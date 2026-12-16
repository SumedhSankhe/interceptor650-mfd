#pragma once
// Navigation source over K1G (the TripperDash++ iOS app, Wi-Fi control plane), as provider-independent navigation
// state, plus the adapter that gives the existing gen3 logic (GuidanceHold, CruiseGate, RouteSwitch) the
// NavigationSnapshot and the face extras it already consumes. Portable and deterministic: no I/O, no clock of its own
// (callers pass now_ms), no allocation on the packet path, no ESP-IDF include. Owner decision 2026-12-13 (#210).
//
// What the app sends, and the rules below that follow from it (TripperDash++ behaviour as recorded in
// docs/research/v1-v2-integration/6-app-source.md; wire layouts from better-dash):
// - The whole record set is resent in one packet every 1.0 s, changed or not, so a set is "the records of one packet".
// - There is no "no distance" sentinel and no route-end record. On arrival the app keeps sending the arrival glyph for
//   about 4 s, then the guidance records stop while the packets (heartbeat, route-card keep-alive) continue.
// - Rules: a step is published only when the glyph, the distance and its unit are all present in the same record set and
//   all three are understood. A session that is up, still sending packets, with no guidance records for guidance_idle_ms is
//   Idle (no route). A session that is up with every packet stopped is Stale from the moment the guidance expires, and
//   its link is lost at link_timeout_ms. A session that is down is Disconnected. 0x1C is
//   rerouting. An arrival glyph at distance 0 is Arrived; elsewhere it is guidance toward the destination.
// - The board reads only; it never sends a navigation record. Next-stop text is carried for the face only and must
//   never be logged.
#include "mfd/k1g.hpp"
#include "mfd/navigation.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace mfd::nav {

// ---- Units and distances --------------------------------------------------------------------------------------------
// The unit the app sent a distance in (owner decision 2026-12-12: the face shows the app's own unit). Unknown is any
// other unit byte; the step is then not published.
enum class AppUnit : std::uint8_t { Unknown, Metres, KmTenths, MilesTenths, Feet };
inline constexpr AppUnit app_unit_of(std::uint8_t wire_unit) {
    switch (wire_unit) {
    case k1g::unit_metres: return AppUnit::Metres;
    case k1g::unit_km_tenths: return AppUnit::KmTenths;
    case k1g::unit_mi_tenths: return AppUnit::MilesTenths;
    case k1g::unit_feet: return AppUnit::Feet;
    default: return AppUnit::Unknown;
    }
}
inline constexpr bool is_imperial(AppUnit u) { return u == AppUnit::MilesTenths || u == AppUnit::Feet; }

// A distance as the app sent it: the raw 16-bit count with its unit.
struct AppDistance {
    std::uint16_t count = 0;
    AppUnit unit = AppUnit::Unknown;
};

// Metres, rounded to the nearest metre, or nothing for an unknown unit. 1 km tenth = 100 m, 1 mile tenth =
// 160.9344 m, 1 ft = 0.3048 m (same arithmetic as the pod path, so both sources agree on a count).
inline std::optional<std::uint32_t> to_metres(AppDistance d) {
    std::uint64_t num = 0, den = 1;  // millimetres per count = num / den
    switch (d.unit) {
    case AppUnit::Metres: num = 1000, den = 1; break;
    case AppUnit::KmTenths: num = 100000, den = 1; break;
    case AppUnit::MilesTenths: num = 1609344, den = 10; break;
    case AppUnit::Feet: num = 3048, den = 10; break;
    case AppUnit::Unknown: return std::nullopt;
    }
    const std::uint64_t mm = std::uint64_t{d.count} * num / den;
    return static_cast<std::uint32_t>((mm + 500) / 1000);
}

