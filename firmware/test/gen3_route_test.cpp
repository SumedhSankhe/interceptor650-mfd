// Host tests for the gen3 route switch (mfd/gen3_route.hpp, Navigator::jump_to, CruiseGate::step_serial): the owner-agreed
// spec of 2026-12-13. The harness repeats what gen3_face_render does each render, so the tests cover the order of calls.
#include "mfd/gen3_route.hpp"
#include <cassert>
#include <iostream>
#include <optional>

using namespace mfd;
using namespace mfd::gen3;

namespace {
NavigationSnapshot active(Maneuver m, std::uint32_t distance_m) {
    NavigationSnapshot n;
    n.state = NavState::Active;
    n.maneuver = m;
    n.distance_m = distance_m;
    return n;
}
NavigationSnapshot in_state(NavState s) {
    NavigationSnapshot n;
    n.state = s;
    return n;
}

// One render of the face, as gen3_face_render orders it.
struct Face {
    Navigator nav{0};
    GuidanceHold hold;
    CruiseGate gate;
    RouteSwitch sw;
    GuidanceView view = GuidanceView::Status;
    std::uint64_t t = 0;
    bool banner = false;

    void render(const NavigationSnapshot &n, std::optional<double> kmh = std::nullopt) {
        nav.tick(t);
        view = hold.update(n, t);
        if (view == GuidanceView::Live && hold.last()) gate.update(*hold.last(), false, kmh);
        else if (view != GuidanceView::Reconnecting && !sw.holds_route(view, n.state, t)) gate.reset();
        if (const auto go = sw.update(view, n.state, gate, nav.mode(), t)) nav.jump_to(*go, t);
        banner = sw.call_banner(view, gate, nav.mode());
    }
    void at(std::uint64_t ms, const NavigationSnapshot &n, std::optional<double> kmh = std::nullopt) {
        t = ms;
        render(n, kmh);
    }
    void swipe_to_telemetry() {  // from Navigation or Hybrid, with no trouble codes, Up goes Navigation -> Telemetry
        for (int i = 0; i < 5 && nav.mode() != Mode::Telemetry; ++i) nav.swipe(SwipeDirection::Up, t);
        assert(nav.mode() == Mode::Telemetry);
    }
    void swipe_to(Mode m) {
        const bool radar = m == Mode::Radar;  // the radar is the sideways page of Speed and RPM
        const Mode via = radar ? Mode::SpeedRpm : m;
        for (int i = 0; i < 6 && nav.mode() != via; ++i) nav.swipe(SwipeDirection::Up, t);
        if (radar) nav.swipe(SwipeDirection::Left, t);
        assert(nav.mode() == m);
    }
};

constexpr std::uint32_t far_m = 5000, near_m = 1000;

void test_jump_to() {
    Navigator n(0);
    assert(n.jump_to(Mode::Navigation, 100) && n.mode() == Mode::Navigation);
    assert(!n.jump_to(Mode::Navigation, 200));  // already there
    assert(!n.jump_to(Mode::Codes, 300) && n.mode() == Mode::Navigation);  // refused without codes
    Conditions c;
    c.codes_present = true;
    n.set_conditions(c, 300);
    assert(n.jump_to(Mode::Codes, 400) && n.mode() == Mode::Codes);
    // Telemetry from elsewhere starts on Health with a fresh dwell and rotation running.
    assert(n.jump_to(Mode::Telemetry, 500) && n.mode() == Mode::Telemetry && n.page() == Page::Health && !n.paused());
    assert(!n.tick(500 + Navigator::default_dwell_ms - 1) && n.tick(500 + Navigator::default_dwell_ms));
}

void test_cruise_gate_steps() {
    CruiseGate g;
    assert(g.step_serial() == 0 && !g.turn_shown());
    g.update(active(Maneuver::Right, far_m), false, std::nullopt);
    const auto s1 = g.step_serial();
    assert(s1 != 0 && !g.turn_shown());
    g.update(active(Maneuver::Right, far_m - 500), false, std::nullopt);
    assert(g.step_serial() == s1);  // same step as the distance falls
    g.update(active(Maneuver::Right, near_m), false, std::nullopt);
    assert(g.step_serial() == s1 && g.turn_shown());
    g.update(active(Maneuver::Left, far_m), false, std::nullopt);  // another maneuver
    assert(g.step_serial() != s1 && !g.turn_shown());
    const auto s2 = g.step_serial();
    g.update(active(Maneuver::Left, 100), false, std::nullopt);
    g.update(active(Maneuver::Left, 100 + 401), false, std::nullopt);  // a distance that grew by more than 400 m
    assert(g.step_serial() != s2);
    g.update(active(Maneuver::Straight, 900), false, std::nullopt);  // not a turn: no step
    assert(g.step_serial() == 0 && !g.turn_shown());
    g.update(active(Maneuver::Right, far_m), true, std::nullopt);  // no usable distance
    assert(g.step_serial() == 0);
}

void test_start_switches_away_modes() {
    for (Mode m : {Mode::Telemetry, Mode::SpeedRpm, Mode::Radar}) {
        Face f;
        f.at(0, in_state(NavState::Idle));
        f.nav.jump_to(m, 0);
        f.at(1000, active(Maneuver::Right, far_m));
        assert(f.nav.mode() == Mode::Navigation);
    }
    // Codes, with codes present.
    Face f;
    Conditions c;
    c.codes_present = true;
    f.nav.set_conditions(c, 0);
    f.at(0, in_state(NavState::Idle));
    f.nav.jump_to(Mode::Codes, 0);
    f.at(1000, active(Maneuver::Right, far_m));
    assert(f.nav.mode() == Mode::Navigation);
}

void test_start_leaves_nav_and_hybrid() {
    for (Mode m : {Mode::Navigation, Mode::Hybrid}) {
        Face f;
        f.at(0, in_state(NavState::Idle));
        f.nav.jump_to(m, 0);
        f.at(1000, active(Maneuver::Right, far_m));
        assert(f.nav.mode() == m);
        f.at(2000, active(Maneuver::Right, near_m));  // and the pull never leaves them either
        assert(f.nav.mode() == m);
    }
}

void test_boot_mid_route() {
    Face f;  // the very first render already has live guidance
    f.at(0, active(Maneuver::Right, far_m));
    assert(f.nav.mode() == Mode::Navigation && f.sw.in_route());
    Face g;  // booting on a close step goes straight to Navigation too
    g.at(0, active(Maneuver::Left, near_m));
    assert(g.nav.mode() == Mode::Navigation);
}

void test_start_after_offline_status_and_end() {
    for (NavState before : {NavState::Disconnected, NavState::Idle, NavState::Arrived, NavState::Unavailable, NavState::Stale}) {
        Face f;
        f.at(0, in_state(before));
        assert(f.nav.mode() == Mode::Telemetry);
        f.at(1000, active(Maneuver::Right, far_m));
        assert(f.nav.mode() == Mode::Navigation);
    }
    // A route that ended and another that starts: the second one is a start again.
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, in_state(NavState::Arrived));
    assert(f.nav.mode() == Mode::Telemetry && !f.sw.in_route());  // route end: nothing switches
    f.at(2000, in_state(NavState::Idle));
    assert(f.nav.mode() == Mode::Telemetry);
    f.at(3000, active(Maneuver::Left, far_m));
    assert(f.nav.mode() == Mode::Navigation);
}

