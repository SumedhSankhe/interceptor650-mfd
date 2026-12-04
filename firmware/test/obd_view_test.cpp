// Application ownership of the OBD parameter and trouble-code stores, and the compact ObdView published in the
// snapshot (obd_view.hpp). Deterministic: every time is supplied by the test.
#include "mfd/application.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <string>

using namespace mfd;

namespace {
// ParameterEvent for a single-byte PID: raw byte `a` (load 0x04, throttle 0x11, MAP 0x0B, timing 0x0E, trims 0x06/0x07).
obd::ParameterEvent param(unsigned pid, std::uint64_t link, std::uint64_t at, std::uint8_t a,
                          Quality quality = Quality::Valid) {
    obd::ParameterEvent e;
    e.pid = static_cast<std::uint8_t>(pid);
    e.quality = quality;
    e.link = link;
    e.acquired_ms = at;
    if (quality == Quality::Valid) {
        e.raw_len = 1;
        e.raw[0] = a;
    }
    return e;
}

// A heap trouble-code read (about 1 KB; never on the stack). Codes are written as "P0301"-style text.
struct Codes {
    std::unique_ptr<obd::DtcRead> read = std::make_unique<obd::DtcRead>();
    Codes(obd::DtcMode mode, obd::DtcStatus status, std::uint64_t link, std::uint64_t at,
          std::initializer_list<const char *> codes = {}) {
        read->reset(mode, link, at);
        read->status = status;
        for (const char *code : codes) add(code);
    }
    void add(const char *code) {
        const auto digit = [](char c) { return std::uint8_t(c <= '9' ? c - '0' : c - 'A' + 10); };
        assert(std::strlen(code) == 5 && code[0] == 'P');  // only powertrain codes are needed here
        read->add(std::uint8_t(digit(code[1]) << 4 | digit(code[2])), std::uint8_t(digit(code[3]) << 4 | digit(code[4])),
                  obd::Header::from("7E8"));
    }
};

bool give(Application &app, const Codes &c, std::uint64_t now) { return app.ingest(*c.read, now); }

ApplicationSnapshot view_at(Application &app, std::uint64_t now) {
    assert(app.tick(now));
    app.publish();
    return app.latest();
}

std::string text(const CodeEntry &e) { return e.text.data(); }

void test_size_budget() {
    // The LVGL task copies the snapshot every render. The stores (several KB) must stay out of it.
    static_assert(sizeof(ObdView) <= 320, "ObdView must stay compact");
    static_assert(sizeof(ApplicationSnapshot) <= 1024, "ApplicationSnapshot must not embed the OBD stores");
    static_assert(sizeof(obd::ParameterStore) > 4096, "the store is what the snapshot must not embed");
    std::cout << "sizeof(ObdView)=" << sizeof(ObdView) << " sizeof(ApplicationSnapshot)=" << sizeof(ApplicationSnapshot)
              << " sizeof(Application)=" << sizeof(Application) << " sizeof(ParameterStore)="
              << sizeof(obd::ParameterStore) << " sizeof(DtcStore)=" << sizeof(obd::DtcStore) << '\n';
}

void test_without_obd() {
    Application app(0);
    assert(!app.parameters() && !app.trouble_codes());
    const auto s = app.latest();
    for (std::size_t i = 0; i < param_slot_count; ++i) {
        assert(s.obd.params[i].quality == Quality::Missing && !s.obd.params[i].value);
        assert(s.obd.params[i].unit == param_slot_info[i].unit && s.obd.params[i].unit != DisplayUnit::None);
    }
    assert(s.obd.codes.status == CodesStatus::Unknown && s.obd.codes.total == 0 && s.obd.codes.shown == 0);
    assert(!s.ecu_answered);
    // No link: events are rejected, and rejection does not allocate the stores.
    assert(!app.ingest(param(0x04, 0, 0, 0x80), 0));
    assert(!app.ingest(param(0x04, 1, 0, 0x80), 0));
    assert(!app.parameters());
    const Codes none(obd::DtcMode::Stored, obd::DtcStatus::None, 1, 0);
    assert(!give(app, none, 0) && !app.trouble_codes());
}

void test_link_discipline() {
    Application app(0);
    assert(app.enable_obd() && app.enable_obd());
    assert(app.parameters() && app.trouble_codes());
    assert(!app.ingest(param(0x04, 1, 0, 0x80), 0));  // ECU link not up
    const auto link = app.set_ecu(true, 100);
    assert(link == 1 && app.parameters()->link() == link && app.trouble_codes()->link() == link);
    assert(!app.ingest(param(0x04, 0, 100, 0x80), 100));         // not the current link
    assert(!app.ingest(param(0x04, link + 1, 100, 0x80), 100));  // a future link
    assert(!app.ingest(param(0x04, link, 99, 0x80), 100));       // acquired before this link began
    assert(app.ingest(param(0x04, link, 100, 0x80), 100));
    assert(!app.ingest(param(0x04, link, 101, 0x80), 100));      // from the future
    const Codes old_link(obd::DtcMode::Stored, obd::DtcStatus::None, link + 1, 100);
    assert(!give(app, old_link, 100));
    const Codes ok(obd::DtcMode::Stored, obd::DtcStatus::None, link, 100);
    assert(give(app, ok, 100));

    // Ending the link clears both stores and rejects the old link's events.
    app.set_ecu(false, 200);
    assert(app.parameters()->link() == 0 && app.trouble_codes()->link() == 0);
    auto s = view_at(app, 200);
    assert(s.obd.at(ParamSlotId::EngineLoad).quality == Quality::Missing && !s.ecu_answered);
    assert(s.obd.codes.status == CodesStatus::Unknown);
    assert(!app.ingest(param(0x04, link, 200, 0x80), 200) && !give(app, ok, 200));

    // A new link has a new generation: the previous one is rejected, and nothing carries over.
    const auto next = app.set_ecu(true, 300);
    assert(next == 2);
    assert(!app.ingest(param(0x04, link, 300, 0x80), 300));
    assert(app.ingest(param(0x04, next, 300, 0x40), 300));
    s = view_at(app, 300);
    assert(s.obd.at(ParamSlotId::EngineLoad).value && s.obd.codes.status == CodesStatus::Unknown);
}

void test_lazy_allocation() {
    Application app(0);
    const auto link = app.set_ecu(true, 0);
    assert(!app.parameters());
    assert(app.ingest(param(0x04, link, 0, 0x80), 0));  // the first accepted event allocates with defaults
    assert(app.parameters() && app.trouble_codes());
    // Stores created while a link is up start on that link.
    Application late(0);
    const auto l = late.set_ecu(true, 0);
    assert(late.enable_obd() && late.parameters()->link() == l);
}

void test_parameter_view() {
    Application app(0);
    const auto link = app.set_ecu(true, 1000);
    assert(!view_at(app, 1000).ecu_answered);
    // load 0x80 -> 50.2 %, throttle 0x00 -> 0 %, MAP 0x65 -> 101 kPa, timing 0x90 -> 8 deg, STFT 0x80 -> 0 %, LTFT 0x90 -> 12.5 %
    assert(app.ingest(param(0x04, link, 1000, 0x80), 1000));
    assert(app.ingest(param(0x11, link, 1000, 0x00), 1000));
    assert(app.ingest(param(0x0B, link, 1000, 0x65), 1000));
    assert(app.ingest(param(0x0E, link, 1000, 0x90), 1000));
    assert(app.ingest(param(0x06, link, 1000, 0x80), 1000));
    assert(app.ingest(param(0x07, link, 1000, 0x90), 1000));
    // gen3 slots: speed 0x30 -> 48 km/h, STFT bank 2 0x7E -> -1.6 % (decoder rounds to 0.1)
    assert(app.ingest(param(0x0D, link, 1000, 0x30), 1000));
    assert(app.ingest(param(0x08, link, 1000, 0x7E), 1000));
    auto s = view_at(app, 1000);
    assert(s.ecu_answered);  // a valid parameter is an ECU answer
    const auto near = [](std::optional<double> v, double expected) { return v && std::abs(*v - expected) < 1e-9; };
    assert(near(s.obd.at(ParamSlotId::EngineLoad).value, 50.2) && s.obd.at(ParamSlotId::EngineLoad).unit == DisplayUnit::Percent);
    assert(near(s.obd.at(ParamSlotId::ThrottlePosition).value, 0.0));
    assert(near(s.obd.at(ParamSlotId::ManifoldPressure).value, 101.0) &&
           s.obd.at(ParamSlotId::ManifoldPressure).unit == DisplayUnit::Kilopascal);
    assert(near(s.obd.at(ParamSlotId::IgnitionAdvance).value, 8.0) &&
           s.obd.at(ParamSlotId::IgnitionAdvance).unit == DisplayUnit::DegreesBeforeTdc);
    assert(near(s.obd.at(ParamSlotId::ShortTermFuelTrim).value, 0.0));
    assert(near(s.obd.at(ParamSlotId::LongTermFuelTrim).value, 12.5));
    assert(near(s.obd.at(ParamSlotId::VehicleSpeed).value, 48.0) &&
           s.obd.at(ParamSlotId::VehicleSpeed).unit == DisplayUnit::KilometresPerHour);
    assert(near(s.obd.at(ParamSlotId::ShortTermFuelTrim2).value, -1.6));
    for (std::size_t i = 0; i < param_slot_count; ++i) {
        assert(s.obd.params[i].quality == Quality::Valid && s.obd.params[i].acquired_ms == 1000);
        // The slot's unit text is the decoder's unit text for that PID.
        const auto *entry = app.parameters()->find(param_slot_info[i].pid);
        assert(entry && entry->field_count >= 1 && entry->fields[0].unit == name(s.obd.params[i].unit));
    }

    // Staleness follows the store: medium-tier PIDs (load) 9 s, slow-tier PIDs (trims) 30 s. Value withheld.
    s = view_at(app, 1000 + 8999);
    assert(s.obd.at(ParamSlotId::EngineLoad).quality == Quality::Valid);
    s = view_at(app, 1000 + 9000);
    assert(s.obd.at(ParamSlotId::EngineLoad).quality == Quality::Stale && !s.obd.at(ParamSlotId::EngineLoad).value);
    assert(s.obd.at(ParamSlotId::EngineLoad).acquired_ms == 1000);
    assert(s.obd.at(ParamSlotId::LongTermFuelTrim).quality == Quality::Valid);
    s = view_at(app, 1000 + 30000);
    assert(s.obd.at(ParamSlotId::LongTermFuelTrim).quality == Quality::Stale);
    assert(s.ecu_answered);  // staleness does not un-answer the link

    // A refresh makes it valid again.
    assert(app.ingest(param(0x04, link, 40000, 0xFF), 40000));
    s = view_at(app, 40000);
    assert(near(s.obd.at(ParamSlotId::EngineLoad).value, 100.0));
}

void test_error_and_unsupported() {
    Application app(0);
    const auto link = app.set_ecu(true, 0);
    assert(app.ingest(param(0x0B, link, 10, 0, Quality::Unsupported), 10));
    assert(app.ingest(param(0x04, link, 10, 0, Quality::Error), 10));
    auto s = view_at(app, 10);
    assert(s.obd.at(ParamSlotId::ManifoldPressure).quality == Quality::Unsupported && !s.obd.at(ParamSlotId::ManifoldPressure).value);
    assert(s.obd.at(ParamSlotId::EngineLoad).quality == Quality::Error && !s.obd.at(ParamSlotId::EngineLoad).value);
    assert(s.obd.at(ParamSlotId::ThrottlePosition).quality == Quality::Missing);
    assert(!s.ecu_answered);  // an Error or Unsupported entry is not a value from the ECU
    // Unsupported never ages; Error ages to Stale.
    s = view_at(app, 1000000);
    assert(s.obd.at(ParamSlotId::ManifoldPressure).quality == Quality::Unsupported);
    assert(s.obd.at(ParamSlotId::EngineLoad).quality == Quality::Stale);
    // An Error does not erase a fresh value.
    assert(app.ingest(param(0x11, link, 1000000, 0x80), 1000000));
    assert(app.ingest(param(0x11, link, 1000100, 0, Quality::Error), 1000100));
    s = view_at(app, 1000100);
    assert(s.obd.at(ParamSlotId::ThrottlePosition).quality == Quality::Valid && s.obd.at(ParamSlotId::ThrottlePosition).value);
}

void test_telemetry_answer_flag() {
    Application app(0);
    assert(!app.latest().ecu_answered);
    const auto link = app.set_ecu(true, 0);
    // Independent voltage (adapter ATRV, link 0) is not an ECU answer.
    assert(app.ingest(TelemetryEvent{Metric::Voltage, {11.5, Source::Adapter, Quality::Valid, 0}, 0}, 0));
    app.publish();
    assert(!app.latest().ecu_answered);
    // An ECU error is not an answer either; a valid ECU value is.
    assert(app.ingest(TelemetryEvent{Metric::Oil, {{}, Source::Ecu, Quality::Error, 0}, link}, 0));
    app.publish();
    assert(!app.latest().ecu_answered);
    assert(app.ingest(TelemetryEvent{Metric::Rpm, {1500, Source::Ecu, Quality::Valid, 0}, link}, 0));
    app.publish();
    assert(app.latest().ecu_answered);
    app.set_ecu(false, 10);
    assert(!app.latest().ecu_answered);
    assert(app.set_ecu(true, 20) == 2 && !app.latest().ecu_answered);
}

void test_codes_summary() {
    Application app(0);
    app.enable_obd();
    const auto link = app.set_ecu(true, 0);
    assert(view_at(app, 0).obd.codes.status == CodesStatus::Unknown);  // nothing read

    // One mode read and empty: the others are unread, so "none" cannot be claimed.
    assert(give(app, Codes(obd::DtcMode::Stored, obd::DtcStatus::None, link, 10), 10));
    assert(view_at(app, 10).obd.codes.status == CodesStatus::Unknown);
    assert(give(app, Codes(obd::DtcMode::Pending, obd::DtcStatus::None, link, 11), 11));
    assert(view_at(app, 11).obd.codes.status == CodesStatus::Unknown);
    // NO DATA, a failed read and a timeout are unknown, never none.
    for (auto status : {obd::DtcStatus::NoData, obd::DtcStatus::Error, obd::DtcStatus::Timeout}) {
        assert(give(app, Codes(obd::DtcMode::Permanent, status, link, 12), 12));
        assert(view_at(app, 12).obd.codes.status == CodesStatus::Unknown);
    }
    // All three read and empty: none, count zero.
    assert(give(app, Codes(obd::DtcMode::Permanent, obd::DtcStatus::None, link, 13), 13));
    auto s = view_at(app, 13);
    assert(s.obd.codes.status == CodesStatus::None && s.obd.codes.total == 0 && s.obd.codes.shown == 0);

    // Present: stored, pending and permanent, applied out of order, still listed stored, pending, permanent.
    assert(give(app, Codes(obd::DtcMode::Permanent, obd::DtcStatus::Ok, link, 20, {"P0420"}), 20));
    s = view_at(app, 20);
    assert(s.obd.codes.status == CodesStatus::Present && s.obd.codes.total == 1);  // present although two modes are empty
    assert(give(app, Codes(obd::DtcMode::Pending, obd::DtcStatus::Ok, link, 21, {"P0301"}), 21));
    assert(give(app, Codes(obd::DtcMode::Stored, obd::DtcStatus::Ok, link, 22, {"P0301", "P0133"}), 22));
    s = view_at(app, 22);
    const auto &c = s.obd.codes;
    assert(c.status == CodesStatus::Present && c.total == 4 && c.shown == 3);
    assert(text(c.entries[0]) == "P0301" && c.entries[0].mode == obd::DtcMode::Stored);
    assert(text(c.entries[1]) == "P0133" && c.entries[1].mode == obd::DtcMode::Stored);
    assert(text(c.entries[2]) == "P0301" && c.entries[2].mode == obd::DtcMode::Pending);  // same code, another mode: kept

    // Exact duplicates within one mode (same code and mode, for example two responders) are removed.
    assert(give(app, Codes(obd::DtcMode::Stored, obd::DtcStatus::Ok, link, 30, {"P0301", "P0133", "P0301", "P0301"}), 30));
    s = view_at(app, 30);
    assert(s.obd.codes.total == 4 && s.obd.codes.shown == 3);

    // A failed re-read of one mode replaces its list: its codes are no longer counted.
    assert(give(app, Codes(obd::DtcMode::Stored, obd::DtcStatus::Error, link, 40, {"P0999"}), 40));
    s = view_at(app, 40);
    assert(s.obd.codes.status == CodesStatus::Present && s.obd.codes.total == 2 && s.obd.codes.shown == 2);
    assert(text(s.obd.codes.entries[0]) == "P0301" && s.obd.codes.entries[0].mode == obd::DtcMode::Pending);
    assert(text(s.obd.codes.entries[1]) == "P0420" && s.obd.codes.entries[1].mode == obd::DtcMode::Permanent);

    // Lists age out by the store's staleness rule (DtcStore::default_stale_ms). Re-read permanent at 100 so that it
    // outlives the pending list (read at 21).
    assert(give(app, Codes(obd::DtcMode::Permanent, obd::DtcStatus::Ok, link, 100, {"P0420"}), 100));
    s = view_at(app, 21 + obd::DtcStore::default_stale_ms - 1);
    assert(s.obd.codes.status == CodesStatus::Present && s.obd.codes.total == 2);
    s = view_at(app, 21 + obd::DtcStore::default_stale_ms);  // pending is now stale and no longer counted
    assert(s.obd.codes.total == 1 && text(s.obd.codes.entries[0]) == "P0420");
    s = view_at(app, 100 + obd::DtcStore::default_stale_ms);
    assert(s.obd.codes.status == CodesStatus::Unknown && s.obd.codes.total == 0 && s.obd.codes.shown == 0);
}

void test_codes_capacity_and_overflow() {
    Application app(0);
    const auto link = app.set_ecu(true, 0);
    Codes stored(obd::DtcMode::Stored, obd::DtcStatus::Ok, link, 5, {"P0101", "P0102", "P0103", "P0104", "P0105"});
    assert(give(app, stored, 5));
    auto s = view_at(app, 5);
    assert(s.obd.codes.total == 5 && s.obd.codes.shown == CodesSummary::display_capacity);
    assert(text(s.obd.codes.entries[2]) == "P0103");

    // Codes the read dropped for capacity are still counted.
    Codes full(obd::DtcMode::Stored, obd::DtcStatus::Ok, link, 6);
    for (unsigned i = 0; i < obd::DtcRead::capacity + 5; ++i) {
        char code[6];
        std::snprintf(code, sizeof code, "P%04X", 0x100 + i);
        full.add(code);
    }
    assert(full.read->count == obd::DtcRead::capacity && full.read->overflow == 5);
    assert(give(app, full, 6));
    s = view_at(app, 6);
    assert(s.obd.codes.total == obd::DtcRead::capacity + 5 && s.obd.codes.status == CodesStatus::Present);
}
} // namespace

int main() {
    test_size_budget();
    test_without_obd();
    test_link_discipline();
    test_lazy_allocation();
    test_parameter_view();
    test_error_and_unsupported();
    test_telemetry_answer_flag();
    test_codes_summary();
    test_codes_capacity_and_overflow();
    std::cout << "OBD view assertions passed\n";
}
