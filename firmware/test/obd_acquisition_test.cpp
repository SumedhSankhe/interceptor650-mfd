// Deterministic tests for the acquisition state machine. A scripted adapter model answers with the real
// Interceptor payloads published in tools/obd/reconstructed-64.tsv and with synthetic faults. Run from the
// repository root. All time is explicit and simulated in 10 ms steps.
#include "mfd/obd_acquisition.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>
#include <utility>
#include <string>
#include <vector>
using namespace mfd;
using namespace mfd::obd;

namespace {
// --- payloads from the repository ------------------------------------------------------------------
using Payloads = std::map<std::string, std::map<std::string, std::string>>;  // run -> command -> payload hex

const Payloads &payloads() {
    static const Payloads all = [] {
        Payloads out;
        std::ifstream in("tools/obd/reconstructed-64.tsv");
        assert(in);
        std::string row;
        std::vector<std::string> runs;
        while (std::getline(in, row)) {
            if (!row.empty() && row.back() == '\r') row.pop_back();
            std::istringstream fields(row);
            std::vector<std::string> cells;
            for (std::string cell; std::getline(fields, cell, '\t');) cells.push_back(cell);
            if (runs.empty()) { runs.assign(cells.begin() + 1, cells.end()); continue; }
            for (size_t i = 0; i < runs.size(); ++i) out[runs[i]][cells[0]] = cells[i + 1];
        }
        assert(out.size() == 3);
        return out;
    }();
    return all;
}

std::string spaced(const std::string &hex) {
    std::string out;
    for (size_t i = 0; i < hex.size(); i += 2) out += (i ? " " : "") + hex.substr(i, 2);
    return out;
}
// One ISO 15765-4 single frame with headers on, as the adapter prints it.
std::string frame(const std::string &header, const std::string &cmd, const std::string &payload) {
    const std::string data = "41" + cmd.substr(2) + payload;
    const std::string digits = "0123456789ABCDEF";
    const auto length = data.size() / 2;  // always below 16 for a single frame
    return header + " 0" + digits[length] + " " + spaced(data);
}
constexpr const char *tail = "\r\r>";

struct Reply {
    std::string text;       // empty: the adapter stays silent
    unsigned latency;       // ms from the write to the first byte
    Reply(std::string t = {}, unsigned l = 80) : text(std::move(t)), latency(l) {}
};
using Behaviour = std::function<Reply(const std::string &cmd, unsigned n)>;  // n: how often cmd was written

// The Interceptor as measured. `run` is key-on, idle-1 or idle-2.
Behaviour interceptor(const std::string &run) {
    return [run](const std::string &cmd, unsigned n) -> Reply {
        const auto &p = payloads().at(run);
        if (cmd == "ATE0") return {"ATE0\rOK" + std::string(tail)};
        if (cmd == "ATL0" || cmd == "ATS1" || cmd == "ATH1") return {"OK" + std::string(tail)};
        if (cmd == "ATRV") return {(n ? p.at("ATRV_end") : p.at("ATRV_start")) + tail};
        if (cmd == "0100") return {"SEARCHING...\r" + frame("7E8", cmd, p.at(cmd)) + tail, 120};
        if (p.count(cmd)) return {frame("7E8", cmd, p.at(cmd)) + tail, 100};
        return {"NO DATA" + std::string(tail)};
    };
}

const std::vector<std::string> forbidden = {"ATZ", "ATSP0", "ATSP6", "ATWS", "ATCV", "ATPP", "ATD", "0902", "03", "04",
                                            "07", "0A", "08", "0142", "0900", "0160"};

// --- test bench -------------------------------------------------------------------------------------
struct Bench {
    AcquisitionConfig cfg;
    Acquisition acq;
    Application app{0};
    Behaviour behave;
    std::uint64_t now = 0, link = 0;
    unsigned chunk = 64, connect_delay = 200, drop_delay = 50;
    bool auto_connect = true;
    std::vector<std::string> sent;
    std::vector<TelemetryEvent> events;
    std::map<std::string, unsigned> counts;
    unsigned connects = 0, drops = 0;
    bool awaiting_prompt = false;
    std::uint64_t last_write = 0, connect_at = 0, down_at = 0;
    bool connecting = false, dropping = false;
    struct Incoming { std::uint64_t at, link; std::string bytes; };
    std::vector<Incoming> inbox;

