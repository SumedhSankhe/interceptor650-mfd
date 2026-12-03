// Gen2 derived display state (hmi.hpp): battery and oil colour classes, ECU-stale definition, exception
// precedence, codes display, navigator conditions and the clock-driven theme. Deterministic.
#include "mfd/hmi.hpp"
#include <cassert>
#include <iostream>
#include <memory>

using namespace mfd;
using namespace mfd::hmi;

namespace {
constexpr auto M = [](Metric m) { return static_cast<unsigned>(m); };

Reading valid(double v, Source s = Source::Ecu, std::uint64_t at = 0) { return {v, s, Quality::Valid, at}; }
Reading quality(Quality q, Source s = Source::Ecu) { return {{}, s, q, 0}; }

// A hand-built snapshot: adapter linked, ECU answered, everything fresh and healthy, engine running, oil 90 C.
ApplicationSnapshot healthy() {
    ApplicationSnapshot s;
    s.ecu_connected = true;
    s.ecu_answered = true;
    s.engine = EngineState::Running;
    s.telemetry[M(Metric::Oil)] = valid(90);
    s.telemetry[M(Metric::Intake)] = valid(30);
    s.telemetry[M(Metric::Voltage)] = valid(13.5, Source::AdapterCorrected);
    s.telemetry[M(Metric::Rpm)] = valid(1500);
    return s;
}

std::int64_t utc(std::int64_t year, unsigned month, unsigned day, unsigned hour, unsigned minute, unsigned second = 0) {
    CivilTime civil;
    civil.year = year;
    civil.month = month;
    civil.day = day;
    civil.hour = hour;
    civil.minute = minute;
    civil.second = second;
    return seconds_from_civil(civil);
}
Timestamp trusted(std::int64_t unix_s) { return {unix_s * 1000, ClockQuality::Trusted}; }

void test_battery_class() {
    const auto battery = [](double v, EngineState e) { return battery_class(valid(v, Source::AdapterCorrected), e); };
    // Engine running: the limits are inclusive at both ends.
    assert(battery(12.5, EngineState::Running) == BatteryClass::InRange);
    assert(battery(15.0, EngineState::Running) == BatteryClass::InRange);
    assert(battery(13.8, EngineState::Running) == BatteryClass::InRange);
    assert(battery(12.4, EngineState::Running) == BatteryClass::Alert);
    assert(battery(12.499, EngineState::Running) == BatteryClass::Alert);
    assert(battery(15.001, EngineState::Running) == BatteryClass::Alert);
    assert(battery(15.1, EngineState::Running) == BatteryClass::Alert);
    assert(battery(0.0, EngineState::Running) == BatteryClass::Alert);
    // Engine stopped or unknown: neutral, whatever the voltage (the key-on 10.8 V reading is not an alarm).
    for (auto e : {EngineState::Stopped, EngineState::Unknown}) {
        assert(battery(10.8, e) == BatteryClass::Neutral && battery(13.8, e) == BatteryClass::Neutral &&
               battery(16.0, e) == BatteryClass::Neutral);
    }
    // No displayable reading: unavailable (a dash), in every engine state.
    for (auto e : {EngineState::Running, EngineState::Stopped, EngineState::Unknown}) {
        assert(battery_class({}, e) == BatteryClass::Unavailable);
        assert(battery_class(quality(Quality::Stale, Source::AdapterCorrected), e) == BatteryClass::Unavailable);
        assert(battery_class(quality(Quality::Error, Source::Adapter), e) == BatteryClass::Unavailable);
        assert(battery_class(quality(Quality::Unsupported), e) == BatteryClass::Unavailable);
    }
}

// The limits apply to the displayed (corrected) voltage, never to raw ATRV (ADR-016).
void test_battery_uses_corrected_voltage() {
    Application app(0);
    const auto link = app.set_ecu(true, 0);
    assert(app.ingest(TelemetryEvent{Metric::Rpm, {1500, Source::Ecu, Quality::Valid, 0}, link}, 0));
    const auto classify = [&](double raw_atrv, std::uint64_t at) {
        assert(app.ingest(TelemetryEvent{Metric::Voltage, {raw_atrv, Source::Adapter, Quality::Valid, at}, 0}, at));
        assert(app.ingest(TelemetryEvent{Metric::Rpm, {1500, Source::Ecu, Quality::Valid, at}, link}, at));
        app.tick(at);
        app.publish();
        const auto s = app.latest();
        assert(s.telemetry[M(Metric::Voltage)].source == Source::AdapterCorrected);
        return derive(s).battery;
    };
    assert(classify(11.5, 100) == BatteryClass::InRange);  // 12.5 V after the +1.0 V correction
    assert(classify(14.0, 200) == BatteryClass::InRange);  // 15.0 V
    assert(classify(14.1, 300) == BatteryClass::Alert);    // 15.1 V
    assert(classify(11.4, 400) == BatteryClass::Alert);    // 12.4 V
    assert(classify(13.0, 500) == BatteryClass::InRange);  // 14.0 V
    assert(classify(11.0, 600) == BatteryClass::Alert);    // 12.0 V: a raw 11.0 is not what the limits see
    assert(classify(15.0, 700) == BatteryClass::Alert);    // 16.0 V: raw 15.0 is not "in range" once corrected
}

void test_oil_class() {
    const auto oil = [](double v) { return oil_class(valid(v)); };
    assert(oil(-5) == OilClass::Cold && oil(59.9) == OilClass::Cold);
    assert(oil(60.0) == OilClass::InRange && oil(90) == OilClass::InRange && oil(120.0) == OilClass::InRange);  // both edges inclusive
    assert(oil(120.1) == OilClass::Hot && oil(150) == OilClass::Hot);
    assert(oil_class({}) == OilClass::Unavailable && oil_class(quality(Quality::Stale)) == OilClass::Unavailable);
    assert(oil_class(quality(Quality::Unsupported)) == OilClass::Unavailable);
    assert(oil_class(quality(Quality::Error)) == OilClass::Unavailable);
    // Mock readings (Quality::Simulated) classify like real ones.
    assert(oil_class({95.0, Source::Mock, Quality::Simulated, 0}) == OilClass::InRange);
    // The edges are provisional and configurable; the defaults are the drawing values.
    static_assert(provisional_oil_cold_edge_c == 60.0 && provisional_oil_hot_edge_c == 120.0);
    const OilEdges wide{40.0, 130.0};
    assert(oil_class(valid(50), wide) == OilClass::InRange && oil_class(valid(39.9), wide) == OilClass::Cold &&
           oil_class(valid(130.0), wide) == OilClass::InRange && oil_class(valid(130.1), wide) == OilClass::Hot);
    // Unordered or NaN edges are not edges.
    assert(!(OilEdges{100.0, 100.0}).valid() && !(OilEdges{120.0, 60.0}).valid() && !(OilEdges{std::nan(""), 120.0}).valid());
    assert(oil_class(valid(90), OilEdges{120.0, 60.0}) == OilClass::Unavailable);
    // Fahrenheit display preference does not move the classes: values are degrees Celsius.
    auto s = healthy();
    s.preferences.temperature = TemperatureUnit::Fahrenheit;
    s.telemetry[M(Metric::Oil)] = valid(119.0);
    assert(derive(s).oil == OilClass::InRange);
    HmiConfig config;
    config.oil = {60.0, 110.0};
    assert(derive(s, config).oil == OilClass::Hot);
}

void test_ecu_stale_definition() {
    // Healthy.
    assert(!ecu_is_stale(healthy()));
    // Link up, the ECU has not answered yet on this link: still connecting, not stale.
    auto s = healthy();
    s.ecu_answered = false;
    for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) s.telemetry[M(metric)] = {};
    assert(!ecu_is_stale(s) && !derive(s).ecu_stale);
    // Answered earlier, now none of oil, intake, RPM is displayable: stale, for each non-numeric quality.
    for (auto q : {Quality::Stale, Quality::Missing, Quality::Error}) {
        s = healthy();
        for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) s.telemetry[M(metric)] = quality(q);
        s.engine = EngineState::Unknown;
        assert(ecu_is_stale(s) && derive(s).ecu_stale);
    }
    // A mix of stale, missing and error among the three is stale as well.
    s = healthy();
    s.telemetry[M(Metric::Oil)] = quality(Quality::Stale);
    s.telemetry[M(Metric::Intake)] = quality(Quality::Error);
    s.telemetry[M(Metric::Rpm)] = quality(Quality::Missing);
    assert(ecu_is_stale(s));
    // One fresh reading among the three: the ECU is answering; the others are just dashes.
    for (auto fresh : {Metric::Oil, Metric::Intake, Metric::Rpm}) {
        s = healthy();
        for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) s.telemetry[M(metric)] = quality(Quality::Stale);
        s.telemetry[M(fresh)] = valid(50);
        assert(!ecu_is_stale(s));
    }
    // Unsupported is not silence: an ECU that answers but supports none of the three is not stale.
    s = healthy();
    for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) s.telemetry[M(metric)] = quality(Quality::Unsupported);
    assert(!ecu_is_stale(s));
    // Unsupported oil and intake with a stale RPM: silent.
    s.telemetry[M(Metric::Rpm)] = quality(Quality::Stale);
    assert(ecu_is_stale(s));
    // Battery voltage does not matter: it does not depend on the ECU answering.
    s = healthy();
    for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) s.telemetry[M(metric)] = quality(Quality::Stale);
    s.telemetry[M(Metric::Voltage)] = valid(13.5, Source::AdapterCorrected);
    assert(ecu_is_stale(s));
    // No adapter link: never "ECU stale" (that is NoAdapter).
    s.ecu_connected = false;
    assert(!ecu_is_stale(s));
}

