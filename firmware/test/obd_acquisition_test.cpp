#include "mfd/application.hpp"
// Deterministic tests for the acquisition state machine. A scripted adapter model answers with the real
// Interceptor payloads published in tools/obd/reconstructed-64.tsv and with synthetic faults. Run from the
// repository root. All time is explicit and simulated in 10 ms steps.
#include "mfd/obd_acquisition.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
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

// SYNTHETIC: the bike advertises 0101 0103 0108 0109 0112 011C 0121 but no payload for them has been captured.
// These values only exercise the plumbing. They are not measurements.
const std::map<std::string, std::string> &synthetic_payloads() {
    static const std::map<std::string, std::string> p = {
        {"0101", "00070000"}, {"0103", "0200"}, {"0108", "80"}, {"0109", "81"}, {"0112", "01"}, {"011C", "06"},
        {"0121", "0000"}};
    return p;
}

// The Interceptor as measured. `run` is key-on, idle-1 or idle-2.
Behaviour interceptor(const std::string &run) {
    return [run](const std::string &cmd, unsigned n) -> Reply {
        const auto &p = payloads().at(run);
        if (cmd == "ATE0") return {"ATE0\rOK" + std::string(tail)};
        if (cmd == "ATL0" || cmd == "ATS1" || cmd == "ATH1") return {"OK" + std::string(tail)};
        if (cmd == "ATRV") return {(n ? p.at("ATRV_end") : p.at("ATRV_start")) + tail};
        if (cmd == "0100") return {"SEARCHING...\r" + frame("7E8", cmd, p.at(cmd)) + tail, 120};
        if (p.count(cmd)) return {frame("7E8", cmd, p.at(cmd)) + tail, 100};
        if (synthetic_payloads().count(cmd)) return {frame("7E8", cmd, synthetic_payloads().at(cmd)) + tail, 100};
        if (cmd == "03" || cmd == "07" || cmd == "0A")  // SYNTHETIC: no code read has been captured on the bike
            return {"7E8 02 " + std::string(cmd == "03" ? "43" : cmd == "07" ? "47" : "4A") + " 00" + tail, 90};
        return {"NO DATA" + std::string(tail)};
    };
}