    explicit Bench(Behaviour b, AcquisitionConfig c = {}) : cfg(c), acq(c), behave(std::move(b)) { acq.start(0); }

    void deliver(std::uint64_t id, const std::string &bytes) {
        acq.notify(id, bytes, now);
        if (id == link && bytes.find('>') != std::string::npos) awaiting_prompt = false;
    }
    void lose_link() {  // the adapter link dropped by itself
        if (!link) return;
        acq.link_down(link, now);
        app.set_ecu(false, now);
        link = 0;
        awaiting_prompt = false;
    }
    void handle(const Action &a) {
        switch (a.kind) {
        case ActionKind::None: break;
        case ActionKind::Connect:
            ++connects;
            connecting = true;
            connect_at = now + connect_delay;
            break;
        case ActionKind::Drop:
            assert(a.link == link);
            ++drops;
            dropping = true;
            down_at = now + drop_delay;
            break;
        case ActionKind::Write: {
            assert(a.link == link && !awaiting_prompt);  // at most one outstanding request
            const std::string cmd(a.command);
            // Allowlist: the bytes are exactly an entry of the constant table, never a caller string.
            bool in_table = false;
            for (View w : wire_requests) in_table |= w.data() == a.wire.data() && w.size() == a.wire.size();
            assert(in_table && a.wire.back() == '\r' && a.wire.substr(0, a.wire.size() - 1) == cmd);
            for (const auto &bad : forbidden) assert(cmd != bad);
            sent.push_back(cmd);
            awaiting_prompt = true;
            last_write = now;
            const auto reply = behave(cmd, counts[cmd]++);
            if (reply.text.empty()) break;
            const auto at = now + reply.latency;
            for (size_t i = 0; i < reply.text.size(); i += chunk)
                inbox.push_back({at, link, reply.text.substr(i, chunk)});
            break;
        }
        }
    }
    void drain() {
        while (auto e = acq.take_event()) {
            events.push_back(*e);
            app.ingest(*e, now);
        }
        for (int i = 0; i < 8; ++i) handle(acq.next_action(now));
        while (auto e = acq.take_event()) {
            events.push_back(*e);
            app.ingest(*e, now);
        }
    }
    void step() {
        now += 10;
        if (connecting && now >= connect_at && auto_connect) {
            connecting = false;
            link = app.set_ecu(true, now);
            assert(acq.link_up(link, now));
            awaiting_prompt = false;
        }
        if (dropping && now >= down_at) {
            dropping = false;
            lose_link();
        }
        for (size_t i = 0; i < inbox.size();) {
            if (inbox[i].at <= now) {
                const auto in = inbox[i];
                inbox.erase(inbox.begin() + long(i));
                deliver(in.link, in.bytes);
            } else {
                ++i;
            }
        }
        acq.tick(now);
        drain();
        // A silent link must never be ready: nothing may be overdue while ready() is true.
        // 0100 keeps the long protocol-search deadline until one has succeeded on the link.
        const auto limit = !sent.empty() && sent.back() == "0100" ? cfg.first_deadline_ms : cfg.deadline_ms;
        if (acq.ready(now) && awaiting_prompt && now - last_write >= limit) {
            std::fprintf(stderr, "ready while overdue: now=%llu last_write=%llu state=%s sent=%s\n",
                         (unsigned long long)now, (unsigned long long)last_write,
                         std::string(name(acq.state())).c_str(), sent.empty() ? "-" : sent.back().c_str());
            assert(false);
        }
    }
    void run(std::uint64_t ms) {
        for (const auto end = now + ms; now < end;) step();
    }
    bool run_until(const std::function<bool()> &done, std::uint64_t limit_ms) {
        for (const auto end = now + limit_ms; now < end;) {
            step();
            if (done()) return true;
        }
        return false;
    }
    ApplicationSnapshot snapshot() { app.tick(now); app.publish(); return app.latest(); }
    unsigned count(const std::string &cmd) const {
        unsigned n = 0;
        for (const auto &s : sent) n += s == cmd;
        return n;
    }
    std::vector<TelemetryEvent> of(Metric m, Quality q) const {
        std::vector<TelemetryEvent> out;
        for (const auto &e : events) if (e.metric == m && e.reading.quality == q) out.push_back(e);
        return out;
    }
};

// Drive an Acquisition by hand to a polling state with the measured replies. Returns the last time used.
std::uint64_t to_polling(Acquisition &a, std::uint64_t link, std::uint64_t t) {
    a.start(t);
    assert(a.next_action(t).kind == ActionKind::Connect);
    assert(a.link_up(link, t));
    const auto b = payloads().at("idle-1");
    const std::vector<std::pair<std::string, std::string>> script = {
        {"ATE0", "ATE0\rOK\r\r>"}, {"ATL0", "OK\r\r>"}, {"ATS1", "OK\r\r>"}, {"ATH1", "OK\r\r>"},
        {"0100", frame("7E8", "0100", b.at("0100")) + tail}, {"0120", frame("7E8", "0120", b.at("0120")) + tail},
        {"0140", frame("7E8", "0140", b.at("0140")) + tail}};
    for (const auto &step : script) {
        auto w = a.next_action(t);
        assert(w.kind == ActionKind::Write && std::string(w.command) == step.first);
        t += 50;
        a.notify(link, step.second, t);
        while (auto e = a.take_event()) (void)e;
    }
    assert(a.state() == AcquisitionState::Polling);
    return t;
}

// --- scenarios --------------------------------------------------------------------------------------
void test_sequence_and_values() {
    Bench b(interceptor("idle-1"));
    assert(b.run_until([&] { return b.acq.state() == AcquisitionState::Polling; }, 5000));
    assert(b.connects == 1 && b.acq.link() == b.link && b.link != 0);
    const std::vector<std::string> expected = {"ATE0", "ATL0", "ATS1", "ATH1", "0100", "0120", "0140"};
    assert(b.sent.size() >= 7 && std::vector<std::string>(b.sent.begin(), b.sent.begin() + 7) == expected);
    // 0160 is never requested: the last bit of 0140 is clear
    b.run(15000);
    // Discovery and polling use only the commands that are advertised. Never 0142, which is unsupported.
    assert(b.count("0142") == 0 && b.count("0160") == 0 && b.count("0100") == 1 && b.count("0120") == 1);
    for (const char *cmd : {"010C", "015C", "010F", "ATRV"}) assert(b.count(cmd) >= 15 && b.count(cmd) <= 17);
    // Each metric has been polled about once a second, one request at a time (asserted in the bench).
    assert(b.acq.ready(b.now) && b.acq.ecu_discovered());
    const auto &st = b.acq.stats();
    assert(st.timeouts == 0 && st.desyncs == 0 && st.drops_requested == 0 && st.events_dropped == 0 &&
           st.internal_errors == 0 && st.old_link_input == 0);
    const auto snap = b.snapshot();
    assert(snap.ecu_connected);
    assert(snap.telemetry[3].quality == Quality::Valid && snap.telemetry[3].value == 1622 &&
           snap.telemetry[3].source == Source::Ecu);
    assert(snap.telemetry[0].value == 19 && snap.telemetry[1].value == 18);
    // 0142 is unsupported: reported as such for the ECU source, and the adapter voltage is what is shown.
    const auto unsupported = b.of(Metric::Voltage, Quality::Unsupported);
    assert(unsupported.size() == 1 && unsupported[0].reading.source == Source::Ecu);
    // ATRV: raw reading with its acquisition time, displayed with the single ADR-016 correction.
    assert(snap.adapter_voltage_raw.source == Source::Adapter && snap.adapter_voltage_raw.value == 13.3);
    assert(snap.telemetry[2].source == Source::AdapterCorrected &&
           snap.telemetry[2].value == 13.3 + Telemetry::adapter_voltage_correction_v);
    bool raw_seen = false;
    for (const auto &e : b.events) {
        if (e.metric != Metric::Voltage || e.reading.source != Source::Adapter) continue;
        assert(e.ecu_link == 0 && e.reading.quality == Quality::Valid);  // raw, uncorrected
        raw_seen |= e.reading.value == 13.3;
    }
    assert(raw_seen);
}

void test_documented_runs() {
    struct Run { const char *name; double rpm, oil, volts; };
    for (const auto &run : {Run{"key-on", 0, 17, 10.8}, Run{"idle-1", 1622, 19, 13.3}, Run{"idle-2", 1648.25, 28, 13.1}}) {
        Bench b(interceptor(run.name));
        b.run(8000);
        const auto snap = b.snapshot();
        assert(snap.telemetry[3].value == run.rpm && snap.telemetry[3].quality == Quality::Valid);  // a valid zero
        assert(snap.telemetry[0].value == run.oil && snap.telemetry[1].value == 18);
        assert(snap.adapter_voltage_raw.value == run.volts);
        assert(snap.telemetry[2].value == run.volts + Telemetry::adapter_voltage_correction_v);
    }
}

void test_fragmented_notifications() {
    auto signature = [](unsigned chunk) {
        Bench b(interceptor("idle-1"));
        b.chunk = chunk;
        b.run(6000);
        std::vector<std::string> out = b.sent;
        for (const auto &e : b.events) {
            out.push_back(std::to_string(int(e.metric)) + "/" + std::to_string(int(e.reading.quality)) + "/" +
                          std::to_string(e.reading.value.value_or(-1)) + "/" + std::to_string(e.reading.acquired_ms));
        }
        assert(b.acq.stats().timeouts == 0 && b.acq.ready(b.now));
        return out;
    };
    const auto whole = signature(4096);
    assert(whole.size() > 20);
    for (unsigned chunk = 1; chunk <= 13; ++chunk) assert(signature(chunk) == whole);  // prompt split anywhere
}

void test_silent_peer_is_detected_and_reconnected() {
    // The adapter answers the setup and discovery, then goes silent while still connected.
    auto base = interceptor("idle-1");
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "010C" || cmd == "015C" || cmd == "010F" || cmd == "ATRV") return {""};
        return base(cmd, n);
    });
    assert(b.run_until([&] { return b.acq.state() == AcquisitionState::Polling; }, 5000));
    assert(b.run_until([&] { return b.awaiting_prompt; }, 2000));
    const auto asked = b.last_write;
    assert(b.run_until([&] { return !b.acq.ready(b.now); }, 5000));
    assert(b.now - asked >= b.cfg.deadline_ms && b.now - asked <= b.cfg.deadline_ms + 20);
    assert(b.acq.state() == AcquisitionState::Recovering && b.drops == 0);
    assert(b.sent.size() == 8);  // nothing was sent while waiting for the prompt
    assert(b.run_until([&] { return b.drops == 1; }, 5000));
    assert(b.now - asked >= b.cfg.deadline_ms + b.cfg.grace_ms && b.now - asked <= b.cfg.deadline_ms + b.cfg.grace_ms + 20);
    assert(b.acq.stats().desyncs == 1 && b.sent.size() == 8);
    // A missed poll is a failure, never a value.
    assert(b.of(Metric::Rpm, Quality::Valid).empty() && b.of(Metric::Rpm, Quality::Error).size() == 1);
    // The link is renewed with bounded backoff, any number of times, and never reported ready while silent.
    b.run(150000);
    assert(b.connects >= 4 && b.connects <= 14);
    assert(b.acq.failed_links() >= 4);
    assert(b.acq.connect_due() <= b.now + b.cfg.backoff_max_ms);
    for (const auto &e : b.events) assert(e.metric != Metric::Rpm || e.reading.quality != Quality::Valid);
}

