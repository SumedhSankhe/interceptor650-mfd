#pragma once
// Ride-log lines for the TripperDash++ navigation link (MFD_MAPNAV): formats and the rules for when a line is written.
// Portable and deterministic: no I/O, no clock of its own, no allocation. The board's nav task calls the poll functions a few
// times a second and writes what they return through the console (so into the SD ride log).
//
//   NAV link ev=up|down session=<n> [reason=<text>]
//   NAV state state=<name> session=<n> seq=<n> glyph=0xNN dist=<count> unit=0xNN then=0xNN total=<count> total_unit=0xNN age_ms=<ms>
//   NAV stat t_s=<s> ... counters (format_stat)
//   LOAD t_s=<s> core0=<%> core1=<%> int_free=<B> int_min=<B> int_largest=<B> psram_free=<B> psram_min=<B> | task:core:% ...
//
// Privacy rule (owner, 2026-12-13): the next-stop, destination and road text is NEVER logged, and neither is a picture's
// content. A "NAV state" line carries only the glyph code, counts and ages; absent fields print "-". The raw wire values
// (glyph code, count, unit byte) are kept as the phone sent them so a log can be replayed.
#include "mfd/k1g_nav.hpp"
#include "mfd/map_view.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace mfd::navlog {

// The unit byte as it was on the wire (nav::app_unit_of is the other direction); 0 for an unknown unit.
inline constexpr std::uint8_t unit_byte(nav::AppUnit u) {
    switch (u) {
    case nav::AppUnit::Metres: return k1g::unit_metres;
    case nav::AppUnit::KmTenths: return k1g::unit_km_tenths;
    case nav::AppUnit::MilesTenths: return k1g::unit_mi_tenths;
    case nav::AppUnit::Feet: return k1g::unit_feet;
    case nav::AppUnit::Unknown: break;
    }
    return 0;
}

inline const char *state_name(::mfd::NavState s) {
    switch (s) {
    case ::mfd::NavState::Idle: return "idle";
    case ::mfd::NavState::Active: return "active";
    case ::mfd::NavState::Rerouting: return "rerouting";
    case ::mfd::NavState::Arrived: return "arrived";
    case ::mfd::NavState::Unavailable: return "unavailable";
    case ::mfd::NavState::Disconnected: return "disconnected";
    case ::mfd::NavState::Stale: return "stale";
    }
    return "?";
}

// The buffer the board formats a NAV line into. The longest line is the stat line with every counter at the largest u32 (tested).
inline constexpr std::size_t line_max = 640;

// True when snprintf wrote n characters into a buffer of cap without cutting them.
inline bool fit(int n, std::size_t cap) { return n > 0 && static_cast<std::size_t>(n) < cap; }

// Decides when the "NAV link" and "NAV state" lines are written. One instance, one calling task.
//  - link: a line whenever link_up changes ("up" when the phone's packets start, "down" when they stop or the session ends),
//    and a line when a new session starts while the link stays up. The reason text is the caller's last stated cause.
//  - state: a line at once when the adapted state class changes (active, idle, stale ...); a line when the published step
//    changes (glyph, distance, look-ahead, total), but not more often than min_state_gap_ms; and a line every max_state_gap_ms
//    while the step is unchanged, so a log shows the phone is still sending.
class NavLogger {
public:
    static constexpr std::uint64_t min_state_gap_ms = 1000;
    static constexpr std::uint64_t max_state_gap_ms = 10000;

    bool link_line(const nav::NavState &st, std::uint64_t, const char *reason, char *out, std::size_t cap) {
        const bool changed = st.link_up != link_up_ || (st.link_up && st.session != session_);
        if (!changed) return false;
        link_up_ = st.link_up;
        session_ = st.session;
        const int n = reason && reason[0] ? std::snprintf(out, cap, "NAV link ev=%s session=%u reason=%s", st.link_up ? "up" : "down",
                                                          unsigned(st.session), reason)
                                          : std::snprintf(out, cap, "NAV link ev=%s session=%u", st.link_up ? "up" : "down",
                                                          unsigned(st.session));
        return fit(n, cap);
    }