void test_grace_reconnect_is_not_a_start() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, in_state(NavState::Disconnected));  // within the grace
    assert(f.view == GuidanceView::Reconnecting && f.nav.mode() == Mode::Telemetry);
    f.at(1000 + GuidanceHold::default_grace_ms - 1, in_state(NavState::Disconnected));
    assert(f.view == GuidanceView::Reconnecting);
    f.at(1000 + GuidanceHold::default_grace_ms - 1000, active(Maneuver::Right, far_m - 200));
    assert(f.view == GuidanceView::Live && f.nav.mode() == Mode::Telemetry);  // back inside the grace: no start
    // The same with a silent app (Stale) instead of a lost link.
    Face g;
    g.at(0, active(Maneuver::Right, far_m));
    g.swipe_to_telemetry();
    g.at(1000, in_state(NavState::Stale));
    g.at(6000, active(Maneuver::Right, far_m));
    assert(g.nav.mode() == Mode::Telemetry);
}

// Measured on the board, 2026-12-13: when the link comes back the Navigation model reports Unavailable until the app's first
// frame, so a return inside the grace passes through a Status render. It is still the same route and the same step.
void test_return_through_unavailable_inside_the_grace_is_not_a_start() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, in_state(NavState::Disconnected));  // Reconnecting from here
    f.at(4000, in_state(NavState::Unavailable));   // link back, no frame yet
    assert(f.view == GuidanceView::Status && f.sw.in_route() && f.nav.mode() == Mode::Telemetry);
    f.at(5000, active(Maneuver::Right, far_m - 100));
    assert(f.view == GuidanceView::Live && f.nav.mode() == Mode::Telemetry);  // no start
    // The step is the same step: a pull used before the drop is not given again after it.
    f.at(6000, active(Maneuver::Right, near_m));
    assert(f.nav.mode() == Mode::Navigation);  // the handover, once
    f.swipe_to_telemetry();
    f.at(7000, in_state(NavState::Disconnected));
    f.at(8000, in_state(NavState::Unavailable));
    f.at(9000, active(Maneuver::Right, 600));
    assert(f.nav.mode() == Mode::Telemetry);  // same step, already used
    // The silent-app variant (Stale) returns the same way.
    Face g;
    g.at(0, active(Maneuver::Right, far_m));
    g.swipe_to_telemetry();
    g.at(4000, in_state(NavState::Stale));
    g.at(6000, in_state(NavState::Unavailable));
    g.at(7000, active(Maneuver::Right, far_m));
    assert(g.nav.mode() == Mode::Telemetry);
}

