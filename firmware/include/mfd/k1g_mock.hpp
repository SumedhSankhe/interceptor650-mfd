#pragma once
// Mock navigation source for tests and the simulator: scripted provider states, and a phone-side packet builder that
// writes the records a TripperDash++ tick carries, so the real K1gProvider can be driven without a phone. Host and
// simulator use only (std::vector, no hot-path guarantees). The record layouts are those of mfd/k1g.hpp.
#include "mfd/k1g_nav.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace mfd::nav {

// ---- Scripted states ------------------------------------------------------------------------------------------------
// A provider that returns the scripted state in force at the asked time. Before the first step it reports a link that
// is down with nothing known (Missing). Steps need not be added in time order.
class MockProvider final : public NavProvider {
public:
    struct Step {
        std::uint64_t from_ms = 0;
        NavState state;
    };

    MockProvider &at(std::uint64_t from_ms, const NavState &state) {
        steps_.push_back({from_ms, state});
        std::stable_sort(steps_.begin(), steps_.end(),
                         [](const Step &a, const Step &b) { return a.from_ms < b.from_ms; });
        return *this;
    }
    void clear() { steps_.clear(); }

    NavState get(std::uint64_t now_ms) const override {
        const Step *current = nullptr;
        for (const auto &s : steps_)
            if (s.from_ms <= now_ms) current = &s;
        return current ? current->state : NavState{};
    }

private:
    std::vector<Step> steps_;
};

namespace mock {
inline NavState link_down() { return {}; }  // no session: Missing, no guidance
inline NavState session_lost_silent() {   // session up, packets gone, guidance seen before
    NavState s;
    s.session_up = true;
    s.availability = Availability::Stale;
    s.session = 1;
    return s;
}
inline NavState missing() {  // link up, nothing usable yet (adapter: Unavailable)
    NavState s;
    s.session_up = s.link_up = true;
    s.session = 1;
    return s;
}
inline NavState idle() {  // link up, no route
    NavState s = missing();
    s.idle = true;
    return s;
}
inline NavState fresh(const Guidance &g, std::uint64_t received_ms = 0) {
    NavState s = missing();
    s.availability = Availability::Fresh;
    s.guidance = g;
    s.received_ms = received_ms;
    return s;
}
// Guidance with a metre distance, a derived proximity and a maneuver; `exit` is a roundabout exit (0 = none).
inline Guidance step(Maneuver m, std::uint32_t distance_m, std::uint8_t exit = 0) {
    Guidance g;
    g.maneuver = m;
    g.exit_number = exit;
    g.distance_m = distance_m;
    g.distance = AppDistance{static_cast<std::uint16_t>(distance_m > 0xFFFF ? 0xFFFF : distance_m), AppUnit::Metres};
    g.proximity = proximity_from(distance_m);
    return g;
}
inline NavState rerouting() {
    Guidance g;
    g.rerouting = true;
    g.glyph = 0x1C;
    return fresh(g);
}
inline NavState arrived() {
    Guidance g;
    g.arrived = true;
    g.glyph = 0x00;
    return fresh(g);
}
}  // namespace mock