// Text for an app distance in the app's own unit (measured on the 2026-12-12 night ride, LOG00074: miles in tenths
// down to 0.1 mi, then feet in about 10 m steps; feet are shown rounded to 10 ft and exactly below 10 ft; metres and
// tenths of km follow the same pattern). Empty for an unknown unit, so the caller keeps the board's formatting.
inline std::string app_distance_text(const AppDistance &d) {
    char text[24];
    switch (d.unit) {
    case AppUnit::Metres: std::snprintf(text, sizeof text, "%u m", unsigned(d.count)); break;
    case AppUnit::KmTenths:
        if (d.count < 1000) std::snprintf(text, sizeof text, "%u.%u km", unsigned(d.count / 10), unsigned(d.count % 10));
        else std::snprintf(text, sizeof text, "%u km", unsigned(d.count / 10));
        break;
    case AppUnit::MilesTenths:
        if (d.count < 1000) std::snprintf(text, sizeof text, "%u.%u mi", unsigned(d.count / 10), unsigned(d.count % 10));
        else std::snprintf(text, sizeof text, "%u mi", unsigned(d.count / 10));
        break;
    case AppUnit::Feet:
        std::snprintf(text, sizeof text, "%u ft", d.count < 10 ? unsigned(d.count) : unsigned((d.count + 5u) / 10u * 10u));
        break;
    case AppUnit::Unknown: return {};
    }
    return text;
}

// ---- Glyph table ----------------------------------------------------------------------------------------------------
// Only the codes the app sends as guidance (6-app-source.md "Glyphs"). The meanings of the roundabout ranges are the
// app's own: counter-clockwise (right-hand traffic) 0x0A-0x13 for exits 0-9 and 0x50-0x59 for 10-19; clockwise (left-hand
// traffic) 0x31-0x3A and 0x46-0x4F. Exit 0 means "no exit number". Everything else, including the codes the app never
// sends as guidance (0x1D-0x22, 0x3B, 0x3C, 0x40, 0x42, 0x44), the ferry (0x3E) and rail-crossing (0x3F) glyphs, which the
// face has no maneuver for, and the hidden range 0x5A-0xFF, is Unsupported and never guessed.
enum class GlyphKind : std::uint8_t {
    Unsupported,  // no maneuver: the step is not published
    Guidance,     // an arrow with a distance
    Arrival,      // destination ahead (0x00), left (0x01) or right (0x02): arrived at distance 0, else guidance
    Rerouting     // 0x1C
};
struct GlyphMeaning {
    GlyphKind kind = GlyphKind::Unsupported;
    Maneuver maneuver = Maneuver::Unknown;
    std::uint8_t exit_number = 0;  // 0 = none; 1..19 only for a roundabout
};

inline constexpr GlyphMeaning glyph_meaning(std::uint8_t g) {
    using M = Maneuver;
    auto guide = [](M m, std::uint8_t exit = 0) { return GlyphMeaning{GlyphKind::Guidance, m, exit}; };
    switch (g) {
    case 0x00: return {GlyphKind::Arrival, M::Straight, 0};
    case 0x01: return {GlyphKind::Arrival, M::Left, 0};
    case 0x02: return {GlyphKind::Arrival, M::Right, 0};
    case 0x03: return guide(M::MergeLeft);
    case 0x04: return guide(M::MergeRight);
    case 0x05: return guide(M::KeepRight);  // fork, right branch
    case 0x06: return guide(M::KeepLeft);   // fork, left branch
    case 0x09: return guide(M::Straight);
    case 0x14: return guide(M::Left);
    case 0x15: return guide(M::Right);
    case 0x16: return guide(M::SharpLeft);
    case 0x17: return guide(M::SharpRight);
    case 0x18: return guide(M::SlightLeft);
    case 0x19: return guide(M::SlightRight);
    case 0x1A: return guide(M::UTurnClockwise);  // right U-turn
    case 0x1B: return guide(M::Straight);        // fork, straight on
    case 0x1C: return {GlyphKind::Rerouting, M::Unknown, 0};
    case 0x27: return guide(M::ExitRight);
    case 0x28: return guide(M::ExitLeft);
    case 0x3D: return guide(M::UTurnCounterClockwise);  // left U-turn
    default: break;
    }
    if (g >= 0x0A && g <= 0x13) return guide(M::RoundaboutCounterClockwise, static_cast<std::uint8_t>(g - 0x0A));
    if (g >= 0x50 && g <= 0x59) return guide(M::RoundaboutCounterClockwise, static_cast<std::uint8_t>(10 + g - 0x50));
    if (g >= 0x31 && g <= 0x3A) return guide(M::RoundaboutClockwise, static_cast<std::uint8_t>(g - 0x31));
    if (g >= 0x46 && g <= 0x4F) return guide(M::RoundaboutClockwise, static_cast<std::uint8_t>(10 + g - 0x46));
    return {};
}