// Never sent, whatever the ECU advertises. 03, 07 and 0A are the read-only code services and 0900, 0904 and 0906
// the read-only Mode 09 reads; 02, 04 (clear), 08 and every other Mode 09 PID, above all 0902 (VIN), never are.
const std::vector<std::string> forbidden = {"ATZ", "ATSP0", "ATSP6", "ATWS", "ATCV", "ATPP", "ATD", "0902", "04",
                                            "08", "0201", "0202", "0160", "0901", "0903", "0905", "0907", "0908",
                                            "090A", "09"};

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
    ParameterStore params{parameter_config(cfg)};  // as the board does: staleness follows the poll intervals
    DtcStore dtcs;
    std::vector<ParameterEvent> pevents;
    std::vector<std::pair<std::uint64_t, DtcRead>> dreads;  // time applied, read
    std::vector<Mode09Read> m09reads;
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
        params.begin_link(0);
        dtcs.begin_link(0);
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
    void collect() {
        while (auto e = acq.take_event()) {
            events.push_back(*e);
            app.ingest(*e, now);
        }
        while (auto e = acq.take_parameter()) {
            pevents.push_back(*e);
            params.apply(*e, now);
        }
        while (auto r = acq.take_mode09()) m09reads.push_back(*r);
        while (const DtcRead *r = acq.peek_dtc()) {
            dreads.emplace_back(now, *r);
            dtcs.apply(*r, now);
            acq.pop_dtc();
        }
    }
    void drain() {
        collect();
        for (int i = 0; i < 8; ++i) handle(acq.next_action(now));
        collect();
    }
    void step() {
        now += 10;
        if (connecting && now >= connect_at && auto_connect) {
            connecting = false;
            link = app.set_ecu(true, now);
            assert(acq.link_up(link, now));
            params.begin_link(link);
            dtcs.begin_link(link);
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

// --- all-PID acquisition, trouble codes and cadence ---------------------------------------------------

// Latency model for the cadence tests: reproducible pseudo-random replies in [lo, hi] ms. The measured replies of
// the Interceptor over the Vgate adapter are about 60 to 250 ms.
Behaviour jittery(Behaviour base, unsigned lo, unsigned hi) {
    std::uint32_t state = 12345;
    return [base, state, lo, hi](const std::string &cmd, unsigned n) mutable -> Reply {
        auto r = base(cmd, n);
        state = state * 1664525u + 1013904223u;
        if (cmd.size() >= 2 && cmd != "0100") r.latency = lo + (state >> 16) % (hi - lo + 1);
        return r;
    };
}

struct Gaps { unsigned count = 0; std::uint64_t first = 0, last = 0, max_gap = 0; };
Gaps gaps_of(const std::vector<std::uint64_t> &times, std::uint64_t from) {
    Gaps g;
    std::uint64_t prev = 0;
    for (auto t : times) {
        if (t < from) continue;
        if (prev) g.max_gap = std::max(g.max_gap, t - prev);
        if (!g.count) g.first = t;
        g.last = t;
        prev = t;
        ++g.count;
    }
    return g;
}
std::vector<std::uint64_t> times_of(const Bench &b, unsigned pid) {
    std::vector<std::uint64_t> out;
    for (const auto &e : b.pevents) if (e.pid == pid && e.quality == Quality::Valid) out.push_back(e.acquired_ms);
    return out;
}
std::vector<std::uint64_t> voltage_times(const Bench &b) {
    std::vector<std::uint64_t> out;
    for (const auto &e : b.events)
        if (e.metric == Metric::Voltage && e.reading.source == Source::Adapter && e.reading.quality == Quality::Valid)
            out.push_back(e.reading.acquired_ms);
    return out;
}

void test_every_advertised_pid_is_polled_and_stored() {
    Bench b(interceptor("idle-1"));
    b.run(130000);
    const auto &st = b.acq.stats();
    assert(st.timeouts == 0 && st.desyncs == 0 && st.drops_requested == 0 && st.events_dropped == 0 &&
           st.internal_errors == 0 && st.old_link_input == 0);
    // Exactly the PIDs the bitmaps advertise were requested, plus the bitmaps and the code services.
    const char *advertised[] = {"0101", "0103", "0104", "0106", "0107", "0108", "0109", "010B", "010C", "010D", "010E",
                                "010F", "0111", "0112", "011C", "0121", "015C"};
    const char *unsupported[] = {"0105", "0142", "011F", "012F", "0160"};
    for (auto cmd : advertised) assert(b.count(cmd) >= 2);
    for (auto cmd : unsupported) assert(b.count(cmd) == 0);
    for (const auto &cmd : b.sent) {
        const bool known = cmd.rfind("AT", 0) == 0 || cmd == "0100" || cmd == "0120" || cmd == "0140" || cmd == "0900" || cmd == "03" ||
                           cmd == "07" || cmd == "0A" || std::find(std::begin(advertised), std::end(advertised), cmd) !=
                           std::end(advertised);
        assert(known);
    }
    // Store: every advertised PID holds its measured raw bytes (synthetic for the ones never captured).
    struct Expect { unsigned pid; const char *raw; double value; };
    for (auto e : {Expect{0x0C, "19 58", 1622}, Expect{0x5C, "3B", 19}, Expect{0x0F, "3A", 18}, Expect{0x0B, "3E", 62},
                   Expect{0x04, "3C", 23.5}, Expect{0x0E, "AA", 21}, Expect{0x0D, "00", 0}, Expect{0x11, "28", 15.7},
                   Expect{0x06, "80", 0}, Expect{0x07, "81", 0.8}, Expect{0x08, "80", 0}, Expect{0x09, "81", 0.8},
                   Expect{0x21, "00 00", 0}}) {
        const auto *entry = b.params.find(e.pid);
        assert(entry && entry->quality == Quality::Valid && b.params.quality(*entry, b.now) == Quality::Valid);
        std::string hexed;
        for (unsigned i = 0; i < entry->raw_len; ++i) { char t[4]; std::snprintf(t, sizeof t, "%s%02X", i ? " " : "", unsigned(entry->raw[i])); hexed += t; }
        assert(hexed == e.raw && std::fabs(entry->fields[0].value - e.value) < 0.05 && entry->link == b.link);
    }
    for (unsigned pid : {0x01u, 0x03u, 0x12u, 0x1Cu}) {  // synthetic coded payloads
        const auto *entry = b.params.find(pid);
        assert(entry->quality == Quality::Valid && entry->field_count >= 1 && b.params.quality(*entry, b.now) == Quality::Valid);
    }
    assert(b.params.find(0x1C)->fields[0].label == "EOBD (Europe)" && b.params.find(0x12)->fields[0].value == 1);
    for (unsigned pid : {0x05u, 0x42u, 0x1Fu, 0x2Fu}) assert(b.params.find(pid)->quality == Quality::Unsupported);
    // Slow and once-per-link groups follow their intervals: a read at start, then every 10 s or 60 s after the last.
    // The short-term trims and 0103 are medium (every 3 s) since #127; the long-term trims stay slow. The status word
    // 0101 has its own 5 s tier (bike status on the face).
    assert(b.count("0107") >= 11 && b.count("0107") <= 14 && b.count("0121") == 3);
    assert(b.count("0101") >= 25 && b.count("0101") <= 27);
    assert(b.count("0106") >= 40 && b.count("0106") <= 46 && b.count("0103") >= 40 && b.count("0103") <= 46);
    // Mode 09 is asked once per boot: the simulator-style NO DATA for 0900 ends it, so 0904 and 0906 are never sent.
    assert(b.count("0900") == 1 && b.count("0904") == 0 && b.count("0906") == 0);
    // Trouble codes: after the first bitmap, once per link and then every 60 s. "No codes" in all three modes.
    assert(b.count("03") == 3 && b.count("07") == 3 && b.count("0A") == 3);
    const auto first_code = std::find(b.sent.begin(), b.sent.end(), "03") - b.sent.begin();
    assert(first_code > std::find(b.sent.begin(), b.sent.end(), "0100") - b.sent.begin());
    for (auto mode : {DtcMode::Stored, DtcMode::Pending, DtcMode::Permanent}) {
        const auto &l = b.dtcs.list(mode);
        assert(l.status == DtcStatus::None && l.count == 0 && l.link == b.link && l.layout == 1);
        assert(!b.dtcs.stale(mode, b.now, DtcStore::default_stale_ms));
    }
    assert(b.dreads.size() == 9);
    // Telemetry is untouched: 0142 is unsupported and the voltage comes from ATRV.
    const auto snap = b.snapshot();
    assert(snap.telemetry[3].value == 1622 && snap.telemetry[2].source == Source::AdapterCorrected);
}

void test_trouble_code_results() {
    // SYNTHETIC replies: stored codes in three frames, pending NO DATA, permanent a negative response. The first
    // pending read is also late (after the deadline): its result is a timeout, never a list.
    auto base = interceptor("idle-1");
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "03")
            return {"7E8 10 10 43 07 01 33 02 34\r7E8 21 03 01 04 20 05 01 06\r7E8 22 02 07 03 00 00 00 00\r\r>", 150};
        if (cmd == "07") return n == 0 ? Reply{"NO DATA\r\r>", 2300} : Reply{"NO DATA\r\r>", 90};
        if (cmd == "0A") return {"7E8 03 7F 0A 12\r\r>", 90};
        return base(cmd, n);
    });
    b.run(9000);
    const auto &stored = b.dtcs.list(DtcMode::Stored);
    assert(stored.status == DtcStatus::Ok && stored.count == 7 && std::string(stored.codes[3].text.data()) == "P0420" &&
           stored.codes[3].raw[0] == 0x04 && stored.codes[3].raw[1] == 0x20 && stored.codes[0].responder.view() == "7E8");
    const auto &pending = b.dtcs.list(DtcMode::Pending);
    assert(pending.status == DtcStatus::Timeout && pending.count == 0);  // the late reply is never a list
    assert(b.acq.stats().late_replies == 1 && b.drops == 0);
    const auto &permanent = b.dtcs.list(DtcMode::Permanent);
    assert(permanent.status == DtcStatus::Error && permanent.negative_code == 0x12 && permanent.count == 0);
    // "None", "no data", "error" and "timeout" are four different things.
    assert(stored.status != pending.status && pending.status != permanent.status);
    assert(b.acq.stats().events_dropped == 0 && b.acq.stats().timeouts == 1);
    // After the next interval every mode is read again. The pending read now answers NO DATA in time.
    const auto stored_at = stored.read_ms;
    b.run(61000);
    assert(b.count("03") == 2 && b.dtcs.list(DtcMode::Stored).read_ms >= stored_at + 59000);
    assert(b.dtcs.list(DtcMode::Pending).status == DtcStatus::NoData && b.dtcs.list(DtcMode::Stored).count == 7);
}

