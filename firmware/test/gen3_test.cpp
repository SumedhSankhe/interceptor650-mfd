// Gen3 navigation and derived state (gen3_navigator.hpp, gen3.hpp). Deterministic: every time is supplied by the test.
#include "mfd/gen3.hpp"
#include <cassert>
#include <cmath>
#include <iostream>

using namespace mfd;
using namespace mfd::gen3;

namespace {
constexpr std::uint64_t dwell = 10000, resume = 30000;  // dwell: owner 2026-12-13
Conditions codes(bool present) { Conditions c; c.codes_present = present; return c; }
bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }
Reading valid(double v, std::uint64_t at = 0) { Reading r; r.value = v; r.quality = Quality::Valid; r.acquired_ms = at; return r; }

void test_rotation() {
    Navigator nav(0);
    assert(nav.mode() == Mode::Telemetry && nav.page() == Page::Health && !nav.paused());
    assert(!nav.tick(dwell - 1) && nav.page() == Page::Health);
    assert(nav.tick(dwell) && nav.page() == Page::Riding);
    assert(nav.tick(2 * dwell) && nav.page() == Page::Tuning);
    assert(nav.tick(3 * dwell) && nav.page() == Page::Health);  // wraps
    Navigator sparse(0);
    sparse.tick(2 * dwell + 7);  // two pages in one late tick, on the dwell grid
    assert(sparse.page() == Page::Tuning);
    assert(!sparse.tick(3 * dwell - 1) && sparse.tick(3 * dwell) && sparse.page() == Page::Health);
    assert(!sparse.tick(0) && sparse.page() == Page::Health);  // time never runs backwards
}

void test_page_time_left() {
    static_assert(Navigator::default_dwell_ms == 10000, "owner 2026-12-13: 10 s per Telemetry page");
    Navigator nav(1000);
    assert(nav.dwell_ms() == dwell && nav.page_left_ms() == dwell);
    nav.tick(1000 + 3000);
    assert(nav.page_left_ms() == dwell - 3000);
    nav.tick(1000 + dwell - 1);
    assert(nav.page_left_ms() == 1 && nav.page() == Page::Health);
    nav.tick(1000 + dwell);  // the page changed: a fresh dwell
    assert(nav.page() == Page::Riding && nav.page_left_ms() == dwell);
    nav.tick(1000 + dwell + 17);
    assert(nav.page_left_ms() == dwell - 17);
    // A late tick keeps the remainder on the dwell grid.
    Navigator sparse(0);
    sparse.tick(2 * dwell + 7);
    assert(sparse.page() == Page::Tuning && sparse.page_left_ms() == dwell - 7);
    // Paused by manual paging: 0 (the caller reads paused()); after the pause, a fresh dwell from its end.
    Navigator paged(0);
    paged.swipe(SwipeDirection::Left, 2000);
    assert(paged.paused() && paged.page_left_ms() == 0);
    paged.tick(2000 + resume + 4000);
    assert(!paged.paused() && paged.page_left_ms() == dwell - 4000);
    // Not in Telemetry: 0.
    Navigator other(0);
    other.swipe(SwipeDirection::Up, 1000);
    assert(other.mode() == Mode::SpeedRpm && other.page_left_ms() == 0);
    // The Codes page counts down like the others.
    Navigator coded(0);
    coded.set_conditions(codes(true), 0);
    coded.tick(3 * dwell + 2500);
    assert(coded.page() == Page::Codes && coded.page_left_ms() == dwell - 2500);
}

void test_mode_cycle() {
    Navigator nav(0);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::SpeedRpm);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Hybrid);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Navigation);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Telemetry);  // Codes skipped while absent
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::Navigation);
    nav.set_conditions(codes(true), 0);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Codes);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Telemetry);
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::Codes);
    // Codes disappearing moves to Telemetry on Health with a fresh dwell.
    nav.tick(12000);
    assert(nav.set_conditions(codes(false), 12000) && nav.mode() == Mode::Telemetry && nav.page() == Page::Health);
    assert(!nav.tick(12000 + dwell - 1) && nav.tick(12000 + dwell) && nav.page() == Page::Riding);
    // Other modes do not rotate and ignore horizontal swipes.
    nav.swipe(SwipeDirection::Up, 20000);
    assert(nav.mode() == Mode::SpeedRpm);
    // Speed and RPM does not page, but a sideways swipe takes it to the radar and back.
    assert(nav.swipe(SwipeDirection::Left, 21000) && nav.mode() == Mode::Radar);
    assert(nav.swipe(SwipeDirection::Right, 21000) && nav.mode() == Mode::SpeedRpm);
    assert(!nav.tick(90000) && nav.mode() == Mode::SpeedRpm);
    // Re-entering Telemetry starts on Health, rotating.
    nav.swipe(SwipeDirection::Down, 100000);
    assert(nav.mode() == Mode::Telemetry && nav.page() == Page::Health && !nav.paused());
    assert(nav.tick(100000 + dwell) && nav.page() == Page::Riding);
}

