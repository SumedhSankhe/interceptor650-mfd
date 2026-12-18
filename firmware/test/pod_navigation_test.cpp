#include "mfd/application.hpp"
#include "mfd/display_format.hpp"
#include "mfd/pod_navigation.hpp"
#include "../waveshare/main/pod_frame.h"
#include <array>
#include <cassert>
#include <iostream>

using namespace mfd;

namespace {
using PodFrame = std::array<std::uint8_t, pod::frame_size>;

PodFrame with_crc(PodFrame frame) {
    const auto crc = pod::crc16(frame.data(), pod::payload_size);
    frame[18] = static_cast<std::uint8_t>(crc >> 8);
    frame[19] = static_cast<std::uint8_t>(crc);
    return frame;
}

// Payload bytes 0-13 of the first navigation frame captured from the official app on 2026-12-02 (stationary,
// depart icon); bytes 14-17 were zero. The CRC is recomputed, which also checks crc16 against the captured frames'
// rule (every captured frame verified with it).
const PodFrame captured_depart =
    with_crc({0x10, 0x45, 0x3C, 0x00, 0x00, 0x01, 0x40, 0x15, 0x00, 0x00, 0x12, 0x00, 0xC8, 0x01});

// CRC-16/CCITT-FALSE check value for "123456789".
void check_crc() {
    const std::uint8_t text[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    assert(pod::crc16(text, sizeof text) == 0x29B1);
    assert(pod::frame_valid(captured_depart.data(), captured_depart.size()));
    auto bad = captured_depart;
    bad[19] ^= 1;
    assert(!pod::frame_valid(bad.data(), bad.size()));
    bad = captured_depart;
    bad[3] ^= 0x80;  // payload corruption
    assert(!pod::frame_valid(bad.data(), bad.size()));
    assert(!pod::frame_valid(captured_depart.data(), 19));
    assert(!pod::frame_valid(nullptr, 20));
}

void check_split() {
    const auto f = pod::split_navigation(captured_depart.data(), captured_depart.size());
    assert(f && f->b1 == 0x45 && f->icon == 0x3C && f->distance == 0 && f->unit == 1 && f->b6 == 0x40);
    assert(f->next_icon == 0x15 && f->b8_9 == 0 && f->b10 == 0x12);
    assert((f->bottom == std::array<std::uint8_t, 3>{0x00, 0xC8, 0x01}));

    // Other CRC-valid frames (set time, resume) are not navigation.
    const auto time = with_crc({0x50, 0x89, 0x34});
    assert(!pod::split_navigation(time.data(), time.size()));
    const auto resume = with_crc({0x21, 0x00});
    assert(!pod::split_navigation(resume.data(), resume.size()));
}

// Test-only meanings, to exercise the active path. They are NOT protocol facts.
constexpr pod::IconMeaning test_icons[] = {
    {0xA1, Maneuver::Right, 0},
    {0xA2, Maneuver::Roundabout, 3},
    {0xA3, Maneuver::Unknown, 0},   // invalid entry: must never yield active guidance
    {0xA4, Maneuver::Left, 2},      // invalid entry: an exit on a non-roundabout
};
constexpr pod::UnitMeaning test_units[] = {{0x07, 1000, 1}, {0x08, 100000, 1}, {0x09, 0, 1}};
constexpr pod::Interpretation test_meaning{test_icons, 4, test_units, 3};

PodFrame nav(std::uint8_t icon, std::uint16_t distance, std::uint8_t unit) {
    return with_crc({0x10, 0x45, icon, static_cast<std::uint8_t>(distance >> 8), static_cast<std::uint8_t>(distance),
                     unit, 0x40, 0x15, 0x00, 0x00, 0x12, 0x00, 0xC8, 0x01});
}

std::optional<NavigationSnapshot> decode(const std::optional<pod::V1Frame> &v1) {
    assert(v1);
    return decode_navigation(v1->data(), v1->size());
}

void check_community_table() {
    pod::Translator t;  // the default: the community-documented table
    t.begin(7);
    auto one = [&](std::uint8_t icon, std::uint16_t distance, std::uint8_t unit) {
        const auto frame = nav(icon, distance, unit);
        return decode(t.translate(frame.data(), frame.size()));
    };

    // The owner's captured frame: depart, 0 m.
    auto s = decode(t.translate(captured_depart.data(), captured_depart.size()));
    assert(s && s->state == NavState::Active && s->maneuver == Maneuver::Straight && s->distance_m == 0u);
    assert(s->session_id == 7 && s->sequence == 1);

    s = one(0x14, 400, 1);
    assert(s && s->state == NavState::Active && s->maneuver == Maneuver::Left && s->distance_m == 400u);
    s = one(0x15, 120, 1);
    assert(s && s->maneuver == Maneuver::Right && s->distance_m == 120u);
    s = one(0x17, 50, 1);  // sharp right
    assert(s && s->state == NavState::Active && s->maneuver == Maneuver::SharpRight && s->distance_m == 50u);
    s = one(0x16, 50, 1);  // sharp left
    assert(s && s->maneuver == Maneuver::SharpLeft);
    s = one(0x03, 50, 1);  // merge right
    assert(s && s->maneuver == Maneuver::MergeRight);
    s = one(0x04, 50, 1);  // merge left
    assert(s && s->maneuver == Maneuver::MergeLeft);
    s = one(0x07, 50, 1);  // off-ramp right
    assert(s && s->maneuver == Maneuver::ExitRight);
    s = one(0x08, 50, 1);  // off-ramp left
    assert(s && s->maneuver == Maneuver::ExitLeft);
    s = one(0x2D, 50, 1);  // off-ramp slight right
    assert(s && s->maneuver == Maneuver::ExitRight);
    s = one(0x2E, 50, 1);  // off-ramp slight left
    assert(s && s->maneuver == Maneuver::ExitLeft);
    s = one(0x18, 50, 1);
    assert(s && s->maneuver == Maneuver::SlightLeft);
    s = one(0x27, 50, 1);
    assert(s && s->maneuver == Maneuver::KeepRight);
    s = one(0x3D, 50, 1);
    assert(s && s->maneuver == Maneuver::UTurnCounterClockwise && s->distance_m == 50u);
    s = one(0x1A, 50, 1);
    assert(s && s->maneuver == Maneuver::UTurnClockwise);

    // Roundabouts: base without exit, right-hand and left-hand exit codes.
    s = one(0x0A, 80, 1);
    assert(s && s->state == NavState::Active && s->maneuver == Maneuver::RoundaboutClockwise && !s->exit_number);
    s = one(0x31, 80, 1);
    assert(s && s->maneuver == Maneuver::RoundaboutCounterClockwise && !s->exit_number);
    s = one(0x34, 80, 1);
    assert(s && s->maneuver == Maneuver::RoundaboutCounterClockwise && s->exit_number == 3);
    s = one(0x0B, 80, 1);
    assert(s && s->maneuver == Maneuver::RoundaboutClockwise && s->exit_number == 1);
    s = one(0x13, 80, 1);
    assert(s && s->maneuver == Maneuver::RoundaboutClockwise && s->exit_number == 9);
    s = one(0x32, 80, 1);
    assert(s && s->maneuver == Maneuver::RoundaboutCounterClockwise && s->exit_number == 1);
    s = one(0x3A, 80, 1);
    assert(s && s->maneuver == Maneuver::RoundaboutCounterClockwise && s->exit_number == 9);

    // Units: km x 10, mi x 10, feet.
    s = one(0x14, 229, 2);
    assert(s && s->distance_m == 22900u);
    s = one(0x14, 5, 3);  // 0.5 mi
    assert(s && s->distance_m == 805u);
    s = one(0x14, 100, 4);  // 100 ft
    assert(s && s->distance_m == 30u);

    // Rerouting and arrival carry no arrow or distance.
    s = one(0x1C, 0, 1);
    assert(s && s->state == NavState::Rerouting && s->maneuver == Maneuver::Unknown && !s->distance_m);
    s = one(0x00, 0, 1);
    assert(s && s->state == NavState::Arrived && !s->distance_m);
    s = one(0x00, 150, 1);  // destination still ahead
    assert(s && s->state == NavState::Active && s->maneuver == Maneuver::Straight && s->distance_m == 150u);
    s = one(0x02, 30, 1);
    assert(s && s->state == NavState::Active && s->maneuver == Maneuver::Right);

    // Not in the table, or an unknown unit: unavailable, never straight.
    // (0x42 and 0x44 are phone warnings since gen3: they change nothing; see check_extras.)
    for (const std::uint8_t icon : {0x3E, 0x3F, 0xFF, 0x23, 0x3B, 0x45}) {
        s = one(icon, 400, 1);
        assert(s && s->state == NavState::Unavailable && s->maneuver == Maneuver::Unknown && !s->distance_m);
    }
    s = one(0x14, 400, 5);
    assert(s && s->state == NavState::Unavailable && !s->distance_m);

    // Every table entry is well formed.
    for (const auto &m : pod::community_icons) {
        if (m.kind == pod::IconKind::Rerouting) continue;
        assert(m.maneuver != Maneuver::Unknown);
        assert(m.exit_number == 0 || is_roundabout(m.maneuver));
    }
}

void check_translation() {
    pod::Translator t(test_meaning);
    // Closed until a link begins.
    assert(!t.translate(captured_depart.data(), captured_depart.size()));
    t.begin(3);

    auto frame = nav(0xA1, 400, 0x07);
    auto s = decode(t.translate(frame.data(), frame.size()));
    assert(s && s->state == NavState::Active && s->maneuver == Maneuver::Right && s->distance_m == 400u);
    assert(!s->exit_number && s->sequence == 1);

    frame = nav(0xA1, 12, 0x08);  // 100 m per count
    s = decode(t.translate(frame.data(), frame.size()));
    assert(s && s->state == NavState::Active && s->distance_m == 1200u && s->sequence == 2);

    frame = nav(0xA2, 50, 0x07);
    s = decode(t.translate(frame.data(), frame.size()));
    assert(s && s->state == NavState::Active && s->maneuver == Maneuver::Roundabout && s->exit_number == 3);

    // Unknown icon, unknown unit, zero scale, invalid entries: unavailable, never straight.
    for (const auto &f : {nav(0x09, 400, 0x07), nav(0xA1, 400, 0x01), nav(0xA1, 400, 0x09), nav(0xA3, 400, 0x07),
                          nav(0xA4, 400, 0x07)}) {
        s = decode(t.translate(f.data(), f.size()));
        assert(s && s->state == NavState::Unavailable && s->maneuver == Maneuver::Unknown && !s->distance_m);
    }

    // A bad CRC or a non-navigation frame produces nothing and does not use a sequence number.
    const auto before = t.sequence();
    auto bad = nav(0xA1, 400, 0x07);
    bad[19] ^= 0xFF;
    assert(!t.translate(bad.data(), bad.size()));
    const auto time = with_crc({0x50, 0x89, 0x34});
    assert(!t.translate(time.data(), time.size()));
    assert(t.sequence() == before);

    t.end();
    assert(!t.translate(frame.data(), frame.size()));
}

// End to end through the application, as the pod image wires it: link up with EveryState freshness, the session
// id is the application's phone generation, frames every ~1.3 s.
void check_application() {
    Application app(0);
    pod::Translator t(test_meaning);
    auto feed = [&](const PodFrame &frame, std::uint64_t link, std::uint64_t now) {
        const auto v1 = t.translate(frame.data(), frame.size());
        if (!v1) return false;
        NavigationEvent event{*v1, v1->size(), link};
        return app.ingest(event, now);
    };
    auto state_at = [&](std::uint64_t now) {
        app.tick(now);
        app.publish();
        return app.latest().navigation;
    };

    assert(state_at(0).state == NavState::Disconnected);
    auto link = app.set_phone(true, 0, NavFreshness::EveryState);
    t.begin(static_cast<std::uint32_t>(link));
    assert(state_at(10).state == NavState::Unavailable);  // linked, nothing received

    const auto right = nav(0xA1, 400, 0x07);
    assert(feed(right, link, 100));
    auto n = state_at(100);
    assert(n.state == NavState::Active && n.maneuver == Maneuver::Right && n.distance_m == 400u);
    assert(feed(right, link, 1400));
    assert(state_at(4399).state == NavState::Active);
    n = state_at(4400);  // 3000 ms after the last frame
    assert(n.state == NavState::Stale && n.maneuver == Maneuver::Unknown && !n.distance_m);
    assert(feed(right, link, 5000));  // frames resume
    assert(state_at(5000).state == NavState::Active);

    // Unavailable also expires on silence with this policy.
    const auto unknown = nav(0x3C, 0, 0x01);
    assert(feed(unknown, link, 6000));
    assert(state_at(8999).state == NavState::Unavailable);
    assert(state_at(9000).state == NavState::Stale);

    // Disconnect clears guidance at once; a new link gets a new session and sequence.
    assert(feed(right, link, 9100));
    app.set_phone(false, 9200);
    t.end();
    assert(state_at(9200).state == NavState::Disconnected);
    assert(!feed(right, link, 9300));
    link = app.set_phone(true, 9400, NavFreshness::EveryState);
    t.begin(static_cast<std::uint32_t>(link));
    assert(feed(right, link, 9500) && state_at(9500).state == NavState::Active);

    // A frame tagged with an older link is refused.
    assert(!feed(right, link - 1, 9600));
}

// The C helpers the pod image uses (pod_frame.h): the same CRC, and the set-time hour byte.
void check_pod_frame_h() {
    assert(pod_crc16(captured_depart.data(), pod::payload_size) == pod::crc16(captured_depart.data(), pod::payload_size));
    assert(pod_frame_valid(captured_depart.data(), captured_depart.size()));
    unsigned h = 99;
    // Captured: 0x89 9 PM, 0x8B 11 PM, 0x4C 12 AM (midnight).
    assert(pod_time_hour24(0x89, &h) && h == 21);
    assert(pod_time_hour24(0x8B, &h) && h == 23);
    assert(pod_time_hour24(0x4C, &h) && h == 0);
    // Not yet captured, follows the same layout: 1 AM, 11 AM, 12 PM.
    assert(pod_time_hour24(0x41, &h) && h == 1);
    assert(pod_time_hour24(0x4B, &h) && h == 11);
    assert(pod_time_hour24(0x8C, &h) && h == 12);
    // Refused: no half code, both, hour 0 or above 12.
    for (const std::uint8_t bad : {0x0C, 0xCC, 0x40, 0x80, 0x4D, 0x8D, 0x7F})
        assert(!pod_time_hour24(bad, &h));
}

// Default freshness is unchanged: only active guidance expires.
void check_default_freshness() {
    Navigation nav;
    nav.connect();
    const std::array<std::uint8_t, navigation_frame_size> unavailable = {1, 4, 0, 0, 9, 0, 0, 0, 1};
    assert(nav.ingest(unavailable.data(), unavailable.size(), 0));
    assert(nav.get(100000).state == NavState::Unavailable);
}
} // namespace

// Gen3 extras, from frames of the 2026-12-03 ride (docs/verification/phone/tripper-pod.md).
void check_extras() {
    // 21:03:37: right at 40 m, b6 0x20, then right (0x15), bottom 00 6A 02 = 106 x 100 m.
    const auto near = with_crc({0x10, 0x45, 0x15, 0x00, 0x28, 0x01, 0x20, 0x15, 0x00, 0x00, 0x12, 0x00, 0x6A, 0x02});
    const auto e = pod::extras_from(*pod::split_navigation(near.data(), near.size()));
    assert(e.then && *e.then == Maneuver::Right && e.then_exit == 0);
    assert(e.proximity == 3 && e.remaining_m && *e.remaining_m == 10600);
    assert(!e.distance_missing && !e.imperial && e.warning == pod::PhoneWarning::None);
    // Far (b6 0x50/0x60), no next icon (0xFF).
    const auto far = with_crc({0x10, 0x45, 0x14, 0x02, 0xBC, 0x01, 0x50, 0xFF, 0x00, 0x00, 0x11, 0x00, 0x5A, 0x02});
    const auto f = pod::extras_from(*pod::split_navigation(far.data(), far.size()));
    assert(!f.then && f.proximity == 0 && *f.remaining_m == 9000);
    // Steps 0x00..0x40 map to 1..5.
    for (unsigned step = 0; step <= 4; ++step) {
        auto frame = near;
        frame[6] = static_cast<std::uint8_t>(step << 4);
        frame = with_crc(frame);
        assert(pod::extras_from(*pod::split_navigation(frame.data(), frame.size())).proximity == step + 1);
    }
    // Roundabout exit 1 as the next maneuver (0x32).
    auto ra = near;
    ra[7] = 0x32;
    ra = with_crc(ra);
    const auto r = pod::extras_from(*pod::split_navigation(ra.data(), ra.size()));
    assert(r.then && *r.then == Maneuver::RoundaboutCounterClockwise && r.then_exit == 1);
    // Depart after a reroute: distance 0xFFF6 is "none".
    const auto depart = with_crc({0x10, 0x45, 0x3C, 0xFF, 0xF6, 0x01, 0x00, 0x14, 0x00, 0x00, 0x12, 0x00, 0x61, 0x02});
    assert(pod::extras_from(*pod::split_navigation(depart.data(), depart.size())).distance_missing);
    // Route start or restart on the 2026-12-05 walk (imperial): depart, distance 0xFFE0 in feet, then right, 0.4 mi
    // left. It is "none", not 65,504 ft (which the face drew as 12.4 mi).
    const auto walk = with_crc({0x10, 0x45, 0x3C, 0xFF, 0xE0, 0x04, 0x00, 0x15, 0x00, 0x00, 0x42, 0x00, 0x04, 0x03});
    const auto w = pod::extras_from(*pod::split_navigation(walk.data(), walk.size()));
    assert(w.distance_missing && w.imperial && *w.remaining_m == 644);
    // A real 12.4 mi turn arrives as 124 x 0.1 mi: a distance, not "none", and it still reads 12.4 mi.
    auto far_turn = walk;
    far_turn[2] = 0x15;
    far_turn[3] = 0x00;
    far_turn[4] = 124;
    far_turn[5] = 0x03;
    far_turn = with_crc(far_turn);
    const auto ft = pod::split_navigation(far_turn.data(), far_turn.size());
    assert(!pod::extras_from(*ft).distance_missing);
    pod::Translator tr;
    tr.begin(1);
    const auto v1 = tr.translate(far_turn.data(), far_turn.size());
    assert(v1 && (*v1)[1] == static_cast<std::uint8_t>(NavState::Active));
    const std::uint32_t metres = (*v1)[12] | (*v1)[13] << 8 | (*v1)[14] << 16 | std::uint32_t((*v1)[15]) << 24;
    assert(metres == 19956 && display_distance(metres, DistanceUnit::Imperial) == "12.4 mi");
    // Units 3 (mi x 10) and 4 (ft) mark imperial; the remaining distance converts from miles.
    auto miles = far;
    miles[5] = 3;
    miles[13] = 3;
    miles = with_crc(miles);
    const auto m = pod::extras_from(*pod::split_navigation(miles.data(), miles.size()));
    assert(m.imperial && *m.remaining_m == 14484);  // 90 x 0.1 mi = 9 mi
    // Warning frames are not guidance: the translator leaves the last guidance in place.
    auto warn = near;
    warn[2] = pod::icon_phone_battery_low;
    warn = with_crc(warn);
    assert(pod::extras_from(*pod::split_navigation(warn.data(), warn.size())).warning == pod::PhoneWarning::PhoneBatteryLow);
    pod::Translator t;
    t.begin(7);
    assert(t.translate(near.data(), near.size()) && t.sequence() == 1);
    assert(!t.translate(warn.data(), warn.size()) && t.sequence() == 1);
    assert(t.translate(near.data(), near.size()) && t.sequence() == 2);
}

// Distances in the app's own unit (owner decision 2026-12-12). Frames are those of the 2026-12-12 night ride (LOG00074):
// roundabout exit 2 at 262 ft, bottom 00 05 03 = 0.5 mi remaining; exit 1 at 196 ft, bottom 00 04 03; exit 2 at 295 ft,
// bottom 00 2A 03 = 4.2 mi.
void check_app_units() {
    auto extras_of = [](std::uint8_t icon, std::uint16_t distance, std::uint8_t unit, std::uint8_t b6, std::uint8_t next,
                        std::uint8_t b11, std::uint8_t b12, std::uint8_t b13) {
        const auto f = with_crc({0x10, 0x45, icon, std::uint8_t(distance >> 8), std::uint8_t(distance & 0xFF), unit, b6, next,
                                 0x00, 0x00, 0x12, b11, b12, b13});
        return pod::extras_from(*pod::split_navigation(f.data(), f.size()));
    };
    const auto a = extras_of(0x33, 262, 0x04, 0x01, 0x15, 0x00, 0x05, 0x03);
    assert(a.distance.unit == pod::AppUnit::Feet && a.distance.count == 262 && pod::app_distance_text(a.distance) == "260 ft");
    assert(a.remaining.unit == pod::AppUnit::MilesTenths && pod::app_distance_text(a.remaining) == "0.5 mi");
    const auto b = extras_of(0x32, 196, 0x04, 0x11, 0x15, 0x00, 0x04, 0x03);
    assert(pod::app_distance_text(b.distance) == "200 ft" && pod::app_distance_text(b.remaining) == "0.4 mi");
    const auto c = extras_of(0x33, 295, 0x04, 0x01, 0x14, 0x00, 0x2A, 0x03);
    assert(pod::app_distance_text(c.distance) == "300 ft" && pod::app_distance_text(c.remaining) == "4.2 mi");
    // Miles as tenths: 0.4 mi is "0.4 mi", never 2110 ft; the larger counts keep one decimal below 100 mi.
    assert(pod::app_distance_text({4, pod::AppUnit::MilesTenths}) == "0.4 mi");
    assert(pod::app_distance_text({1, pod::AppUnit::MilesTenths}) == "0.1 mi");
    assert(pod::app_distance_text({124, pod::AppUnit::MilesTenths}) == "12.4 mi");
    assert(pod::app_distance_text({1000, pod::AppUnit::MilesTenths}) == "100 mi");
    // Feet: the measured steps 492, 459, 426 ... 33 and 0 round to 10 ft; below 10 ft exact.
    const std::pair<unsigned, const char *> feet[] = {{492, "490 ft"}, {459, "460 ft"}, {426, "430 ft"}, {393, "390 ft"},
                                                      {33, "30 ft"}, {10, "10 ft"}, {9, "9 ft"}, {0, "0 ft"}, {495, "500 ft"}};
    for (const auto &[count, text] : feet) assert(pod::app_distance_text({std::uint16_t(count), pod::AppUnit::Feet}) == text);
    // Metric units follow the same rule: metres as counted, km as tenths.
    assert(pod::app_distance_text({950, pod::AppUnit::Metres}) == "950 m");
    assert(pod::app_distance_text({12, pod::AppUnit::KmTenths}) == "1.2 km");
    assert(pod::app_distance_text({1200, pod::AppUnit::KmTenths}) == "120 km");
    // An unknown unit gives no text, so the caller keeps the board's own formatting.
    assert(pod::app_distance_text({5, pod::AppUnit::Unknown}).empty());
    assert(pod::app_unit_of(0x00) == pod::AppUnit::Unknown && pod::app_unit_of(0x05) == pod::AppUnit::Unknown);
    // Every unit the translator accepts is one the formatter knows (no drift between the two tables).
    for (const auto &u : pod::community_units) assert(pod::app_unit_of(u.unit) != pod::AppUnit::Unknown);
}

int main() {
    check_app_units();
    check_crc();
    check_split();
    check_community_table();
    check_translation();
    check_application();
    check_default_freshness();
    check_pod_frame_h();
    check_extras();
    std::cout << "pod navigation tests passed\n";
}