void test_ecu_stale_through_the_application() {
    Application app(0);
    auto link = app.set_ecu(true, 0);
    const auto feed = [&](std::uint64_t at) {
        for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm})
            assert(app.ingest(TelemetryEvent{metric, {metric == Metric::Rpm ? 1500.0 : 80.0, Source::Ecu, Quality::Valid, at}, link}, at));
    };
    const auto look = [&](std::uint64_t at) {
        app.tick(at);
        app.publish();
        return derive(app.latest());
    };
    assert(!look(0).ecu_stale);                  // linked, nothing answered yet
    feed(1000);
    assert(!look(1000).ecu_stale && !look(3999).ecu_stale);
    assert(look(4000).ecu_stale);                // 3 s without any of the three
    feed(5000);
    assert(!look(5000).ecu_stale);               // recovered
    // Link loss: not stale but no adapter; a new link starts "not answered" again.
    app.set_ecu(false, 6000);
    auto d = look(6000);
    assert(!d.ecu_stale && !d.adapter_linked);
    link = app.set_ecu(true, 7000);
    assert(!look(7000).ecu_stale && !look(20000).ecu_stale);
}

void test_exception_precedence() {
    const auto ex = [](const ApplicationSnapshot &s, Screen screen) { return exception_state(s, derive(s), screen); };
    const Screen all[] = {Screen::Oil, Screen::Engine, Screen::FuelIgnition, Screen::Hybrid, Screen::Navigation, Screen::Codes};
    for (auto screen : all) assert(ex(healthy(), screen) == ExceptionState::None);

    // 1. NoAdapter beats everything, on every screen.
    auto s = healthy();
    s.ecu_connected = false;
    s.engine = EngineState::Stopped;
    s.telemetry[M(Metric::Oil)] = quality(Quality::Unsupported);
    for (auto screen : all) assert(ex(s, screen) == ExceptionState::NoAdapter);

    // 2. EcuStale beats EngineOff, Unsupported and the hot chip (the readings are gone, but the flags are forced).
    s = healthy();
    for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) s.telemetry[M(metric)] = quality(Quality::Stale);
    s.engine = EngineState::Stopped;  // an inconsistent combination, to prove the order
    s.obd.params[static_cast<unsigned>(ParamSlotId::EngineLoad)].quality = Quality::Unsupported;
    for (auto screen : all) assert(ex(s, screen) == ExceptionState::EcuStale);
    // Real combination: stale RPM makes the engine state Unknown, so no EngineOff.
    s.engine = EngineState::Unknown;
    assert(ex(s, Screen::Oil) == ExceptionState::EcuStale);

    // 3. EngineOff beats Unsupported and the hot chip.
    s = healthy();
    s.engine = EngineState::Stopped;
    s.telemetry[M(Metric::Rpm)] = valid(0);
    s.telemetry[M(Metric::Oil)] = valid(130);
    s.obd.params[static_cast<unsigned>(ParamSlotId::EngineLoad)].quality = Quality::Unsupported;
    for (auto screen : all) assert(ex(s, screen) == ExceptionState::EngineOff);

    // 4. Unsupported beats the hot chip, on the screens that draw the unsupported metric.
    s = healthy();
    s.telemetry[M(Metric::Oil)] = valid(130);
    s.obd.params[static_cast<unsigned>(ParamSlotId::EngineLoad)].quality = Quality::Unsupported;
    assert(ex(s, Screen::Engine) == ExceptionState::Unsupported);
    assert(ex(s, Screen::FuelIgnition) == ExceptionState::OilHotChip);  // load is not drawn there
    assert(ex(s, Screen::Navigation) == ExceptionState::OilHotChip && ex(s, Screen::Codes) == ExceptionState::None);
    assert(ex(s, Screen::Oil) == ExceptionState::None && ex(s, Screen::Hybrid) == ExceptionState::None);  // oil colour instead

    // 5. The hot chip alone: only where oil is not drawn, and never on Codes.
    s = healthy();
    s.telemetry[M(Metric::Oil)] = valid(120.5);
    for (auto screen : all)
        assert(ex(s, screen) == (shows_oil(screen) || screen == Screen::Codes ? ExceptionState::None
                                                                                : ExceptionState::OilHotChip));
    s.telemetry[M(Metric::Oil)] = valid(120.0);  // on the edge is not hot
    for (auto screen : all) assert(ex(s, screen) == ExceptionState::None);
    // Cold oil never shows a chip.
    s.telemetry[M(Metric::Oil)] = valid(20.0);
    for (auto screen : all) assert(ex(s, screen) == ExceptionState::None);
}