void test_slow_replies_drop_after_repeated_timeouts() {
    // Every poll is answered after its deadline but inside the grace period: alive, but never in time.
    auto base = interceptor("idle-1");
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        auto r = base(cmd, n);
        if (cmd == "010C" || cmd == "015C" || cmd == "010F" || cmd == "ATRV") r.latency = 2500;
        return r;
    });
    b.run(40000);
    assert(b.acq.stats().late_replies >= 2 && b.drops >= 1);
    for (const auto &e : b.events) assert(!e.reading.value || e.metric == Metric::Voltage);  // only the unsupported-0142 event
    assert(b.of(Metric::Rpm, Quality::Valid).empty() && b.of(Metric::Oil, Quality::Valid).empty());
    assert(b.acq.stats().desyncs == 0);
}

void test_late_reply_never_yields_a_value() {
    auto base = interceptor("idle-1");
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "010C" && n == 4) return {frame("7E8", cmd, "1234") + tail, 2500};  // 1165 rpm, late
        return base(cmd, n);
    });
    b.run(20000);
    for (const auto &e : b.events) assert(e.reading.value != 1165);
    const auto &st = b.acq.stats();
    assert(st.timeouts == 1 && st.late_replies == 1 && st.desyncs == 0 && b.drops == 0);
    assert(b.acq.consecutive_timeouts() == 0 && b.acq.ready(b.now));
    assert(b.of(Metric::Rpm, Quality::Error).size() == 1);   // the missed poll
    assert(b.snapshot().telemetry[3].value == 1622);         // polling resumed
    assert(b.snapshot().telemetry[3].quality == Quality::Valid);

    // A reply later than the grace period: desync and a new link. Bytes arrive for the old link and are dropped.
    Bench c([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "010C" && n == 2) return {frame("7E8", cmd, "1234") + tail, 6000};
        return base(cmd, n);
    });
    c.run(30000);
    for (const auto &e : c.events) assert(e.reading.value != 1165);
    assert(c.acq.stats().desyncs == 1 && c.drops == 1 && c.connects >= 2);
    assert(c.acq.stats().old_link_input >= 1);
}