void test_codes_need_an_ecu() {
    // No ECU answers 0100: no code service and no PID request is ever sent.
    Bench b([](const std::string &cmd, unsigned) -> Reply {
        if (cmd == "ATE0") return {"ATE0\rOK\r\r>"};
        if (cmd == "ATL0" || cmd == "ATS1" || cmd == "ATH1") return {"OK\r\r>"};
        if (cmd == "ATRV") return {"12.1V\r\r>"};
        return {"UNABLE TO CONNECT\r\r>", 150};
    });
    b.run(40000);
    for (const auto &cmd : b.sent) assert(cmd.rfind("AT", 0) == 0 || cmd == "0100");
    assert(b.dreads.empty() && b.pevents.empty() && b.dtcs.list(DtcMode::Stored).status == DtcStatus::NotRead);
}

// All 17 advertised PIDs plus the code reads, one request at a time, with reply latency drawn from [lo, hi] ms.
// The priority metrics (010C, 015C, 010F, ATRV) must keep about one update a second whatever the others cost.
struct CadenceResult { double medium_not_valid_percent; unsigned medium_min_count; std::uint64_t medium_max_gap; };
CadenceResult check_priority_cadence(unsigned lo, unsigned hi) {
    Bench b(jittery(interceptor("idle-1"), lo, hi));
    unsigned priority_samples = 0, priority_bad = 0, medium_samples = 0, medium_bad = 0;
    const std::uint64_t start = 15000, end = 135000;
    b.run(start);
    while (b.now < end) {
        b.run(100);
        for (unsigned pid : {0x0Cu, 0x5Cu, 0x0Fu}) {
            ++priority_samples;
            priority_bad += b.params.quality(*b.params.find(pid), b.now) != Quality::Valid;
        }
        for (unsigned pid : {0x11u, 0x0Bu, 0x04u, 0x0Eu, 0x0Du, 0x06u, 0x08u, 0x03u}) {
            ++medium_samples;
            medium_bad += b.params.quality(*b.params.find(pid), b.now) != Quality::Valid;
        }
    }
    assert(b.acq.stats().timeouts == 0 && b.acq.stats().drops_requested == 0 && b.acq.stats().events_dropped == 0 &&
           b.acq.stats().late_replies == 0);
    const double span = double(end - start) / 1000.0;
    const std::vector<std::vector<std::uint64_t>> series = {times_of(b, 0x0C), times_of(b, 0x5C), times_of(b, 0x0F),
                                                            voltage_times(b)};
    for (const auto &times : series) {
        const auto g = gaps_of(times, start);
        const double rate = (g.count - 1) / (double(g.last - g.first) / 1000.0);
        std::fprintf(stderr, "latency %u-%u ms: priority n=%u rate=%.3f/s max_gap=%llu ms\n", lo, hi, g.count, rate,
                     (unsigned long long)g.max_gap);
        assert(g.count >= unsigned(span) - 2 && g.count <= unsigned(span) + 2);  // about one a second
        assert(rate > 0.97 && rate < 1.03);
        assert(g.max_gap <= 2000);  // measured maximum is below 1.6 s; a single non-priority request can delay a round
    }
    assert(priority_bad == 0);  // the priority parameters were never stale, sampled every 100 ms
    CadenceResult r{100.0 * medium_bad / medium_samples, ~0u, 0};
    for (unsigned pid : {0x11u, 0x0Bu, 0x04u, 0x0Eu, 0x0Du, 0x06u, 0x08u, 0x03u}) {
        const auto g = gaps_of(times_of(b, pid), start);
        std::fprintf(stderr, "latency %u-%u ms: medium %02X n=%u max_gap=%llu ms\n", lo, hi, pid, g.count,
                     (unsigned long long)g.max_gap);
        r.medium_min_count = std::min(r.medium_min_count, g.count);
        r.medium_max_gap = std::max(r.medium_max_gap, g.max_gap);
    }
    // The slower groups are served at their own pace, without starving whatever the latency.
    for (unsigned pid : {0x07u, 0x09u}) {
        const auto g = gaps_of(times_of(b, pid), start);
        std::fprintf(stderr, "latency %u-%u ms: slow %02X n=%u max_gap=%llu ms\n", lo, hi, pid, g.count,
                     (unsigned long long)g.max_gap);
        assert(g.count >= 8 && g.count <= 14 && g.max_gap <= 20000);
    }
    assert(b.count("03") >= 2 && b.count("03") <= 3);  // each 60 s
    // The status word 0101 every 5 s (bike status), within its 15 s staleness window whatever the latency.
    const auto status = gaps_of(times_of(b, 0x01), start);
    std::fprintf(stderr, "latency %u-%u ms: status 01 n=%u max_gap=%llu ms\n", lo, hi, status.count,
                 (unsigned long long)status.max_gap);
    assert(status.count + 2 >= unsigned(span / 5) && status.max_gap < 15000);
    // #127: loop status and the short-term trims are medium (3 s) and stayed fresh like the other medium PIDs.
    for (unsigned pid : {0x03u, 0x06u, 0x08u}) assert(b.params.quality(*b.params.find(pid), b.now) == Quality::Valid);
    return r;
}