void test_unsupported_per_screen() {
    const auto ex = [](const ApplicationSnapshot &s, Screen screen) { return exception_state(s, derive(s), screen); };
    const auto slot = [](ApplicationSnapshot &s, ParamSlotId id) -> ParamView & { return s.obd.params[static_cast<unsigned>(id)]; };
    auto s = healthy();
    s.telemetry[M(Metric::Intake)] = quality(Quality::Unsupported);
    assert(ex(s, Screen::Oil) == ExceptionState::Unsupported);
    assert(ex(s, Screen::Hybrid) == ExceptionState::None);  // intake is not drawn on Hybrid
    s = healthy();
    s.telemetry[M(Metric::Oil)] = quality(Quality::Unsupported);
    assert(ex(s, Screen::Oil) == ExceptionState::Unsupported && ex(s, Screen::Hybrid) == ExceptionState::Unsupported);
    assert(ex(s, Screen::Engine) == ExceptionState::None && ex(s, Screen::Navigation) == ExceptionState::None);
    s = healthy();
    slot(s, ParamSlotId::ThrottlePosition).quality = Quality::Unsupported;
    slot(s, ParamSlotId::LongTermFuelTrim).quality = Quality::Unsupported;
    assert(ex(s, Screen::Engine) == ExceptionState::Unsupported && ex(s, Screen::FuelIgnition) == ExceptionState::Unsupported);
    assert(ex(s, Screen::Oil) == ExceptionState::None && ex(s, Screen::Codes) == ExceptionState::None);
    // Stale, error and missing slots are not "unsupported".
    s = healthy();
    for (auto q : {Quality::Stale, Quality::Error, Quality::Missing}) {
        slot(s, ParamSlotId::EngineLoad).quality = q;
        assert(ex(s, Screen::Engine) == ExceptionState::None);
    }
}

