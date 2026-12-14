// Independent black-box tests for the gen3 display logic (gen3_navigator.hpp, gen3.hpp), written from
// docs/research/mfd-hmi-gen3.md and the header comments. Deterministic: every time is supplied by the test.
#include "mfd/gen3.hpp"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <vector>

using namespace mfd::gen3;
using mfd::Quality;

namespace {
constexpr std::uint64_t dwell = 10000;
constexpr std::uint64_t pause = 30000;

Conditions codes(bool present = true) {
    Conditions c;
    c.codes_present = present;
    return c;
}

mfd::Reading rd(std::optional<double> v, Quality q = Quality::Valid, std::uint64_t at = 0) {
    mfd::Reading r;
    r.value = v;
    r.quality = q;
    r.acquired_ms = at;
    return r;
}

bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) < eps; }

// ---------------------------------------------------------------- Navigator
void test_start_and_rotation() {
    Navigator nav(0);
    assert(nav.mode() == Mode::Telemetry && nav.page() == Page::Health && !nav.paused());
    assert(!nav.tick(dwell - 1) && nav.page() == Page::Health);
    assert(nav.tick(dwell) && nav.page() == Page::Riding);
    assert(!nav.tick(2 * dwell - 1) && nav.page() == Page::Riding);
    assert(nav.tick(2 * dwell) && nav.page() == Page::Tuning);
    assert(nav.tick(3 * dwell) && nav.page() == Page::Health);  // wraps
    assert(nav.tick(4 * dwell) && nav.page() == Page::Riding);
    assert(!nav.paused());

    // A Navigator constructed late starts a fresh dwell at its construction time.
    Navigator late(123456);
    assert(!late.tick(123456 + dwell - 1) && late.page() == Page::Health);
    assert(late.tick(123456 + dwell) && late.page() == Page::Riding);

    // Zero dwell / resume arguments fall back to the defaults.
    Navigator zero(0, 0, 0);
    assert(!zero.tick(dwell - 1));
    assert(zero.tick(dwell) && zero.page() == Page::Riding);
    zero.swipe(SwipeDirection::Left, dwell);
    assert(zero.paused());
    zero.tick(dwell + pause - 1);
    assert(zero.paused());
    zero.tick(dwell + pause);
    assert(!zero.paused());

    // Custom dwell and resume.
    Navigator custom(0, 1000, 2000);
    assert(custom.tick(1000) && custom.page() == Page::Riding);
    custom.swipe(SwipeDirection::Left, 1000);
    assert(custom.paused());
    custom.tick(2999);
    assert(custom.paused());
    custom.tick(3000);
    assert(!custom.paused());
}

void test_sparse_ticks() {
    Navigator nav(0);
    // Three pages in one tick wraps to the same page: nothing visible changed.
    assert(!nav.tick(3 * dwell) && nav.page() == Page::Health);
    // Four pages: Riding.
    Navigator n4(0);
    assert(n4.tick(4 * dwell + 17) && n4.page() == Page::Riding);
    // The 17 ms remainder is kept: the next page is due at 5 * dwell, not 4*dwell+17+dwell.
    assert(!n4.tick(5 * dwell - 1) && n4.page() == Page::Riding);
    assert(n4.tick(5 * dwell) && n4.page() == Page::Tuning);
    // A huge gap: floor(elapsed / dwell) pages.
    Navigator big(0);
    const std::uint64_t pages = 1000003;  // 1000003 % 3 == 1
    big.tick(pages * dwell + 4999);
    assert(big.page() == Page::Riding);
    // Dense and sparse agree.
    Navigator dense(0), sparse(0);
    for (std::uint64_t t = 0; t <= 123456; t += 7) dense.tick(t);
    sparse.tick(123456);
    assert(dense.page() == sparse.page() && dense.mode() == sparse.mode());
    // Duplicate time and zero elapsed.
    assert(!sparse.tick(123456) && !sparse.tick(123456));
}

void test_time_backwards() {
    Navigator nav(0);
    nav.tick(dwell);  // Riding
    assert(!nav.tick(0));
    assert(!nav.tick(dwell - 1));
    assert(nav.page() == Page::Riding);
    // Rotation is not disturbed: next page still due at 2*dwell.
    assert(!nav.tick(2 * dwell - 1));
    assert(nav.tick(2 * dwell) && nav.page() == Page::Tuning);

    // A swipe stamped in the past is treated as happening at the latest time seen.
    Navigator s(0);
    s.tick(2 * dwell);  // Health -> Tuning (2 pages), since = 2 * dwell
    assert(s.page() == Page::Tuning);
    assert(s.swipe(SwipeDirection::Left, 2000));  // stamped earlier; treated as 2 * dwell
    assert(s.page() == Page::Health && s.paused());
    s.tick(2 * dwell + pause - 1);
    assert(s.paused());
    s.tick(2 * dwell + pause);
    assert(!s.paused());

    // Backwards time must not wrap the elapsed computation into a flood of pages.
    Navigator w(50000);
    w.tick(50000);
    const auto page_before = w.page();
    w.tick(1);
    assert(w.page() == page_before);
    w.swipe(SwipeDirection::Up, 0);
    assert(w.mode() == Mode::SpeedRpm);
    w.swipe(SwipeDirection::Down, 0);
    assert(w.mode() == Mode::Telemetry && w.page() == Page::Health);
    assert(!w.tick(50000 + dwell - 1));
    assert(w.tick(50000 + dwell));
}