void test_priority_cadence_with_everything_advertised() {
    // Medium PIDs poll every 3 s (owner, 2026-12-02), a load the link carries at any measured latency.
    // Replies measured on the motorcycle at idle took 59-120 ms: every medium PID keeps its 3 s cadence, never stale.
    const auto idle = check_priority_cadence(59, 120);
    std::fprintf(stderr, "idle: medium not valid %.2f%% min_n=%u max_gap=%llu\n", idle.medium_not_valid_percent,
                 idle.medium_min_count, (unsigned long long)idle.medium_max_gap);
    assert(idle.medium_not_valid_percent == 0 && idle.medium_min_count >= 38 && idle.medium_max_gap <= 4000);
    // The wider 60-250 ms span (key-on replies were up to 254 ms, mean 155 ms here). Since #127 added three medium
    // PIDs (0106, 0108, 0103) the 3 s medium cadence no longer fits at that mean (about 3.9 s each: 31 reads in
    // 120 s instead of 40); the priority group keeps 1 Hz and the medium group is never stale. Measured on the
    // bike: median 62 ms, 90th percentile 123 ms between back-to-back requests, where the 3 s cadence holds.
    const auto slow = check_priority_cadence(60, 250);
    std::fprintf(stderr, "slow: medium not valid %.2f%% min_n=%u max_gap=%llu\n", slow.medium_not_valid_percent,
                 slow.medium_min_count, (unsigned long long)slow.medium_max_gap);
    assert(slow.medium_not_valid_percent == 0 && slow.medium_min_count >= 28 && slow.medium_max_gap <= 8000);  // below the 9 s stale window
}

void test_priority_cadence_at_the_latency_limit() {
    // Every reply takes the full 250 ms. Four priority requests then need the whole second. The priority metrics
    // must still hold about 1 Hz. The lower groups get whatever is left, which here is little.
    Bench b(jittery(interceptor("idle-1"), 250, 250));
    const std::uint64_t start = 15000, end = 75000;
    b.run(end);
    for (const auto &times : {times_of(b, 0x0C), times_of(b, 0x5C), times_of(b, 0x0F), voltage_times(b)}) {
        const auto g = gaps_of(times, start);
        const double rate = (g.count - 1) / (double(g.last - g.first) / 1000.0);
        std::fprintf(stderr, "limit cadence: n=%u rate=%.3f/s max_gap=%llu ms\n", g.count, rate, (unsigned long long)g.max_gap);
        assert(rate > 0.95 && rate < 1.05 && g.max_gap <= 1600);
    }
    assert(b.acq.stats().timeouts == 0 && b.acq.stats().drops_requested == 0);
}

void test_tier_intervals_are_configurable() {
    AcquisitionConfig cfg;
    cfg.poll_medium_ms = 4000;
    cfg.poll_slow_ms = 2000;
    cfg.poll_info_ms = 5000;
    cfg.dtc_ms = 7000;
    Bench b(interceptor("idle-1"), cfg);
    b.run(31000);
    assert(b.count("0111") >= 7 && b.count("0111") <= 9);    // 4 s
    assert(b.count("0107") >= 14 && b.count("0107") <= 17);  // 2 s (slow tier)
    assert(b.count("0112") >= 6 && b.count("0112") <= 8);    // 5 s
    assert(b.count("03") >= 4 && b.count("03") <= 6);        // 7 s
    assert(b.count("010C") >= 28 && b.count("010C") <= 32);  // the priority group is unchanged
    // The staleness rule follows the tier intervals.
    const auto pc = parameter_config(cfg);
    assert(pc.interval_ms[0] == 1000 && pc.interval_ms[1] == 4000 && pc.interval_ms[2] == 2000 && pc.interval_ms[3] == 5000 &&
           pc.interval_ms[4] == 5000);
    ParameterStore store(pc);
    assert(store.stale_after_ms(*find_param(0x11)) == 12000 && store.stale_after_ms(*find_param(0x07)) == 6000 &&
           store.stale_after_ms(*find_param(0x0C)) == 3000);
}