void test_deadlines() {
    // First 0100 gets 8 s for the protocol search. 7 s is in time.
    auto base = interceptor("idle-1");
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        auto r = base(cmd, n);
        if (cmd == "0100") r.latency = 7000;
        return r;
    });
    b.run(12000);
    assert(b.acq.stats().timeouts == 0 && b.acq.ecu_discovered() && b.count("0120") == 1);
    // Beyond 8 s the first 0100 misses its deadline. The late reply is discarded, nothing is learned from it,
    // and 0100 is asked again later with the long deadline. ATRV keeps being polled meanwhile.
    Bench c([base](const std::string &cmd, unsigned n) -> Reply {
        auto r = base(cmd, n);
        if (cmd == "0100" && n == 0) r.latency = 9000;
        return r;
    });
    c.run(10500);
    assert(c.acq.stats().timeouts == 1 && c.acq.stats().late_replies == 1 && !c.acq.ecu_discovered());
    assert(c.count("0120") == 0 && c.count("010C") == 0);  // support is unknown, so nothing is polled
    assert(c.of(Metric::Rpm, Quality::Valid).empty() && c.snapshot().telemetry[3].quality == Quality::Missing);
    c.run(20000);
    assert(c.acq.ecu_discovered() && c.count("0100") == 2 && c.count("010C") > 5 && c.drops == 0);

    // Exact boundary of a 2 s deadline, by hand.
    Acquisition a;
    auto t = to_polling(a, 1, 0);
    t += 1000;
    auto w = a.next_action(t);
    assert(w.kind == ActionKind::Write);
    const auto sent_at = t;
    a.notify(1, "OK", sent_at + 1999);  // not a reply to this request, no prompt yet: still waiting
    a.tick(sent_at + 1999);
    assert(a.state() == AcquisitionState::Polling && a.ready(sent_at + 1999));
    a.tick(sent_at + 2000);
    assert(a.state() == AcquisitionState::Recovering && !a.ready(sent_at + 2000));
    assert(a.next_action(sent_at + 2000).kind == ActionKind::None);
}

