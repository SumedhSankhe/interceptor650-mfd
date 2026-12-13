// Host test for the phone link speed decision (mfd/link_speed.hpp, owner decision 2026-12-12).
#include "mfd/link_speed.hpp"
#include <cassert>
#include <iostream>

using namespace mfd::link;

namespace {
// Every parameter set the tables hold satisfies Apple's rules, and the rules reject what they should.
void check_apple_rules() {
    for (const auto &p : fast_candidates) assert(apple_valid(p));
    for (const auto &p : slow_candidates) assert(apple_valid(p));
    for (const auto &p : slowest_candidates) assert(apple_valid(p));
    const Params good{30, 45, 0, 6000};
    assert(apple_valid(good));
    // The ride's setting (30 ms, latency 0, 720 ms) breaks the timeout rule; so does pinning min = max = 30 ms.
    assert(!apple_valid({30, 30, 0, 720}));
    assert(!apple_valid({30, 30, 0, 6000}));
    assert(apple_valid({15, 15, 0, 6000}));                   // both 15 ms is allowed
    assert(!apple_valid({10, 25, 0, 6000}));                  // min < 15
    assert(!apple_valid({20, 35, 0, 6000}));                  // not a multiple of 15
    assert(!apple_valid({30, 45, 31, 18000}));                // latency > 30
    assert(!apple_valid({30, 45, 0, 5985}));                  // timeout below 6 s
    assert(!apple_valid({30, 45, 0, 18010}));                 // timeout above 18 s
    assert(!apple_valid({1980, 2010, 0, 6000}));              // interval above 2 s
    assert(!apple_valid({1980, 1995, 3, 18000}));             // 1995 x 4 = 7980 > 6 s
    assert(apple_valid({1980, 1995, 2, 18000}));              // 5985 <= 6000 and 18000 > 17955
    assert(!apple_valid({1980, 1995, 2, 17940}));             // timeout not above 3 x 5985
    assert(!apple_valid({1980, 1995, 2, 6000}));              // 6000 <= 17955
    assert(apple_valid({1980, 1995, 0, 6000}));               // 6000 > 5985
    // NimBLE units convert exactly: 285 ms = 228 x 1.25 ms, 1995 ms = 1596 x 1.25 ms, 18 s = 1800 x 10 ms.
    assert(Params({285, 300, 0, 6000}).itvl_min_units() == 228 && Params({285, 300, 0, 6000}).itvl_max_units() == 240);
    assert(Params({1980, 1995, 2, 18000}).itvl_max_units() == 1596 && Params({1980, 1995, 2, 18000}).timeout_units() == 1800);
    for (const auto &p : {fast_candidates[0], slow_candidates[0], slowest_candidates[0], slowest_candidates[1]})
        assert(p.itvl_min_units() * 5u == p.itvl_min_ms * 4u && p.itvl_max_units() * 5u == p.itvl_max_ms * 4u);
    // The slow state keeps an alert within about 1 s (3 intervals worst case).
    assert(slow_candidates[0].itvl_max_ms * 3 <= 1000);
}

constexpr std::uint64_t s = 1000;
Inputs in(bool connected, bool running, std::optional<std::uint64_t> guidance = std::nullopt) {
    Inputs i;
    i.connected = connected;
    i.engine_running = running;
    i.last_guidance_ms = guidance;
    return i;
}
Actual actual_of(const Params &p) { return {p.itvl_max_ms, p.latency, p.timeout_ms}; }

// Runs one tick; when it asks, the phone accepts at once.
Speed settle(LinkSpeed &l, std::uint64_t now, const Inputs &i) {
    if (const auto r = l.tick(now, i)) {
        assert(apple_valid(r->params));
        assert(l.on_result(now, true, actual_of(r->params)));
    }
    return l.applied();
}

void check_states() {
    LinkSpeed l;
    // Not connected: nothing to do.
    assert(!l.tick(0, in(false, true)));
    // Connect with the engine running and navigating: no request before the link has settled (10 s).
    auto nav = [](std::uint64_t now) { return std::optional<std::uint64_t>(now > 1 * s ? now - 1 * s : 0); };
    assert(!l.tick(0, in(true, true, nav(0))));  // the link comes up at 0 s
    assert(!l.tick(9 * s, in(true, true, nav(9 * s))));
    auto r = l.tick(10 * s, in(true, true, nav(10 * s)));
    assert(r && r->speed == Speed::Fast && r->attempt == 0 && r->params.timeout_ms == 6000);
    // One request at a time.
    assert(!l.tick(11 * s, in(true, true, nav(11 * s))));
    assert(l.on_result(11 * s, true, actual_of(r->params)));
    assert(l.applied() == Speed::Fast);
    assert(!l.tick(12 * s, in(true, true, nav(12 * s))));  // nothing more while the state holds

    // Navigation stops: Slow only after the guidance has been quiet for 15 s (a dropout does not flip it).
    const std::uint64_t last = 12 * s;
    assert(settle(l, 20 * s, in(true, true, last)) == Speed::Fast);
    assert(settle(l, 26 * s, in(true, true, last)) == Speed::Fast);    // 14 s quiet
    assert(settle(l, 28 * s, in(true, true, last)) == Speed::Slow);   // 16 s quiet
    // Guidance returns: Fast again (after the 10 s dwell since the last accepted request).
    assert(settle(l, 30 * s, in(true, true, 29 * s)) == Speed::Slow);  // dwell: 28 -> 30 s is too soon
    assert(settle(l, 39 * s, in(true, true, 38 * s)) == Speed::Fast);

    // Engine stops (RPM 0 / OBD down / stale all arrive as engine_running = false): hold 45 s before Slowest.
    const std::uint64_t t0 = 40 * s;  // the last tick with the engine running is at 39 s
    assert(settle(l, t0, in(true, false, 39 * s)) == Speed::Fast);
    assert(settle(l, 39 * s + 44 * s, in(true, false, 80 * s)) != Speed::Slowest);  // 44 s off
    assert(settle(l, 39 * s + 45 * s, in(true, false, 80 * s)) == Speed::Slowest);  // 45 s off
    // A stop at a light never gets there: RPM comes back within the hold and nothing is requested.
    LinkSpeed light;
    assert(!light.tick(0, in(true, true)));
    for (std::uint64_t t = 1 * s; t <= 60 * s; t += 1 * s) {
        const bool running = (t / s) % 40 != 0 && (t / s) % 41 != 0;  // short gaps only
        const auto req = light.tick(t, in(true, running));
        if (req) {
            assert(req->speed != Speed::Slowest);
            light.on_result(t, true, actual_of(req->params));
        }
    }
    // Engine starts again from Slowest: the state follows at once (dwell permitting).
    assert(settle(l, 200 * s, in(true, true)) == Speed::Slow);
    assert(settle(l, 210 * s, in(true, true, 209 * s)) == Speed::Fast);
    // The phone drops: the state is forgotten, a new link starts from the phone's own values.
    assert(!l.tick(220 * s, in(false, true)));
    assert(l.applied() == Speed::None);
    assert(!l.tick(221 * s, in(true, true)));  // settle starts again
}

void check_engine_off_from_boot() {
    // Key on, engine never started: Slowest after the hold, counted from the link, not from boot.
    LinkSpeed l;
    assert(!l.tick(5 * s, in(true, false)));
    settle(l, 30 * s, in(true, false));  // the engine still counts as on for 45 s
    assert(l.applied() != Speed::Slowest);
    assert(settle(l, 5 * s + 45 * s, in(true, false)) == Speed::Slowest);
}

void check_refusals() {
    LinkSpeed l;
    assert(!l.tick(0, in(true, false)));
    // Slowest: the first candidate (latency 2, 18 s) is refused, the second (latency 0, 6 s) is tried at once.
    auto r = l.tick(45 * s, in(true, false));
    assert(r && r->speed == Speed::Slowest && r->attempt == 0 && r->params.latency == 2 && r->params.timeout_ms == 18000);
    assert(!l.on_result(46 * s, false, actual_of(slow_candidates[0])));
    r = l.tick(47 * s, in(true, false));
    assert(r && r->attempt == 1 && r->params.latency == 0 && r->params.timeout_ms == 6000);
    // The phone answers "success" but keeps its own values: that is a refusal too. Every candidate refused: wait 30 s.
    assert(!l.on_result(48 * s, true, Actual{30, 0, 720}));
    assert(!l.tick(49 * s, in(true, false)));
    assert(!l.tick(77 * s, in(true, false)));
    r = l.tick(78 * s, in(true, false));
    assert(r && r->speed == Speed::Slowest && r->attempt == 0);
    // No answer within 8 s counts as refused; a send error counts too.
    assert(!l.tick(80 * s, in(true, false)));
    r = l.tick(86 * s + 1, in(true, false));
    assert(r && r->attempt == 1);
    l.on_send_failed(87 * s);
    assert(!l.pending());
    assert(!l.tick(88 * s, in(true, false)));  // failed state: backing off
    // A result with no request outstanding changes nothing (an update the phone started itself).
    LinkSpeed idle;
    assert(!idle.on_result(1, true, Actual{30, 0, 720}) && idle.applied() == Speed::None);
}

void check_accepts_in_range() {
    LinkSpeed l;
    assert(!l.tick(0, in(true, true, 0)));
    const auto r = l.tick(10 * s, in(true, true, 9 * s));
    assert(r && r->speed == Speed::Fast);
    // iOS may pick anywhere in the requested range: 30 ms is accepted, 60 ms is not.
    assert(l.on_result(10 * s, true, Actual{30, 0, 6000}));
    LinkSpeed m;
    assert(!m.tick(0, in(true, true, 0)));
    assert(m.tick(10 * s, in(true, true, 9 * s)));
    assert(!m.on_result(10 * s, true, Actual{60, 0, 6000}));
}
} // namespace

int main() {
    check_apple_rules();
    check_states();
    check_engine_off_from_boot();
    check_refusals();
    check_accepts_in_range();
    std::cout << "link speed tests passed\n";
}
