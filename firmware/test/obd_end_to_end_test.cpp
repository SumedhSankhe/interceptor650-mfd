// End-to-end scenarios across Acquisition, Application and the face text, for issues #15 and #6. Additive to
// obd_acquisition_test.cpp: it has its own small scripted adapter and does not share state with that file.
// Run from the repository root (it reads tools/obd/reconstructed-64.tsv). All time is explicit, in 10 ms steps.
//   1. A recorded raw reply reaches the text the gen2 and gen3 faces draw for RPM, oil and intake (#6 box 1).
//   2. The adapter goes silent for minutes and comes back: values resume within the reconnect backoff, bytes of
//      the old link are ignored, and the faces show the dash while the data is gone (#15 box 6).
#include "mfd/application.hpp"
#include "mfd/gen2_format.hpp"
#include "mfd/gen3.hpp"
#include "mfd/obd_acquisition.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>
using namespace mfd;
using namespace mfd::obd;

namespace {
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
std::string frame(const std::string &cmd, const std::string &payload) {
    const std::string data = "41" + cmd.substr(2) + payload;
    return std::string("7E8 0") + "0123456789ABCDEF"[data.size() / 2] + " " + spaced(data);
}
constexpr const char *tail = "\r\r>";
unsigned byte_at(const std::string &hex, size_t i) { return unsigned(std::stoul(hex.substr(2 * i, 2), nullptr, 16)); }

struct Reply { std::string text; unsigned latency = 80; };
using Behaviour = std::function<Reply(const std::string &cmd, unsigned n)>;

Behaviour interceptor(const std::string &run) {
    return [run](const std::string &cmd, unsigned n) -> Reply {
        const auto &p = payloads().at(run);
        if (cmd == "ATE0") return {"ATE0\rOK" + std::string(tail)};
        if (cmd == "ATL0" || cmd == "ATS1" || cmd == "ATH1") return {"OK" + std::string(tail)};
        if (cmd == "ATRV") return {(n ? p.at("ATRV_end") : p.at("ATRV_start")) + tail};
        if (cmd == "0100") return {"SEARCHING...\r" + frame(cmd, p.at(cmd)) + tail, 120};
        if (p.count(cmd)) return {frame(cmd, p.at(cmd)) + tail, 100};
        return {"NO DATA" + std::string(tail)};
    };
}

// Acquisition and Application joined the way the board joins them, with a scripted adapter.
struct Bench {
    Acquisition acq;
    Application app{0};
    Behaviour behave;
    std::uint64_t now = 0, link = 0, connect_at = 0;
    bool connecting = false, awaiting = false, adapter_present = true;
    unsigned connect_delay = 200, connects = 0;
    std::vector<TelemetryEvent> events;
    struct Incoming { std::uint64_t at, link; std::string bytes; };
    std::vector<Incoming> inbox;
    std::map<std::string, unsigned> counts;

    explicit Bench(Behaviour b, AcquisitionConfig c = {}) : acq(c), behave(std::move(b)) { acq.start(0); }