// ---- Navigation state -----------------------------------------------------------------------------------------------
enum class Availability : std::uint8_t {
    Missing,  // nothing usable: no guidance yet, or the app's record set was incomplete or not understood
    Fresh,    // a published step (or rerouting, or arrived) younger than guidance_idle_ms
    Stale     // guidance was seen on this session, but the packets have stopped (or the link is lost)
};

struct Then {
    std::uint8_t glyph = 0xFF;              // the raw look-ahead glyph code, for the ride log
    Maneuver maneuver = Maneuver::Unknown;
    std::uint8_t exit_number = 0;
    std::optional<AppDistance> distance;  // the look-ahead's own distance, when its unit is understood
};

struct NextStop {
    std::array<char, k1g::next_stop_max + 1> text{};  // NUL-terminated ASCII, "N min to <next stop>". Never log.
};

struct Guidance {
    bool rerouting = false;
    bool arrived = false;
    Maneuver maneuver = Maneuver::Unknown;  // Unknown while rerouting or arrived
    std::uint8_t exit_number = 0;           // 0 = none
    std::uint8_t glyph = 0;                 // the raw glyph code, for the ride log
    std::optional<AppDistance> distance;    // the primary distance as the app sent it
    std::optional<std::uint32_t> distance_m;
    std::optional<Then> then;               // the look-ahead glyph, when one is sent
    std::optional<AppDistance> remaining;   // distance to the final destination as sent
    std::optional<std::uint32_t> remaining_m;
    std::optional<k1g::ClockHm> eta;
    std::optional<k1g::Duration> time_left;
    std::optional<NextStop> next_stop;
    std::uint8_t proximity = 0;             // 0 far, 1..5 at about 90, 70, 50, 30 and 10 m (see proximity_from)
};

// Provider-independent state. Every provider (K1gProvider, MockProvider) returns this; one adapter turns it into what the
// face consumes.
struct NavState {
    bool session_up = false;  // the handshake has completed and the board has not dropped the session
    bool link_up = false;     // session_up and a packet arrived within link_timeout_ms
    Availability availability = Availability::Missing;
    bool idle = false;        // link_up, no guidance records for guidance_idle_ms: no route
    std::optional<Guidance> guidance;  // only while availability is Fresh
    std::uint64_t received_ms = 0;     // when the latest guidance record set arrived
    std::uint32_t session = 0;         // counts sessions, from 1
    std::uint32_t sequence = 0;        // published record sets on this session
};

class NavProvider {
public:
    virtual ~NavProvider() = default;
    virtual NavState get(std::uint64_t now_ms) const = 0;
};

// Proximity steps from the distance in metres. The pod frame carried a step byte that stepped at about 90, 70, 50, 30
// and 10 m before a turn (docs/research/mfd-hmi-gen3.md; a design reading, not a confirmed meaning). K1G has no such
// record, so the board computes the same steps: 1 at or inside 90 m, 2 at 70, 3 at 50, 4 at 30, 5 at 10; 0 beyond 90 m.
inline constexpr std::uint8_t proximity_from(std::uint32_t distance_m) {
    return distance_m <= 10 ? 5 : distance_m <= 30 ? 4 : distance_m <= 50 ? 3 : distance_m <= 70 ? 2 : distance_m <= 90 ? 1 : 0;
}