// Pictures is the sideways page after Radar, only while the card holds pictures (owner, 2026-12-30).
void test_pictures_is_sideways_after_radar() {
    Conditions c;
    c.pictures_present = true;
    Navigator nav(0);
    assert(!nav.jump_to(Mode::Pictures, 0) && nav.mode() == Mode::Telemetry);  // refused without pictures
    nav.jump_to(Mode::SpeedRpm, 0);
    nav.set_conditions(c, 0);
    for (Mode m : {Mode::Radar, Mode::Pictures, Mode::SpeedRpm}) assert(nav.swipe(SwipeDirection::Left, 1) && nav.mode() == m);
    for (Mode m : {Mode::Pictures, Mode::Radar, Mode::SpeedRpm}) assert(nav.swipe(SwipeDirection::Right, 2) && nav.mode() == m);
    nav.jump_to(Mode::Pictures, 3);
    assert(!nav.tick(600000) && nav.mode() == Mode::Pictures);  // stays until the rider leaves
    assert(nav.swipe(SwipeDirection::Up, 600000) && nav.mode() == Mode::Hybrid);
    nav.jump_to(Mode::Pictures, 600001);
    assert(nav.swipe(SwipeDirection::Down, 600001) && nav.mode() == Mode::Telemetry);
    for (int i = 0; i < 12; ++i) assert(nav.swipe(SwipeDirection::Up, 600002) && nav.mode() != Mode::Pictures);
    nav.jump_to(Mode::Pictures, 600003);
    assert(nav.set_conditions({}, 600004) && nav.mode() == Mode::SpeedRpm);  // the pictures went away
    assert(nav.swipe(SwipeDirection::Left, 600005) && nav.swipe(SwipeDirection::Left, 600006) && nav.mode() == Mode::SpeedRpm);
}

// Radar is the sideways page of Speed and RPM (owner, 2026-12-13), not a step of the vertical cycle.
void test_radar_is_sideways() {
    Navigator nav(0);
    nav.swipe(SwipeDirection::Up, 0);
    assert(nav.mode() == Mode::SpeedRpm);
    assert(nav.swipe(SwipeDirection::Left, 1) && nav.mode() == Mode::Radar);
    assert(nav.swipe(SwipeDirection::Right, 2) && nav.mode() == Mode::SpeedRpm);
    assert(nav.swipe(SwipeDirection::Right, 3) && nav.mode() == Mode::Radar);  // either direction toggles
    assert(!nav.paused() && nav.page_left_ms() == 0);
    // Vertical from Radar goes where it would from Speed and RPM.
    assert(nav.swipe(SwipeDirection::Up, 4) && nav.mode() == Mode::Hybrid);
    nav.swipe(SwipeDirection::Down, 5);
    nav.swipe(SwipeDirection::Left, 6);
    assert(nav.mode() == Mode::Radar);
    assert(nav.swipe(SwipeDirection::Down, 7) && nav.mode() == Mode::Telemetry && nav.page() == Page::Health);
    // The vertical cycle never lands on it, in either direction, with or without codes.
    for (bool codes_present : {false, true}) {
        Navigator c(0);
        c.set_conditions(codes(codes_present), 0);
        for (int i = 0; i < 12; ++i) assert(c.swipe(SwipeDirection::Up, 0) && c.mode() != Mode::Radar);
        for (int i = 0; i < 12; ++i) assert(c.swipe(SwipeDirection::Down, 0) && c.mode() != Mode::Radar);
    }
    // Horizontal swipes elsewhere still do nothing, and Telemetry still pages.
    Navigator h(0);
    h.swipe(SwipeDirection::Up, 0);
    h.swipe(SwipeDirection::Up, 0);
    assert(h.mode() == Mode::Hybrid && !h.swipe(SwipeDirection::Left, 1) && h.mode() == Mode::Hybrid);
    Navigator t(0);
    assert(t.swipe(SwipeDirection::Left, 1) && t.mode() == Mode::Telemetry && t.page() == Page::Riding);
}

