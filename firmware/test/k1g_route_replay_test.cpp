// Replay of the gen3 route-switch scenarios through the K1G navigation source (mfd/k1g_nav.hpp, mfd/k1g_mock.hpp):
// source state -> nav::adapt -> GuidanceHold, CruiseGate, RouteSwitch, unchanged. Issue #210.
//
// Part 1 repeats the scenarios of gen3_route_test.cpp one for one (the scenario bodies below are copied from that file
// unchanged; only the harness differs: each in_state()/active() builds a scripted nav::NavState for the mock provider, and
// the face reads it through nav::adapt). Passing means the K1G source gives the same route start, per-turn pull-back and
// call-banner outcomes as the pod source for the same navigation states.
// Part 2 drives the real K1gProvider with K1G packets at the app's 1.0 s cadence, with the timings of the provider
// (idle after 3 s without guidance, stale after 5 s without a packet), for the cases that depend on those timings.
// gen3_route_test.cpp's two source-independent tests (Navigator::jump_to and CruiseGate step numbering) are not repeated.
#include "mfd/gen3_route.hpp"
#include "mfd/k1g_mock.hpp"
#include <cassert>
#include <iostream>
#include <optional>

using namespace mfd;
using namespace mfd::gen3;

namespace {
// Scripted K1G navigation states, named as gen3_route_test.cpp names the states it feeds.
nav::NavState active(Maneuver m, std::uint32_t distance_m) { return nav::mock::fresh(nav::mock::step(m, distance_m)); }
nav::NavState in_state(NavState s) {
    switch (s) {
    case NavState::Idle: return nav::mock::idle();
    case NavState::Disconnected: return nav::mock::link_down();
    case NavState::Stale: return nav::mock::session_lost_silent();
    case NavState::Unavailable: return nav::mock::missing();
    case NavState::Arrived: return nav::mock::arrived();
    case NavState::Rerouting: return nav::mock::rerouting();
    case NavState::Active: break;
    }
    assert(false && "Active needs a maneuver: use active()");
    return {};
}

// One render of the face, as gen3_face_render orders it, reading the state through the mock provider and the adapter.
struct Face {
    Navigator nav{0};
    GuidanceHold hold;
    CruiseGate gate;
    RouteSwitch sw;
    nav::MockProvider source;
    GuidanceView view = GuidanceView::Status;
    std::uint64_t t = 0;
    bool banner = false;