void test_ecu_voltage_pid_stays_out_of_telemetry() {
    // 0142 advertised: it is polled into the parameter store only. Telemetry keeps the four-slot behaviour.
    auto base = interceptor("idle-1");
    Bench b([base](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "0140") return {"7E8 06 41 40 40 00 00 00\r\r>", 100};
        if (cmd == "0142") return {"7E8 04 41 42 30 39\r\r>", 100};
        return base(cmd, n);
    });
    b.run(20000);  // medium tier: every 3 s
    assert(b.count("0142") >= 5 && b.count("0160") == 0);
    const auto *volts = b.params.find(0x42);
    assert(volts->quality == Quality::Valid && std::fabs(volts->fields[0].value - 12.345) < 1e-9 && volts->fields[0].unit == "V");
    for (const auto &e : b.events) assert(!(e.metric == Metric::Voltage && e.reading.source == Source::Ecu));
    assert(b.snapshot().telemetry[2].source == Source::AdapterCorrected);
}

void test_stores_follow_the_link() {
    Bench b(interceptor("idle-1"));
    b.run(6000);
    const auto old_link = b.link;
    assert(old_link && b.params.link() == old_link && b.params.find(0x0C)->quality == Quality::Valid);
    const auto stale_event = b.pevents.back();
    b.lose_link();
    assert(b.params.link() == 0 && b.params.find(0x0C)->quality == Quality::Missing &&
           b.dtcs.list(DtcMode::Stored).status == DtcStatus::NotRead);
    b.run_until([&] { return b.link != 0 && b.link != old_link; }, 10000);
    assert(b.link != old_link && b.params.link() == b.link);
    assert(!b.params.apply(stale_event, b.now));  // an event of the old link is never applied
    b.run(6000);
    assert(b.params.find(0x0C)->link == b.link && b.params.find(0x0C)->quality == Quality::Valid);
    assert(b.dtcs.list(DtcMode::Stored).link == b.link && b.acq.stats().events_dropped == 0);
}

void test_no_request_outside_the_allowlist() {
    Bench b(jittery(interceptor("idle-1"), 60, 250));
    b.run(130000);
    for (const auto &cmd : b.sent) {
        assert(request(cmd));  // present in wire_requests
        assert(cmd != "04" && cmd != "0902" && cmd.rfind("02", 0) != 0 &&
               (cmd.rfind("09", 0) != 0 || cmd == "0900" || cmd == "0904" || cmd == "0906") &&
               cmd.rfind("08", 0) != 0 && cmd != "ATZ" && cmd.rfind("ATSP", 0) != 0 && cmd.rfind("ATPP", 0) != 0 &&
               cmd.rfind("ATCV", 0) != 0 && cmd != "ATWS");
    }
}

// --- Mode 09: calibration ID and CVN (#127) ---------------------------------------------------------
// SYNTHETIC replies in the J1979 layout. No Mode 09 reply from the bike had been captured when these were written;
// the strings are made up (CALID "SYNTHETIC-CAL-01", CVN DE AD BE EF) and only exercise the plumbing.
const std::string m09_bitmap_vin = "7E8 06 49 00 55 40 00 00";  // advertises 02 04 06 08 0A (0902 is the VIN)
const std::string m09_calid = "7E8 10 13 49 04 01 53 59 4E\r7E8 21 54 48 45 54 49 43 2D\r7E8 22 43 41 4C 2D 30 31 00";
const std::string m09_cvn = "7E8 07 49 06 01 DE AD BE EF";

Behaviour with_mode09(Behaviour base, std::map<std::string, std::string> replies, unsigned latency = 90) {
    return [base, replies, latency](const std::string &cmd, unsigned n) -> Reply {
        const auto it = replies.find(cmd);
        if (it != replies.end()) return {it->second + tail, latency};
        return base(cmd, n);
    };
}
Behaviour mode09_ecu() {
    return with_mode09(interceptor("idle-1"), {{"0900", m09_bitmap_vin}, {"0904", m09_calid}, {"0906", m09_cvn}});
}
std::string line_of(const Mode09Read &r) {
    char out[400];
    format_mode09(r, out, sizeof out);
    return out;
}

void test_mode09_is_read_once_after_discovery() {
    Bench b(mode09_ecu());
    b.run(15000);
    assert(b.count("0900") == 1 && b.count("0904") == 1 && b.count("0906") == 1);
    // Requested after the Mode 01 discovery, in order, and never the VIN, even though the bitmap advertises 0902.
    const auto at = [&](const char *cmd) { return std::find(b.sent.begin(), b.sent.end(), cmd) - b.sent.begin(); };
    assert(at("0140") < at("0900") && at("0900") < at("0904") && at("0904") < at("0906"));
    assert(b.count("0902") == 0 && b.count("0901") == 0 && b.count("0908") == 0 && b.count("090A") == 0);
    assert(b.m09reads.size() == 3 && b.acq.mode09_done());
    assert(b.m09reads[0].pid == Mode09Pid::Supported && b.m09reads[0].status == Mode09Status::Ok &&
           b.m09reads[0].layout == 3 && b.m09reads[0].link == b.link);
    assert(mode09_advertises(b.m09reads[0], 4) == true && mode09_advertises(b.m09reads[0], 2) == true &&
           mode09_advertises(b.m09reads[0], 3) == false);
    assert(b.m09reads[1].pid == Mode09Pid::CalibrationId && b.m09reads[1].status == Mode09Status::Ok &&
           b.m09reads[1].layout == 1 && b.m09reads[1].items == 1 && b.m09reads[1].length == 17);
    assert(line_of(b.m09reads[1]).find("ascii=SYNTHETIC-CAL-01") != std::string::npos);
    assert(b.m09reads[2].pid == Mode09Pid::Cvn && b.m09reads[2].status == Mode09Status::Ok && b.m09reads[2].items == 1);
    assert(line_of(b.m09reads[2]).find("hex=01 DE AD BE EF") != std::string::npos);
    // The Mode 01 telemetry is unaffected.
    const auto &st = b.acq.stats();
    assert(st.timeouts == 0 && st.desyncs == 0 && st.events_dropped == 0 && st.internal_errors == 0);
    assert(b.snapshot().telemetry[3].value == 1622);
}