void test_mode_cycle_without_codes() {
    Navigator nav(0);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::SpeedRpm);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Radar);  // right after Speed and RPM (owner, 2026-12-13)
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Hybrid);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Navigation);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Telemetry);  // Codes skipped
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::Navigation);
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::Hybrid);
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::Radar);
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::SpeedRpm);
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::Telemetry);
    // Full lap many times stays consistent.
    for (int i = 0; i < 1000; ++i) nav.swipe(SwipeDirection::Up, 0);
    assert(nav.mode() == Mode::Telemetry);  // 1000 % 5 == 0: whole laps
}

void test_mode_cycle_with_codes() {
    Navigator nav(0);
    nav.set_conditions(codes(), 0);
    assert(nav.mode() == Mode::Telemetry);  // codes appearing in Telemetry change nothing
    const Mode up[] = {Mode::SpeedRpm, Mode::Radar, Mode::Hybrid, Mode::Navigation, Mode::Codes, Mode::Telemetry};
    for (auto m : up) {
        assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == m);
    }
    // Reachable from both directions.
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::Codes);
    assert(nav.swipe(SwipeDirection::Down, 0) && nav.mode() == Mode::Navigation);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Codes);
    assert(nav.swipe(SwipeDirection::Up, 0) && nav.mode() == Mode::Telemetry);
    // Horizontal swipes in Codes do nothing.
    nav.swipe(SwipeDirection::Down, 0);
    assert(nav.mode() == Mode::Codes);
    assert(!nav.swipe(SwipeDirection::Left, 0) && !nav.swipe(SwipeDirection::Right, 0));
    assert(nav.mode() == Mode::Codes && !nav.paused());
}

void test_codes_appearing_and_disappearing() {
    // Disappearing while in Codes: next update moves to Telemetry/Health, fresh dwell from that moment.
    Navigator nav(0);
    nav.set_conditions(codes(), 0);
    nav.swipe(SwipeDirection::Down, 100);  // Telemetry -> Codes
    assert(nav.mode() == Mode::Codes);
    assert(!nav.tick(100000) && nav.mode() == Mode::Codes);  // Codes has no rotation, nothing else changes
    assert(nav.set_conditions(codes(false), 200000));
    assert(nav.mode() == Mode::Telemetry && nav.page() == Page::Health && !nav.paused());
    assert(!nav.tick(200000 + dwell - 1) && nav.page() == Page::Health);
    assert(nav.tick(200000 + dwell) && nav.page() == Page::Riding);

    // Disappearing via tick() only (conditions were stored earlier) is not possible; but a plain tick after
    // set_conditions(false) from another mode must not pull the mode anywhere.
    Navigator o(0);
    o.set_conditions(codes(), 0);
    o.swipe(SwipeDirection::Up, 0);
    o.swipe(SwipeDirection::Up, 0);
    o.swipe(SwipeDirection::Up, 0);
    o.swipe(SwipeDirection::Up, 0);
    assert(o.mode() == Mode::Navigation);
    assert(!o.set_conditions(codes(false), 10));
    assert(o.mode() == Mode::Navigation);
    // Now Codes is not in the cycle: Up goes to Telemetry, Down goes to Hybrid.
    Navigator o2 = o;
    assert(o.swipe(SwipeDirection::Up, 20) && o.mode() == Mode::Telemetry);
    assert(o2.swipe(SwipeDirection::Down, 20) && o2.mode() == Mode::Hybrid);
    // From Telemetry going Down skips Codes too.
    assert(o.swipe(SwipeDirection::Down, 30) && o.mode() == Mode::Navigation);

    // Codes appearing while in Navigation: Up now reaches Codes.
    o.set_conditions(codes(), 40);
    assert(o.mode() == Mode::Navigation);
    assert(o.swipe(SwipeDirection::Up, 50) && o.mode() == Mode::Codes);

    // A swipe delivered after codes vanish (without separate set_conditions) acts from Telemetry... the swipe path
    // itself must also notice: here conditions are cleared, then a swipe arrives in Codes.
    o.set_conditions(codes(false), 60);
    assert(o.mode() == Mode::Telemetry);
    // Codes flapping: appear and vanish repeatedly in Telemetry do not disturb rotation timing.
    Navigator f(0);
    for (std::uint64_t t = 0; t < dwell - 1; t += 100) f.set_conditions(codes((t / 100) % 2 == 0), t);
    assert(f.page() == Page::Health);
    f.set_conditions(codes(false), dwell);
    assert(f.page() == Page::Riding);

    // Codes -> vanish while paused state was set before: entering Telemetry gives running rotation.
    Navigator p(0);
    p.set_conditions(codes(), 0);
    p.swipe(SwipeDirection::Left, 0);
    assert(p.paused());
    p.swipe(SwipeDirection::Down, 1000);  // to Codes
    assert(p.mode() == Mode::Codes && !p.paused());
    p.set_conditions(codes(false), 2000);
    assert(p.mode() == Mode::Telemetry && !p.paused() && p.page() == Page::Health);
    // Codes vanishes while in Codes and a swipe Down arrives in the same instant afterwards.
    Navigator q(0);
    q.set_conditions(codes(), 0);
    q.swipe(SwipeDirection::Down, 0);
    q.set_conditions(codes(false), 10);
    assert(q.mode() == Mode::Telemetry);
    assert(q.swipe(SwipeDirection::Up, 20) && q.mode() == Mode::SpeedRpm);
    // set_conditions returns false when nothing changes.
    assert(!q.set_conditions(codes(false), 21));
}