// ---- K1G provider ---------------------------------------------------------------------------------------------------
class K1gProvider final : public NavProvider {
public:
    static constexpr std::uint64_t guidance_idle_ms = 3000;  // PLACEHOLDER: three missed 1.0 s ticks
    static constexpr std::uint64_t link_timeout_ms = 5000;   // no packet at all for this long: the link is lost
    // An arrival glyph with a distance at or below this is "arrived" (the pod path used 0). Not confirmed against the app's
    // own arrival tick, which sends "the real remaining distance" (6-app-source.md).
    static constexpr std::uint32_t arrival_max_distance_m = 0;

    // The handshake completed (board code). Starts a new session: all navigation state is cleared.
    void session_up(std::uint64_t now_ms) {
        advance(now_ms);
        session_up_ = true;
        ++session_;
        have_packet_ = true;  // the handshake that opened the session counts as the first sign of life
        last_packet_ms_ = now_;
        link_since_ = now_;
        guidance_seen_ = false;
        had_guidance_ = false;
        latest_.reset();
        sequence_ = 0;
    }
    // The session ended (board code: auth failure, new handshake, shutdown).
    void session_down(std::uint64_t now_ms) {
        advance(now_ms);
        session_up_ = false;
        have_packet_ = false;
        latest_.reset();
    }

    // Feed every UDP packet received on the control port. Returns true when it carried the K1G magic. Navigation records are
    // used only while a session is up. The connect-burst clock, battery and charging records are kept either way (the
    // clock arrives before the handshake finishes). Packets are never written to or logged by this class.
    bool ingest_packet(const std::uint8_t *data, std::size_t size, std::uint64_t now_ms) {
        if (!k1g::has_magic(data, size)) return false;
        advance(now_ms);
        const std::uint64_t now = now_;
        if (session_up_) {
            if (!have_packet_ || now - last_packet_ms_ >= link_timeout_ms) link_since_ = now;
            have_packet_ = true;
            last_packet_ms_ = now;
        }
        std::array<k1g::Segment, k1g::max_segments> segments{};
        const std::size_t count = k1g::decode(data, size, segments.data(), segments.size());
        k1g::NavRecords records;
        for (std::size_t i = 0; i < count; ++i) {
            const auto &s = segments[i];
            switch (k1g::classify(s)) {
            case k1g::Kind::nav_info:
                if (session_up_) k1g::apply(records, s);
                break;
            case k1g::Kind::heartbeat:
            case k1g::Kind::clock:
            case k1g::Kind::charging:
            case k1g::Kind::projection:
            case k1g::Kind::decimal_flag:
                if (k1g::apply(status_, s)) {
                    if (s.sub == 0x06) clock_ms_ = now;
                    if (s.sub == 0x04) battery_ms_ = now;
                }
                break;
            default: break;  // handshake records are the board's; call, music and joystick are never parsed
            }
        }
        if (session_up_ && records.has_guidance_fields()) interpret(records, now);
        return true;
    }

    NavState get(std::uint64_t now_ms) const override {
        NavState st;
        st.session_up = session_up_;
        st.session = session_;
        st.sequence = sequence_;
        st.received_ms = latest_ms_;
        if (!session_up_) {
            st.availability = Availability::Missing;
            return st;
        }
        st.link_up = have_packet_ && age(now_ms, last_packet_ms_) < link_timeout_ms;
        if (!st.link_up) {
            st.availability = had_guidance_ ? Availability::Stale : Availability::Missing;
            return st;
        }
        if (latest_ && age(now_ms, latest_ms_) < guidance_idle_ms) {
            st.availability = Availability::Fresh;
            st.guidance = latest_;
            return st;
        }
        // No fresh step. "No route" (Idle) needs proof that the phone is still talking: a packet within the last
        // guidance_idle_ms, so that the heartbeat shows it is the guidance that stopped. If every packet has stopped, the
        // app is silent (Stale) well before link_timeout_ms, and a short dropout never reads as a finished route.
        if (age(now_ms, last_packet_ms_) >= guidance_idle_ms) {
            st.availability = had_guidance_ ? Availability::Stale : Availability::Missing;
            return st;
        }
        const std::uint64_t since = guidance_seen_ && guidance_ms_ > link_since_ ? guidance_ms_ : link_since_;
        st.idle = age(now_ms, since) >= guidance_idle_ms;
        return st;
    }