void test_codes_display() {
    const auto codes = [](CodesStatus status, std::uint16_t total) {
        auto s = healthy();
        s.obd.codes.status = status;
        s.obd.codes.total = total;
        return s;
    };
    // Present and trusted: the pill appears on every mode but Codes.
    auto s = codes(CodesStatus::Present, 3);
    auto d = derive(s);
    for (auto mode : {Mode::Telemetry, Mode::Hybrid, Mode::Navigation}) {
        const auto c = codes_display(s, d, mode);
        assert(c.codes_known && !c.show_dash && c.pill_visible && c.count == 3);
    }
    auto on_codes = codes_display(s, d, Mode::Codes);
    assert(on_codes.codes_known && !on_codes.show_dash && !on_codes.pill_visible && on_codes.count == 3);
    // Known none: the Codes screen may say none, there is no pill.
    s = codes(CodesStatus::None, 0);
    d = derive(s);
    auto c = codes_display(s, d, Mode::Codes);
    assert(c.codes_known && !c.show_dash && !c.pill_visible && c.count == 0);
    // Unknown: a dash, never none; no pill.
    s = codes(CodesStatus::Unknown, 0);
    d = derive(s);
    c = codes_display(s, d, Mode::Codes);
    assert(!c.codes_known && c.show_dash && !c.pill_visible && c.count == 0);
    // ECU stale: even a Present or None summary is not trusted. Dash, no pill, no count.
    for (auto status : {CodesStatus::Present, CodesStatus::None}) {
        s = codes(status, 2);
        for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) s.telemetry[M(metric)] = quality(Quality::Stale);
        s.engine = EngineState::Unknown;
        d = derive(s);
        assert(d.ecu_stale && !d.codes_known);
        for (auto mode : {Mode::Telemetry, Mode::Codes}) {
            c = codes_display(s, d, mode);
            assert(!c.codes_known && c.show_dash && !c.pill_visible && c.count == 0);
        }
    }
    // Adapter down: the same.
    s = codes(CodesStatus::Present, 2);
    s.ecu_connected = false;
    d = derive(s);
    c = codes_display(s, d, Mode::Telemetry);
    assert(!c.codes_known && c.show_dash && !c.pill_visible);
    // The summary status still drives the navigator's cycle (Codes is in the cycle only while present).
    assert(navigator_conditions(derive(codes(CodesStatus::Present, 1))).codes_present);
    assert(!navigator_conditions(derive(codes(CodesStatus::None, 0))).codes_present);
    assert(!navigator_conditions(derive(codes(CodesStatus::Unknown, 0))).codes_present);
}