    void render(const nav::NavState &state, std::optional<double> kmh = std::nullopt) {
        source.at(t, state);
        const NavigationSnapshot n = nav::adapt(source.get(t)).snapshot;
        this->nav.tick(t);
        view = hold.update(n, t);
        if (view == GuidanceView::Live && hold.last()) gate.update(*hold.last(), false, kmh);
        else if (view != GuidanceView::Reconnecting && !sw.holds_route(view, n.state, t)) gate.reset();
        if (const auto go = sw.update(view, n.state, gate, this->nav.mode(), t)) this->nav.jump_to(*go, t);
        banner = sw.call_banner(view, gate, this->nav.mode());
    }
    void at(std::uint64_t ms, const nav::NavState &state, std::optional<double> kmh = std::nullopt) {
        t = ms;
        render(state, kmh);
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

// ---- Part 1: the scenarios of gen3_route_test.cpp, unchanged ------------------------------------------------------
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

// ---- Part 2: the real K1gProvider, driven with K1G packets ------------------------------------------------------
// The app resends its whole record set once a second. The provider reads guidance as absent after 3 s (Idle) and the
// link as lost after 5 s without any packet (Stale); the harness advances time in the app's 1 s steps.
struct LiveFace {
    Navigator nav{0};
    GuidanceHold hold;
    CruiseGate gate;
    RouteSwitch sw;
    nav::K1gProvider prov;
    GuidanceView view = GuidanceView::Status;
    NavState state = NavState::Disconnected;
    std::uint64_t t = 0;
    bool banner = false;

    void render() {
        const auto n = nav::adapt(prov.get(t)).snapshot;
        state = n.state;
        this->nav.tick(t);
        view = hold.update(n, t);
        if (view == GuidanceView::Live && hold.last()) gate.update(*hold.last(), false, std::nullopt);
        else if (view != GuidanceView::Reconnecting && !sw.holds_route(view, n.state, t)) gate.reset();
        if (const auto go = sw.update(view, n.state, gate, this->nav.mode(), t)) this->nav.jump_to(*go, t);
        banner = sw.call_banner(view, gate, this->nav.mode());
    }
    // A tick with guidance (and the status record that travels in every second).
    void tick(std::uint64_t ms, const nav::sim::Tick &k) {
        t = ms;
        const auto p = nav::sim::build_tick(k, 1);
        assert(prov.ingest_packet(p.data(), p.size(), t));
        render();
    }
    // A packet with no guidance records: the heartbeat of a session with no route.
    void beat(std::uint64_t ms) {
        t = ms;
        const auto p = nav::sim::build_heartbeat(80, 1);
        assert(prov.ingest_packet(p.data(), p.size(), t));
        render();
    }
    void quiet(std::uint64_t ms) {  // no packet at all
        t = ms;
        render();
    }
    void swipe_to_telemetry() {
        for (int i = 0; i < 5 && nav.mode() != Mode::Telemetry; ++i) nav.swipe(SwipeDirection::Up, t);
        assert(nav.mode() == Mode::Telemetry);
    }
};

nav::sim::Tick turn_tick(std::uint8_t glyph, std::uint16_t metres) {
    nav::sim::Tick k;
    k.glyph = glyph;
    k.distance = metres;
    return k;
}
constexpr std::uint8_t g_right = 0x15, g_left = 0x14, g_reroute = 0x1C, g_arrive = 0x00;

// A phone connects, the app has no route: Idle after 3 s of heartbeats. The first route tick is a start.
void test_k1g_route_start_from_idle() {
    for (Mode m : {Mode::Telemetry, Mode::SpeedRpm, Mode::Radar}) {
        LiveFace f;
        f.prov.session_up(0);
        f.nav.jump_to(m, 0);
        for (std::uint64_t ms = 0; ms <= 4000; ms += 1000) f.beat(ms);
        assert(f.state == NavState::Idle && !f.sw.in_route() && f.nav.mode() == m);
        f.tick(5000, turn_tick(g_right, far_m));
        assert(f.view == GuidanceView::Live && f.sw.in_route() && f.nav.mode() == Mode::Navigation);
    }
    for (Mode m : {Mode::Navigation, Mode::Hybrid}) {
        LiveFace f;
        f.prov.session_up(0);
        f.nav.jump_to(m, 0);
        for (std::uint64_t ms = 0; ms <= 4000; ms += 1000) f.beat(ms);
        f.tick(5000, turn_tick(g_right, far_m));
        assert(f.nav.mode() == m);
    }
}

// Boot with a route already running: the first tick after the session comes up is a start too.
void test_k1g_boot_mid_route() {
    LiveFace f;
    f.prov.session_up(0);
    f.tick(100, turn_tick(g_right, far_m));
    assert(f.nav.mode() == Mode::Navigation && f.sw.in_route());
}

void test_k1g_pull_back_once_per_step() {
    LiveFace f;
    f.prov.session_up(0);
    f.tick(0, turn_tick(g_right, far_m));
    f.swipe_to_telemetry();
    f.tick(1000, turn_tick(g_right, 3000));
    f.tick(2000, turn_tick(g_right, 1700));
    assert(f.nav.mode() == Mode::Telemetry);
    f.tick(3000, turn_tick(g_right, 1609));  // the handover
    assert(f.nav.mode() == Mode::Navigation && f.banner);
    f.swipe_to_telemetry();
    f.tick(4000, turn_tick(g_right, 800));
    f.tick(5000, turn_tick(g_right, 100));
    assert(f.nav.mode() == Mode::Telemetry);  // the same step: left alone
    f.tick(6000, turn_tick(g_left, far_m));   // the next step, far
    assert(f.nav.mode() == Mode::Telemetry && !f.banner);
    f.tick(7000, turn_tick(g_left, 1500));
    assert(f.nav.mode() == Mode::Navigation);
}

// A roundabout step keeps its identity through the gate: the exit number, including 10-19, is part of the step.
void test_k1g_roundabout_exit_is_part_of_the_step() {
    LiveFace f;
    f.prov.session_up(0);
    f.tick(0, turn_tick(nav::sim::roundabout_glyph(2, false), far_m));
    f.swipe_to_telemetry();
    f.tick(1000, turn_tick(nav::sim::roundabout_glyph(2, false), 3000));
    assert(f.nav.mode() == Mode::Telemetry);
    const auto step = f.gate.step_serial();
    f.tick(2000, turn_tick(nav::sim::roundabout_glyph(12, false), 3000));  // another exit: another step
    assert(f.gate.step_serial() != step && f.nav.mode() == Mode::Telemetry);
    f.tick(3000, turn_tick(nav::sim::roundabout_glyph(12, false), 1200));
    assert(f.nav.mode() == Mode::Navigation);
}

// The app stops sending guidance at arrival: Arrived for about 3 s, then Idle; nothing switches; the next route is a start.
void test_k1g_route_end_and_next_route() {
    LiveFace f;
    f.prov.session_up(0);
    f.tick(0, turn_tick(g_right, far_m));
    f.swipe_to_telemetry();
    f.tick(1000, turn_tick(g_arrive, 0));
    assert(f.state == NavState::Arrived && !f.sw.in_route() && f.nav.mode() == Mode::Telemetry);
    f.tick(2000, turn_tick(g_arrive, 0));
    f.beat(3000);
    f.beat(4000);
    f.beat(5000);
    assert(f.state == NavState::Idle && f.nav.mode() == Mode::Telemetry);
    f.tick(6000, turn_tick(g_left, far_m));
    assert(f.nav.mode() == Mode::Navigation);
}

// Packets stop for more than 5 s inside the 20 s grace: held greyed, and the return is the same route, not a start.
void test_k1g_silence_inside_the_grace_is_not_a_start() {
    LiveFace f;
    f.prov.session_up(0);
    f.tick(0, turn_tick(g_right, far_m));
    f.swipe_to_telemetry();
    f.tick(1000, turn_tick(g_right, 4000));
    for (std::uint64_t ms = 2000; ms < 6000; ms += 1000) f.quiet(ms);  // 3 s of nothing: still Live, then Idle
    f.quiet(6000);  // 5 s since the last packet: the link is lost
    assert(f.state == NavState::Stale && f.view == GuidanceView::Reconnecting && f.nav.mode() == Mode::Telemetry);
    f.quiet(15000);
    assert(f.view == GuidanceView::Reconnecting);
    // The first packet back is a heartbeat, so one render sees Unavailable (link back, no guidance yet): still the route.
    f.beat(16000);
    assert(f.state == NavState::Unavailable && f.view == GuidanceView::Status && f.sw.in_route());
    f.tick(17000, turn_tick(g_right, 3800));
    assert(f.view == GuidanceView::Live && f.nav.mode() == Mode::Telemetry);
    // The step is the same step: its pull-back still comes once.
    f.tick(18000, turn_tick(g_right, 1500));
    assert(f.nav.mode() == Mode::Navigation);
}

// The phone leaves the Wi-Fi (session down) and comes back inside the grace: no start. After the grace it is one.
void test_k1g_session_drop() {
    LiveFace f;
    f.prov.session_up(0);
    f.tick(0, turn_tick(g_right, far_m));
    f.swipe_to_telemetry();
    f.prov.session_down(1000);
    f.quiet(1000);
    assert(f.state == NavState::Disconnected && f.view == GuidanceView::Reconnecting);
    f.prov.session_up(8000);
    f.quiet(8000);
    assert(f.state == NavState::Unavailable && f.sw.in_route());
    f.tick(9000, turn_tick(g_right, 4000));
    assert(f.view == GuidanceView::Live && f.nav.mode() == Mode::Telemetry);
    // Gone for longer than the grace: Offline, no route, and the next tick starts one.
    f.prov.session_down(10000);
    f.quiet(10000);
    f.quiet(10000 + GuidanceHold::default_grace_ms);
    assert(f.view == GuidanceView::Offline && !f.sw.in_route() && f.nav.mode() == Mode::Telemetry);
    f.prov.session_up(40000);
    f.tick(41000, turn_tick(g_right, far_m));
    assert(f.nav.mode() == Mode::Navigation);
}

// Rerouting is not a start and not a route end; the new route's first step far away does not pull.
void test_k1g_reroute() {
    LiveFace f;
    f.prov.session_up(0);
    f.tick(0, turn_tick(g_right, far_m));
    f.swipe_to_telemetry();
    for (std::uint64_t ms = 1000; ms <= 3000; ms += 1000) {
        f.tick(ms, turn_tick(g_reroute, far_m));  // the app keeps the old route's distance while recalculating
        assert(f.state == NavState::Rerouting && f.view == GuidanceView::Status && f.sw.in_route());
    }
    f.tick(4000, turn_tick(g_left, far_m));
    assert(f.view == GuidanceView::Live && f.nav.mode() == Mode::Telemetry);
}

// One lost tick (under 3 s) with heartbeats continuing does not end the route.
void test_k1g_one_missed_tick_keeps_the_route() {
    LiveFace f;
    f.prov.session_up(0);
    f.tick(0, turn_tick(g_right, far_m));
    f.swipe_to_telemetry();
    f.beat(1000);  // guidance missing from this second's packet
    f.beat(2000);
    assert(f.view == GuidanceView::Live && f.sw.in_route());
    f.tick(3000, turn_tick(g_right, 4000));
    assert(f.nav.mode() == Mode::Telemetry && f.sw.in_route());
}

// A call banner follows the step's hand-over to the turn arrow, as in test_call_banner.
void test_k1g_call_banner() {
    LiveFace f;
    f.prov.session_up(0);
    f.nav.jump_to(Mode::Navigation, 0);
    f.beat(0);
    f.tick(1000, turn_tick(g_right, far_m));
    assert(!f.banner);
    f.tick(2000, turn_tick(g_right, 1609));
    assert(f.banner);
    f.tick(3000, turn_tick(g_right, 50));
    assert(f.banner);
    f.tick(4000, turn_tick(g_left, far_m));
    assert(!f.banner);
    f.tick(5000, turn_tick(g_left, 900));
    assert(f.banner);
    f.quiet(6000);  // the link drops: the banner holds through the grace
    f.quiet(11000);
    assert(f.view == GuidanceView::Reconnecting && f.banner);
    f.quiet(11000 + GuidanceHold::default_grace_ms);
    assert(!f.banner);
}

// The cruise glyph's far-turn rule works from the metres the app's unit gives, whichever unit it sent.
void test_k1g_units_reach_the_gate() {
    LiveFace f;
    f.prov.session_up(0);
    nav::sim::Tick k = turn_tick(g_right, 52);
    k.unit = k1g::unit_mi_tenths;  // 5.2 mi: far
    f.tick(0, k);
    f.swipe_to_telemetry();
    k.distance = 12;  // 1.2 mi = 1931 m: still far
    f.tick(1000, k);
    assert(f.nav.mode() == Mode::Telemetry);
    k.distance = 10;  // 1.0 mi = 1609 m: handover
    f.tick(2000, k);
    assert(f.nav.mode() == Mode::Navigation);
    LiveFace g;
    g.prov.session_up(0);
    nav::sim::Tick feet = turn_tick(g_right, 6000);
    feet.unit = k1g::unit_feet;  // 1829 m: far
    g.tick(0, feet);
    g.swipe_to_telemetry();
    feet.distance = 5000;  // 1524 m: handover
    g.tick(1000, feet);
    assert(g.nav.mode() == Mode::Navigation);
}
}  // namespace

int main() {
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
    test_k1g_route_start_from_idle();
    test_k1g_boot_mid_route();
    test_k1g_pull_back_once_per_step();
    test_k1g_roundabout_exit_is_part_of_the_step();
    test_k1g_route_end_and_next_route();
    test_k1g_silence_inside_the_grace_is_not_a_start();
    test_k1g_session_drop();
    test_k1g_reroute();
    test_k1g_one_missed_tick_keeps_the_route();
    test_k1g_call_banner();
    test_k1g_units_reach_the_gate();
    std::cout << "k1g route replay assertions passed\n";
}
