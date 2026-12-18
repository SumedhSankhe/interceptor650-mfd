// Independent black-box tests for the gen3 Navigation and Hybrid support code: pod::extras_from, the Translator's
// handling of phone warning frames, and gen3::GuidanceHold. Written from the spec (docs/research/mfd-hmi-gen3.md and the
// ride record in docs/verification/phone/tripper-pod.md), not from the implementation's tests.
#include "mfd/gen3.hpp"
#include "mfd/pod_navigation.hpp"
#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                                                              \
    do {                                                                                                         \
        if (!(cond)) {                                                                                           \
            std::fprintf(stderr, "%s:%d: FAILED: %s\n", __FILE__, __LINE__, #cond);                              \
            std::exit(1);                                                                                        \
        }                                                                                                        \
    } while (0)

using namespace mfd;

namespace {
// Pod navigation frame: 0x10, b1, icon, distance (be16), unit, b6, next icon, b8-9, b10, bytes 11-13, CRC-16 big-endian.
struct F {
    std::uint8_t b1 = 0x45, icon = 0x15;
    std::uint16_t distance = 250;
    std::uint8_t unit = 1, b6 = 0x50, next = 0xFF;
    std::uint16_t b8_9 = 0;
    std::uint8_t b10 = 0x11;
    std::uint8_t r0 = 0, r1 = 0, r2 = 0;
};

std::array<std::uint8_t, 20> frame(const F &f, std::uint8_t opcode = 0x10, bool good_crc = true) {
    std::array<std::uint8_t, 20> b{};
    b[0] = opcode;
    b[1] = f.b1;
    b[2] = f.icon;
    b[3] = std::uint8_t(f.distance >> 8);
    b[4] = std::uint8_t(f.distance);
    b[5] = f.unit;
    b[6] = f.b6;
    b[7] = f.next;
    b[8] = std::uint8_t(f.b8_9 >> 8);
    b[9] = std::uint8_t(f.b8_9);
    b[10] = f.b10;
    b[11] = f.r0;
    b[12] = f.r1;
    b[13] = f.r2;
    const auto crc = pod::crc16(b.data(), 18);
    b[18] = std::uint8_t(crc >> 8);
    b[19] = std::uint8_t(crc);
    if (!good_crc) b[19] ^= 0x5A;
    return b;
}

pod::Extras extras(const F &f) {
    const auto b = frame(f);
    const auto fields = pod::split_navigation(b.data(), b.size());
    CHECK(fields.has_value());
    return pod::extras_from(*fields);
}

std::uint32_t le32(const pod::V1Frame &v, std::size_t at) {
    return std::uint32_t(v[at]) | std::uint32_t(v[at + 1]) << 8 | std::uint32_t(v[at + 2]) << 16 | std::uint32_t(v[at + 3]) << 24;
}

void check_proximity() {
    for (unsigned b6 = 0; b6 < 256; ++b6) {
        F f;
        f.b6 = std::uint8_t(b6);
        const auto e = extras(f);
        // Ride record: 00 (90 m) 10 20 30 40 (10 m) light 1..5 segments; 50/60 are far (empty); the high nibble is the step.
        const unsigned high = b6 >> 4;
        const unsigned expected = high <= 4 ? high + 1 : 0;
        if (e.proximity != expected) {
            std::fprintf(stderr, "b6=0x%02X proximity %u expected %u\n", b6, unsigned(e.proximity), expected);
            std::exit(1);
        }
    }
    const std::uint8_t ride[] = {0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    const std::uint8_t want[] = {1, 2, 3, 4, 5, 0, 0};
    for (int i = 0; i < 7; ++i) {
        F f;
        f.b6 = ride[i];
        CHECK(extras(f).proximity == want[i]);
    }
}

void check_then() {
    {
        F f;
        f.next = 0xFF;
        const auto e = extras(f);
        CHECK(!e.then);
        CHECK(e.then_exit == 0);
    }
    {
        F f;
        f.next = 0x14;
        const auto e = extras(f);
        CHECK(e.then && *e.then == Maneuver::Left);
        CHECK(e.then_exit == 0);
        f.next = 0x15;
        CHECK(*extras(f).then == Maneuver::Right);
        f.next = 0x1A;
        CHECK(*extras(f).then == Maneuver::UTurnClockwise);
        f.next = 0x3C;
        CHECK(*extras(f).then == Maneuver::Straight);
    }
    // Unknown, rerouting, warning and blank next icons give no hint.
    const std::uint8_t none[] = {0x1C, 0x23, 0x3E, 0x3F, 0x42, 0x44, 0x80, 0xFE};
    for (auto n : none) {
        F f;
        f.next = n;
        const auto e = extras(f);
        if (e.then) {
            std::fprintf(stderr, "next 0x%02X should not give a then maneuver\n", n);
            std::exit(1);
        }
        CHECK(e.then_exit == 0);
    }
    // Roundabout exits: left-hand (clockwise) 0x0B..0x13, right-hand (counter-clockwise) 0x32..0x3A; bases 0x0A
    // (clockwise) and 0x31 (counter-clockwise) have exit 0.
    for (unsigned i = 0; i < 9; ++i) {
        F f;
        f.next = std::uint8_t(0x0B + i);
        auto e = extras(f);
        CHECK(e.then && *e.then == Maneuver::RoundaboutClockwise && e.then_exit == i + 1);
        f.next = std::uint8_t(0x32 + i);
        e = extras(f);
        CHECK(e.then && *e.then == Maneuver::RoundaboutCounterClockwise && e.then_exit == i + 1);
    }
    {
        F f;
        f.next = 0x0A;
        const auto e = extras(f);
        CHECK(e.then && *e.then == Maneuver::RoundaboutClockwise && e.then_exit == 0);
        f.next = 0x31;
        const auto e2 = extras(f);
        CHECK(e2.then && *e2.then == Maneuver::RoundaboutCounterClockwise && e2.then_exit == 0);
    }
}

void check_remaining_and_flags() {
    struct Case {
        std::uint16_t count;
        std::uint8_t unit;
        std::optional<std::uint32_t> metres;
    };
    const Case cases[] = {
        {0x006D, 2, 10900},      // ride record: 006D02 = 10.9 km
        {0x0226, 1, 550},        // 022601 = 550 m
        {0, 1, 0},
        {1, 2, 100},             // km x 10: one count is 100 m
        {10, 3, 1609},           // mi x 10: ten counts is one mile = 1609.344 m
        {100, 4, 30},            // feet: 100 ft = 30.48 m
        {5280, 4, 1609},
        {0xFFFF, 2, 6553500},
        {0xFFFF, 1, 65535},
        {5, 0, std::nullopt},    // unknown units
        {5, 5, std::nullopt},
        {5, 0x80, std::nullopt},
        {5, 0xFF, std::nullopt},
    };
    for (const auto &c : cases) {
        F f;
        f.r0 = std::uint8_t(c.count >> 8);
        f.r1 = std::uint8_t(c.count);
        f.r2 = c.unit;
        const auto e = extras(f);
        if (e.remaining_m != c.metres) {
            std::fprintf(stderr, "remaining count=%u unit=%u got %lld\n", unsigned(c.count), unsigned(c.unit),
                         e.remaining_m ? (long long)*e.remaining_m : -1LL);
            std::exit(1);
        }
    }
    // The remaining distance is independent of the main distance and unit.
    {
        F f;
        f.distance = 500;
        f.unit = 4;
        f.r0 = 0;
        f.r1 = 10;
        f.r2 = 1;
        CHECK(*extras(f).remaining_m == 10);
    }
    // Every count from 0xFF00 up is "none" (0xFFF6 and 0xFFE0 seen), in every unit; counts below it are distances.
    for (unsigned u : {1u, 2u, 3u, 4u}) {
        for (unsigned d : {0u, 1u, 124u, 950u, 0xF6FFu, 0xFEFFu, 0xFF00u, 0xFFE0u, 0xFFF5u, 0xFFF6u, 0xFFF7u, 0xFFFFu}) {
            F f;
            f.unit = std::uint8_t(u);
            f.distance = std::uint16_t(d);
            CHECK(extras(f).distance_missing == (d >= 0xFF00));
        }
    }
    // Imperial iff the main unit is 3 or 4.
    for (unsigned u = 0; u < 256; ++u) {
        F f;
        f.unit = std::uint8_t(u);
        CHECK(extras(f).imperial == (u == 3 || u == 4));
    }
    // Warning icons: 0x42 no mobile data, 0x44 low phone battery; no other icon is a warning.
    for (unsigned i = 0; i < 256; ++i) {
        F f;
        f.icon = std::uint8_t(i);
        const auto w = extras(f).warning;
        const auto want = i == 0x42 ? pod::PhoneWarning::NoMobileData
                                    : (i == 0x44 ? pod::PhoneWarning::PhoneBatteryLow : pod::PhoneWarning::None);
        CHECK(w == want);
    }
}

void check_translator() {
    pod::Translator t;
    {  // Closed translator answers nothing.
        const auto b = frame(F{});
        CHECK(!t.translate(b.data(), b.size()));
        CHECK(t.sequence() == 0);
    }
    t.begin(0xA1B2C3D4);
    CHECK(t.sequence() == 0);
    {  // Ordinary frame: right turn in 250 m.
        const auto b = frame(F{});
        const auto v = t.translate(b.data(), b.size());
        CHECK(v.has_value());
        CHECK((*v)[0] == 1);
        CHECK((*v)[1] == std::uint8_t(NavState::Active));
        CHECK((*v)[2] == std::uint8_t(Maneuver::Right));
        CHECK(le32(*v, 4) == 0xA1B2C3D4);
        CHECK(le32(*v, 8) == 1);
        CHECK(le32(*v, 12) == 250);
        CHECK(t.sequence() == 1);
    }
    // Warning frames: answered with nothing, the sequence does not move, so the store keeps its last guidance.
    for (std::uint8_t w : {0x42, 0x44}) {
        for (std::uint16_t dist : {std::uint16_t(0), std::uint16_t(250), std::uint16_t(0xFFF6)}) {
            F f;
            f.icon = w;
            f.distance = dist;
            const auto b = frame(f);
            const auto seq = t.sequence();
            CHECK(!t.translate(b.data(), b.size()));
            CHECK(t.sequence() == seq);
        }
    }
    {  // The next ordinary frame continues the sequence without a gap.
        F f;
        f.icon = 0x14;
        f.distance = 90;
        const auto b = frame(f);
        const auto v = t.translate(b.data(), b.size());
        CHECK(v && le32(*v, 8) == 2);
        CHECK((*v)[2] == std::uint8_t(Maneuver::Left));
        CHECK(le32(*v, 12) == 90);
    }
    {  // Warning frame with a bad CRC or another opcode: nothing, no sequence change.
        F f;
        f.icon = 0x42;
        auto bad = frame(f, 0x10, false);
        CHECK(!t.translate(bad.data(), bad.size()));
        auto other = frame(f, 0x11);
        CHECK(!t.translate(other.data(), other.size()));
        CHECK(t.sequence() == 2);
    }
    {  // Unknown icons still answer "unavailable" (consumes a sequence, keeps the freshness cadence).
        F f;
        f.icon = 0x80;
        const auto b = frame(f);
        const auto v = t.translate(b.data(), b.size());
        CHECK(v && (*v)[1] == std::uint8_t(NavState::Unavailable) && le32(*v, 8) == 3);
    }
    {  // Rerouting and arrived.
        F f;
        f.icon = 0x1C;
        auto b = frame(f);
        auto v = t.translate(b.data(), b.size());
        CHECK(v && (*v)[1] == std::uint8_t(NavState::Rerouting));
        f.icon = 0x00;
        f.distance = 0;
        b = frame(f);
        v = t.translate(b.data(), b.size());
        CHECK(v && (*v)[1] == std::uint8_t(NavState::Arrived));
    }
    {  // Roundabout exit 2 (right-hand, counter-clockwise, 0x33) at 150 m.
        F f;
        f.icon = 0x33;
        f.distance = 150;
        const auto b = frame(f);
        const auto v = t.translate(b.data(), b.size());
        CHECK(v && (*v)[1] == std::uint8_t(NavState::Active) &&
              (*v)[2] == std::uint8_t(Maneuver::RoundaboutCounterClockwise));
        CHECK((*v)[16] == 2);
        CHECK(((*v)[3] & 2) != 0);
    }
    {  // After a restart the sequence starts from 1 again and warnings still do not consume one.
        t.end();
        t.begin(5);
        F w;
        w.icon = 0x44;
        const auto wb = frame(w);
        CHECK(!t.translate(wb.data(), wb.size()));
        const auto b = frame(F{});
        const auto v = t.translate(b.data(), b.size());
        CHECK(v && le32(*v, 8) == 1 && le32(*v, 4) == 5);
    }
    {  // A first frame that is a warning must not use up sequence 1 (the first accepted frame must be 1).
        pod::Translator u;
        u.begin(9);
        F w;
        w.icon = 0x42;
        const auto wb = frame(w);
        CHECK(!u.translate(wb.data(), wb.size()));
        const auto b = frame(F{});
        const auto v = u.translate(b.data(), b.size());
        CHECK(v && le32(*v, 8) == 1);
    }
    {  // The depart distance 0xFFF6 in v1 terms (documents current behaviour: the held snapshot carries 65526 m).
        pod::Translator u;
        u.begin(3);
        F f;
        f.icon = 0x3C;
        f.distance = 0xFFF6;
        const auto b = frame(f);
        const auto v = u.translate(b.data(), b.size());
        CHECK(v && (*v)[1] == std::uint8_t(NavState::Active));
        CHECK(le32(*v, 12) == 65526);
    }
}

NavigationSnapshot snap(NavState s, Maneuver m = Maneuver::Unknown, std::uint32_t metres = 0) {
    NavigationSnapshot n;
    n.state = s;
    n.maneuver = m;
    if (s == NavState::Active) n.distance_m = metres;
    return n;
}

using gen3::GuidanceHold;
using gen3::GuidanceView;

void check_hold() {
    CHECK(GuidanceHold::default_grace_ms == 20000);
    {  // Boundaries with the default 20 s grace.
        GuidanceHold h;
        CHECK(h.update(snap(NavState::Active, Maneuver::Right, 250), 1000) == GuidanceView::Live);
        CHECK(h.last() && h.last()->maneuver == Maneuver::Right && *h.last()->distance_m == 250);
        // Loss first seen at 2000 (grace counted from the first update that sees the loss).
        CHECK(h.update(snap(NavState::Stale), 2000) == GuidanceView::Reconnecting);
        CHECK(h.last() && h.last()->maneuver == Maneuver::Right);  // the last instruction, not the stale snapshot
        CHECK(h.update(snap(NavState::Stale), 2001) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Disconnected), 21999) == GuidanceView::Reconnecting);  // Stale to Disconnected keeps the clock
        CHECK(h.update(snap(NavState::Disconnected), 22000) == GuidanceView::Offline);       // exactly the grace: offline
        CHECK(!h.last());
        CHECK(h.update(snap(NavState::Disconnected), 22001) == GuidanceView::Offline);
        // Changed after this suite's review: a silent app on a live link (Stale) shows the app's headline, not
        // "phone offline"; only a lost link (Disconnected) is offline.
        CHECK(h.update(snap(NavState::Stale), 30000) == GuidanceView::Status);
        CHECK(!h.last());
        // Re-acquisition shows live guidance and a later drop gets a fresh grace.
        CHECK(h.update(snap(NavState::Active, Maneuver::Left, 90), 31000) == GuidanceView::Live);
        CHECK(*h.last()->distance_m == 90 && h.last()->maneuver == Maneuver::Left);
        CHECK(h.update(snap(NavState::Disconnected), 32000) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Disconnected), 51999) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Disconnected), 52000) == GuidanceView::Offline);
    }
    {  // Active during the grace restarts it.
        GuidanceHold h;
        CHECK(h.update(snap(NavState::Active, Maneuver::Right, 1), 0) == GuidanceView::Live);
        CHECK(h.update(snap(NavState::Stale), 2000) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Active, Maneuver::Right, 2), 10000) == GuidanceView::Live);
        CHECK(h.update(snap(NavState::Stale), 11000) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Stale), 30999) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Stale), 31000) == GuidanceView::Status);
    }
    // Revised after this suite's own review (defect 2): a Stale app (silent on a live link) is not "phone offline";
    // it keeps the app's headline (Status). Only Disconnected is Offline.
    {  // Never connected, or nothing seen: a lost link is offline; a silent app shows its headline.
        GuidanceHold h;
        CHECK(h.update(snap(NavState::Disconnected), 0) == GuidanceView::Offline);
        CHECK(h.update(snap(NavState::Stale), 100) == GuidanceView::Status);
        CHECK(!h.last());
    }
    {  // Other app states are statuses and discard the held instruction.
        for (NavState s : {NavState::Idle, NavState::Rerouting, NavState::Arrived, NavState::Unavailable}) {
            GuidanceHold h;
            CHECK(h.update(snap(NavState::Active, Maneuver::Right, 5), 0) == GuidanceView::Live);
            CHECK(h.update(snap(s), 100) == GuidanceView::Status);
            CHECK(!h.last());
            // A drop after the status must not resurrect the old instruction.
            CHECK(h.update(snap(NavState::Disconnected), 200) == GuidanceView::Offline);
        }
        GuidanceHold h;
        CHECK(h.update(snap(NavState::Idle), 0) == GuidanceView::Status);
        CHECK(h.update(snap(NavState::Unavailable), 1) == GuidanceView::Status);
    }
    {  // Status during the grace ends the hold.
        GuidanceHold h;
        h.update(snap(NavState::Active, Maneuver::Right, 5), 0);
        CHECK(h.update(snap(NavState::Stale), 1000) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Rerouting), 2000) == GuidanceView::Status);
        CHECK(h.update(snap(NavState::Stale), 3000) == GuidanceView::Status);
    }
    {  // Custom grace lengths, including zero.
        GuidanceHold h(5000);
        h.update(snap(NavState::Active, Maneuver::Straight, 10), 0);
        CHECK(h.update(snap(NavState::Stale), 100) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Stale), 5099) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Stale), 5100) == GuidanceView::Status);
        GuidanceHold z(0);
        z.update(snap(NavState::Active, Maneuver::Straight, 10), 0);
        CHECK(z.update(snap(NavState::Stale), 10) == GuidanceView::Status);
    }
    {  // Time going backwards never extends the grace or shortens it below what has elapsed.
        GuidanceHold h;
        h.update(snap(NavState::Active, Maneuver::Right, 5), 100000);
        CHECK(h.update(snap(NavState::Stale), 100500) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Stale), 10) == GuidanceView::Reconnecting);  // clock stepped back: still within
        CHECK(h.update(snap(NavState::Stale), 120499) == GuidanceView::Reconnecting);
        CHECK(h.update(snap(NavState::Stale), 5) == GuidanceView::Reconnecting);   // backwards again, no expiry
        CHECK(h.update(snap(NavState::Stale), 120500) == GuidanceView::Status);
        GuidanceHold g;
        g.update(snap(NavState::Active, Maneuver::Right, 5), 50000);
        CHECK(g.update(snap(NavState::Stale), 40000) == GuidanceView::Reconnecting);  // treated as 50000
        CHECK(g.update(snap(NavState::Stale), 69999) == GuidanceView::Reconnecting);
        CHECK(g.update(snap(NavState::Stale), 70000) == GuidanceView::Status);
    }
    {  // Live while time wanders backwards is still live.
        GuidanceHold h;
        h.update(snap(NavState::Active, Maneuver::Right, 5), 5000);
        CHECK(h.update(snap(NavState::Active, Maneuver::Left, 6), 10) == GuidanceView::Live);
        CHECK(h.last()->maneuver == Maneuver::Left);
    }
}
} // namespace

int main() {
    check_proximity();
    check_then();
    check_remaining_and_flags();
    check_translator();
    check_hold();
    std::puts("Gen3 nav independent assertions passed");
    return 0;
}