void test_mode09_is_not_repeated_on_reconnect() {
    Bench b(mode09_ecu());
    b.run(12000);
    assert(b.count("0900") == 1 && b.m09reads.size() == 3);
    const auto old_link = b.link;
    b.lose_link();
    assert(b.run_until([&] { return b.link != 0 && b.link != old_link && b.acq.state() == AcquisitionState::Polling; }, 20000));
    b.run(20000);
    assert(b.count("0100") == 2);  // the new link did its Mode 01 discovery again
    assert(b.count("0900") == 1 && b.count("0904") == 1 && b.count("0906") == 1 && b.m09reads.size() == 3);
}

void test_mode09_unanswered_stops_after_the_bitmap() {
    Bench b(interceptor("idle-1"));  // 0900 gets NO DATA, as the simulator does when Mode 09 is off
    b.run(15000);
    assert(b.count("0900") == 1 && b.count("0904") == 0 && b.count("0906") == 0);
    assert(b.m09reads.size() == 1 && b.m09reads[0].status == Mode09Status::NoData && b.acq.mode09_done());
    // A negative response ends it the same way.
    Bench n(with_mode09(interceptor("idle-1"), {{"0900", "7E8 03 7F 09 12"}}));
    n.run(15000);
    assert(n.count("0900") == 1 && n.count("0904") == 0 && n.m09reads.size() == 1);
    assert(n.m09reads[0].status == Mode09Status::Negative && n.m09reads[0].negative_code == 0x12);
}

void test_mode09_only_asks_for_what_the_bitmap_advertises() {
    // Only 0904 advertised (bit 28): 0906 is never requested.
    Bench b(with_mode09(interceptor("idle-1"), {{"0900", "7E8 06 49 00 10 00 00 00"}, {"0904", m09_calid}, {"0906", m09_cvn}}));
    b.run(15000);
    assert(b.count("0904") == 1 && b.count("0906") == 0 && b.m09reads.size() == 2);
    // Only 0906 advertised (bit 26): 0904 is never requested.
    Bench c(with_mode09(interceptor("idle-1"), {{"0900", "7E8 06 49 00 04 00 00 00"}, {"0904", m09_calid}, {"0906", m09_cvn}}));
    c.run(15000);
    assert(c.count("0904") == 0 && c.count("0906") == 1 && c.m09reads.size() == 2);
    // Nothing advertised: only 0900.
    Bench d(with_mode09(interceptor("idle-1"), {{"0900", "7E8 06 49 00 00 00 00 00"}, {"0904", m09_calid}}));
    d.run(15000);
    assert(d.count("0904") == 0 && d.count("0906") == 0 && d.acq.mode09_done());
}

void test_mode09_retries_once_then_gives_up() {
    // A first 0900 whose prompt comes after the deadline times out (status Timeout), the second try is answered and the sequence goes on.
    Bench c(with_mode09([](const std::string &cmd, unsigned n) -> Reply {
                if (cmd == "0900") return n == 0 ? Reply{"NO DATA" + std::string(tail), 2300} : Reply{m09_bitmap_vin + tail, 90};
                return interceptor("idle-1")(cmd, n);
            }, {{"0904", m09_calid}, {"0906", m09_cvn}}));
    c.run(30000);
    assert(c.count("0900") == 2 && c.count("0904") == 1 && c.count("0906") == 1);
    assert(c.m09reads.size() == 4 && c.m09reads[0].status == Mode09Status::Timeout && c.m09reads[1].status == Mode09Status::Ok);
    assert(c.acq.link() == c.link && c.acq.stats().drops_requested == 0);
    // Always late: two tries, then it stops asking for this boot, and nothing else is requested from Mode 09.
    Bench d(with_mode09([](const std::string &cmd, unsigned n) -> Reply {
                return cmd == "0900" ? Reply{"NO DATA" + std::string(tail), 2300} : interceptor("idle-1")(cmd, n);
            }, {}));
    d.run(60000);
    assert(d.count("0900") == 2 && d.count("0904") == 0 && d.count("0906") == 0 && d.acq.mode09_done());
    assert(d.m09reads.size() == 2 && d.m09reads[0].status == Mode09Status::Timeout);
}

void test_mode09_does_not_delay_the_priority_group() {
    Bench b(mode09_ecu());
    b.run(30000);
    // The priority group keeps one read per second although Mode 09 ran in the same window.
    for (const char *cmd : {"010C", "015C", "010F", "ATRV"}) assert(b.count(cmd) >= 28 && b.count(cmd) <= 31);
    assert(b.m09reads.size() == 3);
}

void test_trims_and_loop_status_poll_every_3_seconds() {
    // #127: 0106, 0108 and 0103 moved to the medium tier (3 s). The long-term trims stay at 10 s.
    Bench b(interceptor("idle-1"));
    b.run(60000);
    for (const char *cmd : {"0106", "0108", "0103"}) assert(b.count(cmd) >= 18 && b.count(cmd) <= 21);
    for (const char *cmd : {"0107", "0109"}) assert(b.count(cmd) >= 5 && b.count(cmd) <= 7);
    for (const char *cmd : {"010C", "015C", "010F", "ATRV"}) assert(b.count(cmd) >= 58 && b.count(cmd) <= 61);
    for (const char *cmd : {"010B", "0104", "010E", "010D", "0111"}) assert(b.count(cmd) >= 18 && b.count(cmd) <= 21);
    assert(b.acq.stats().timeouts == 0);
}