void test_manual_paging() {
    Navigator nav(0);
    assert(nav.swipe(SwipeDirection::Left, 1000) && nav.page() == Page::Riding && nav.paused());
    assert(nav.swipe(SwipeDirection::Right, 2000) && nav.page() == Page::Health);
    assert(nav.swipe(SwipeDirection::Right, 3000) && nav.page() == Page::Tuning);  // wraps backwards
    // Paused: no rotation until 30 s after the last swipe (at 3000).
    assert(!nav.tick(3000 + resume - 1) && nav.page() == Page::Tuning && nav.paused());
    assert(!nav.tick(3000 + resume) && !nav.paused() && nav.page() == Page::Tuning);
    // Fresh dwell from the end of the pause, even when noticed late.
    Navigator late(0);
    late.swipe(SwipeDirection::Left, 0);  // Riding, paused until 30000
    late.tick(resume + dwell + 1);         // pause ended at 30000; one dwell since then
    assert(late.page() == Page::Tuning && !late.paused());
    // A further swipe restarts the pause.
    Navigator again(0);
    again.swipe(SwipeDirection::Left, 0);
    again.swipe(SwipeDirection::Left, 20000);
    assert(again.page() == Page::Tuning && !again.tick(45000) && again.paused());
    assert(!again.tick(50000) && !again.paused());
    // Leaving Telemetry ends the pause.
    Navigator leave(0);
    leave.swipe(SwipeDirection::Left, 0);
    leave.swipe(SwipeDirection::Up, 1000);
    leave.swipe(SwipeDirection::Down, 2000);
    assert(leave.mode() == Mode::Telemetry && !leave.paused() && leave.tick(2000 + dwell) && leave.page() == Page::Riding);
    // Taps do nothing but advance time.
    Navigator tap(0);
    tap.tap(dwell);
    assert(tap.page() == Page::Riding && !tap.paused());
}

void test_engine_data_and_conditions() {
    hmi::Derived d;
    d.adapter_linked = false;
    assert(engine_data_lost(d));
    d.adapter_linked = true;
    assert(!engine_data_lost(d));
    d.ecu_stale = true;
    assert(engine_data_lost(d));
    d.codes_status = CodesStatus::Present;
    d.codes_known = false;
    assert(!mode_conditions(d).codes_present);  // an untrusted count does not open the Codes mode
    d.codes_known = true;
    assert(mode_conditions(d).codes_present);
}

void test_ride_time() {
    RideTimer t;
    t.update(EngineState::Unknown, 1000);
    t.update(EngineState::Stopped, 2000);
    assert(!t.elapsed_ms() && ride_time_text(t.elapsed_ms()) == gen2::dash);
    t.update(EngineState::Running, 5000);
    t.update(EngineState::Unknown, 5000 + 34 * 60000 + 12000);  // keeps counting through lost data
    assert(*t.elapsed_ms() == 34 * 60000 + 12000 && ride_time_text(t.elapsed_ms()) == "34:12");
    t.update(EngineState::Running, 5000 + 3600000 + 4 * 60000 + 59000);
    assert(ride_time_text(t.elapsed_ms()) == "1h04");
    assert(ride_time_text(std::uint64_t{0}) == "0:00" && ride_time_text(std::uint64_t{59999}) == "0:59");
}

void test_rpm_arc() {
    // 30 segments of 300 rpm; centres at 150, 450, ... Zone: centres above 7000, i.e. from segment 23 (7050).
    auto a = rpm_arc(valid(3050));
    assert(a.available && a.lit == 10 && a.zone_first == 23);
    assert(rpm_arc(valid(149)).lit == 0 && rpm_arc(valid(150)).lit == 1);
    assert(rpm_arc(valid(0)).lit == 0 && rpm_arc(valid(0)).available);
    assert(rpm_arc(valid(9000)).lit == 30 && rpm_arc(valid(12000)).lit == 30);
    Reading stale = valid(3000);
    stale.quality = Quality::Stale;
    assert(!rpm_arc(stale).available && rpm_arc(stale).lit == 0 && rpm_arc(stale).zone_first == 23);
    RpmArcConfig bad;
    bad.segments = 0;
    assert(!rpm_arc(valid(3000), bad).available);
}

