// Host tests for the K1G navigation provider, glyph table, adapter and mock (mfd/k1g_nav.hpp, mfd/k1g_mock.hpp).
// The record layouts and the glyph codes are those of docs/research/v1-v2-integration/6-app-source.md.
#include "mfd/k1g_mock.hpp"
#include "mfd/pod_navigation.hpp"
#include <cassert>
#include <cstring>
#include <iostream>

namespace n = mfd::nav;
namespace k = mfd::k1g;
using mfd::Maneuver;
using S = mfd::NavState;

namespace {
using Tick = n::sim::Tick;

void send(n::K1gProvider &p, const Tick &t, std::uint64_t now) {
    const auto bytes = n::sim::build_tick(t, 1);
    assert(p.ingest_packet(bytes.data(), bytes.size(), now));
}
void beat(n::K1gProvider &p, std::uint64_t now) {
    const auto bytes = n::sim::build_heartbeat(80, 1);
    assert(p.ingest_packet(bytes.data(), bytes.size(), now));
}
Tick turn(std::uint8_t glyph, std::uint16_t dist, std::uint8_t unit = k::unit_metres) {
    Tick t;
    t.glyph = glyph;
    t.distance = dist;
    t.unit = unit;
    return t;
}
S state_of(const n::K1gProvider &p, std::uint64_t now) { return n::adapt(p.get(now)).snapshot.state; }

void check_glyph_table() {
    using K = n::GlyphKind;
    struct Row {
        std::uint8_t code;
        K kind;
        Maneuver m;
        std::uint8_t exit;
    };
    const Row rows[] = {
        {0x00, K::Arrival, Maneuver::Straight, 0}, {0x01, K::Arrival, Maneuver::Left, 0},
        {0x02, K::Arrival, Maneuver::Right, 0},    {0x03, K::Guidance, Maneuver::MergeLeft, 0},
        {0x04, K::Guidance, Maneuver::MergeRight, 0}, {0x05, K::Guidance, Maneuver::KeepRight, 0},
        {0x06, K::Guidance, Maneuver::KeepLeft, 0},   {0x09, K::Guidance, Maneuver::Straight, 0},
        {0x14, K::Guidance, Maneuver::Left, 0},       {0x15, K::Guidance, Maneuver::Right, 0},
        {0x16, K::Guidance, Maneuver::SharpLeft, 0},  {0x17, K::Guidance, Maneuver::SharpRight, 0},
        {0x18, K::Guidance, Maneuver::SlightLeft, 0}, {0x19, K::Guidance, Maneuver::SlightRight, 0},
        {0x1A, K::Guidance, Maneuver::UTurnClockwise, 0}, {0x1B, K::Guidance, Maneuver::Straight, 0},
        {0x1C, K::Rerouting, Maneuver::Unknown, 0},   {0x27, K::Guidance, Maneuver::ExitRight, 0},
        {0x28, K::Guidance, Maneuver::ExitLeft, 0},   {0x3D, K::Guidance, Maneuver::UTurnCounterClockwise, 0},
    };
    for (const auto &r : rows) {
        const auto g = n::glyph_meaning(r.code);
        assert(g.kind == r.kind && g.maneuver == r.m && g.exit_number == r.exit);
    }
    // Every other code is Unsupported with no maneuver, except the four roundabout ranges: 0x0A-0x13, 0x31-0x3A,
    // 0x46-0x4F and 0x50-0x59. That includes the codes the app never sends as guidance (0x1D-0x22, 0x3B, 0x3C, 0x40, 0x42,
    // 0x44), the ferry and rail-crossing glyphs (0x3E, 0x3F) and the hidden range from 0x5A.
    for (unsigned c = 0; c < 256; ++c) {
        bool listed = false;
        for (const auto &r : rows) listed = listed || r.code == c;
        const bool ring = (c >= 0x0A && c <= 0x13) || (c >= 0x31 && c <= 0x3A) || (c >= 0x46 && c <= 0x4F) ||
                          (c >= 0x50 && c <= 0x59);
        const auto g = n::glyph_meaning(static_cast<std::uint8_t>(c));
        if (listed || ring) {
            assert(g.kind != K::Unsupported);
        } else {
            assert(g.kind == K::Unsupported && g.maneuver == Maneuver::Unknown && g.exit_number == 0);
        }
    }
    for (std::uint8_t c : {0x1D, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x3B, 0x3C, 0x3E, 0x3F, 0x40, 0x42, 0x44, 0x5A, 0xFF, 0x07, 0x08})
        assert(n::glyph_meaning(c).kind == K::Unsupported);
}

void check_roundabout_exits_both_sides() {
    for (unsigned exit = 0; exit <= 19; ++exit) {
        const auto right_hand = n::glyph_meaning(n::sim::roundabout_glyph(exit, false));
        assert(right_hand.kind == n::GlyphKind::Guidance && right_hand.maneuver == Maneuver::RoundaboutCounterClockwise);
        assert(right_hand.exit_number == exit);
        const auto left_hand = n::glyph_meaning(n::sim::roundabout_glyph(exit, true));
        assert(left_hand.kind == n::GlyphKind::Guidance && left_hand.maneuver == Maneuver::RoundaboutClockwise);
        assert(left_hand.exit_number == exit);
    }
    // The codes themselves: right-hand traffic 0x0A+n (0-9), 0x50+(n-10); left-hand 0x31+n, 0x46+(n-10).
    assert(n::sim::roundabout_glyph(0, false) == 0x0A && n::sim::roundabout_glyph(9, false) == 0x13);
    assert(n::sim::roundabout_glyph(10, false) == 0x50 && n::sim::roundabout_glyph(19, false) == 0x59);
    assert(n::sim::roundabout_glyph(0, true) == 0x31 && n::sim::roundabout_glyph(9, true) == 0x3A);
    assert(n::sim::roundabout_glyph(10, true) == 0x46 && n::sim::roundabout_glyph(19, true) == 0x4F);
    // Through the provider: exit 12 reaches the snapshot, exit 0 gives no exit number.
    n::K1gProvider p;
    p.session_up(0);
    send(p, turn(n::sim::roundabout_glyph(12, false), 120), 100);
    auto a = n::adapt(p.get(100));
    assert(a.snapshot.state == S::Active && a.snapshot.maneuver == Maneuver::RoundaboutCounterClockwise);
    assert(a.snapshot.exit_number == 12);
    send(p, turn(n::sim::roundabout_glyph(0, true), 120), 200);
    a = n::adapt(p.get(200));
    assert(a.snapshot.maneuver == Maneuver::RoundaboutClockwise && !a.snapshot.exit_number);
}

void check_units_and_distance() {
    assert(n::app_unit_of(k::unit_km_tenths) == n::AppUnit::KmTenths);
    assert(n::app_unit_of(k::unit_mi_tenths) == n::AppUnit::MilesTenths);
    assert(n::app_unit_of(k::unit_metres) == n::AppUnit::Metres);
    assert(n::app_unit_of(k::unit_feet) == n::AppUnit::Feet);
    assert(n::app_unit_of(0x01) == n::AppUnit::Unknown && n::app_unit_of(0x40) == n::AppUnit::Unknown);
    assert(*n::to_metres({950, n::AppUnit::Metres}) == 950);
    assert(*n::to_metres({12, n::AppUnit::KmTenths}) == 1200);
    assert(*n::to_metres({10, n::AppUnit::MilesTenths}) == 1609);  // 1.0 mi
    assert(*n::to_metres({492, n::AppUnit::Feet}) == 150);
    assert(!n::to_metres({5, n::AppUnit::Unknown}));
    assert(*n::to_metres({65535, n::AppUnit::MilesTenths}) == 10546836);  // 16-bit counts stay in range
    // The app's own unit decides the text; it matches the pod path's text for the same count and unit.
    using mfd::pod::AppUnit;
    const struct {
        n::AppUnit mine;
        AppUnit pod;
        std::uint16_t counts[6];
    } cases[] = {{n::AppUnit::Metres, AppUnit::Metres, {0, 7, 950, 999, 1200, 65535}},
                 {n::AppUnit::KmTenths, AppUnit::KmTenths, {0, 7, 12, 999, 1000, 1234}},
                 {n::AppUnit::MilesTenths, AppUnit::MilesTenths, {0, 4, 10, 999, 1000, 1234}},
                 {n::AppUnit::Feet, AppUnit::Feet, {0, 9, 10, 459, 492, 1000}}};
    for (const auto &c : cases)
        for (auto count : c.counts)
            assert(n::app_distance_text({count, c.mine}) == mfd::pod::app_distance_text({count, c.pod}));
    assert(n::app_distance_text({4, n::AppUnit::MilesTenths}) == "0.4 mi");
    assert(n::app_distance_text({492, n::AppUnit::Feet}) == "490 ft");
    assert(n::app_distance_text({1, n::AppUnit::Unknown}).empty());
    // Units end to end: the face sees the unit the app used, and the metres derived from it.
    for (auto u : {k::unit_km_tenths, k::unit_mi_tenths, k::unit_metres, k::unit_feet}) {
        n::K1gProvider p;
        p.session_up(0);
        send(p, turn(0x15, 100, u), 10);
        const auto a = n::adapt(p.get(10));
        assert(a.snapshot.state == S::Active && a.extras.distance.count == 100);
        assert(a.extras.distance.unit == n::app_unit_of(u));
        assert(a.extras.imperial == (u == k::unit_mi_tenths || u == k::unit_feet));
        assert(a.snapshot.distance_m == *n::to_metres(a.extras.distance));
    }
    // An unknown unit is not published.
    n::K1gProvider p;
    p.session_up(0);
    send(p, turn(0x15, 100, 0x40), 10);
    assert(state_of(p, 10) == S::Unavailable && p.unsupported_sets() == 1);
}

void check_completeness_rule() {
    n::K1gProvider p;
    p.session_up(0);
    Tick t = turn(0x15, 300);
    t.omit_unit = true;
    send(p, t, 100);
    assert(state_of(p, 100) == S::Unavailable && p.incomplete_sets() == 1 && p.get(100).sequence == 0);
    t = turn(0x15, 300);
    t.omit_distance = true;
    send(p, t, 200);
    assert(state_of(p, 200) == S::Unavailable && p.incomplete_sets() == 2);
    t = turn(0x15, 300);
    t.omit_glyph = true;
    send(p, t, 300);
    assert(state_of(p, 300) == S::Unavailable && p.incomplete_sets() == 3);
    // Records from different packets do not combine: a glyph in one packet and a distance and unit in the next is not a step.
    {
        n::K1gProvider q;
        q.session_up(0);
        Tick a = turn(0x15, 300);
        a.omit_distance = a.omit_unit = true;
        Tick b = turn(0x15, 300);
        b.omit_glyph = true;
        send(q, a, 100);
        send(q, b, 200);
        assert(state_of(q, 200) == S::Unavailable && q.get(200).sequence == 0);
    }
    send(p, turn(0x15, 300), 400);
    const auto st = p.get(400);
    assert(st.availability == n::Availability::Fresh && st.sequence == 1 && st.guidance->glyph == 0x15);
    // An incomplete set after a good one drops the step at once rather than keeping the old one on show.
    t = turn(0x14, 250);
    t.omit_unit = true;
    send(p, t, 1400);
    assert(state_of(p, 1400) == S::Unavailable);
    assert(p.get(1400).availability == n::Availability::Missing && !p.get(1400).idle);
    // A packet with no guidance records and no segments are not guidance either.
    const auto bare = n::sim::build_bare(2);
    assert(p.ingest_packet(bare.data(), bare.size(), 1500));
    assert(p.get(1500).sequence == 1);
}

void check_unknown_glyph() {
    n::K1gProvider p;
    p.session_up(0);
    for (std::uint8_t g : {0x3C, 0x42, 0x44, 0x3E, 0x3F, 0x5A, 0xFF, 0x20}) {
        send(p, turn(g, 300), 100);
        const auto a = n::adapt(p.get(100));
        assert(a.snapshot.state == S::Unavailable && a.snapshot.maneuver == Maneuver::Unknown);
        assert(!a.snapshot.distance_m && !a.extras.fresh);
    }
    assert(p.unsupported_sets() == 8);
    // The packets keep arriving, so the route is not "idle": the face keeps its Status headline, not a no-route reading.
    send(p, turn(0x3C, 300), 4000);
    assert(!p.get(4000).idle && state_of(p, 4000) == S::Unavailable);
    // An unknown glyph in the look-ahead slot gives no "then", and the step stays published.
    Tick t = turn(0x15, 300);
    t.then_glyph = 0x3C;
    t.then_distance = 50;
    send(p, t, 5000);
    const auto a = n::adapt(p.get(5000));
    assert(a.snapshot.state == S::Active && !a.extras.then);
}

void check_then_and_extras() {
    n::K1gProvider p;
    p.session_up(0);
    Tick t = turn(0x15, 250);
    t.then_glyph = 0x14;
    t.then_distance = 80;
    t.total = 125;
    t.total_unit = k::unit_km_tenths;
    t.eta = k::ClockHm{18, 32};
    t.time_left = k::Duration{0, 1, 5};
    t.next_stop = "12 min to Home";
    send(p, t, 50);
    const auto st = p.get(50);
    const auto a = n::adapt(st);
    assert(a.snapshot.state == S::Active && a.snapshot.maneuver == Maneuver::Right && *a.snapshot.distance_m == 250);
    assert(a.extras.fresh && a.extras.then == Maneuver::Left && a.extras.then_exit == 0);
    assert(st.guidance->then->distance && st.guidance->then->distance->count == 80);
    assert(a.extras.remaining_m == 12500 && a.extras.remaining.count == 125 &&
           a.extras.remaining.unit == n::AppUnit::KmTenths);
    assert(a.extras.eta == (k::ClockHm{18, 32}) && a.extras.time_left == (k::Duration{0, 1, 5}));
    assert(a.extras.has_next_stop && std::strcmp(st.guidance->next_stop->text.data(), "12 min to Home") == 0);
    assert(!a.extras.distance_missing && !a.extras.imperial);
    // The next tick without the optional records clears them: nothing is carried over from an earlier set.
    send(p, turn(0x15, 240), 1050);
    const auto b = n::adapt(p.get(1050));
    assert(!b.extras.then && b.extras.remaining_m == 0 && !b.extras.eta && !b.extras.time_left && !b.extras.has_next_stop);
    // A look-ahead that is a roundabout keeps its exit; the hidden slot (0xFF) is no look-ahead.
    t = turn(0x15, 250);
    t.then_glyph = n::sim::roundabout_glyph(3, false);
    send(p, t, 2050);
    const auto c = n::adapt(p.get(2050));
    assert(c.extras.then == Maneuver::RoundaboutCounterClockwise && c.extras.then_exit == 3);
    send(p, turn(0x15, 250), 3050);
    assert(!n::adapt(p.get(3050)).extras.then);
}

void check_proximity() {
    // The step edges, from the distance in metres.
    const std::uint32_t m[] = {0, 10, 11, 30, 31, 50, 51, 70, 71, 90, 91, 400, 100000};
    const std::uint8_t want[] = {5, 5, 4, 4, 3, 3, 2, 2, 1, 1, 0, 0, 0};
    for (std::size_t i = 0; i < sizeof m / sizeof m[0]; ++i) assert(n::proximity_from(m[i]) == want[i]);
    // Computed from the distance in metres whatever the unit: 300 ft is 91 m (far), 250 ft is 76 m (step 1).
    n::K1gProvider p;
    p.session_up(0);
    send(p, turn(0x15, 300, k::unit_feet), 10);
    assert(n::adapt(p.get(10)).extras.proximity == 0);
    send(p, turn(0x15, 250, k::unit_feet), 20);
    assert(n::adapt(p.get(20)).extras.proximity == 1);
    send(p, turn(0x15, 40), 30);
    assert(n::adapt(p.get(30)).extras.proximity == 3);
    send(p, turn(0x15, 0), 40);
    assert(n::adapt(p.get(40)).extras.proximity == 5);
}

void check_rerouting_and_arrival() {
    n::K1gProvider p;
    p.session_up(0);
    send(p, turn(0x15, 300), 100);
    send(p, turn(0x1C, 300), 1100);  // rerouting keeps the old route's distance
    auto a = n::adapt(p.get(1100));
    assert(a.snapshot.state == S::Rerouting && a.snapshot.maneuver == Maneuver::Unknown && !a.snapshot.distance_m);
    assert(p.get(1100).guidance->rerouting);
    send(p, turn(0x14, 800), 2100);
    assert(state_of(p, 2100) == S::Active);
    // Arrival codes at distance 0.
    for (std::uint8_t g : {0x00, 0x01, 0x02}) {
        send(p, turn(g, 0), 3000);
        a = n::adapt(p.get(3000));
        assert(a.snapshot.state == S::Arrived && !a.snapshot.distance_m);
    }
    // The same codes far from the destination are guidance toward it, not an arrival.
    send(p, turn(0x01, 300), 4000);
    a = n::adapt(p.get(4000));
    assert(a.snapshot.state == S::Active && a.snapshot.maneuver == Maneuver::Left && *a.snapshot.distance_m == 300);
    send(p, turn(0x00, 300), 4100);
    assert(n::adapt(p.get(4100)).snapshot.maneuver == Maneuver::Straight);
    // About 4 s after arrival the guidance stops while the heartbeat continues: arrived, then Idle after the idle time.
    send(p, turn(0x00, 0), 5000);
    for (std::uint64_t t = 6000; t <= 9000; t += 1000) beat(p, t);
    assert(state_of(p, 5000 + n::K1gProvider::guidance_idle_ms - 1) == S::Arrived);
    assert(state_of(p, 5000 + n::K1gProvider::guidance_idle_ms) == S::Idle);
}

void check_idle_versus_stale_timing() {
    constexpr auto idle_ms = n::K1gProvider::guidance_idle_ms;
    constexpr auto link_ms = n::K1gProvider::link_timeout_ms;
    static_assert(idle_ms == 3000 && link_ms == 5000, "the timing constants");
    n::K1gProvider p;
    // No session: link down, nothing known.
    auto st = p.get(0);
    assert(!st.session_up && !st.link_up && st.availability == n::Availability::Missing);
    assert(state_of(p, 0) == S::Disconnected);
    p.session_up(1000);
    // Session just up, no guidance yet: Unavailable (the link-return gap), then Idle once guidance has been absent for 3 s.
    assert(state_of(p, 1000) == S::Unavailable && state_of(p, 1000 + idle_ms - 1) == S::Unavailable);
    beat(p, 2000);
    beat(p, 3000);
    assert(state_of(p, 1000 + idle_ms) == S::Idle);
    assert(p.get(1000 + idle_ms).idle && p.get(1000 + idle_ms).link_up);
    // Guidance arrives and is Fresh for just under 3 s, then the route is Idle while packets continue.
    send(p, turn(0x15, 500), 4000);
    assert(state_of(p, 4000) == S::Active && state_of(p, 4000 + idle_ms - 1) == S::Active);
    beat(p, 5000);
    beat(p, 6000);
    assert(state_of(p, 4000 + idle_ms) == S::Idle);
    assert(!p.get(4000 + idle_ms).guidance && p.get(4000 + idle_ms).availability == n::Availability::Missing);
    // Guidance resumes: Active again.
    send(p, turn(0x15, 400), 7000);
    assert(state_of(p, 7000) == S::Active);
    // No packet of any kind: Active while the step is fresh, then Stale (never Idle: the heartbeat that would show a live
    // session without a route is missing). The link itself is lost at 5 s.
    assert(state_of(p, 7000 + idle_ms - 1) == S::Active);
    st = p.get(7000 + idle_ms);
    assert(st.link_up && st.availability == n::Availability::Stale && !st.idle && !st.guidance);
    assert(state_of(p, 7000 + idle_ms) == S::Stale && state_of(p, 7000 + link_ms - 1) == S::Stale);
    st = p.get(7000 + link_ms);
    assert(st.session_up && !st.link_up && st.availability == n::Availability::Stale && !st.guidance);
    assert(state_of(p, 7000 + link_ms) == S::Stale);
    // The first packet after the gap is a heartbeat: not Idle at once, the idle timer restarts with the link.
    beat(p, 20000);
    assert(state_of(p, 20000) == S::Unavailable && state_of(p, 20000 + idle_ms - 1) == S::Unavailable);
    beat(p, 21000);
    beat(p, 22000);
    beat(p, 23000);
    assert(state_of(p, 20000 + idle_ms) == S::Idle);
    send(p, turn(0x15, 300), 20500);
    assert(state_of(p, 20500) == S::Active);
    // A stale session with no guidance seen on it is "Missing", not "Stale", though the adapter still says Stale.
    n::K1gProvider q;
    q.session_up(0);
    st = q.get(link_ms);
    assert(!st.link_up && st.availability == n::Availability::Missing && state_of(q, link_ms) == S::Stale);
    // Session down is Disconnected, and a new session starts clean with a new id.
    p.session_down(30000);
    assert(state_of(p, 30000) == S::Disconnected && !p.get(30000).guidance);
    const auto old_session = p.get(30000).session;
    p.session_up(31000);
    assert(p.get(31000).session == old_session + 1 && state_of(p, 31000) == S::Unavailable && p.get(31000).sequence == 0);
    // Packets before a session is up are not navigation: they change nothing.
    n::K1gProvider r;
    const auto tick = n::sim::build_tick(turn(0x15, 100), 1);
    assert(r.ingest_packet(tick.data(), tick.size(), 10) && !r.get(10).session_up && state_of(r, 10) == S::Disconnected);
    r.session_up(20);
    assert(state_of(r, 20) == S::Unavailable);
    // A time that goes backwards is read as the latest time seen: no underflow, no false staleness.
    n::K1gProvider u;
    u.session_up(5000);
    send(u, turn(0x15, 100), 6000);
    assert(state_of(u, 5500) == S::Active);
}

void check_not_a_k1g_packet() {
    n::K1gProvider p;
    p.session_up(0);
    const std::uint8_t junk[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    assert(!p.ingest_packet(junk, sizeof junk, 100));
    assert(!p.ingest_packet(nullptr, 20, 100));
    assert(!p.ingest_packet(junk, 3, 100));
    // Nothing counted as a packet: after link_timeout_ms from the session start the link is lost.
    assert(state_of(p, n::K1gProvider::link_timeout_ms) == S::Stale);
    // A tick cut inside its distance record keeps only the records before it: a glyph with no distance and unit is not a step.
    auto tick = n::sim::build_tick(turn(0x15, 100), 1);
    tick.resize(k::header_size + 5 + 5 + 3);  // 02 and 03 whole, 04 cut short
    assert(p.ingest_packet(tick.data(), tick.size(), 200));
    assert(p.incomplete_sets() == 1 && state_of(p, 200) == S::Unavailable);
}

void check_status_records() {
    n::K1gProvider p;
    // The clock record arrives in the connect burst, before the session is up, and is kept.
    const auto clock = n::sim::build_clock(14, 51, 52);
    assert(p.ingest_packet(clock.data(), clock.size(), 1000));
    assert(p.status().clock && *p.status().clock == (k::ClockHms{14, 51, 52}));
    assert(*p.phone_seconds_of_day(1000) == 14 * 3600 + 51 * 60 + 52);
    assert(*p.phone_seconds_of_day(11000) == 14 * 3600 + 52 * 60 + 2);  // ten seconds later
    // It wraps at midnight.
    const auto late = n::sim::build_clock(23, 59, 59);
    p.ingest_packet(late.data(), late.size(), 2000);
    assert(*p.phone_seconds_of_day(4000) == 1);
    assert(!p.phone_battery_percent());
    const auto hb = n::sim::build_heartbeat(62, 2, true);
    p.ingest_packet(hb.data(), hb.size(), 3000);
    assert(p.phone_battery_percent() == 62 && p.status().charging == true);
    n::K1gProvider none;
    assert(!none.phone_seconds_of_day(0));
}

void check_mock_provider() {
    n::MockProvider m;
    // Before the first step: link down, Missing.
    auto st = m.get(0);
    assert(!st.link_up && st.availability == n::Availability::Missing && !st.guidance);
    assert(n::adapt(st).snapshot.state == S::Disconnected);
    m.at(1000, n::mock::missing()).at(2000, n::mock::fresh(n::mock::step(Maneuver::Right, 400))).at(500, n::mock::idle());
    assert(n::adapt(m.get(499)).snapshot.state == S::Disconnected);
    assert(n::adapt(m.get(500)).snapshot.state == S::Idle);  // steps are ordered by time, not by insertion
    assert(n::adapt(m.get(1000)).snapshot.state == S::Unavailable);
    const auto a = n::adapt(m.get(2500));
    assert(a.snapshot.state == S::Active && a.snapshot.maneuver == Maneuver::Right && *a.snapshot.distance_m == 400);
    assert(a.extras.proximity == 0 && a.extras.distance.unit == n::AppUnit::Metres);
    m.at(3000, n::mock::session_lost_silent());
    st = m.get(3000);
    assert(st.availability == n::Availability::Stale && n::adapt(st).snapshot.state == S::Stale);
    m.at(4000, n::mock::rerouting()).at(5000, n::mock::arrived()).at(6000, n::mock::link_down());
    assert(n::adapt(m.get(4000)).snapshot.state == S::Rerouting);
    assert(n::adapt(m.get(5000)).snapshot.state == S::Arrived);
    assert(n::adapt(m.get(6000)).snapshot.state == S::Disconnected);
    const n::NavProvider &base = m;  // usable through the provider interface
    assert(n::adapt(base.get(2500)).snapshot.state == S::Active);
    m.clear();
    assert(n::adapt(m.get(2500)).snapshot.state == S::Disconnected);
}

void check_snapshot_fields() {
    n::K1gProvider p;
    p.session_up(0);
    p.session_down(1);
    p.session_up(2);
    send(p, turn(0x14, 700), 100);
    const auto a = n::adapt(p.get(100));
    assert(a.snapshot.session_id == 2 && a.snapshot.sequence == 1 && a.snapshot.received_ms == 100);
    send(p, turn(0x14, 650), 1100);
    assert(n::adapt(p.get(1100)).snapshot.sequence == 2 && n::adapt(p.get(1100)).snapshot.received_ms == 1100);
}
}  // namespace

int main() {
    check_glyph_table();
    check_roundabout_exits_both_sides();
    check_units_and_distance();
    check_completeness_rule();
    check_unknown_glyph();
    check_then_and_extras();
    check_proximity();
    check_rerouting_and_arrival();
    check_idle_versus_stale_timing();
    check_not_a_k1g_packet();
    check_status_records();
    check_mock_provider();
    check_snapshot_fields();
    std::cout << "k1g navigation tests passed\n";
}