// --- bike status: 0101 every 5 s, code reads triggered by a change of 0101 --------------------------
void test_status_word_every_5_seconds() {
    Bench b(interceptor("idle-1"));
    b.run(60000);
    assert(b.count("0101") >= 11 && b.count("0101") <= 13);  // was once per link, then every 60 s
    assert(b.count("0112") >= 1 && b.count("0112") <= 2);    // the info tier is unchanged
    assert(b.count("03") >= 1 && b.count("03") <= 2);        // once per link, then every 60 s: no trigger
    for (const char *cmd : {"010C", "015C", "010F", "ATRV"}) assert(b.count(cmd) >= 58 && b.count(cmd) <= 61);
    assert(b.acq.stats().dtc_triggers == 0);  // the same 0101 every time
    ParameterStore store(parameter_config(AcquisitionConfig{}));
    assert(store.stale_after_ms(*find_param(0x01)) == 15000 && find_param(0x01)->tier == ParamTier::Status);
    assert(parameter_config(fast_profile()).interval_ms[4] == 5000);
}

// SYNTHETIC: 0101 reports the light off and no codes for its first six reads, then the light on and two stored codes
// (P0133, P0171), which Mode 03 then lists. Not a capture: the bike has never reported a code.
Behaviour light_comes_on(unsigned after) {
    auto base = interceptor("idle-1");
    auto status_reads = std::make_shared<unsigned>(0);
    return [base, after, status_reads](const std::string &cmd, unsigned n) -> Reply {
        if (cmd == "0101") {
            *status_reads = n + 1;
            return {frame("7E8", cmd, n < after ? "00446C00" : "82446C00") + tail, 100};
        }
        if (cmd == "03" && *status_reads > after) return {"7E8 06 43 02 01 33 01 71" + std::string(tail), 90};
        return base(cmd, n);
    };
}

void test_status_change_triggers_code_reads() {
    for (auto profile : {AcquisitionConfig{}, fast_profile()}) {
        Bench b(light_comes_on(6), profile);
        b.run(60000);
        assert(b.acq.stats().dtc_triggers == 1);
        std::uint64_t on_at = 0;
        for (const auto &e : b.pevents)
            if (e.pid == 0x01 && e.quality == Quality::Valid && e.raw[0] == 0x82) { on_at = e.acquired_ms; break; }
        assert(on_at);
        std::uint64_t stored_at = 0, pending_at = 0, permanent_at = 0;
        for (const auto &[t, r] : b.dreads) {
            if (r.read_ms < on_at) continue;
            auto &slot = r.mode == DtcMode::Stored ? stored_at : r.mode == DtcMode::Pending ? pending_at : permanent_at;
            if (!slot) slot = r.read_ms;
        }
        // All three are read within a few requests of the change, ahead of the medium group, and the list follows.
        std::fprintf(stderr, "trigger (%s): 0101 on at %llu ms, 03 +%llu ms, 07 +%llu ms, 0A +%llu ms\n",
                     profile.favour_key ? "fast" : "default", (unsigned long long)on_at,
                     (unsigned long long)(stored_at - on_at), (unsigned long long)(pending_at - on_at),
                     (unsigned long long)(permanent_at - on_at));
        assert(stored_at && pending_at && permanent_at);
        assert(stored_at - on_at <= 1500 && pending_at - on_at <= 1500 && permanent_at - on_at <= 1500);
        const auto &stored = b.dtcs.list(DtcMode::Stored);
        assert(stored.status == DtcStatus::Ok && stored.count == 2);
        assert(std::string(stored.codes[0].text.data()) == "P0133" && std::string(stored.codes[1].text.data()) == "P0171");
        // The priority group is never delayed by the triggered reads.
        for (const char *cmd : {"010C", "015C", "010F", "ATRV"}) assert(b.count(cmd) >= 58 && b.count(cmd) <= 61);
        const auto view = make_obd_view(&b.params, &b.dtcs, b.now);
        assert(view.monitor.quality == Quality::Valid && view.monitor.mil && view.monitor.dtc_count == 2);
        assert(view.codes.status == CodesStatus::Present && view.codes.total == 2);
    }
}

void test_status_change_trigger_resets_with_the_link() {
    // A new link starts without a remembered 0101: its first read only records the byte (the once-per-link code
    // read covers it), so a reconnect with the light already on is not counted as a change.
    Bench b(light_comes_on(0));
    b.run(20000);
    assert(b.acq.stats().dtc_triggers == 0);
    b.lose_link();
    b.run(20000);
    assert(b.acq.stats().dtc_triggers == 0 && b.count("03") >= 2);
}

// --- fast profile (#127): the medium group every second ---------------------------------------------
struct FastResult {
    double rate[16];  // per second, over the measured window, indexed like `pids`
    std::uint64_t gap[16];
    double not_valid_percent[16];
};
const unsigned fast_pids[] = {0x0C, 0x5C, 0x0F, 0xFFFF /* ATRV */, 0x0B, 0x11, 0x04, 0x0E, 0x0D, 0x06, 0x08, 0x03};
constexpr unsigned fast_pid_count = sizeof(fast_pids) / sizeof(fast_pids[0]);