void test_horizontal_paging() {
    Navigator nav(0);
    assert(nav.swipe(SwipeDirection::Left, 0) && nav.page() == Page::Riding && nav.paused());
    assert(nav.swipe(SwipeDirection::Left, 0) && nav.page() == Page::Tuning);
    assert(nav.swipe(SwipeDirection::Left, 0) && nav.page() == Page::Health);  // wraps
    assert(nav.swipe(SwipeDirection::Right, 0) && nav.page() == Page::Tuning);  // wraps backwards
    assert(nav.swipe(SwipeDirection::Right, 0) && nav.page() == Page::Riding);
    assert(nav.swipe(SwipeDirection::Right, 0) && nav.page() == Page::Health);
    // Many swipes.
    Navigator many(0);
    for (int i = 0; i < 1000; ++i) many.swipe(SwipeDirection::Left, 0);
    assert(many.page() == Page::Riding);  // 1000 % 3 == 1
    for (int i = 0; i < 1001; ++i) many.swipe(SwipeDirection::Right, 0);
    assert(many.page() == Page::Tuning);  // (1 - 1001) mod 3 = -1000 mod 3 = 2
    assert(many.paused());
    // Left/Right in other modes do nothing and do not pause anything.
    for (auto m : {Mode::SpeedRpm, Mode::Radar, Mode::Hybrid, Mode::Navigation}) {
        Navigator n(0);
        while (n.mode() != m) n.swipe(SwipeDirection::Up, 0);
        assert(!n.swipe(SwipeDirection::Left, 1) && !n.swipe(SwipeDirection::Right, 2));
        assert(n.mode() == m && !n.paused() && n.page() == Page::Health);
        // Coming back to Telemetry: fresh Health, running.
        while (n.mode() != Mode::Telemetry) n.swipe(SwipeDirection::Up, 10);
        assert(n.page() == Page::Health && !n.paused());
    }
    // A horizontal swipe in another mode must not leave a stale pause that pauses a later Telemetry visit.
    Navigator st(0);
    st.swipe(SwipeDirection::Up, 0);
    st.swipe(SwipeDirection::Left, 0);
    st.swipe(SwipeDirection::Down, 100);
    assert(st.mode() == Mode::Telemetry && !st.paused());
    assert(st.tick(100 + dwell) && st.page() == Page::Riding);
}

void test_pause_boundaries() {
    Navigator nav(0);
    nav.swipe(SwipeDirection::Left, 0);  // Riding, paused until 30000
    assert(!nav.tick(pause - 1) && nav.paused() && nav.page() == Page::Riding);
    // Exactly at the end of the pause: resumes, same page, fresh dwell from that moment.
    assert(!nav.tick(pause) && !nav.paused() && nav.page() == Page::Riding);
    assert(!nav.tick(pause + dwell - 1) && nav.page() == Page::Riding);
    assert(nav.tick(pause + dwell) && nav.page() == Page::Tuning);

    // Resume noticed late: fresh dwell counts from the end of the pause, not from the noticing tick.
    Navigator late(0);
    late.swipe(SwipeDirection::Left, 0);  // Riding
    late.tick(pause + dwell - 1);          // noticed one ms short of a dwell after the pause end
    assert(!late.paused() && late.page() == Page::Riding);
    assert(late.tick(pause + dwell) && late.page() == Page::Tuning);
    Navigator late2(0);
    late2.swipe(SwipeDirection::Left, 0);  // Riding
    late2.tick(100000);                     // 70000 ms after pause end = 7 dwells; 7 % 3 == 1 -> Riding+1 = Tuning
    assert(late2.page() == Page::Tuning && !late2.paused());
    late2.tick(100000 + dwell - 1);  // since = 100000 (pause_until + 7 * dwell)
    assert(late2.page() == Page::Tuning);
    assert(late2.tick(100000 + dwell) && late2.page() == Page::Health);

    // Each further swipe restarts the count.
    Navigator re(0);
    re.swipe(SwipeDirection::Left, 0);
    re.swipe(SwipeDirection::Right, 20000);
    re.tick(30000);
    assert(re.paused());
    re.tick(49999);
    assert(re.paused());
    re.tick(50000);
    assert(!re.paused());

    // Pause is paused() only while in Telemetry; a pause is ended by leaving Telemetry.
    Navigator leave(0);
    leave.swipe(SwipeDirection::Left, 0);
    leave.swipe(SwipeDirection::Up, 1000);
    assert(!leave.paused());
    leave.swipe(SwipeDirection::Down, 2000);
    assert(leave.mode() == Mode::Telemetry && leave.page() == Page::Health && !leave.paused());
    assert(!leave.tick(2000 + dwell - 1) && leave.tick(2000 + dwell));
    // Entering Telemetry again clears the pause even though the old pause_until has not passed.
    Navigator again(0);
    again.swipe(SwipeDirection::Left, 0);
    again.swipe(SwipeDirection::Down, 10);   // Navigation
    again.swipe(SwipeDirection::Up, 20);     // Telemetry
    assert(!again.paused() && again.page() == Page::Health);

    // Taps do nothing but advance time; they do not extend the pause.
    Navigator tap(0);
    tap.swipe(SwipeDirection::Left, 0);
    tap.tap(25000);
    assert(tap.paused());
    tap.tap(pause);
    assert(!tap.paused());
    // Rotation advances through a tap too.
    Navigator tp(0);
    tp.tap(dwell);
    assert(tp.page() == Page::Riding);
}