void test_voltage_average_and_needle() {
    VoltageAverage avg;
    assert(!avg.value());
    avg.update(valid(14.0, 1000), 1000);
    avg.update(valid(14.0, 1000), 1500);  // same acquisition: counted once
    avg.update(valid(13.0, 2000), 2000);
    assert(near(*avg.value(), 13.5));
    Reading lost = valid(5.0, 3000);
    lost.quality = Quality::Missing;
    avg.update(lost, 3000);  // not displayable: ignored
    assert(near(*avg.value(), 13.5));
    avg.update(valid(12.0, 11500), 11500);  // the 1000 sample is now outside the 10 s window
    assert(near(*avg.value(), 12.5));
    avg.update(Reading{}, 30000);  // everything aged out
    assert(!avg.value());

    // Needle: 12.0 -> -1, 12.5 -> 0, 14.6 -> +1, linear each side, clamped.
    assert(!charge_needle(std::nullopt));
    assert(near(*charge_needle(12.5), 0.0) && near(*charge_needle(12.0), -1.0) && near(*charge_needle(14.6), 1.0));
    assert(near(*charge_needle(12.25), -0.5) && near(*charge_needle(13.55), 0.5));
    assert(near(*charge_needle(10.0), -1.0) && near(*charge_needle(16.0), 1.0));
    ChargeScale bad;
    bad.neutral_v = 15.0;
    assert(!charge_needle(13.0, bad));
}
void test_tile_values() {
    ParamView p;
    p.quality = Quality::Valid;
    p.value = 31.37;
    assert(param_value(p, ParamSlotId::EngineLoad) == "31" && param_value(p, ParamSlotId::ManifoldPressure) == "31");
    p.value = 24.0;
    assert(param_value(p, ParamSlotId::IgnitionAdvance) == "24.0");
    p.value = -1.5625;
    assert(param_value(p, ParamSlotId::ShortTermFuelTrim) == "−1.6" && param_value(p, ParamSlotId::ShortTermFuelTrim2) == "−1.6");
    p.value = 2.34;
    assert(param_value(p, ParamSlotId::ShortTermFuelTrim2) == "+2.3");
    p.value = 0.0;
    assert(param_value(p, ParamSlotId::LongTermFuelTrim) == "0.0");
    p.value = 48;
    assert(speed_value(p, DistanceUnit::Metric) == "48" && speed_value(p, DistanceUnit::Imperial) == "30");
    p.quality = Quality::Stale;
    assert(param_value(p, ParamSlotId::EngineLoad) == gen2::dash && speed_value(p, DistanceUnit::Metric) == gen2::dash);
    assert(rpm_value(valid(3050.4)) == "3050" && rpm_value(Reading{}) == gen2::dash);
    assert(battery_value(valid(14.4)) == "14.4" && battery_value(Reading{}) == gen2::dash);
    assert(temperature_value(valid(100), TemperatureUnit::Celsius) == "100");
    assert(temperature_value(valid(100), TemperatureUnit::Fahrenheit) == "212");
    // The new slots map to the PIDs the parameter store reads.
    assert(param_slot_info[unsigned(ParamSlotId::VehicleSpeed)].pid == 0x0D);
    assert(param_slot_info[unsigned(ParamSlotId::ShortTermFuelTrim2)].pid == 0x08);
}
void test_guidance_hold() {
    NavigationSnapshot active;
    active.state = NavState::Active;
    active.maneuver = Maneuver::Right;
    active.distance_m = 250;
    NavigationSnapshot gone;
    gone.state = NavState::Disconnected;
    NavigationSnapshot stale;
    stale.state = NavState::Stale;
    NavigationSnapshot idle;
    idle.state = NavState::Idle;

    GuidanceHold h;
    assert(h.update(gone, 0) == GuidanceView::Offline && !h.last());  // never had guidance
    assert(h.update(active, 1000) == GuidanceView::Live && h.last()->distance_m == 250u);
    assert(h.update(gone, 2000) == GuidanceView::Reconnecting && h.last());
    assert(h.update(gone, 21999) == GuidanceView::Reconnecting);
    assert(h.update(gone, 22000) == GuidanceView::Offline && !h.last());
    assert(h.update(gone, 30000) == GuidanceView::Offline);
    // Back within the grace: live again, and a new grace after the next loss.
    assert(h.update(active, 31000) == GuidanceView::Live);
    assert(h.update(stale, 32000) == GuidanceView::Reconnecting);  // a silent app counts as lost
    assert(h.update(active, 40000) == GuidanceView::Live);
    assert(h.update(gone, 41000) == GuidanceView::Reconnecting && h.update(gone, 60999) == GuidanceView::Reconnecting);
    // Other app states show their headline and forget the last instruction.
    assert(h.update(idle, 61000) == GuidanceView::Status && !h.last());
    assert(h.update(gone, 62000) == GuidanceView::Offline);
    // A silent app on a live link is not "phone offline": with nothing held it keeps the app's headline, and after
    // the grace too (found by the independent check).
    assert(h.update(stale, 63000) == GuidanceView::Status);
    GuidanceHold q;
    q.update(active, 0);
    assert(q.update(stale, 1000) == GuidanceView::Reconnecting && q.update(stale, 21000) == GuidanceView::Status);
}