    void lose_link() {
        if (!link) return;
        acq.link_down(link, now);
        app.set_ecu(false, now);
        link = 0;
        awaiting = false;
    }
    void collect() {
        while (auto e = acq.take_event()) { events.push_back(*e); app.ingest(*e, now); }
    }
    void handle(const Action &a) {
        if (a.kind == ActionKind::Connect) {
            ++connects;
            connecting = true;
            connect_at = now + connect_delay;
        } else if (a.kind == ActionKind::Drop) {
            lose_link();
        } else if (a.kind == ActionKind::Write) {
            assert(a.link == link && !awaiting);
            awaiting = true;
            const std::string cmd(a.command);
            const auto reply = behave(cmd, counts[cmd]++);
            for (size_t i = 0; i < reply.text.size(); i += 64)
                inbox.push_back({now + reply.latency, link, reply.text.substr(i, 64)});
        }
    }
    void step() {
        now += 10;
        if (connecting && adapter_present && now >= connect_at) {  // an absent adapter never answers the connect
            connecting = false;
            link = app.set_ecu(true, now);
            assert(acq.link_up(link, now));
            awaiting = false;
        }
        for (size_t i = 0; i < inbox.size();) {
            if (inbox[i].at <= now) {
                const auto in = inbox[i];
                inbox.erase(inbox.begin() + long(i));
                acq.notify(in.link, in.bytes, now);
                if (in.link == link && in.bytes.find('>') != std::string::npos) awaiting = false;
            } else {
                ++i;
            }
        }
        acq.tick(now);
        collect();
        for (int i = 0; i < 8; ++i) handle(acq.next_action(now));
        collect();
    }
    void run(std::uint64_t ms) { for (const auto end = now + ms; now < end;) step(); }
    bool run_until(const std::function<bool()> &done, std::uint64_t limit_ms) {
        for (const auto end = now + limit_ms; now < end;) { step(); if (done()) return true; }
        return false;
    }
    ApplicationSnapshot snapshot() { app.tick(now); app.publish(); return app.latest(); }
    bool valid_rpm_after(std::uint64_t t) const {
        for (const auto &e : events)
            if (e.metric == Metric::Rpm && e.reading.quality == Quality::Valid && e.reading.acquired_ms > t) return true;
        return false;
    }
};

// #6 box 1: "the displayed value equals the recorded value", host side. The expected text is decoded here from the
// recorded payload hex with the SAE J1979 formulas, not with the firmware's decoder, then compared with what the
// faces would draw. The panel itself is not covered: that needs the board.
void test_recorded_reply_reaches_the_face_text() {
    for (const char *run : {"key-on", "idle-1", "idle-2"}) {
        const auto &p = payloads().at(run);
        const double rpm = (byte_at(p.at("010C"), 0) * 256.0 + byte_at(p.at("010C"), 1)) / 4.0;
        const double oil = byte_at(p.at("015C"), 0) - 40.0;
        const double intake = byte_at(p.at("010F"), 0) - 40.0;
        char want_rpm[16], want_oil[16], want_intake[16];
        std::snprintf(want_rpm, sizeof want_rpm, "%.0f", rpm);
        std::snprintf(want_oil, sizeof want_oil, "%.0f", oil);
        std::snprintf(want_intake, sizeof want_intake, "%.0f", intake);

        Bench b(interceptor(run));
        assert(b.run_until([&] { return b.valid_rpm_after(0); }, 15000));
        b.run(4000);
        const auto snap = b.snapshot();
        const auto &oil_r = snap.telemetry[0], &intake_r = snap.telemetry[1], &rpm_r = snap.telemetry[3];
        assert(snap.ecu_connected && rpm_r.source == Source::Ecu && oil_r.source == Source::Ecu);

        assert(gen3::rpm_value(rpm_r) == want_rpm);
        assert(gen2::oil_value_text(oil_r, TemperatureUnit::Celsius) == want_oil);
        assert(gen3::temperature_value(oil_r, TemperatureUnit::Celsius) == want_oil);
        assert(gen2::temperature_text(intake_r, TemperatureUnit::Celsius) == std::string(want_intake) + "°C");
        assert(gen3::temperature_value(intake_r, TemperatureUnit::Celsius) == want_intake);
        // Fahrenheit is the same reading converted once; the Celsius reading is untouched.
        char want_f[16];
        std::snprintf(want_f, sizeof want_f, "%.0f", oil * 9.0 / 5.0 + 32.0);
        assert(gen2::oil_value_text(oil_r, TemperatureUnit::Fahrenheit) == want_f);
        assert(*oil_r.value == oil && *rpm_r.value == rpm);
    }
    // Pin one recorded run to literal text so a change to the tsv or the decoder shows up here.
    Bench b(interceptor("idle-1"));
    b.run(8000);
    const auto snap = b.snapshot();
    assert(gen3::rpm_value(snap.telemetry[3]) == "1622");
    assert(gen2::oil_value_text(snap.telemetry[0], TemperatureUnit::Celsius) == "19");
    assert(gen2::temperature_text(snap.telemetry[1], TemperatureUnit::Celsius) == "18°C");
}

// #15 box 6: "reconnect, old-link rejection, stale state". The adapter is absent for five minutes (key off), a reply
// from the dead link arrives during that time, then the adapter returns.
void test_adapter_returns_after_minutes_of_silence() {
    AcquisitionConfig cfg;
    Bench b(interceptor("idle-1"), cfg);
    assert(b.run_until([&] { return b.valid_rpm_after(0); }, 15000));
    b.run(5000);
    const auto first_link = b.link;
    assert(first_link != 0 && b.snapshot().ecu_connected);

    // Adapter powers off: the link is gone, the connect never completes, and a stray complete RPM reply (8000 rpm)
    // from the old link is delivered late. It must be counted and ignored.
    b.adapter_present = false;
    b.lose_link();
    b.inbox.push_back({b.now + 20000, first_link, frame("010C", "7D00") + tail});
    const auto lost_at = b.now;
    b.run(60000);
    // Explicit missing state, not a frozen number: no link, no displayable RPM, and the faces show the dash.
    auto snap = b.snapshot();
    assert(!snap.ecu_connected && !snap.ecu_answered);
    assert(gen3::rpm_value(snap.telemetry[3]) == gen2::dash);
    assert(gen2::oil_value_text(snap.telemetry[0], TemperatureUnit::Celsius) == gen2::dash);
    b.run(5 * 60000 - 60000);
    assert(b.now - lost_at == 5 * 60000);
    assert(b.acq.failed_links() >= 4 && b.connects >= 5);  // it kept trying, with growing but bounded gaps
    assert(!b.acq.ready(b.now));
    assert(b.acq.stats().old_link_input >= 1);

    // The adapter returns. Values resume within the longest backoff plus connect, setup and one poll cycle.
    b.adapter_present = true;
    const auto back_at = b.now;
    assert(b.run_until([&] { return b.valid_rpm_after(back_at); }, cfg.backoff_max_ms + 15000));
    const auto resumed_ms = b.now - back_at;
    assert(b.link != 0 && b.link != first_link && b.acq.link() == b.link);
    for (const auto &e : b.events) assert(e.reading.value != 8000);  // the old link's reply never became a value
    b.run(3000);
    snap = b.snapshot();
    assert(snap.ecu_connected && snap.ecu_answered && b.acq.ready(b.now));
    assert(gen3::rpm_value(snap.telemetry[3]) == "1622");
    assert(b.acq.stats().desyncs == 0 && b.acq.stats().internal_errors == 0);
    std::printf("adapter back after %llu s of silence; first new value %llu ms later\n",
                (unsigned long long)((back_at - lost_at) / 1000), (unsigned long long)resumed_ms);
}
}  // namespace

int main() {
    test_recorded_reply_reaches_the_face_text();
    test_adapter_returns_after_minutes_of_silence();
    std::puts("obd_end_to_end_test: ok");
}