    // Phone status from the heartbeat and connect burst (nothing here is a vehicle value).
    const k1g::StatusRecords &status() const { return status_; }
    // The phone's local time of day in seconds, advanced by the time since the 06/06 record arrived. Nothing before one.
    std::optional<std::uint32_t> phone_seconds_of_day(std::uint64_t now_ms) const {
        if (!status_.clock) return std::nullopt;
        const std::uint64_t base = std::uint64_t{status_.clock->hour} * 3600 + std::uint64_t{status_.clock->minute} * 60 +
                                   status_.clock->second;
        return static_cast<std::uint32_t>((base + age(now_ms, clock_ms_) / 1000) % 86400);
    }
    std::optional<std::uint8_t> phone_battery_percent() const { return status_.battery_percent; }

    // Counters for the ride log (no content).
    std::uint32_t incomplete_sets() const { return incomplete_; }
    std::uint32_t published_sets() const { return published_total_; }  // steps published since construction, over all sessions
    std::uint32_t unsupported_sets() const { return unsupported_; }

private:
    static std::uint64_t age(std::uint64_t now, std::uint64_t then) { return now >= then ? now - then : 0; }
    void advance(std::uint64_t now) {
        if (now > now_) now_ = now;  // an earlier time counts as the latest seen
    }

    void interpret(const k1g::NavRecords &r, std::uint64_t now) {
        guidance_seen_ = true;
        guidance_ms_ = now;
        latest_.reset();
        // A step needs the glyph, the distance and the unit in this one set.
        if (!r.primary_glyph || !r.primary_distance || !r.primary_unit) {
            ++incomplete_;
            return;
        }
        const GlyphMeaning meaning = glyph_meaning(*r.primary_glyph);
        const AppDistance distance{*r.primary_distance, app_unit_of(*r.primary_unit)};
        const auto metres = to_metres(distance);
        if (meaning.kind == GlyphKind::Unsupported || !metres) {
            ++unsupported_;
            return;
        }
        Guidance g;
        g.glyph = *r.primary_glyph;
        if (meaning.kind == GlyphKind::Rerouting) {
            g.rerouting = true;
            return publish(g, now);
        }
        if (meaning.kind == GlyphKind::Arrival && *metres <= arrival_max_distance_m) {
            g.arrived = true;
            return publish(g, now);
        }
        g.maneuver = meaning.maneuver;
        g.exit_number = meaning.exit_number;
        g.distance = distance;
        g.distance_m = metres;
        g.proximity = proximity_from(*metres);
        if (r.secondary_glyph) {
            const GlyphMeaning next = glyph_meaning(*r.secondary_glyph);
            if (next.kind == GlyphKind::Guidance) {
                Then t;
                t.glyph = *r.secondary_glyph;
                t.maneuver = next.maneuver;
                t.exit_number = next.exit_number;
                if (r.secondary_distance && r.secondary_unit) {
                    const AppDistance d{*r.secondary_distance, app_unit_of(*r.secondary_unit)};
                    if (d.unit != AppUnit::Unknown) t.distance = d;
                }
                g.then = t;
            }
        }
        if (r.total_distance && r.total_unit) {
            const AppDistance d{*r.total_distance, app_unit_of(*r.total_unit)};
            if (const auto m = to_metres(d)) {
                g.remaining = d;
                g.remaining_m = m;
            }
        }
        g.eta = r.eta;
        g.time_left = r.time_left;
        if (r.next_stop_set) {
            NextStop n;
            n.text = r.next_stop;
            g.next_stop = n;
        }
        publish(g, now);
    }
    void publish(const Guidance &g, std::uint64_t now) {
        latest_ = g;
        latest_ms_ = now;
        had_guidance_ = true;
        ++sequence_;
        ++published_total_;
    }