void test_navigator_conditions() {
    auto s = healthy();
    auto c = navigator_conditions(derive(s));
    assert(!c.oil_hot && !c.no_adapter && !c.ecu_stale && !c.codes_present && !c.holds());
    s.telemetry[M(Metric::Oil)] = valid(121);
    assert(navigator_conditions(derive(s)).oil_hot && navigator_conditions(derive(s)).holds());
    // Cold oil is not a hold.
    s.telemetry[M(Metric::Oil)] = valid(30);
    assert(derive(s).oil == OilClass::Cold && !navigator_conditions(derive(s)).holds());
    s = healthy();
    s.ecu_connected = false;
    assert(navigator_conditions(derive(s)).no_adapter && navigator_conditions(derive(s)).holds());
    s = healthy();
    for (auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) s.telemetry[M(metric)] = quality(Quality::Stale);
    assert(navigator_conditions(derive(s)).ecu_stale && navigator_conditions(derive(s)).holds());

    // End to end: a hold from the derived state pins the navigator on Oil.
    Navigator nav(0);
    auto h = healthy();
    nav.set_conditions(navigator_conditions(derive(h)), 0);
    nav.tick(10000);
    assert(nav.screen() == Screen::Engine);
    h.telemetry[M(Metric::Oil)] = valid(125);
    nav.set_conditions(navigator_conditions(derive(h)), 10100);
    assert(nav.screen() == Screen::Oil && nav.holding());
    h.telemetry[M(Metric::Oil)] = valid(30);  // cold: the hold clears, rotation resumes
    nav.set_conditions(navigator_conditions(derive(h)), 50000);
    assert(!nav.holding() && nav.screen() == Screen::Oil);
    assert(nav.tick(60000) && nav.screen() == Screen::Engine);
}