void test_swipes_at_boundaries() {
    // A rotation due at exactly the swipe time is applied before the swipe (the gen2 rule).
    Navigator nav(0);
    assert(nav.swipe(SwipeDirection::Left, dwell));
    assert(nav.page() == Page::Tuning && nav.paused());
    // Just before the boundary: no rotation yet.
    Navigator before(0);
    before.swipe(SwipeDirection::Left, dwell - 1);
    assert(before.page() == Page::Riding);
    // Swipe exactly at the end of the pause: pause ends first, then the swipe re-pauses from there.
    Navigator at_end(0);
    at_end.swipe(SwipeDirection::Left, 0);        // Riding, until 30000
    at_end.swipe(SwipeDirection::Left, pause);    // ends pause, swipes -> Tuning, paused until 60000
    assert(at_end.page() == Page::Tuning && at_end.paused());
    at_end.tick(pause + pause - 1);
    assert(at_end.paused());
    at_end.tick(2 * pause);
    assert(!at_end.paused() && at_end.page() == Page::Tuning);
    // Swipe one ms before the end of the pause restarts it.
    Navigator one(0);
    one.swipe(SwipeDirection::Left, 0);
    one.swipe(SwipeDirection::Left, pause - 1);
    assert(one.paused());
    one.tick(pause);
    assert(one.paused());
    one.tick(pause - 1 + pause);
    assert(!one.paused());
    // Vertical swipe at a dwell boundary: the rotation lands first, then the mode changes; the new mode is
    // entered at that time.
    Navigator v(0);
    v.swipe(SwipeDirection::Up, dwell);
    assert(v.mode() == Mode::SpeedRpm);
    v.swipe(SwipeDirection::Down, dwell);
    assert(v.mode() == Mode::Telemetry && v.page() == Page::Health);
    assert(!v.tick(2 * dwell - 1) && v.tick(2 * dwell));
    // Swipe return values: true for a page move, false for ignored horizontal swipes.
    Navigator r(0);
    r.swipe(SwipeDirection::Up, 0);
    assert(!r.swipe(SwipeDirection::Left, 0));
}

void test_large_times() {
    const std::uint64_t base = 1ULL << 60;
    Navigator nav(base);
    assert(!nav.tick(base + dwell - 1));
    assert(nav.tick(base + dwell) && nav.page() == Page::Riding);
    nav.swipe(SwipeDirection::Left, base + 7 * dwell);
    assert(nav.page() == Page::Tuning && nav.paused());
    nav.tick(base + 7 * dwell + pause - 1);
    assert(nav.paused());
    nav.tick(base + 7 * dwell + pause);
    assert(!nav.paused());
    assert(nav.tick(base + 7 * dwell + pause + dwell) && nav.page() == Page::Health);
    // Starting from time zero but ticking to a very large time is just floor(elapsed / dwell).
    Navigator z(0);
    const std::uint64_t k = 3ULL * (1ULL << 40) + 2;  // pages = k, k % 3 == 2
    z.tick(k * dwell);
    assert(z.page() == Page::Tuning);
    // Near the top of the range: no crash and mode state stays valid. A swipe whose pause end would overflow
    // uint64_t is outside any realistic clock (584 million years), so only non-swipe use is asserted here.
    const std::uint64_t top = std::numeric_limits<std::uint64_t>::max() - 1000;
    Navigator t(top);
    assert(!t.tick(top + 999));
    assert(t.page() == Page::Health);
    t.tick(top + 1000);
    assert(t.mode() == Mode::Telemetry);
}

// Property: the observable state after an event does not depend on how many extra ticks occurred before it.
void test_sparse_equals_dense_random() {
    std::uint64_t seed = 12345;
    auto next = [&]() {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<unsigned>(seed >> 33);
    };
    for (int run = 0; run < 200; ++run) {
        Navigator a(0), b(0);
        std::uint64_t t = 0;
        bool codes_now = false;
        for (int ev = 0; ev < 60; ++ev) {
            const std::uint64_t step = next() % 3 == 0 ? next() % 40000 : next() % 3000;
            // Dense side ticks every 250 ms up to the event; the sparse side sees only the event.
            for (std::uint64_t d = t + 250; d < t + step; d += 250) b.tick(d);
            t += step;
            switch (next() % 7) {
            case 0: a.swipe(SwipeDirection::Up, t); b.swipe(SwipeDirection::Up, t); break;
            case 1: a.swipe(SwipeDirection::Down, t); b.swipe(SwipeDirection::Down, t); break;
            case 2:
            case 3: a.swipe(SwipeDirection::Left, t); b.swipe(SwipeDirection::Left, t); break;
            case 4: a.swipe(SwipeDirection::Right, t); b.swipe(SwipeDirection::Right, t); break;
            case 5: codes_now = !codes_now; a.set_conditions(codes(codes_now), t); b.set_conditions(codes(codes_now), t); break;
            default: a.tap(t); b.tap(t); break;
            }
            assert(a.mode() == b.mode());
            assert(a.page() == b.page());
            assert(a.paused() == b.paused());
            // Codes mode is never held while codes are absent.
            if (!codes_now) assert(a.mode() != Mode::Codes);
        }
    }
}