// ---- Phone-side packet builder ---------------------------------------------------------------------------------------
namespace sim {
using Bytes = std::vector<std::uint8_t>;

// One navigation tick as the app writes it: glyph, look-ahead glyph, distances, units, total and optional records.
struct Tick {
    std::uint8_t glyph = 0x09;
    std::uint8_t then_glyph = k1g::glyph_no_look_ahead;
    std::uint16_t distance = 0;
    std::uint8_t unit = k1g::unit_metres;
    std::uint16_t then_distance = 0;
    std::uint8_t then_unit = k1g::unit_metres;
    std::uint16_t total = 0;
    std::uint8_t total_unit = k1g::unit_metres;
    bool comma = false;
    std::optional<k1g::ClockHm> eta;
    std::optional<k1g::Duration> time_left;
    const char *next_stop = nullptr;  // "N min to <next stop>", NUL terminated
    // Drop a record to build an incomplete set.
    bool omit_glyph = false, omit_distance = false, omit_unit = false;
};

inline Bytes pack(const std::vector<k1g::Segment> &segments, std::uint8_t seq) {
    Bytes out(k1g::header_size + 512);
    const auto n = k1g::build_envelope(segments.data(), segments.size(), seq, out.data(), out.size());
    out.resize(n);
    return out;
}

inline Bytes build_tick(const Tick &t, std::uint8_t seq = 0) {
    using k1g::Type;
    struct Field {
        std::uint8_t sub;
        Bytes payload;
    };
    auto one = [](std::uint8_t v) { return Bytes{v}; };
    auto be = [](std::uint16_t v) { return Bytes{static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v)}; };
    auto digits = [](unsigned v, int width) {
        Bytes b;
        for (int i = 0; i < width; ++i) {
            unsigned p = 1;
            for (int k = 0; k < width - 1 - i; ++k) p *= 10;
            b.push_back(static_cast<std::uint8_t>('0' + (v / p) % 10));
        }
        return b;
    };
    std::vector<Field> fields;
    if (t.next_stop) {
        Bytes text(t.next_stop, t.next_stop + std::strlen(t.next_stop));
        text.push_back(0);
        fields.push_back({0x01, text});
    }
    if (!t.omit_glyph) fields.push_back({0x02, one(t.glyph)});
    fields.push_back({0x03, one(t.then_glyph)});
    if (!t.omit_distance) fields.push_back({0x04, be(t.distance)});
    fields.push_back({0x05, be(t.then_distance)});
    if (!t.omit_unit) fields.push_back({0x06, one(t.unit)});
    fields.push_back({0x07, one(t.then_unit)});
    if (t.eta) {
        Bytes h = digits(t.eta->hour, 2), m = digits(t.eta->minute, 2);
        h.insert(h.end(), m.begin(), m.end());
        fields.push_back({0x08, h});
        fields.push_back({0x54, one(0x30)});  // ETA format flag, always 0x30
    }
    fields.push_back({0x09, be(t.total)});
    fields.push_back({0x46, one(t.total_unit)});
    fields.push_back({0x0A, one(t.comma ? 0xAA : 0x55)});
    if (t.time_left) {
        Bytes b = digits(t.time_left->days, 2);
        for (auto v : {t.time_left->hours, t.time_left->minutes}) {
            const Bytes d = digits(v, 2);
            b.insert(b.end(), d.begin(), d.end());
        }
        fields.push_back({0x0B, b});
        fields.push_back({0x55, one(0x20)});  // time-left unit flag
    }
    std::vector<k1g::Segment> segs;
    for (const auto &f : fields)
        segs.push_back({static_cast<std::uint8_t>(Type::nav_info), f.sub, f.payload.data(), f.payload.size()});
    return pack(segs, seq);
}

// The phone's 06/04 heartbeat: battery percent plus 100.
inline Bytes build_heartbeat(std::uint8_t battery_percent, std::uint8_t seq = 0, bool charging = false) {
    const Bytes b = {static_cast<std::uint8_t>(battery_percent + 100)};
    const Bytes c = {static_cast<std::uint8_t>(charging ? 0x55 : 0xAA)};
    return pack({{0x06, 0x04, b.data(), b.size()}, {0x06, 0x0F, c.data(), c.size()}}, seq);
}
// The 06/06 time record of the connect burst: hour, minute, second as binary.
inline Bytes build_clock(std::uint8_t h, std::uint8_t m, std::uint8_t s, std::uint8_t seq = 0) {
    const Bytes b = {h, m, s};
    return pack({{0x06, 0x06, b.data(), b.size()}}, seq);
}
// A packet with no segments: the shape of a bare keep-alive.
inline Bytes build_bare(std::uint8_t seq = 0) { return pack({}, seq); }

// Glyph helpers for the table tests: the code the app sends for a roundabout exit (0..19), by traffic side.
inline std::uint8_t roundabout_glyph(unsigned exit, bool left_hand_traffic) {
    if (exit > 19) exit = 19;
    if (left_hand_traffic) return static_cast<std::uint8_t>(exit < 10 ? 0x31 + exit : 0x46 + exit - 10);
    return static_cast<std::uint8_t>(exit < 10 ? 0x0A + exit : 0x50 + exit - 10);
}
}  // namespace sim
}  // namespace mfd::nav