// ---- Theme ------------------------------------------------------------------------------------------------
Theme theme_at(std::int64_t unix_s, const ClockSettings &settings, ThemeSchedule schedule = {}) {
    return theme_for(trusted(unix_s), settings, schedule);
}

void test_theme_boundaries() {
    const ClockSettings pacific{HourFormat::H24, zones::us_pacific};
    // 2026-12-02 is standard time (UTC-8): local 06:59 is 14:59 UTC.
    assert(theme_at(utc(2026, 12, 2, 14, 59), pacific) == Theme::Night);   // 06:59
    assert(theme_at(utc(2026, 12, 2, 15, 0), pacific) == Theme::Day);      // 07:00
    assert(theme_at(utc(2026, 12, 3, 0, 59), pacific) == Theme::Day);      // 16:59
    assert(theme_at(utc(2026, 12, 3, 1, 0), pacific) == Theme::Night);     // 17:00
    assert(theme_at(utc(2026, 12, 2, 20, 0), pacific) == Theme::Day);      // noon
    assert(theme_at(utc(2026, 12, 2, 8, 0), pacific) == Theme::Night);     // midnight
    // Seconds do not matter: 16:59:59 is day, 17:00:00 is night, 06:59:59 is night.
    assert(theme_at(utc(2026, 12, 3, 0, 59, 59), pacific) == Theme::Day);
    assert(theme_at(utc(2026, 12, 3, 1, 0, 0), pacific) == Theme::Night);
    assert(theme_at(utc(2026, 12, 2, 14, 59, 59), pacific) == Theme::Night);
    // The 12-hour preference does not change the schedule.
    const ClockSettings twelve{HourFormat::H12, zones::us_pacific};
    assert(theme_at(utc(2026, 12, 2, 15, 0), twelve) == Theme::Day && theme_at(utc(2026, 12, 3, 1, 0), twelve) == Theme::Night);
    // UTC zone: boundaries are in UTC.
    const ClockSettings zulu{HourFormat::H24, zones::utc};
    assert(theme_at(utc(2026, 12, 2, 6, 59), zulu) == Theme::Night && theme_at(utc(2026, 12, 2, 7, 0), zulu) == Theme::Day);
    assert(theme_at(utc(2026, 12, 2, 16, 59), zulu) == Theme::Day && theme_at(utc(2026, 12, 2, 17, 0), zulu) == Theme::Night);
    // A fractional-hour zone (IST, UTC+5:30): 07:00 local is 01:30 UTC.
    const ClockSettings india{HourFormat::H24, zones::india};
    assert(theme_at(utc(2026, 12, 2, 1, 29), india) == Theme::Night && theme_at(utc(2026, 12, 2, 1, 30), india) == Theme::Day);
}