    bool state_line(const nav::NavState &st, std::uint64_t now_ms, char *out, std::size_t cap) {
        const auto adapted = nav::adapt(st);
        const auto cls = adapted.snapshot.state;
        Key key;
        key.cls = static_cast<std::uint8_t>(cls);
        key.session = st.session;
        if (st.guidance) {
            const auto &g = *st.guidance;
            key.glyph = g.glyph;
            if (g.distance) key.dist = g.distance->count, key.unit = unit_byte(g.distance->unit);
            if (g.then) key.then = g.then->glyph;
            if (g.remaining) key.total = g.remaining->count, key.total_unit = unit_byte(g.remaining->unit);
        }
        const bool first = !have_;
        const bool class_changed = first || key.cls != last_.cls || key.session != last_.session;
        const bool value_changed = !class_changed && !(key == last_);
        const std::uint64_t since = now_ms >= last_ms_ ? now_ms - last_ms_ : 0;
        if (!class_changed) {
            if (value_changed && since < min_state_gap_ms) return false;
            if (!value_changed && since < max_state_gap_ms) return false;
        }
        have_ = true;
        last_ = key;
        last_ms_ = now_ms;
        char glyph[8] = "-", dist[24] = "-", unit[8] = "-", then[8] = "-", total[24] = "-", total_unit[8] = "-", age[24] = "-";
        if (st.guidance) {
            std::snprintf(glyph, sizeof glyph, "0x%02X", unsigned(key.glyph));
            if (st.guidance->distance) {
                std::snprintf(dist, sizeof dist, "%u", unsigned(key.dist));
                std::snprintf(unit, sizeof unit, "0x%02X", unsigned(key.unit));
            }
            if (st.guidance->then) std::snprintf(then, sizeof then, "0x%02X", unsigned(key.then));
            if (st.guidance->remaining) {
                std::snprintf(total, sizeof total, "%u", unsigned(key.total));
                std::snprintf(total_unit, sizeof total_unit, "0x%02X", unsigned(key.total_unit));
            }
        }
        if (st.received_ms && now_ms >= st.received_ms)
            std::snprintf(age, sizeof age, "%llu", static_cast<unsigned long long>(now_ms - st.received_ms));
        const int n = std::snprintf(out, cap,
                                    "NAV state state=%s session=%u seq=%u glyph=%s dist=%s unit=%s then=%s total=%s total_unit=%s age_ms=%s",
                                    state_name(cls), unsigned(st.session), unsigned(st.sequence), glyph, dist, unit, then, total,
                                    total_unit, age);
        overflow_ = !fit(n, cap);
        return !overflow_;
    }
    // True when the last state_line() that was due did not fit its buffer (the board logs a marker then).
    bool overflowed() const { return overflow_; }

private:
    bool overflow_ = false;
    struct Key {
        std::uint8_t cls = 0;
        std::uint32_t session = 0;
        std::uint8_t glyph = 0xFF;
        std::uint16_t dist = 0;
        std::uint8_t unit = 0;
        std::uint8_t then = 0xFF;
        std::uint16_t total = 0;
        std::uint8_t total_unit = 0;
        bool operator==(const Key &o) const {
            return cls == o.cls && session == o.session && glyph == o.glyph && dist == o.dist && unit == o.unit && then == o.then &&
                   total == o.total && total_unit == o.total_unit;
        }
    };
    bool link_up_ = false;
    std::uint32_t session_ = 0;
    bool have_ = false;
    Key last_;
    std::uint64_t last_ms_ = 0;
};

// ---- Counters of the NAV stat line ---------------------------------------------------------------------------------
struct NavCounters {
    std::uint32_t stations = 0;          // Wi-Fi stations joined now
    std::uint32_t sessions = 0;          // K1G sessions established since boot
    std::uint32_t handshakes = 0;        // public-key requests seen
    std::uint32_t auth_fail = 0;         // session keys refused
    std::uint32_t key_limited = 0;       // session-key packets dropped by the per-peer rate limit (no decryption)
    std::uint32_t packets = 0;           // K1G packets received
    std::uint32_t heartbeats = 0;        // heartbeat acknowledgements sent
    std::uint32_t records = 0;           // packets that set a published navigation step
    std::uint32_t incomplete = 0;        // record sets that lacked glyph, distance or unit
    std::uint32_t unsupported = 0;       // record sets with a glyph or unit the board does not draw
    std::uint32_t rtp_packets = 0;
    std::uint32_t rtp_frames = 0;        // pictures assembled and handed to the decoder queue
    std::uint32_t rtp_lost = 0;          // RTP packets missing in the sequence
    std::uint32_t rtp_dropped = 0;       // pictures lost to damage, an incomplete picture or a full queue
    std::uint32_t rtp_waiting = 0;       // complete pictures discarded while waiting for an IDR
    std::uint32_t decoded = 0;           // pictures decoded and converted
    std::uint32_t decode_fail = 0;
    std::uint32_t drain_limit = 0;       // access units that hit the decoder call limit (the rest of the unit was not decoded)
    std::uint32_t decode_ms_avg = 0;     // mean decode time over the last stat interval, milliseconds
    std::uint32_t convert_ms_avg = 0;    // mean colour conversion time
    std::uint32_t shown = 0;             // 1 while the decoder is switched on (Nav++ on screen)
    std::uint32_t max_au_bytes = 0;      // largest picture assembled
    std::uint32_t frame_age_ms = 0;      // age of the newest decoded picture at this line (0 when none)
    const char *map_state = "-";         // mapnav::name of the Nav++ state
};

inline bool format_stat(char *out, std::size_t cap, std::uint32_t t_s, const NavCounters &c) {
    const int n = std::snprintf(
        out, cap,
        "NAV stat t_s=%u stations=%u sessions=%u handshakes=%u auth_fail=%u key_limited=%u pkts=%u hb=%u records=%u incomplete=%u unsupported=%u "
        "rtp_pkts=%u rtp_frames=%u rtp_lost=%u rtp_dropped=%u rtp_waiting=%u decoded=%u decode_fail=%u drain_limit=%u decode_ms=%u convert_ms=%u "
        "shown=%u au_max=%u frame_age_ms=%u map=%s",
        unsigned(t_s), unsigned(c.stations), unsigned(c.sessions), unsigned(c.handshakes), unsigned(c.auth_fail), unsigned(c.key_limited), unsigned(c.packets),
        unsigned(c.heartbeats), unsigned(c.records), unsigned(c.incomplete), unsigned(c.unsupported), unsigned(c.rtp_packets),
        unsigned(c.rtp_frames), unsigned(c.rtp_lost), unsigned(c.rtp_dropped), unsigned(c.rtp_waiting), unsigned(c.decoded),
        unsigned(c.decode_fail), unsigned(c.drain_limit), unsigned(c.decode_ms_avg), unsigned(c.convert_ms_avg), unsigned(c.shown), unsigned(c.max_au_bytes),
        unsigned(c.frame_age_ms), c.map_state ? c.map_state : "-");
    return fit(n, cap);
}

}  // namespace mfd::navlog