// ---------------------------------------------------------------- no engine data
void test_engine_data_lost_and_conditions() {
    mfd::hmi::Derived d;
    d.adapter_linked = false;
    d.ecu_stale = false;
    assert(engine_data_lost(d));  // no adapter
    d.ecu_stale = true;
    assert(engine_data_lost(d));
    d.adapter_linked = true;
    assert(engine_data_lost(d));  // ECU silent
    d.ecu_stale = false;
    assert(!engine_data_lost(d));

    using mfd::CodesStatus;
    mfd::hmi::Derived c;
    assert(!mode_conditions(c).codes_present);
    for (auto s : {CodesStatus::Unknown, CodesStatus::None, CodesStatus::Present}) {
        for (bool known : {false, true}) {
            c.codes_status = s;
            c.codes_known = known;
            assert(mode_conditions(c).codes_present == (known && s == CodesStatus::Present));
        }
    }
    // Lost engine data does not itself change the conditions (no holds, no mode change).
    c.adapter_linked = false;
    c.ecu_stale = true;
    c.codes_status = CodesStatus::None;
    c.codes_known = true;
    assert(!mode_conditions(c).codes_present);
    // Rotation continues regardless (there is no hold input at all).
    Navigator nav(0);
    nav.set_conditions(mode_conditions(c), 0);
    assert(nav.tick(dwell) && nav.page() == Page::Riding);
}

// ---------------------------------------------------------------- ride timer / text
void test_ride_timer() {
    using mfd::EngineState;
    RideTimer t;
    assert(!t.elapsed_ms());
    t.update(EngineState::Unknown, 100);
    t.update(EngineState::Stopped, 200);
    assert(!t.elapsed_ms());  // not before the engine has run
    t.update(EngineState::Running, 1000);
    assert(t.elapsed_ms() && *t.elapsed_ms() == 0);
    t.update(EngineState::Running, 4000);
    assert(*t.elapsed_ms() == 3000);
    // Keeps counting while stopped / unknown (engine data lost).
    t.update(EngineState::Unknown, 10000);
    assert(*t.elapsed_ms() == 9000);
    t.update(EngineState::Stopped, 20000);
    assert(*t.elapsed_ms() == 19000);
    // A restart does not reset it.
    t.update(EngineState::Running, 30000);
    assert(*t.elapsed_ms() == 29000);
    // Time going backwards never reduces elapsed.
    t.update(EngineState::Running, 5);
    assert(*t.elapsed_ms() == 29000);
    // Calling elapsed_ms() alone does not advance anything.
    assert(*t.elapsed_ms() == 29000);
    // Duplicate time.
    t.update(EngineState::Running, 30000);
    assert(*t.elapsed_ms() == 29000);

    // Running at time zero is a valid start (no zero sentinel).
    RideTimer z;
    z.update(EngineState::Running, 0);
    assert(z.elapsed_ms() && *z.elapsed_ms() == 0);
    z.update(EngineState::Stopped, 500);
    assert(*z.elapsed_ms() == 500);

    // Engine first seen running long after boot.
    RideTimer l;
    l.update(EngineState::Stopped, 1ULL << 50);
    l.update(EngineState::Running, (1ULL << 50) + 7000);
    assert(*l.elapsed_ms() == 0);
    l.update(EngineState::Stopped, (1ULL << 50) + 12000);
    assert(*l.elapsed_ms() == 5000);

    // Found by this suite and fixed: an engine first seen Running at a time earlier than the latest time already
    // fed (clock going backwards) starts the timer at the latest time, as every other class here treats time.
    RideTimer b;
    b.update(EngineState::Stopped, 5000);
    b.update(EngineState::Running, 3000);
    assert(*b.elapsed_ms() == 0);
}

void test_ride_time_text() {
    using O = std::optional<std::uint64_t>;
    assert(ride_time_text(std::nullopt) == mfd::gen2::dash);
    assert(ride_time_text(O{0}) == "0:00");
    assert(ride_time_text(O{999}) == "0:00");
    assert(ride_time_text(O{1000}) == "0:01");
    assert(ride_time_text(O{9000}) == "0:09");
    assert(ride_time_text(O{59999}) == "0:59");
    assert(ride_time_text(O{60000}) == "1:00");
    assert(ride_time_text(O{(34 * 60 + 12) * 1000ULL}) == "34:12");
    assert(ride_time_text(O{3599999}) == "59:59");
    assert(ride_time_text(O{3600000}) == "1h00");
    assert(ride_time_text(O{3600000 + 4 * 60000ULL}) == "1h04");
    assert(ride_time_text(O{3600000 + 59 * 60000ULL + 59999}) == "1h59");
    assert(ride_time_text(O{2 * 3600000ULL}) == "2h00");
    assert(ride_time_text(O{10 * 3600000ULL + 30 * 60000ULL}) == "10h30");
    assert(ride_time_text(O{100 * 3600000ULL}) == "100h00");
    assert(ride_time_text(O{1000 * 3600000ULL + 5 * 60000ULL}) == "1000h05");
    // The 64-minute ride in the record.
    assert(ride_time_text(O{64 * 60000ULL}) == "1h04");
    // Huge values must not crash or truncate to an empty string.
    assert(!ride_time_text(O{1ULL << 62}).empty());
}