void test_failures_and_malformed_data() {
    auto base = interceptor("idle-1");
    const std::vector<std::string> faults = {
        "NO DATA", "STOPPED", "BUFFER FULL", "?", "CAN ERROR", "UNABLE TO CONNECT",
        "SEARCHING...\rUNABLE TO CONNECT",
        "7E8 03 41 5C",              // short frame
        "7E8 04 41 5C 3B 00",        // two data bytes for a one-byte PID
        "7E8 03 41 0F 3A",           // answers another PID
        "7E8 03 7F 09 12",           // negative response to another service
        "7E8 03 7F 01 12",           // negative response to this service
        "7e8 03 41 5C 3B",           // lower case header
        "\xFF\xFE garbage",
        std::string(5000, 'A'),      // overflows the 4 kB reply buffer
        "",                          // prompt only
    };
    Bench b([base, faults](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "015C" && n >= 2 && n < 2 + faults.size()) return {faults[n - 2] + tail};
        if (cmd == "ATRV" && n == 3) return {"NO DATA" + std::string(tail)};
        return base(cmd, n);
    });
    b.run(40000);
    // The adapter kept answering, so the link stays up and no fault becomes a value.
    assert(b.drops == 0 && b.acq.stats().timeouts == 0 && b.acq.state() == AcquisitionState::Polling);
    assert(b.of(Metric::Oil, Quality::Error).size() == faults.size());
    for (const auto &e : b.of(Metric::Oil, Quality::Valid)) assert(e.reading.value == 19);
    assert(b.of(Metric::Voltage, Quality::Error).size() == 1);
    assert(b.snapshot().telemetry[0].value == 19 && b.snapshot().telemetry[0].quality == Quality::Valid);
    assert(b.snapshot().telemetry[2].quality == Quality::Valid);  // one failed ATRV did not erase the voltage
    // A failure alone, with nothing valid to keep, is visible as Error and then ages out to Stale.
    Bench c([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "015C") return {"NO DATA" + std::string(tail)};
        return base(cmd, n);
    });
    c.run(3000);
    assert(c.snapshot().telemetry[0].quality == Quality::Error && !c.snapshot().telemetry[0].value);
    c.run(6000);
    assert(c.snapshot().telemetry[0].quality == Quality::Error);  // refreshed by each failed poll
    assert(c.acq.state() == AcquisitionState::Polling && c.drops == 0);
}