void test_unavailable_after_the_grace_or_without_a_drop_ends_the_route() {
    Face f;  // Unavailable once the grace since the drop has run out: the route is over, the next Live is a start
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, in_state(NavState::Disconnected));
    f.at(1000 + GuidanceHold::default_grace_ms - 1, in_state(NavState::Disconnected));
    f.at(1000 + GuidanceHold::default_grace_ms, in_state(NavState::Unavailable));
    assert(!f.sw.in_route());
    f.at(30000, active(Maneuver::Right, far_m));
    assert(f.nav.mode() == Mode::Navigation);
    Face g;  // Unavailable with no drop before it (the app reports it mid-route): the route ends
    g.at(0, active(Maneuver::Right, far_m));
    g.swipe_to_telemetry();
    g.at(1000, in_state(NavState::Unavailable));
    assert(!g.sw.in_route());
    g.at(2000, active(Maneuver::Right, far_m));
    assert(g.nav.mode() == Mode::Navigation);
    Face h;  // Unavailable at boot is not a route
    h.at(0, in_state(NavState::Unavailable));
    assert(!h.sw.in_route());
}

void test_return_after_grace_is_a_start() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, in_state(NavState::Disconnected));
    f.at(1000 + GuidanceHold::default_grace_ms, in_state(NavState::Disconnected));
    assert(f.view == GuidanceView::Offline && !f.sw.in_route() && f.nav.mode() == Mode::Telemetry);
    f.at(30000, active(Maneuver::Right, far_m));
    assert(f.view == GuidanceView::Live && f.nav.mode() == Mode::Navigation);
}

void test_reroute_is_not_a_start() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, in_state(NavState::Rerouting));
    assert(f.view == GuidanceView::Status && f.sw.in_route() && f.nav.mode() == Mode::Telemetry);
    f.at(3000, active(Maneuver::Left, far_m));  // a new route line, far from its first turn
    assert(f.nav.mode() == Mode::Telemetry);
    // Rerouting with no route before it (the app opens in that state) does not make a route.
    Face g;
    g.at(0, in_state(NavState::Rerouting));
    assert(!g.sw.in_route());
    g.at(1000, active(Maneuver::Left, far_m));
    assert(g.nav.mode() == Mode::Navigation);
}

void test_next_step_is_not_a_start() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, active(Maneuver::Left, far_m));  // the app moved on, still far
    assert(f.nav.mode() == Mode::Telemetry);
}

void test_pull_back_at_handover_once_per_step() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    assert(f.nav.mode() == Mode::Navigation);
    f.swipe_to_telemetry();
    f.at(1000, active(Maneuver::Right, 3000));
    f.at(2000, active(Maneuver::Right, 1700));  // still outside 1 mi (1609 m) and no speed
    assert(f.nav.mode() == Mode::Telemetry);
    f.at(3000, active(Maneuver::Right, 1609));  // the handover
    assert(f.nav.mode() == Mode::Navigation);
    // Swiped away again in the same step: left alone until the next step.
    f.swipe_to_telemetry();
    f.at(4000, active(Maneuver::Right, 800));
    f.at(5000, active(Maneuver::Right, 100));
    assert(f.nav.mode() == Mode::Telemetry);
    // The next step is far: nothing; at its handover: pulled again, once.
    f.at(6000, active(Maneuver::Left, far_m));
    assert(f.nav.mode() == Mode::Telemetry);
    f.at(7000, active(Maneuver::Left, 1500));
    assert(f.nav.mode() == Mode::Navigation);
    // After the turn the rider stays on the nav screen.
    f.at(8000, active(Maneuver::Left, 50));
    f.at(9000, active(Maneuver::Straight, 3000));
    f.at(10000, active(Maneuver::Right, far_m));
    assert(f.nav.mode() == Mode::Navigation);
}