void test_theme_dst_days() {
    const ClockSettings pacific{HourFormat::H24, zones::us_pacific};
    // 2026-03-08: US clocks spring forward at 02:00 PST. After that the offset is UTC-7 (PDT).
    assert(theme_at(utc(2026, 3, 8, 13, 59), pacific) == Theme::Night);   // 06:59 PDT
    assert(theme_at(utc(2026, 3, 8, 14, 0), pacific) == Theme::Day);      // 07:00 PDT (06:00 if PST were wrongly kept)
    assert(theme_at(utc(2026, 3, 8, 23, 59), pacific) == Theme::Day);     // 16:59 PDT
    assert(theme_at(utc(2026, 3, 9, 0, 0), pacific) == Theme::Night);     // 17:00 PDT
    assert(theme_at(utc(2026, 3, 8, 9, 59), pacific) == Theme::Night);    // 01:59 PST, before the change
    assert(theme_at(utc(2026, 3, 8, 10, 0), pacific) == Theme::Night);    // 03:00 PDT, just after it
    // The day before is plain standard time: 07:00 PST is 15:00 UTC, so 14:00 UTC is still night.
    assert(theme_at(utc(2026, 3, 7, 14, 0), pacific) == Theme::Night && theme_at(utc(2026, 3, 7, 15, 0), pacific) == Theme::Day);
    // 2026-11-01: clocks fall back at 02:00 PDT. After that the offset is UTC-8 (PST).
    assert(theme_at(utc(2026, 11, 1, 14, 59), pacific) == Theme::Night);  // 06:59 PST
    assert(theme_at(utc(2026, 11, 1, 15, 0), pacific) == Theme::Day);     // 07:00 PST
    assert(theme_at(utc(2026, 11, 1, 14, 0), pacific) == Theme::Night);   // 06:00 PST (07:00 if PDT were wrongly kept)
    assert(theme_at(utc(2026, 11, 2, 0, 59), pacific) == Theme::Day);     // 16:59 PST
    assert(theme_at(utc(2026, 11, 2, 1, 0), pacific) == Theme::Night);    // 17:00 PST
    // The day before is still daylight time: 07:00 PDT is 14:00 UTC.
    assert(theme_at(utc(2026, 10, 31, 13, 59), pacific) == Theme::Night && theme_at(utc(2026, 10, 31, 14, 0), pacific) == Theme::Day);
}

void test_theme_for_minute() {
    assert(theme_for_minute(0) == Theme::Night);
    assert(theme_for_minute(6 * 60 + 59) == Theme::Night);
    assert(theme_for_minute(7 * 60) == Theme::Day);
    assert(theme_for_minute(16 * 60 + 59) == Theme::Day);
    assert(theme_for_minute(17 * 60) == Theme::Night);
    assert(theme_for_minute(23 * 60 + 59) == Theme::Night);
    assert(theme_for_minute(24 * 60) == Theme::Night);  // out of range
    ThemeSchedule wrap{22 * 60, 6 * 60};  // a day window across midnight
    assert(theme_for_minute(23 * 60, wrap) == Theme::Day && theme_for_minute(12 * 60, wrap) == Theme::Night);
    ThemeSchedule bad{7 * 60, 7 * 60};  // invalid: the defaults apply
    assert(theme_for_minute(12 * 60, bad) == Theme::Day);
}

void test_theme_unavailable_time() {
    const ClockSettings pacific{HourFormat::H24, zones::us_pacific};
    const auto noon = utc(2026, 12, 2, 20, 0) * 1000;  // local noon: would be Day if it were shown
    assert(theme_for({noon, ClockQuality::Trusted}, pacific) == Theme::Day);
    // Unknown, unverified and unzoned time shows --:--, so the theme is night.
    assert(theme_for({noon, ClockQuality::Unverified}, pacific) == Theme::Night);
    assert(theme_for({noon, ClockQuality::Unknown}, pacific) == Theme::Night);
    assert(theme_for({}, pacific) == Theme::Night);
    assert(theme_for({std::nullopt, ClockQuality::Trusted}, pacific) == Theme::Night);
    assert(theme_for({noon, ClockQuality::Trusted}, ClockSettings{}) == Theme::Night);  // no zone
    ClockSettings bad = pacific;
    bad.zone->standard_minutes = 20 * 60;  // invalid zone: the clock shows --:--
    assert(display_clock({noon, ClockQuality::Trusted}, bad).text == "--:--");
    assert(theme_for({noon, ClockQuality::Trusted}, bad) == Theme::Night);
    // Schedule uses only what the clock shows: the same instant, shown or not.
    assert(display_clock({noon, ClockQuality::Trusted}, pacific).text == "12:00");
}