void test_unsupported_and_unknown_support() {
    auto base = interceptor("idle-1");
    // 0140 read, oil temperature bit clear: Unsupported, and 015C is never requested.
    Bench a([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "0140") return {frame("7E8", cmd, "00000000") + tail};
        return base(cmd, n);
    });
    a.run(6000);
    assert(a.count("015C") == 0 && a.count("010C") > 3);
    assert(a.snapshot().telemetry[0].quality == Quality::Unsupported && a.snapshot().telemetry[0].source == Source::Ecu);
    assert(a.of(Metric::Oil, Quality::Unsupported).size() == 1);
    // 0120 never succeeds: the 0x40 range is never read, so oil temperature support is UNKNOWN. That is Missing,
    // never Error and never polled. The attempts are bounded.
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "0120") return {"NO DATA" + std::string(tail)};
        return base(cmd, n);
    });
    b.run(40000);
    assert(b.count("0120") == b.cfg.range_attempts && b.count("0140") == 0 && b.count("015C") == 0);
    assert(!b.acq.support().supports(0x5C).has_value());
    assert(b.snapshot().telemetry[0].quality == Quality::Missing && !b.snapshot().telemetry[0].value);
    for (const auto &e : b.events) assert(e.metric != Metric::Oil);
    assert(b.count("010C") > 10 && b.snapshot().telemetry[3].quality == Quality::Valid);
    // Nothing advertises the next range: 0100 alone is read.
    Bench c([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "0100") return {"SEARCHING...\r" + frame("7E8", cmd, "B7BEC010") + tail};
        return base(cmd, n);
    });
    c.run(4000);
    assert(c.count("0120") == 0 && c.snapshot().telemetry[0].quality == Quality::Missing && c.count("015C") == 0);
}

void test_ecu_unavailable_then_available() {
    // Key off: the adapter answers 0100 promptly with an error. Adapter polling goes on, the ECU PIDs wait.
    auto base = interceptor("idle-1");
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "0100" && n < 2) return {"SEARCHING...\rUNABLE TO CONNECT" + std::string(tail), 3000};
        return base(cmd, n);
    });
    b.run(8000);
    assert(b.acq.state() == AcquisitionState::Polling && !b.acq.ecu_discovered());
    assert(b.count("010C") == 0 && b.count("ATRV") >= 3 && b.snapshot().telemetry[3].quality == Quality::Missing);
    b.run(15000);
    assert(b.acq.ecu_discovered() && b.count("0100") == 3 && b.count("010C") > 3);
    assert(b.drops == 0 && b.acq.stats().timeouts == 0);  // prompted errors prove the adapter is alive
    assert(b.snapshot().telemetry[3].value == 1622);
}

void test_conflicting_responders() {
    auto base = interceptor("idle-1");
    auto both = [](const std::string &cmd, const std::string &p1, const std::string &p2) {
        return frame("7E8", cmd, p1) + "\r" + frame("7E9", cmd, p2) + tail;
    };
    Bench b([base, both](const std::string &cmd, unsigned n) -> Reply {
        const auto &p = payloads().at("idle-1");
        if (cmd == "0100" || cmd == "0120" || cmd == "0140") return {both(cmd, p.at(cmd), p.at(cmd)), 100};
        if (cmd == "010C") return {both(cmd, "1958", n < 4 ? "1959" : "1958"), 100};
        return base(cmd, n);
    });
    b.run(10000);
    assert(b.acq.support().size() == 2);
    assert(b.of(Metric::Rpm, Quality::Error).size() == 4);  // differing values from advertising responders
    for (const auto &e : b.of(Metric::Rpm, Quality::Valid)) assert(e.reading.value == 1622);
    assert(!b.of(Metric::Rpm, Quality::Valid).empty() && b.drops == 0);
}