void test_time_rule_pulls() {
    Face f;
    f.at(0, active(Maneuver::Right, 4000), 100.0);
    f.swipe_to_telemetry();
    f.at(1000, active(Maneuver::Right, 2200), 100.0);  // 79 s at 100 km/h
    assert(f.nav.mode() == Mode::Telemetry);
    f.at(2000, active(Maneuver::Right, 1650), 100.0);  // 59.4 s: the time rule hands over before 1609 m
    assert(f.nav.mode() == Mode::Navigation);
}

void test_close_step_pulls_at_once() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, active(Maneuver::Left, 800));  // a new step that arrives inside the range: no cruise phase
    assert(f.nav.mode() == Mode::Navigation);
    f.swipe_to_telemetry();
    f.at(2000, active(Maneuver::Left, 700));
    assert(f.nav.mode() == Mode::Telemetry);  // the same step, already used
}

void test_rider_on_nav_when_step_is_due_uses_it_up() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.at(1000, active(Maneuver::Right, near_m));  // the handover while on Navigation: no pull needed
    f.swipe_to_telemetry();
    f.at(2000, active(Maneuver::Right, 500));  // swiped away in the same step: left there
    assert(f.nav.mode() == Mode::Telemetry);
}

void test_pull_applies_to_all_away_modes() {
    for (Mode m : {Mode::Telemetry, Mode::SpeedRpm, Mode::Radar, Mode::Codes}) {
        Face f;
        Conditions c;
        c.codes_present = true;
        f.nav.set_conditions(c, 0);
        f.at(0, active(Maneuver::Right, far_m));
        f.swipe_to(m);
        f.at(1000, active(Maneuver::Right, near_m));
        assert(f.nav.mode() == Mode::Navigation);
    }
}

// The radar is an away mode like Telemetry (owner decision 2026-12-13): a rider who swipes to it during a step stays there until
// the next step's turn arrow, and is then pulled back once.
void test_radar_is_an_away_mode() {
    Face f;
    f.at(0, active(Maneuver::Right, near_m));
    assert(f.nav.mode() == Mode::Navigation);
    f.nav.jump_to(Mode::Radar, 500);
    f.at(1000, active(Maneuver::Right, near_m - 100));  // same step: left on the radar
    assert(f.nav.mode() == Mode::Radar);
    f.at(2000, active(Maneuver::Left, far_m));          // the next step, far: no pull yet
    assert(f.nav.mode() == Mode::Radar);
    f.at(3000, active(Maneuver::Left, near_m));         // its turn arrow shows: pulled back to the nav screen, once
    assert(f.nav.mode() == Mode::Navigation);
    f.nav.jump_to(Mode::Radar, 3500);
    f.at(4000, active(Maneuver::Left, near_m - 100));
    assert(f.nav.mode() == Mode::Radar);
}

void test_last_used_nav_screen() {
    {  // started on Hybrid: Hybrid is the one pulled back to
        Face f;
        f.at(0, in_state(NavState::Idle));
        f.nav.jump_to(Mode::Hybrid, 0);
        f.at(1000, active(Maneuver::Right, far_m));
        f.swipe_to_telemetry();
        f.at(2000, active(Maneuver::Right, near_m));
        assert(f.nav.mode() == Mode::Hybrid);
    }
    {  // started on Telemetry: Navigation
        Face f;
        f.at(0, in_state(NavState::Idle));
        f.at(1000, active(Maneuver::Right, far_m));
        f.swipe_to_telemetry();
        f.at(2000, active(Maneuver::Right, near_m));
        assert(f.nav.mode() == Mode::Navigation);
    }
    {  // started on Navigation, the rider moves to Hybrid and then away: Hybrid
        Face f;
        f.at(0, in_state(NavState::Idle));
        f.at(1000, active(Maneuver::Right, far_m));
        f.nav.jump_to(Mode::Hybrid, 1500);
        f.at(2000, active(Maneuver::Right, far_m - 100));
        f.swipe_to_telemetry();
        f.at(3000, active(Maneuver::Right, near_m));
        assert(f.nav.mode() == Mode::Hybrid);
    }
    {  // a new route forgets the last route's choice
        Face f;
        f.at(0, in_state(NavState::Idle));
        f.nav.jump_to(Mode::Hybrid, 0);
        f.at(1000, active(Maneuver::Right, far_m));
        f.at(2000, in_state(NavState::Arrived));
        f.nav.jump_to(Mode::Telemetry, 2000);
        f.at(3000, active(Maneuver::Right, far_m));
        assert(f.nav.mode() == Mode::Navigation);
    }
}