// ---------------------------------------------------------------- RPM arc
void test_rpm_arc() {
    const RpmArcConfig cfg;
    assert(cfg.segments == 30 && cfg.max_rpm == 9000.0 && cfg.zone_start_rpm == 7000.0 && cfg.valid());

    auto arc = rpm_arc(rd(0.0));
    assert(arc.available && arc.lit == 0);
    assert(arc.zone_first == 23);  // first centre above 7000 is 7050 (index 23)
    arc = rpm_arc(rd(149.99));
    assert(arc.available && arc.lit == 0);
    arc = rpm_arc(rd(150.0));
    assert(arc.lit == 1);  // first centre 150 is "at or below"
    arc = rpm_arc(rd(449.99));
    assert(arc.lit == 1);
    arc = rpm_arc(rd(450.0));
    assert(arc.lit == 2);
    arc = rpm_arc(rd(1200.0));  // idle: centres 150..1050 (4 segments), 1350 > 1200
    assert(arc.lit == 4);
    arc = rpm_arc(rd(5074.0));  // peak on the logged ride: centres up to 4950 -> 17 segments
    assert(arc.lit == 17);
    arc = rpm_arc(rd(7049.99));
    assert(arc.lit == 23);  // indices 0..22 (centre 6750)
    arc = rpm_arc(rd(7050.0));
    assert(arc.lit == 24);  // centre of the first zone segment reached
    arc = rpm_arc(rd(8849.99));
    assert(arc.lit == 29);
    arc = rpm_arc(rd(8850.0));
    assert(arc.lit == 30);
    arc = rpm_arc(rd(9000.0));
    assert(arc.lit == 30 && arc.available);
    arc = rpm_arc(rd(1e9));
    assert(arc.lit == 30 && arc.available);
    arc = rpm_arc(rd(std::numeric_limits<double>::infinity()));
    assert(arc.lit == 30 && arc.available);

    // Monotonic sweep.
    unsigned prev = 0;
    for (double v = 0; v <= 10000; v += 7.3) {
        const auto a = rpm_arc(rd(v));
        assert(a.available && a.lit >= prev && a.lit <= 30);
        unsigned expect = 0;
        for (unsigned i = 0; i < 30; ++i)
            if ((i + 0.5) * 300.0 <= v) expect = i + 1;
        assert(a.lit == expect);
        prev = a.lit;
    }

    // Unavailable readings: nothing lit, available false, zone still described.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const auto &r : {rd(nan), rd(-1.0), rd(-0.001), rd(std::nullopt), rd(3000.0, Quality::Stale),
                          rd(3000.0, Quality::Missing), rd(3000.0, Quality::Error), rd(3000.0, Quality::Unsupported),
                          rd(-std::numeric_limits<double>::infinity()), rd(nan, Quality::Simulated)}) {
        const auto a = rpm_arc(r);
        assert(!a.available && a.lit == 0 && a.zone_first == 23);
    }
    // Simulated readings are displayable.
    arc = rpm_arc(rd(3000.0, Quality::Simulated));
    assert(arc.available && arc.lit == 10);
    // Negative zero is zero.
    arc = rpm_arc(rd(-0.0));
    assert(arc.available && arc.lit == 0);

    // Zone start on a segment centre: a centre equal to the start is NOT in the zone (zone is "above").
    RpmArcConfig on_centre;
    on_centre.zone_start_rpm = 7050.0;
    assert(rpm_arc(rd(0.0), on_centre).zone_first == 24);
    on_centre.zone_start_rpm = 7049.99;
    assert(rpm_arc(rd(0.0), on_centre).zone_first == 23);
    // Zone start at or above the top centre: no zone segment.
    RpmArcConfig none;
    none.zone_start_rpm = 8850.0;
    assert(rpm_arc(rd(0.0), none).zone_first == 30);
    none.zone_start_rpm = 20000.0;
    assert(rpm_arc(rd(0.0), none).zone_first == 30);
    // Zone from the start.
    RpmArcConfig all;
    all.zone_start_rpm = 0.0;
    assert(rpm_arc(rd(0.0), all).zone_first == 0);

    // Custom geometry.
    RpmArcConfig ten;
    ten.segments = 10;
    ten.max_rpm = 100.0;
    ten.zone_start_rpm = 70.0;
    assert(rpm_arc(rd(14.99), ten).lit == 1);
    assert(rpm_arc(rd(15.0), ten).lit == 2);
    assert(rpm_arc(rd(0.0), ten).zone_first == 7);  // centre 75 is the first above 70
    RpmArcConfig one;
    one.segments = 1;
    assert(rpm_arc(rd(4499.0), one).lit == 0);
    assert(rpm_arc(rd(4500.0), one).lit == 1);

    // Invalid configurations give an all-empty arc, even for a good reading.
    RpmArcConfig bad;
    bad.segments = 0;
    assert(!bad.valid());
    auto a = rpm_arc(rd(3000.0), bad);
    assert(!a.available && a.lit == 0 && a.zone_first == 0);
    bad = RpmArcConfig{};
    bad.max_rpm = 0;
    a = rpm_arc(rd(3000.0), bad);
    assert(!a.available && a.lit == 0);
    bad.max_rpm = -9000;
    assert(!rpm_arc(rd(3000.0), bad).available);
    bad = RpmArcConfig{};
    bad.zone_start_rpm = -1;
    assert(!rpm_arc(rd(3000.0), bad).available);
    bad = RpmArcConfig{};
    bad.max_rpm = nan;
    assert(!bad.valid() && !rpm_arc(rd(3000.0), bad).available);
    bad = RpmArcConfig{};
    bad.zone_start_rpm = nan;
    assert(!bad.valid() && !rpm_arc(rd(3000.0), bad).available);
}