void test_adapter_setup_failures() {
    auto base = interceptor("idle-1");
    // ATH1 refused: responders could not be told apart, so no ECU request is sent. The link is renewed.
    Bench a([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "ATH1") return {"?" + std::string(tail)};
        return base(cmd, n);
    });
    a.run(30000);
    assert(a.count("0100") == 0 && a.count("ATH1") >= 2 && a.drops >= 2 && a.connects >= 3);
    assert(a.acq.failed_links() >= 2 && a.of(Metric::Rpm, Quality::Valid).empty());
    // A silent ATE0 is detected within deadline plus grace.
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "ATE0") return {""};
        return base(cmd, n);
    });
    b.run(20000);
    assert(b.count("ATL0") == 0 && b.drops >= 1 && b.acq.state() != AcquisitionState::Polling);
}

void test_reconnect_resets_and_ignores_old_link_bytes() {
    // By hand: link 1 drops mid-request; link 2's request must not be completed by link 1's bytes.
    Acquisition a;
    a.start(0);
    assert(a.next_action(0).kind == ActionKind::Connect);
    assert(a.link_up(1, 10));
    auto w = a.next_action(10);
    assert(w.kind == ActionKind::Write && w.command == "ATE0" && w.link == 1);
    a.link_down(1, 50);  // mid-request
    assert(a.state() == AcquisitionState::Waiting && a.link() == 0);
    assert(a.next_action(50).kind == ActionKind::None);  // backoff first
    const auto due = a.connect_due();
    assert(due > 50 && due <= 50 + 2 * 1000);
    assert(a.next_action(due).kind == ActionKind::Connect);
    assert(a.link_up(2, due + 100));
    w = a.next_action(due + 100);
    assert(w.kind == ActionKind::Write && w.command == "ATE0" && w.link == 2);
    // Old-link bytes, even a complete reply with a prompt, change nothing.
    a.notify(1, "ATE0\rOK\r\r>", due + 110);
    assert(a.stats().old_link_input == 1 && a.state() == AcquisitionState::Init);
    assert(a.next_action(due + 110).kind == ActionKind::None);  // still waiting for link 2's reply
    a.link_down(1, due + 115);  // a late disconnect report for the old link is not the new link going down
    assert(a.stats().old_link_input == 2 && a.link() == 2 && a.state() == AcquisitionState::Init);
    a.notify(2, "ATE0\rOK\r\r>", due + 120);
    w = a.next_action(due + 120);
    assert(w.kind == ActionKind::Write && w.command == "ATL0");

    // Bitmaps and header mode do not survive a link: after a reconnect everything is unknown again.
    Acquisition c;
    auto t = to_polling(c, 1, 0);
    assert(c.support().supports(0x5C) == true && c.ecu_discovered());
    c.link_down(1, t + 10);
    assert(!c.support().supports(0x5C).has_value() && !c.ecu_discovered() && c.support().size() == 0);
    t = c.connect_due();
    assert(c.next_action(t).kind == ActionKind::Connect);
    assert(c.link_up(2, t));
    w = c.next_action(t);
    assert(w.kind == ActionKind::Write && w.command == "ATE0");  // setup is repeated, headers included

    // Through the bench: the link drops while a request is outstanding and its reply arrives after the
    // reconnect, tagged with the old link. It never yields a value.
    auto base = interceptor("idle-1");
    AcquisitionConfig fast;
    fast.backoff_initial_ms = 100;
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "010C" && n == 3) return {frame("7E8", cmd, "1234") + tail, 3000};
        return base(cmd, n);
    }, fast);
    assert(b.run_until([&] { return b.counts["010C"] == 4 && b.awaiting_prompt; }, 20000));
    const auto old_link = b.link;
    b.lose_link();
    b.run(10000);
    assert(b.link != old_link && b.link != 0 && b.connects >= 2);
    for (const auto &e : b.events) assert(e.reading.value != 1165);
    assert(b.acq.stats().old_link_input >= 1);
    assert(b.snapshot().telemetry[3].value == 1622 && b.acq.ready(b.now));
}