FastResult measure_fast(unsigned lo, unsigned hi, bool report) {
    Bench b(jittery(interceptor("idle-1"), lo, hi), fast_profile());
    const std::uint64_t start = 15000, end = 135000;
    unsigned samples = 0, bad[fast_pid_count] = {};
    b.run(start);
    while (b.now < end) {
        b.run(100);
        ++samples;
        for (unsigned i = 0; i < fast_pid_count; ++i) {
            if (fast_pids[i] == 0xFFFF) continue;
            bad[i] += b.params.quality(*b.params.find(fast_pids[i]), b.now) != Quality::Valid;
        }
    }
    assert(b.acq.stats().timeouts == 0 && b.acq.stats().drops_requested == 0 && b.acq.stats().events_dropped == 0);
    if (report) {  // the status word 0101 (5 s) and the code reads, for the request budget in the PR record
        const auto g = gaps_of(times_of(b, 0x01), start);
        std::fprintf(stderr, "fast %3u-%3u ms: 0101 rate=%.3f/s max_gap=%llu ms; 03 reads=%u in %llu s\n", lo, hi,
                     g.count > 1 ? (g.count - 1) / (double(g.last - g.first) / 1000.0) : 0.0,
                     (unsigned long long)g.max_gap, b.count("03"), (unsigned long long)(end / 1000));
    }
    FastResult r{};
    for (unsigned i = 0; i < fast_pid_count; ++i) {
        const auto times = fast_pids[i] == 0xFFFF ? voltage_times(b) : times_of(b, fast_pids[i]);
        const auto g = gaps_of(times, start);
        r.rate[i] = g.count > 1 ? (g.count - 1) / (double(g.last - g.first) / 1000.0) : 0;
        r.gap[i] = g.max_gap;
        r.not_valid_percent[i] = fast_pids[i] == 0xFFFF ? 0 : 100.0 * bad[i] / samples;
        if (report)
            std::fprintf(stderr, "fast %3u-%3u ms: %s%02X rate=%.3f/s max_gap=%llu ms not_valid=%.1f%%\n", lo, hi,
                         fast_pids[i] == 0xFFFF ? "ATRV " : "01", fast_pids[i] == 0xFFFF ? 0u : fast_pids[i],
                         r.rate[i], (unsigned long long)r.gap[i], r.not_valid_percent[i]);
    }
    return r;
}

void test_fast_profile_rates() {
    // Replies measured on the bike took 62 ms (median) and 123 ms (90th percentile) between back-to-back requests.
    for (auto span : {std::pair<unsigned, unsigned>{59, 70}, {59, 120}, {60, 250}, {100, 100}, {150, 150}}) {
        const auto r = measure_fast(span.first, span.second, true);
        // Whatever the latency, the priority group keeps 1 Hz and is never stale.
        for (unsigned i = 0; i < 4; ++i) assert(r.rate[i] > 0.95 && r.rate[i] < 1.05 && r.gap[i] <= 2000);
        for (unsigned i = 0; i < 3; ++i) assert(r.not_valid_percent[i] == 0);
        // Every medium PID stays inside its staleness window (3 s floor) while the replies average up to 100 ms.
        const bool fits = span.second <= 120;
        if (fits) for (unsigned i = 4; i < fast_pid_count; ++i) assert(r.not_valid_percent[i] == 0);
        // At 62 ms replies all twelve metrics run at 1 Hz. At 90 to 100 ms the key items (010B, 0111, 0103) still do, and
        // the others (0104, 010E, 010D, 0106, 0108) drop to about 0.55 to 0.67 Hz. Beyond that the link is saturated.
        const unsigned key[] = {4, 5, 11}, rest[] = {6, 7, 8, 9, 10};
        if (span.second <= 70) for (unsigned i = 4; i < fast_pid_count; ++i) assert(r.rate[i] > 0.95);
        if (fits) {
            for (unsigned i : key) assert(r.rate[i] > 0.95);
            for (unsigned i : rest) assert(r.rate[i] > 0.5 && r.gap[i] <= 3100);
        }
    }
}

void test_fast_profile_keeps_the_long_term_trims_slow() {
    Bench b(jittery(interceptor("idle-1"), 59, 70), fast_profile());
    b.run(60000);
    for (const char *cmd : {"010B", "0111", "0104", "010E", "010D", "0106", "0108", "0103"})
        assert(b.count(cmd) >= 55 && b.count(cmd) <= 61);
    for (const char *cmd : {"0107", "0109"}) assert(b.count(cmd) >= 5 && b.count(cmd) <= 7);
    for (const char *cmd : {"010C", "015C", "010F", "ATRV"}) assert(b.count(cmd) >= 58 && b.count(cmd) <= 61);
    // The store's staleness follows the faster interval: the 3 s floor applies to the medium group.
    assert(b.params.find(0x0B)->def != nullptr);
    assert(ParameterStore(parameter_config(fast_profile())).stale_after_ms(*find_param(0x0B)) == 3000);
    assert(ParameterStore(parameter_config(AcquisitionConfig{})).stale_after_ms(*find_param(0x0B)) == 9000);
    assert(fast_profile().poll_rpm_ms == 1000 && fast_profile().poll_slow_ms == 10000 && fast_profile().poll_medium_ms == 1000);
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
    test_every_advertised_pid_is_polled_and_stored();
    test_trouble_code_results();
    test_codes_need_an_ecu();
    test_priority_cadence_with_everything_advertised();
    test_priority_cadence_at_the_latency_limit();
    test_tier_intervals_are_configurable();
    test_ecu_voltage_pid_stays_out_of_telemetry();
    test_stores_follow_the_link();
    test_no_request_outside_the_allowlist();
    test_mode09_is_read_once_after_discovery();
    test_mode09_is_not_repeated_on_reconnect();
    test_mode09_unanswered_stops_after_the_bitmap();
    test_mode09_only_asks_for_what_the_bitmap_advertises();
    test_mode09_retries_once_then_gives_up();
    test_mode09_does_not_delay_the_priority_group();
    test_trims_and_loop_status_poll_every_3_seconds();
    test_fast_profile_rates();
    test_fast_profile_keeps_the_long_term_trims_slow();
    test_status_word_every_5_seconds();
    test_status_change_triggers_code_reads();
    test_status_change_trigger_resets_with_the_link();
    std::cout << "OBD acquisition assertions passed\n";
}