    bool session_up_ = false;
    std::uint32_t session_ = 0;
    bool have_packet_ = false;
    std::uint64_t last_packet_ms_ = 0;
    std::uint64_t link_since_ = 0;  // session start, or the first packet after a gap of link_timeout_ms
    bool guidance_seen_ = false;
    std::uint64_t guidance_ms_ = 0;  // the latest packet with any guidance record
    bool had_guidance_ = false;      // a step was published on this session
    std::optional<Guidance> latest_;
    std::uint64_t latest_ms_ = 0;
    std::uint32_t sequence_ = 0;
    std::uint32_t incomplete_ = 0, unsupported_ = 0, published_total_ = 0;
    std::uint64_t now_ = 0;
    k1g::StatusRecords status_;
    std::uint64_t clock_ms_ = 0, battery_ms_ = 0;
};

// ---- Adapter to the existing face --------------------------------------------------------------------------------
// What the Navigation and Hybrid faces draw beyond the v1 snapshot. The names follow the pod path's Extras so the face's
// consumer changes only its source. K1G has no phone-warning records (0x42 and 0x44 are never sent), so there is no
// warning field, and no "no distance" marker, so distance_missing is always false.
struct FaceExtras {
    bool fresh = false;                          // a published step is on show
    std::optional<Maneuver> then;                // the look-ahead maneuver, when the app sends one
    std::uint8_t then_exit = 0;                  // its roundabout exit, 0 when none
    std::uint8_t proximity = 0;                  // 0 far, then 1..5 at about 90, 70, 50, 30, 10 m
    std::optional<std::uint32_t> remaining_m;    // route distance remaining
    bool distance_missing = false;               // always false: K1G has no "no distance" sentinel
    bool imperial = false;                       // the app sends miles or feet
    AppDistance distance;                        // the main distance as the app sent it
    AppDistance remaining;                       // the route distance remaining as the app sent it
    std::optional<k1g::ClockHm> eta;             // arrival time at the final destination (12-hour hour has no AM/PM)
    std::optional<k1g::Duration> time_left;      // route time left
    bool has_next_stop = false;                  // optional "N min to <next stop>" text exists (read it from the state)
    std::uint8_t glyph = 0;                      // raw glyph code, for logs
};

struct Adapted {
    NavigationSnapshot snapshot;
    FaceExtras extras;
};

// Maps provider state to the snapshot GuidanceHold, CruiseGate and RouteSwitch already take:
//   session down -> Disconnected; session up but the app silent (packets lost) -> Stale; Fresh guidance -> Active, Rerouting or Arrived;
//   link up with no guidance for guidance_idle_ms -> Idle; link up otherwise (nothing yet, or a set that was incomplete or
//   not understood) -> Unavailable.
inline Adapted adapt(const NavState &st) {
    using S = ::mfd::NavState;
    Adapted out;
    auto &snap = out.snapshot;
    snap.session_id = st.session;
    snap.sequence = st.sequence;
    snap.received_ms = st.received_ms;
    if (!st.session_up) {
        snap.state = S::Disconnected;
        return out;
    }
    if (!st.link_up || st.availability == Availability::Stale) {
        snap.state = S::Stale;
        return out;
    }
    if (st.availability != Availability::Fresh || !st.guidance) {
        snap.state = st.idle ? S::Idle : S::Unavailable;
        return out;
    }
    const Guidance &g = *st.guidance;
    auto &e = out.extras;
    e.fresh = true;
    e.glyph = g.glyph;
    if (g.rerouting) {
        snap.state = S::Rerouting;
        return out;
    }
    if (g.arrived) {
        snap.state = S::Arrived;
        return out;
    }
    snap.state = S::Active;
    snap.maneuver = g.maneuver;
    snap.distance_m = g.distance_m;
    if (g.exit_number) snap.exit_number = g.exit_number;
    if (g.then) {
        e.then = g.then->maneuver;
        e.then_exit = g.then->exit_number;
    }
    e.proximity = g.proximity;
    e.remaining_m = g.remaining_m;
    if (g.distance) {
        e.distance = *g.distance;
        e.imperial = is_imperial(g.distance->unit);
    }
    if (g.remaining) e.remaining = *g.remaining;
    e.eta = g.eta;
    e.time_left = g.time_left;
    e.has_next_stop = g.next_stop.has_value();
    return out;
}
}  // namespace mfd::nav