NavigationSnapshot step(Maneuver m, std::uint32_t metres, std::optional<std::uint8_t> exit = std::nullopt) {
    NavigationSnapshot n;
    n.state = NavState::Active;
    n.maneuver = m;
    n.distance_m = metres;
    n.exit_number = exit;
    return n;
}

void test_cruise_gate() {
    const std::optional<double> none;
    // Far turn, no speed: cruise until the distance reaches 1 mi (1609 m), then the turn arrow.
    CruiseGate g;
    assert(g.update(step(Maneuver::Right, 15450), false, none));
    assert(g.update(step(Maneuver::Right, 1610), false, none));
    assert(!g.update(step(Maneuver::Right, 1609), false, none));
    // Latched for the step: a reading back above the threshold (unit rounding) does not return to cruise.
    assert(!g.update(step(Maneuver::Right, 1770), false, none));
    // The app moves to the next step (distance jumps up, same maneuver): cruise again.
    assert(g.update(step(Maneuver::Right, 16000), false, none));
    // A different maneuver is a new step even at a similar distance.
    assert(!g.update(step(Maneuver::Left, 900), false, none));
    assert(g.update(step(Maneuver::Right, 5000), false, none));

    // Time rule: at 113 km/h (70 mph) 60 s is about 1883 m, so the arrow comes before the 1 mi distance.
    CruiseGate t;
    assert(t.update(step(Maneuver::Right, 1900), false, 113.0));
    assert(!t.update(step(Maneuver::Right, 1880), false, 113.0));
    // Slowing down afterwards does not bring cruise back.
    assert(!t.update(step(Maneuver::Right, 1870), false, 30.0));
    // In town (40 km/h) the distance rule comes first: 60 s is 667 m, but 1 mi is reached earlier.
    CruiseGate town;
    assert(town.update(step(Maneuver::Left, 1700), false, 40.0));
    assert(!town.update(step(Maneuver::Left, 1600), false, 40.0));
    // Speeds below 5 km/h, NaN or missing leave the distance alone.
    CruiseGate slow;
    assert(slow.update(step(Maneuver::Right, 100000), false, 1.0));
    assert(slow.update(step(Maneuver::Right, 99000), false, std::nan("")));

    // Never cruise: straight, unknown, missing distance, the app's "no distance" mark.
    CruiseGate n;
    assert(!n.update(step(Maneuver::Straight, 20000), false, none));
    NavigationSnapshot nodist = step(Maneuver::Right, 0);
    nodist.distance_m.reset();
    assert(!n.update(nodist, false, none));
    assert(!n.update(step(Maneuver::Right, 20000), true, none));
    assert(!n.update(step(Maneuver::Unknown, 20000), false, none));
    // After any of those the next far turn starts fresh.
    assert(n.update(step(Maneuver::Right, 20000), false, none));

    // Roundabouts: the exit is part of the step.
    CruiseGate r;
    assert(!r.update(step(Maneuver::Roundabout, 800, 2), false, none));
    assert(r.update(step(Maneuver::Roundabout, 8000, 3), false, none));

    // Thresholds are configuration.
    CruiseThresholds k;
    k.turn_distance_m = 500;
    k.turn_seconds = 10;
    CruiseGate c(k);
    assert(c.update(step(Maneuver::Right, 600), false, 100.0));   // 600 m at 27.8 m/s is 21.6 s
    assert(!c.update(step(Maneuver::Right, 270), false, 100.0));  // 9.7 s
}
} // namespace

int main() {
    test_rotation();
    test_page_time_left();
    test_mode_cycle();
    test_radar_is_sideways();
    test_pictures_is_sideways_after_radar();
    test_manual_paging();
    test_engine_data_and_conditions();
    test_ride_time();
    test_rpm_arc();
    test_voltage_average_and_needle();
    test_tile_values();
    test_guidance_hold();
    test_cruise_gate();
    std::cout << "Gen3 assertions passed\n";
}