// ---------------------------------------------------------------- voltage average
void test_voltage_average() {
    VoltageAverage avg;
    assert(!avg.value());
    avg.update(rd(std::nullopt), 0);
    assert(!avg.value());

    // Basic mean.
    avg.update(rd(13.0, Quality::Valid, 1000), 1000);
    assert(avg.value() && near(*avg.value(), 13.0));
    avg.update(rd(14.0, Quality::Valid, 2000), 2000);
    assert(near(*avg.value(), 13.5));

    // Window edge: a sample exactly one window old is still inside; one ms older is out.
    VoltageAverage w;
    w.update(rd(12.0, Quality::Valid, 1000), 1000);
    w.update(rd(14.0, Quality::Valid, 6000), 6000);
    w.update(rd(14.0, Quality::Valid, 6000), 10999);  // same acquisition re-fed; sample at 1000 is 9999 old
    assert(near(*w.value(), 13.0));
    w.update(rd(14.0, Quality::Valid, 6000), 11000);  // exactly 10000 old: kept
    assert(near(*w.value(), 13.0));
    w.update(rd(14.0, Quality::Valid, 6000), 11001);  // 10001 old: dropped
    assert(near(*w.value(), 14.0));
    w.update(rd(14.0, Quality::Valid, 6000), 16000);  // exactly 10000 old: kept
    assert(w.value() && near(*w.value(), 14.0));
    w.update(rd(14.0, Quality::Valid, 6000), 16001);  // gone
    assert(!w.value());

    // Silent source: only expiry, no new samples (invalid readings do not enter).
    VoltageAverage silent;
    silent.update(rd(13.0, Quality::Valid, 0), 0);
    silent.update(rd(std::nullopt, Quality::Missing), 5000);
    assert(near(*silent.value(), 13.0));
    silent.update(rd(13.0, Quality::Stale, 0), 10001);
    assert(!silent.value());
    // Stale/Error/Unsupported/Missing readings carrying a value do not enter.
    VoltageAverage q;
    for (auto qual : {Quality::Stale, Quality::Error, Quality::Unsupported, Quality::Missing}) {
        q.update(rd(13.0, qual, 100), 100);
        assert(!q.value());
    }
    q.update(rd(13.0, Quality::Simulated, 100), 100);  // Simulated is displayable
    assert(q.value() && near(*q.value(), 13.0));
    // NaN and infinity never enter, even when marked Valid.
    VoltageAverage f;
    f.update(rd(std::numeric_limits<double>::quiet_NaN(), Quality::Valid, 1), 1);
    f.update(rd(std::numeric_limits<double>::infinity(), Quality::Valid, 2), 2);
    f.update(rd(-std::numeric_limits<double>::infinity(), Quality::Valid, 3), 3);
    assert(!f.value());
    f.update(rd(13.0, Quality::Valid, 4), 4);
    assert(near(*f.value(), 13.0));

    // Duplicate acquisition times count once; distinct acquisitions with equal values count separately.
    VoltageAverage dup;
    dup.update(rd(12.0, Quality::Valid, 500), 500);
    dup.update(rd(12.0, Quality::Valid, 500), 600);
    dup.update(rd(12.0, Quality::Valid, 500), 700);
    dup.update(rd(15.0, Quality::Valid, 800), 800);
    assert(near(*dup.value(), 13.5));  // (12 + 15) / 2, not (12*3 + 15) / 4
    // Two different values with the SAME acquisition time: the second is the same acquisition, ignored.
    VoltageAverage same;
    same.update(rd(12.0, Quality::Valid, 500), 500);
    same.update(rd(20.0, Quality::Valid, 500), 500);
    assert(near(*same.value(), 12.0));
    // First sample with acquisition time 0 is accepted.
    VoltageAverage zero;
    zero.update(rd(13.2, Quality::Valid, 0), 0);
    assert(zero.value() && near(*zero.value(), 13.2));

    // A reading acquired before the window opened (already stale by acquisition time) does not count.
    VoltageAverage old;
    old.update(rd(13.0, Quality::Valid, 0), 20000);
    assert(!old.value());
    // Now going backwards: `now` earlier than before is treated as equal to the latest.
    VoltageAverage back;
    back.update(rd(13.0, Quality::Valid, 1000), 1000);
    back.update(rd(std::nullopt), 50000);
    assert(!back.value());
    back.update(rd(14.0, Quality::Valid, 2000), 3000);  // acquired and updated "in the past"
    assert(!back.value());  // 50000 is the latest time; 2000 + 10000 < 50000

    // Custom window and zero window fallback.
    VoltageAverage w1(1000);
    w1.update(rd(10.0, Quality::Valid, 0), 0);
    w1.update(rd(12.0, Quality::Valid, 1000), 1000);
    assert(near(*w1.value(), 11.0));
    w1.update(rd(14.0, Quality::Valid, 1001), 1001);
    assert(near(*w1.value(), 13.0));
    VoltageAverage w0(0);
    w0.update(rd(10.0, Quality::Valid, 0), 0);
    w0.update(rd(std::nullopt), 10000);
    assert(w0.value());
    w0.update(rd(std::nullopt), 10001);
    assert(!w0.value());

    // Capacity: more than 64 samples inside the window keep the newest 64.
    VoltageAverage cap;
    for (unsigned i = 0; i < 100; ++i) cap.update(rd(double(i), Quality::Valid, 1000 + i * 10), 1000 + i * 10);
    // newest 64 are values 36..99, mean 67.5
    assert(near(*cap.value(), 67.5));
    // Exactly 64 samples: all retained.
    VoltageAverage c64;
    for (unsigned i = 0; i < 64; ++i) c64.update(rd(double(i), Quality::Valid, 100 + i), 100 + i);
    assert(near(*c64.value(), 31.5));
    c64.update(rd(64.0, Quality::Valid, 164), 164);  // 65th: oldest (0) goes
    assert(near(*c64.value(), (31.5 * 64 - 0 + 64) / 64));
    // Ring wraparound over many cycles with a steady value, then a step change.
    VoltageAverage ring;
    std::uint64_t t = 1;
    for (int i = 0; i < 5000; ++i, t += 100) ring.update(rd(13.0, Quality::Valid, t), t);
    assert(near(*ring.value(), 13.0));
    for (int i = 0; i < 200; ++i, t += 100) ring.update(rd(14.0, Quality::Valid, t), t);
    assert(near(*ring.value(), 14.0));  // 100 ms spacing, 10 s window: only the new level remains
    // Overflowed buffer followed by expiry empties cleanly.
    ring.update(rd(std::nullopt), t + 100000);
    assert(!ring.value());
    ring.update(rd(12.5, Quality::Valid, t + 100001), t + 100001);
    assert(near(*ring.value(), 12.5));

    // Large times.
    const std::uint64_t big = 1ULL << 60;
    VoltageAverage lg;
    lg.update(rd(13.0, Quality::Valid, big), big);
    lg.update(rd(14.0, Quality::Valid, big + 4000), big + 4000);
    assert(near(*lg.value(), 13.5));
    lg.update(rd(std::nullopt), big + 10001);
    assert(near(*lg.value(), 14.0));
}