void test_reconnect_backoff_is_bounded() {
    AcquisitionConfig cfg;
    Acquisition a(cfg);
    a.start(0);
    std::uint64_t t = 0, last_delay = 0;
    std::vector<std::uint64_t> delays;
    for (int i = 0; i < 9; ++i) {
        assert(a.next_action(t).kind == ActionKind::Connect);
        a.connect_failed(t);
        const auto delay = a.connect_due() - t;
        assert(delay >= last_delay && delay <= cfg.backoff_max_ms);
        delays.push_back(delay);
        last_delay = delay;
        assert(a.state() == AcquisitionState::Waiting && a.next_action(t + delay - 1).kind == ActionKind::None);
        t += delay;
    }
    assert(delays.front() == 2000 && delays[1] == 4000 && delays.back() == cfg.backoff_max_ms);
    // A connect that never reports back times out the same way.
    assert(a.next_action(t).kind == ActionKind::Connect);
    a.tick(t + cfg.connect_timeout_ms);
    assert(a.state() == AcquisitionState::Waiting);
    // A healthy link, polling for stable_ms, resets the backoff.
    t = a.connect_due();
    t = to_polling(a, 5, t);  // starts again from Waiting: link_up while Connecting is accepted
    t += cfg.stable_ms;
    a.link_down(5, t);
    assert(a.failed_links() == 0 && a.connect_due() - t == cfg.backoff_initial_ms);
}

void test_stop_and_input_hygiene() {
    Acquisition a;
    auto t = to_polling(a, 1, 0);
    a.stop(t + 10);
    auto d = a.next_action(t + 10);
    assert(d.kind == ActionKind::Drop && d.link == 1 && a.next_action(t + 11).kind == ActionKind::None);
    // The drop is repeated if the transport never reports it.
    assert(a.next_action(t + 10 + AcquisitionConfig{}.drop_retry_ms).kind == ActionKind::Drop);
    a.link_down(1, t + 6000);
    assert(a.state() == AcquisitionState::Idle && a.next_action(t + 100000).kind == ActionKind::None);
    // Input hygiene: link id 0, a disabled machine and a clock that goes backwards.
    assert(!a.link_up(0, t + 7000) && !a.link_up(3, t + 7000));
    Acquisition c;
    t = to_polling(c, 1, 100);
    c.tick(t - 1);
    assert(c.stats().clock_regressions == 1);
    c.notify(1, "7E8 04 41 0C 1A F8\r\r>", t + 5);  // unsolicited: nothing is outstanding
    assert(c.stats().unsolicited_bytes == 1 && !c.take_event());
    c.write_failed(1, t + 6);
    assert(c.next_action(t + 6).kind == ActionKind::Drop && c.stats().write_failures == 1);
}

void test_cadence_is_configurable() {
    AcquisitionConfig cfg;
    cfg.poll_rpm_ms = 250;
    cfg.poll_oil_ms = 2000;
    cfg.poll_voltage_ms = 5000;
    Bench b(interceptor("idle-1"), cfg);
    b.run(21000);
    assert(b.count("010C") >= 70 && b.count("010C") <= 84);
    assert(b.count("015C") >= 9 && b.count("015C") <= 11);
    assert(b.count("ATRV") >= 3 && b.count("ATRV") <= 5);
    assert(b.count("010F") >= 17 && b.count("010F") <= 21);
}
} // namespace

int main() {
    test_sequence_and_values();
    test_documented_runs();
    test_fragmented_notifications();
    test_silent_peer_is_detected_and_reconnected();
    test_slow_replies_drop_after_repeated_timeouts();
    test_late_reply_never_yields_a_value();
    test_deadlines();
    test_failures_and_malformed_data();
    test_unsupported_and_unknown_support();
    test_ecu_unavailable_then_available();
    test_conflicting_responders();
    test_adapter_setup_failures();
    test_reconnect_resets_and_ignores_old_link_bytes();
    test_reconnect_backoff_is_bounded();
    test_stop_and_input_hygiene();
    test_cadence_is_configurable();
    std::cout << "OBD acquisition assertions passed\n";
}
