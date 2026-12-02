// Gen2 mode cycle and telemetry rotation (hmi_navigator.hpp). Deterministic: every time is supplied by the test.
#include "mfd/hmi_navigator.hpp"
#include <cassert>
#include <iostream>

using namespace mfd::hmi;

namespace {
constexpr std::uint64_t dwell = 10000;
const Conditions calm{};
Conditions codes() { Conditions c; c.codes_present = true; return c; }
Conditions oil_hot() { Conditions c; c.oil_hot = true; return c; }
Conditions no_adapter() { Conditions c; c.no_adapter = true; return c; }
Conditions ecu_stale() { Conditions c; c.ecu_stale = true; return c; }

void test_start_and_rotation() {
    Navigator nav(0);
    assert(nav.mode() == Mode::Telemetry && nav.page() == Page::Oil && nav.screen() == Screen::Oil && !nav.holding());
    nav.set_conditions(calm, 0);
    assert(!nav.tick(dwell - 1) && nav.screen() == Screen::Oil);
    assert(nav.tick(dwell) && nav.screen() == Screen::Engine);
    assert(!nav.tick(2 * dwell - 1) && nav.screen() == Screen::Engine);
    assert(nav.tick(2 * dwell) && nav.screen() == Screen::FuelIgnition);
    assert(nav.tick(3 * dwell) && nav.screen() == Screen::Oil);  // wraps
    assert(nav.tick(4 * dwell) && nav.screen() == Screen::Engine);

    // The result does not depend on how often tick() is called: two pages in one late tick.
    Navigator sparse(0);
    sparse.set_conditions(calm, 0);
    sparse.tick(2 * dwell + 5);
    assert(sparse.screen() == Screen::FuelIgnition);
    assert(!sparse.tick(3 * dwell - 1) && sparse.tick(3 * dwell) && sparse.screen() == Screen::Oil);
    // 10 s dwell is counted on a grid, not from the late tick: the next change is still at 4 x dwell.
    assert(!sparse.tick(4 * dwell - 1) && sparse.tick(4 * dwell) && sparse.screen() == Screen::Engine);

    // Time never runs backwards.
    Navigator back(1000);
    back.set_conditions(calm, 1000);
    back.tick(5000);
    assert(!back.tick(0) && back.screen() == Screen::Oil);
    assert(back.tick(1000 + dwell) && back.screen() == Screen::Engine);
}

void test_mode_cycle_without_codes() {
    Navigator nav(0);
    nav.set_conditions(calm, 0);
    assert(nav.swipe(SwipeDirection::Up, 100) && nav.mode() == Mode::Hybrid && nav.screen() == Screen::Hybrid);
    assert(nav.swipe(SwipeDirection::Up, 200) && nav.mode() == Mode::Navigation && nav.screen() == Screen::Navigation);
    assert(nav.swipe(SwipeDirection::Up, 300) && nav.mode() == Mode::Telemetry && nav.screen() == Screen::Oil);  // Codes skipped
    assert(nav.swipe(SwipeDirection::Down, 400) && nav.mode() == Mode::Navigation);
    assert(nav.swipe(SwipeDirection::Down, 500) && nav.mode() == Mode::Hybrid);
    assert(nav.swipe(SwipeDirection::Down, 600) && nav.mode() == Mode::Telemetry);
    assert(nav.swipe(SwipeDirection::Down, 700) && nav.mode() == Mode::Navigation);  // previous of Telemetry wraps
}

void test_mode_cycle_with_codes() {
    Navigator nav(0);
    nav.set_conditions(codes(), 0);
    assert(nav.swipe(SwipeDirection::Up, 1) && nav.mode() == Mode::Hybrid);
    assert(nav.swipe(SwipeDirection::Up, 2) && nav.mode() == Mode::Navigation);
    assert(nav.swipe(SwipeDirection::Up, 3) && nav.mode() == Mode::Codes && nav.screen() == Screen::Codes);
    assert(nav.swipe(SwipeDirection::Up, 4) && nav.mode() == Mode::Telemetry);
    assert(nav.swipe(SwipeDirection::Down, 5) && nav.mode() == Mode::Codes);  // previous of Telemetry is Codes
    assert(nav.swipe(SwipeDirection::Down, 6) && nav.mode() == Mode::Navigation);

    // Codes appear while on Navigation: the next swipe reaches them.
    Navigator late(0);
    late.set_conditions(calm, 0);
    late.swipe(SwipeDirection::Up, 1);
    late.swipe(SwipeDirection::Up, 2);
    late.set_conditions(codes(), 3);
    assert(late.mode() == Mode::Navigation);
    assert(late.swipe(SwipeDirection::Up, 4) && late.mode() == Mode::Codes);
}

void test_horizontal_and_taps_do_nothing() {
    Navigator nav(0);
    nav.set_conditions(codes(), 0);
    for (auto d : {SwipeDirection::Left, SwipeDirection::Right}) {
        assert(!nav.swipe(d, 100) && nav.screen() == Screen::Oil);
        nav.tap(200);
        assert(nav.screen() == Screen::Oil && nav.mode() == Mode::Telemetry);
    }
    // They change no mode in any mode, and a tap does not restart the dwell.
    nav.swipe(SwipeDirection::Up, 300);
    assert(nav.mode() == Mode::Hybrid);
    assert(!nav.swipe(SwipeDirection::Left, 400) && !nav.swipe(SwipeDirection::Right, 500) && nav.mode() == Mode::Hybrid);
    nav.tap(600);
    assert(nav.mode() == Mode::Hybrid);
    nav.swipe(SwipeDirection::Down, 1000);  // back to Telemetry at 1000
    nav.tap(5000);
    nav.swipe(SwipeDirection::Right, 9000);
    assert(nav.screen() == Screen::Oil);
    nav.tap(1000 + dwell);  // the dwell ran from entry, untouched by the taps and horizontal swipes
    assert(nav.screen() == Screen::Engine);
    // A gesture's time still advances rotation that was already due.
    nav.swipe(SwipeDirection::Left, 1000 + 2 * dwell);
    assert(nav.screen() == Screen::FuelIgnition && nav.mode() == Mode::Telemetry);
}

void test_entering_telemetry_restarts_at_oil() {
    Navigator nav(0);
    nav.set_conditions(calm, 0);
    nav.tick(dwell);
    assert(nav.screen() == Screen::Engine);
    nav.swipe(SwipeDirection::Up, 12000);  // Hybrid
    nav.swipe(SwipeDirection::Up, 13000);  // Navigation
    nav.tick(40000);                       // time passes in a non-telemetry mode: no rotation state moves
    assert(nav.mode() == Mode::Navigation);
    assert(nav.swipe(SwipeDirection::Up, 41000) && nav.screen() == Screen::Oil);
    assert(!nav.tick(41000 + dwell - 1) && nav.screen() == Screen::Oil);
    assert(nav.tick(41000 + dwell) && nav.screen() == Screen::Engine);
    // From Fuel and ignition too.
    nav.tick(41000 + 2 * dwell);
    assert(nav.screen() == Screen::FuelIgnition);
    nav.swipe(SwipeDirection::Down, 62000);  // Navigation
    assert(nav.swipe(SwipeDirection::Up, 63000) && nav.screen() == Screen::Oil);
}

void test_hold(const Conditions &hold, const char *what) {
    Navigator nav(0);
    nav.set_conditions(calm, 0);
    nav.tick(dwell);
    assert(nav.screen() == Screen::Engine && !nav.holding());
    // The hold jumps to Oil at once and stays however long it lasts.
    assert(nav.set_conditions(hold, dwell + 100) && nav.screen() == Screen::Oil && nav.holding());
    for (std::uint64_t t = dwell + 200; t < 5 * dwell; t += 700) {
        nav.tick(t);
        assert(nav.screen() == Screen::Oil && nav.holding());
    }
    nav.tick(5 * dwell + 123456);  // one very late tick does not rotate either
    assert(nav.screen() == Screen::Oil && nav.holding());
    // It clears: rotation resumes with a fresh dwell on Oil, counted from the update that saw it clear.
    const std::uint64_t clear = 5 * dwell + 130000;
    assert(!nav.set_conditions(calm, clear) && nav.screen() == Screen::Oil && !nav.holding());
    assert(!nav.tick(clear + dwell - 1) && nav.screen() == Screen::Oil);
    assert(nav.tick(clear + dwell) && nav.screen() == Screen::Engine);
    (void)what;
}

void test_holds() {
    test_hold(oil_hot(), "oil hot");
    test_hold(no_adapter(), "no adapter");
    test_hold(ecu_stale(), "ecu stale");

    // Overlapping holds release only when the last one clears.
    Navigator nav(0);
    nav.set_conditions(oil_hot(), 0);
    Conditions both = oil_hot();
    both.no_adapter = true;
    nav.set_conditions(both, 1000);
    nav.set_conditions(no_adapter(), 2000);
    nav.tick(100000);
    assert(nav.holding() && nav.screen() == Screen::Oil);
    nav.set_conditions(calm, 100000);
    assert(!nav.holding());
    assert(!nav.tick(100000 + dwell - 1) && nav.tick(100000 + dwell) && nav.screen() == Screen::Engine);

    // A hold at boot: the first update already holds.
    Navigator boot(0);
    boot.set_conditions(no_adapter(), 50);
    assert(boot.holding() && boot.screen() == Screen::Oil);
}

void test_hold_affects_only_telemetry() {
    Navigator nav(0);
    nav.set_conditions(calm, 0);
    nav.swipe(SwipeDirection::Up, 10);  // Hybrid
    nav.set_conditions(oil_hot(), 20);
    assert(nav.mode() == Mode::Hybrid && !nav.holding() && nav.screen() == Screen::Hybrid);
    nav.swipe(SwipeDirection::Up, 30);  // Navigation
    assert(nav.mode() == Mode::Navigation);
    // Swiping into Telemetry during a hold lands on Oil and holds.
    assert(nav.swipe(SwipeDirection::Up, 40) && nav.screen() == Screen::Oil && nav.holding());
    // The hold does not block leaving Telemetry.
    assert(nav.swipe(SwipeDirection::Up, 50) && nav.mode() == Mode::Hybrid);
    // The hold cleared while away: back in Telemetry the dwell starts at entry.
    nav.set_conditions(calm, 60);
    nav.swipe(SwipeDirection::Down, 1000);
    assert(nav.mode() == Mode::Telemetry && !nav.holding());
    assert(!nav.tick(1000 + dwell - 1) && nav.tick(1000 + dwell) && nav.screen() == Screen::Engine);
}

void test_codes_disappearing() {
    Navigator nav(0);
    nav.set_conditions(codes(), 0);
    nav.swipe(SwipeDirection::Down, 1000);  // Codes
    assert(nav.mode() == Mode::Codes);
    nav.tick(50000);
    assert(nav.mode() == Mode::Codes);  // rotation never touches the other modes
    assert(nav.set_conditions(codes(), 51000) == false && nav.mode() == Mode::Codes);
    // The codes stop being present: Telemetry on Oil with a fresh dwell.
    assert(nav.set_conditions(calm, 52000) && nav.mode() == Mode::Telemetry && nav.screen() == Screen::Oil);
    assert(!nav.tick(52000 + dwell - 1) && nav.tick(52000 + dwell) && nav.screen() == Screen::Engine);

    // A hold that is active at that moment still takes effect after the move.
    Navigator held(0);
    held.set_conditions(codes(), 0);
    held.swipe(SwipeDirection::Down, 10);
    Conditions gone = no_adapter();
    gone.codes_present = false;
    assert(held.set_conditions(gone, 20) && held.mode() == Mode::Telemetry && held.holding());

    // Codes in the cycle again once they return.
    held.set_conditions(codes(), 30);
    assert(held.swipe(SwipeDirection::Down, 40) && held.mode() == Mode::Codes);
}

void test_zero_dwell_is_not_a_division_by_zero() {
    Navigator nav(0, 0);  // falls back to the 10 s default
    nav.set_conditions(calm, 0);
    assert(!nav.tick(dwell - 1) && nav.tick(dwell) && nav.screen() == Screen::Engine);
    Navigator fast(0, 100);
    fast.set_conditions(calm, 0);
    fast.tick(100);
    assert(fast.screen() == Screen::Engine);
}
} // namespace

int main() {
    test_start_and_rotation();
    test_mode_cycle_without_codes();
    test_mode_cycle_with_codes();
    test_horizontal_and_taps_do_nothing();
    test_entering_telemetry_restarts_at_oil();
    test_holds();
    test_hold_affects_only_telemetry();
    test_codes_disappearing();
    test_zero_dwell_is_not_a_division_by_zero();
    std::cout << "HMI navigator assertions passed\n";
}
