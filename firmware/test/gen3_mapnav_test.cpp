// Host tests for Nav++ in the gen3 navigator (MapNav mode, Conditions::map_nav), its place in the route switch, and the application's
// external navigation source (Application::set_navigation_source) fed by the K1G provider. Deterministic: every time is supplied.
#include "mfd/application.hpp"
#include "mfd/display_rotation.hpp"
#include "mfd/gen3.hpp"
#include "mfd/gen3_route.hpp"
#include "mfd/k1g_mock.hpp"
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <iostream>
#include <vector>

using namespace mfd;
using namespace mfd::gen3;

namespace {
Conditions cond(bool codes, bool map) {
    Conditions c;
    c.codes_present = codes;
    c.map_nav = map;
    return c;
}

// The modes a run of vertical swipes visits, starting from the Navigator's current mode.
std::vector<Mode> walk(Navigator &n, SwipeDirection d, unsigned steps, std::uint64_t &t) {
    std::vector<Mode> v;
    for (unsigned i = 0; i < steps; ++i) {
        t += 100;
        n.swipe(d, t);
        v.push_back(n.mode());
    }
    return v;
}

void check_cycle_without_map_is_unchanged() {
    Navigator n(0);
    n.set_conditions(cond(false, false), 0);
    std::uint64_t t = 0;
    const std::vector<Mode> up = {Mode::SpeedRpm, Mode::Hybrid, Mode::Navigation, Mode::Telemetry, Mode::SpeedRpm};
    assert(walk(n, SwipeDirection::Up, 5, t) == up);
    // With codes: Codes after Navigation, as before.
    Navigator c(0);
    c.set_conditions(cond(true, false), 0);
    t = 0;
    const std::vector<Mode> upc = {Mode::SpeedRpm, Mode::Hybrid, Mode::Navigation, Mode::Codes, Mode::Telemetry};
    assert(walk(c, SwipeDirection::Up, 5, t) == upc);
    // A jump to MapNav is refused where the image has no Nav++.
    Navigator j(0);
    j.set_conditions(cond(false, false), 0);
    assert(!j.jump_to(Mode::MapNav, 10) && j.mode() == Mode::Telemetry);
    // The numeric values the refresh log line prints did not move.
    static_assert(static_cast<unsigned>(Mode::Codes) == 5 && static_cast<unsigned>(Mode::Radar) == 2, "log values");
    static_assert(static_cast<unsigned>(Mode::MapNav) == 6 && mode_count == 7, "Nav++ is the last value");
}

void check_cycle_with_map() {
    Navigator n(0);
    n.set_conditions(cond(false, true), 0);
    std::uint64_t t = 0;
    const std::vector<Mode> up = {Mode::SpeedRpm, Mode::Hybrid, Mode::Navigation, Mode::MapNav, Mode::Telemetry};
    assert(walk(n, SwipeDirection::Up, 5, t) == up);
    // Codes sits after Nav++ while codes are present.
    Navigator c(0);
    c.set_conditions(cond(true, true), 0);
    t = 0;
    const std::vector<Mode> upc = {Mode::SpeedRpm, Mode::Hybrid, Mode::Navigation, Mode::MapNav, Mode::Codes, Mode::Telemetry};
    assert(walk(c, SwipeDirection::Up, 6, t) == upc);
    // Down is the reverse.
    Navigator d(0);
    d.set_conditions(cond(false, true), 0);
    t = 0;
    const std::vector<Mode> down = {Mode::MapNav, Mode::Navigation, Mode::Hybrid, Mode::SpeedRpm, Mode::Telemetry};
    assert(walk(d, SwipeDirection::Down, 5, t) == down);
    Navigator dc(0);
    dc.set_conditions(cond(true, true), 0);
    t = 0;
    const std::vector<Mode> downc = {Mode::Codes, Mode::MapNav, Mode::Navigation};
    assert(walk(dc, SwipeDirection::Down, 3, t) == downc);
}

void check_radar_still_sideways() {
    Navigator n(0);
    n.set_conditions(cond(false, true), 0);
    n.swipe(SwipeDirection::Up, 10);
    assert(n.mode() == Mode::SpeedRpm);
    assert(n.swipe(SwipeDirection::Left, 20) && n.mode() == Mode::Radar);
    assert(n.swipe(SwipeDirection::Up, 30) && n.mode() == Mode::Hybrid);  // from Radar as from Speed and RPM
    Navigator r(0);
    r.set_conditions(cond(false, true), 0);
    r.swipe(SwipeDirection::Up, 10);
    r.swipe(SwipeDirection::Left, 20);
    assert(r.swipe(SwipeDirection::Down, 30) && r.mode() == Mode::Telemetry);
}

void check_map_mode_rules() {
    Navigator n(0);
    n.set_conditions(cond(false, true), 0);
    assert(n.jump_to(Mode::MapNav, 100) && n.mode() == Mode::MapNav && n.page() == Page::Health);
    // Horizontal swipes do nothing on Nav++ (no manual zoom, no pages: swipe only changes mode).
    assert(!n.swipe(SwipeDirection::Left, 200) && n.mode() == Mode::MapNav);
    assert(!n.swipe(SwipeDirection::Right, 300) && n.mode() == Mode::MapNav);
    assert(!n.tick(100000) && n.mode() == Mode::MapNav);  // no rotation
    // Codes appearing or going away does not move the rider off Nav++.
    assert(!n.set_conditions(cond(true, true), 100100) && n.mode() == Mode::MapNav);
    assert(!n.set_conditions(cond(false, true), 100200) && n.mode() == Mode::MapNav);
    // Without Nav++ in the image the mode cannot be kept.
    assert(n.set_conditions(cond(false, false), 100300) && n.mode() == Mode::Telemetry);
}

void check_route_switch_returns_to_the_last_nav_screen() {
    // Owner, 2026-12-13: a route returns the rider to whichever nav screen they last used, Nav++ included ("whatever was previous,
    // it should jump there"). Nav++ is never pulled off and has no call banner.
    auto step = [](Maneuver m, std::uint32_t d) {
        NavigationSnapshot n;
        n.state = NavState::Active;
        n.maneuver = m;
        n.distance_m = d;
        return n;
    };
    {   // A route that starts while the rider is on Nav++ leaves them there and remembers Nav++.
        RouteSwitch rs;
        CruiseGate gate;
        gate.update(step(Maneuver::Right, 5000), false, std::nullopt);
        assert(!rs.update(GuidanceView::Live, NavState::Active, gate, Mode::MapNav, 1000));
        assert(rs.last_nav() == Mode::MapNav);
        assert(!rs.call_banner(GuidanceView::Live, gate, Mode::MapNav));
        // The step hands over to the turn arrow while the rider is on Telemetry: pulled back to Nav++.
        gate.update(step(Maneuver::Right, 1000), false, std::nullopt);
        const auto go = rs.update(GuidanceView::Live, NavState::Active, gate, Mode::Telemetry, 2000);
        assert(go && *go == Mode::MapNav);
        // On Nav++ at a later handover: never pulled off.
        gate.update(step(Maneuver::Left, 900), false, std::nullopt);
        assert(!rs.update(GuidanceView::Live, NavState::Active, gate, Mode::MapNav, 3000));
    }
    {   // Nav++ used during a route becomes the target; switching to Navigation later makes Navigation the target again.
        RouteSwitch rs;
        CruiseGate gate;
        gate.update(step(Maneuver::Right, 5000), false, std::nullopt);
        const auto start = rs.update(GuidanceView::Live, NavState::Active, gate, Mode::Telemetry, 1000);
        assert(start && *start == Mode::Navigation);  // a start from elsewhere still lands on Navigation
        assert(!rs.update(GuidanceView::Live, NavState::Active, gate, Mode::MapNav, 1500));
        assert(rs.last_nav() == Mode::MapNav);
        gate.update(step(Maneuver::Right, 1000), false, std::nullopt);
        const auto to_map = rs.update(GuidanceView::Live, NavState::Active, gate, Mode::SpeedRpm, 2000);
        assert(to_map && *to_map == Mode::MapNav);
        assert(!rs.update(GuidanceView::Live, NavState::Active, gate, Mode::Navigation, 2500));
        assert(rs.last_nav() == Mode::Navigation);
        gate.update(step(Maneuver::Left, 1000), false, std::nullopt);
        const auto to_nav = rs.update(GuidanceView::Live, NavState::Active, gate, Mode::Telemetry, 3000);
        assert(to_nav && *to_nav == Mode::Navigation);
    }
    {   // Hybrid stays as before.
        RouteSwitch rs;
        CruiseGate gate;
        assert(!rs.update(GuidanceView::Live, NavState::Active, gate, Mode::Hybrid, 1000));
        assert(rs.last_nav() == Mode::Hybrid);
    }
}


// A swipe as the rider makes it on the panel at 60 degrees: the finger moves in the picture's frame, the module view is the picture turned
// 60 degrees clockwise, the touch controller reports the raw point, touch_to_logical() maps it back, and the gesture is read from the
// logical movement (the dominant axis, as LVGL reads it). The navigator must see the direction the rider meant.
std::optional<SwipeDirection> swipe_on_the_panel(double dx, double dy) {
    namespace dr = mfd::display_rotation;
    constexpr int N = dr::panel_size;
    constexpr double c = N / 2.0, k = 0.8660254037844386;  // cos 30, sin 60 = 0.866; R60 maps the rider's offset to the module view
    auto raw = [&](double ox, double oy) {
        const double vx = c + ox * 0.5 - oy * k, vy = c + ox * k + oy * 0.5;  // rotate the offset 60 degrees clockwise (y down)
        return dr::touch_to_logical<60>(N - 1 - static_cast<int>(vy + 0.5), static_cast<int>(vx + 0.5));
    };
    const auto a = raw(0, 0), b = raw(dx, dy);
    if (!a.valid || !b.valid) return std::nullopt;
    const int ldx = b.p.x - a.p.x, ldy = b.p.y - a.p.y;
    if (std::abs(ldy) >= std::abs(ldx)) return ldy < 0 ? SwipeDirection::Up : SwipeDirection::Down;
    return ldx < 0 ? SwipeDirection::Left : SwipeDirection::Right;
}

void check_swipes_at_sixty_degrees_reach_the_map() {
    // The rider swipes upward in the picture's frame: Up. The same through the whole cycle of an image with Nav++.
    const auto up = swipe_on_the_panel(0, -100), down = swipe_on_the_panel(0, 100), left = swipe_on_the_panel(-100, 0),
               right = swipe_on_the_panel(100, 0);
    assert(up && *up == SwipeDirection::Up && down && *down == SwipeDirection::Down);
    assert(left && *left == SwipeDirection::Left && right && *right == SwipeDirection::Right);
    Navigator n(0);
    n.set_conditions(cond(false, true), 0);
    std::uint64_t t = 0;
    const std::vector<Mode> expected = {Mode::SpeedRpm, Mode::Hybrid, Mode::Navigation, Mode::MapNav, Mode::Telemetry};
    for (const Mode m : expected) {
        t += 200;
        assert(n.swipe(*up, t) && n.mode() == m);
    }
    // And back down from Telemetry: Nav++ is the previous screen.
    t += 200;
    assert(n.swipe(*down, t) && n.mode() == Mode::MapNav);
    t += 200;
    assert(n.swipe(*down, t) && n.mode() == Mode::Navigation);
    // A sideways swipe on the map changes nothing.
    t += 200;
    n.swipe(*up, t);
    assert(n.mode() == Mode::MapNav);
    assert(!n.swipe(*left, t + 200) && !n.swipe(*right, t + 400) && n.mode() == Mode::MapNav);
}

void check_application_takes_the_external_source() {
    namespace n = mfd::nav;
    Application app(0);
    // Without a source the v1 reducer answers: no phone, Disconnected.
    app.publish();
    assert(app.latest().navigation.state == NavState::Disconnected && !app.latest().phone_connected);

    n::K1gProvider p;
    p.session_up(1000);
    const auto bytes = n::sim::build_tick([] {
        n::sim::Tick t;
        t.glyph = 0x14;
        t.distance = 400;
        t.total = 1000;
        return t;
    }(), 1);
    assert(p.ingest_packet(bytes.data(), bytes.size(), 1200));
    const auto adapted = n::adapt(p.get(1300));
    assert(app.set_navigation_source(adapted.snapshot, true, 1300));
    app.publish();
    const auto &s = app.latest();
    assert(s.navigation.state == NavState::Active && s.navigation.maneuver == Maneuver::Left && s.navigation.distance_m == 400u);
    assert(s.phone_connected);
    // The source computes staleness for its own clock: three silent seconds later the same provider says Stale and the face follows.
    const auto stale = n::adapt(p.get(9000));
    assert(app.set_navigation_source(stale.snapshot, true, 9000));
    app.publish();
    assert(app.latest().navigation.state == NavState::Stale);
    // The session ends: Disconnected and no phone.
    p.session_down(9500);
    assert(app.set_navigation_source(n::adapt(p.get(9500)).snapshot, false, 9500));
    app.publish();
    assert(app.latest().navigation.state == NavState::Disconnected && !app.latest().phone_connected);
    // A clock that runs backwards is refused, as for every other input.
    assert(!app.set_navigation_source(adapted.snapshot, true, 100));
}
}  // namespace

int main() {
    check_cycle_without_map_is_unchanged();
    check_cycle_with_map();
    check_radar_still_sideways();
    check_map_mode_rules();
    check_swipes_at_sixty_degrees_reach_the_map();
    check_route_switch_returns_to_the_last_nav_screen();
    check_application_takes_the_external_source();
    std::cout << "gen3 mapnav tests passed\n";
}