// ---------------------------------------------------------------- charge needle
void test_charge_needle() {
    const ChargeScale s;
    assert(s.discharge_end_v == 12.0 && s.neutral_v == 12.5 && s.charge_end_v == 14.6 && s.valid());
    assert(!charge_needle(std::nullopt));
    assert(charge_needle(12.5) && near(*charge_needle(12.5), 0.0));
    assert(near(*charge_needle(12.0), -1.0));
    assert(near(*charge_needle(11.0), -1.0));
    assert(near(*charge_needle(0.0), -1.0));
    assert(near(*charge_needle(-5.0), -1.0));
    assert(near(*charge_needle(14.6), 1.0));
    assert(near(*charge_needle(20.0), 1.0));
    assert(near(*charge_needle(12.25), -0.5));
    assert(near(*charge_needle(13.55), 0.5));
    assert(near(*charge_needle(12.2), -0.6));
    assert(near(*charge_needle(12.5 + 1e-9), 1e-9 / 2.1, 1e-12));
    // Not finite: no needle (including +/- infinity).
    const double inf = std::numeric_limits<double>::infinity();
    assert(!charge_needle(std::numeric_limits<double>::quiet_NaN()));
    assert(!charge_needle(inf));
    assert(!charge_needle(-inf));
    // Monotonic, bounded sweep.
    double prev = -2;
    for (double v = 9.0; v <= 17.0; v += 0.013) {
        const auto n = charge_needle(v);
        assert(n && *n >= -1.0 && *n <= 1.0 && *n >= prev);
        prev = *n;
    }
    // Custom scale: asymmetric linear sides.
    ChargeScale c;
    c.discharge_end_v = 10.0;
    c.neutral_v = 12.0;
    c.charge_end_v = 16.0;
    assert(near(*charge_needle(11.0, c), -0.5));
    assert(near(*charge_needle(14.0, c), 0.5));
    assert(near(*charge_needle(12.0, c), 0.0));
    // Invalid scales: no needle for any voltage.
    ChargeScale bad;
    bad.discharge_end_v = 12.5;  // equals neutral
    assert(!bad.valid() && !charge_needle(12.5, bad) && !charge_needle(13.0, bad));
    bad = ChargeScale{};
    bad.charge_end_v = 12.5;  // equals neutral
    assert(!bad.valid() && !charge_needle(13.0, bad));
    bad = ChargeScale{};
    bad.discharge_end_v = 13.0;  // inverted
    assert(!bad.valid() && !charge_needle(12.0, bad));
    bad = ChargeScale{};
    bad.charge_end_v = 11.0;  // inverted
    assert(!bad.valid() && !charge_needle(12.0, bad));
    bad = ChargeScale{};
    bad.neutral_v = std::numeric_limits<double>::quiet_NaN();
    assert(!bad.valid() && !charge_needle(12.0, bad));
    bad = ChargeScale{};
    bad.discharge_end_v = std::numeric_limits<double>::quiet_NaN();
    assert(!bad.valid() && !charge_needle(12.0, bad));
    bad = ChargeScale{};
    bad.charge_end_v = std::numeric_limits<double>::quiet_NaN();
    assert(!bad.valid() && !charge_needle(12.0, bad));
}

void test_needle_from_average() {
    // The needle follows the average, not the latest reading.
    VoltageAverage avg;
    std::uint64_t t = 0;
    for (int i = 0; i < 9; ++i, t += 1000) avg.update(rd(12.0, Quality::Valid, t), t);
    avg.update(rd(14.6, Quality::Valid, t), t);  // a single spike
    const auto n = charge_needle(avg.value());
    assert(n && *n < 0.0 && *n > -1.0);  // mean is (9*12 + 14.6)/10 = 12.26
    // Silent adapter: the needle goes away once the window empties.
    avg.update(rd(std::nullopt, Quality::Missing), t + 20000);
    assert(!charge_needle(avg.value()));
}
} // namespace

int main() {
    test_start_and_rotation();
    test_sparse_ticks();
    test_time_backwards();
    test_mode_cycle_without_codes();
    test_mode_cycle_with_codes();
    test_codes_appearing_and_disappearing();
    test_horizontal_paging();
    test_pause_boundaries();
    test_swipes_at_boundaries();
    test_large_times();
    test_sparse_equals_dense_random();
    test_engine_data_lost_and_conditions();
    test_ride_timer();
    test_ride_time_text();
    test_rpm_arc();
    test_voltage_average();
    test_charge_needle();
    test_needle_from_average();
    std::cout << "Gen3 independent assertions passed\n";
}