void test_never_pulls_off_nav_or_hybrid_and_not_on_straight() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.nav.jump_to(Mode::Hybrid, 100);
    f.at(1000, active(Maneuver::Right, near_m));
    f.at(2000, active(Maneuver::Left, 300));
    assert(f.nav.mode() == Mode::Hybrid);
    Face g;  // a straight instruction is no turn: nothing pulls
    g.at(0, active(Maneuver::Right, far_m));
    g.swipe_to_telemetry();
    g.at(1000, active(Maneuver::Straight, 200));
    assert(g.nav.mode() == Mode::Telemetry);
}

void test_hold_does_not_pull() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, in_state(NavState::Disconnected));
    f.at(2000, in_state(NavState::Disconnected));
    assert(f.view == GuidanceView::Reconnecting && f.nav.mode() == Mode::Telemetry);
}

void test_call_banner() {
    Face f;
    assert(!f.banner);  // no route
    f.at(0, in_state(NavState::Idle));
    f.nav.jump_to(Mode::Navigation, 0);
    f.at(1000, active(Maneuver::Right, far_m));
    assert(!f.banner);  // cruise: a call stays full screen
    f.at(2000, active(Maneuver::Right, 1609));
    assert(f.banner);  // the handover
    f.at(3000, active(Maneuver::Right, 50));
    assert(f.banner);
    f.nav.jump_to(Mode::Hybrid, 3000);
    f.at(3500, active(Maneuver::Right, 50));
    assert(f.banner);  // Hybrid has a banner layout too
    // The next step is far again: full screen again.
    f.at(4000, active(Maneuver::Left, far_m));
    assert(!f.banner);
    // A phone drop inside the grace keeps the step as it was.
    f.at(5000, active(Maneuver::Left, 900));
    assert(f.banner);
    f.at(6000, in_state(NavState::Disconnected));
    assert(f.view == GuidanceView::Reconnecting && f.banner);
    f.at(6000 + GuidanceHold::default_grace_ms, in_state(NavState::Disconnected));
    assert(!f.banner);  // no route
    // Route over: full screen.
    f.at(40000, in_state(NavState::Arrived));
    assert(!f.banner);
}

void test_call_banner_modes_and_straight() {
    Face f;
    f.at(0, active(Maneuver::Right, near_m));
    assert(f.nav.mode() == Mode::Navigation && f.banner);
    f.swipe_to_telemetry();
    f.at(1000, active(Maneuver::Right, 500));
    assert(f.nav.mode() == Mode::Telemetry && !f.banner);  // no banner layout there: full screen
    f.nav.jump_to(Mode::SpeedRpm, 1000);
    f.at(1500, active(Maneuver::Right, 400));
    assert(!f.banner);
    f.nav.jump_to(Mode::Radar, 1700);
    f.at(1800, active(Maneuver::Right, 400));
    assert(!f.banner);  // the radar has no banner layout either
    f.nav.jump_to(Mode::Navigation, 2000);
    f.at(2500, active(Maneuver::Straight, 400));
    assert(!f.banner);  // a straight instruction is no turn
}

void test_pull_due_during_a_call_shows_the_banner_underneath() {
    Face f;
    f.at(0, active(Maneuver::Right, far_m));
    f.swipe_to_telemetry();
    f.at(1000, active(Maneuver::Right, 2000));
    assert(f.nav.mode() == Mode::Telemetry && !f.banner);  // a call here is full screen
    f.at(2000, active(Maneuver::Right, 1500));  // the handover comes due during the call
    assert(f.nav.mode() == Mode::Navigation && f.banner);
}
}  // namespace

int main() {
    test_jump_to();
    test_cruise_gate_steps();
    test_start_switches_away_modes();
    test_start_leaves_nav_and_hybrid();
    test_boot_mid_route();
    test_start_after_offline_status_and_end();
    test_grace_reconnect_is_not_a_start();
    test_return_through_unavailable_inside_the_grace_is_not_a_start();
    test_unavailable_after_the_grace_or_without_a_drop_ends_the_route();
    test_return_after_grace_is_a_start();
    test_reroute_is_not_a_start();
    test_next_step_is_not_a_start();
    test_pull_back_at_handover_once_per_step();
    test_time_rule_pulls();
    test_close_step_pulls_at_once();
    test_rider_on_nav_when_step_is_due_uses_it_up();
    test_pull_applies_to_all_away_modes();
    test_radar_is_an_away_mode();
    test_last_used_nav_screen();
    test_never_pulls_off_nav_or_hybrid_and_not_on_straight();
    test_hold_does_not_pull();
    test_call_banner();
    test_call_banner_modes_and_straight();
    test_pull_due_during_a_call_shows_the_banner_underneath();
    std::cout << "gen3 route switch assertions passed\n";
}