void test_theme_schedule_settings() {
    const ClockSettings zulu{HourFormat::H24, zones::utc};
    // Custom times: day 08:30 to 18:15.
    const ThemeSchedule custom{8 * 60 + 30, 18 * 60 + 15};
    assert(custom.valid());
    assert(theme_at(utc(2026, 12, 2, 8, 29), zulu, custom) == Theme::Night && theme_at(utc(2026, 12, 2, 8, 30), zulu, custom) == Theme::Day);
    assert(theme_at(utc(2026, 12, 2, 18, 14), zulu, custom) == Theme::Day && theme_at(utc(2026, 12, 2, 18, 15), zulu, custom) == Theme::Night);
    // A schedule that wraps midnight (day 22:00 to 06:00).
    const ThemeSchedule wrap{22 * 60, 6 * 60};
    assert(theme_at(utc(2026, 12, 2, 21, 59), zulu, wrap) == Theme::Night && theme_at(utc(2026, 12, 2, 22, 0), zulu, wrap) == Theme::Day);
    assert(theme_at(utc(2026, 12, 3, 5, 59), zulu, wrap) == Theme::Day && theme_at(utc(2026, 12, 3, 6, 0), zulu, wrap) == Theme::Night);
    assert(theme_at(utc(2026, 12, 3, 0, 0), zulu, wrap) == Theme::Day && theme_at(utc(2026, 12, 2, 12, 0), zulu, wrap) == Theme::Night);
    // Invalid schedules fall back to 07:00 and 17:00.
    for (const ThemeSchedule bad : {ThemeSchedule{600, 600}, ThemeSchedule{24 * 60, 17 * 60}, ThemeSchedule{7 * 60, 2000}}) {
        assert(!bad.valid());
        assert(theme_at(utc(2026, 12, 2, 6, 59), zulu, bad) == Theme::Night && theme_at(utc(2026, 12, 2, 7, 0), zulu, bad) == Theme::Day);
        assert(theme_at(utc(2026, 12, 2, 16, 59), zulu, bad) == Theme::Day && theme_at(utc(2026, 12, 2, 17, 0), zulu, bad) == Theme::Night);
    }
    assert(ThemeSchedule().day_start_minute == 420 && ThemeSchedule().night_start_minute == 1020);
    // The schedule is in HmiConfig and reaches derive().
    Application app(0);
    app.apply_clock_settings({HourFormat::H24, zones::us_pacific}, 0);
    app.set_clock(trusted(utc(2026, 12, 2, 15, 0)), 0);  // 07:00 PST
    app.publish();
    assert(derive(app.latest()).theme == Theme::Day);
    HmiConfig config;
    config.schedule = {8 * 60, 17 * 60};
    assert(derive(app.latest(), config).theme == Theme::Night);
    // The application's clock advances with its monotonic time: 07:00 PST + 10 h is 17:00 PST.
    app.tick(10ull * 3600 * 1000 - 1);
    app.publish();
    assert(derive(app.latest()).theme == Theme::Day);
    app.tick(10ull * 3600 * 1000);
    app.publish();
    assert(derive(app.latest()).theme == Theme::Night);
    // Losing trust gives night.
    app.set_clock({}, 10ull * 3600 * 1000 + 1);
    app.publish();
    assert(derive(app.latest()).theme == Theme::Night);
}
} // namespace

int main() {
    test_battery_class();
    test_battery_uses_corrected_voltage();
    test_oil_class();
    test_ecu_stale_definition();
    test_ecu_stale_through_the_application();
    test_exception_precedence();
    test_unsupported_per_screen();
    test_codes_display();
    test_navigator_conditions();
    test_theme_boundaries();
    test_theme_dst_days();
    test_theme_for_minute();
    test_theme_unavailable_time();
    test_theme_schedule_settings();
    std::cout << "HMI derived-state assertions passed\n";
}
