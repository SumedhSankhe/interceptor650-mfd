#pragma once
// K1G control-plane packets as a phone (the TripperDash++ iOS app) sends them to the board over UDP port 2000:
// framing, classification and decoding of the navigation (05/xx) and status (06/xx) records the board uses.
// Portable: no ESP-IDF, lwIP or mbedTLS dependency, no allocation. The RSA handshake itself (key generation and
// PKCS#1 v1.5 decryption) stays in board code; this header only frames, classifies and decodes packets.
//
// Sources for the wire layouts: the better-dash protocol notes (Apache-2.0) and TripperDash++ behaviour as recorded
// in docs/research/v1-v2-integration/6-app-source.md. No TripperDash++ code or tables are copied.
//
// Scope (owner, 2026-12-08): navigation, the phone battery and the connect-time clock only. Joystick, call, message
// and music segments are never parsed, stored or logged: anything this header does not name is ignored. The
// board answers phone heartbeats and handshake requests only; it sends no joystick or control records.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace mfd::k1g {

// UDP ports of the dash access point.
inline constexpr std::uint16_t control_port = 2000;  // the board listens here (phone -> board)
inline constexpr std::uint16_t reply_port = 2002;    // the phone listens here (board -> phone)
inline constexpr std::uint16_t video_port = 5000;    // RTP H.264 (not handled in this header)

inline constexpr std::size_t header_size = 17;  // outer_len, seg_count, pad, marker, "K1G ", seq
inline constexpr std::size_t segment_header_size = 4;
inline constexpr std::size_t max_segments = 24;
inline constexpr std::size_t rsa_ciphertext_size = 128;

inline constexpr std::array<std::uint8_t, 4> magic{0x4B, 0x31, 0x47, 0x20};  // "K1G "

// Segment families (type byte).
enum class Type : std::uint8_t {
    nav_info = 0x05,  // phone -> board: navigation records
    status = 0x06,    // phone -> board: status records
    auth = 0x07,      // board -> phone: handshake replies
    session = 0x08,   // phone -> board: handshake requests
};

struct Segment {
    std::uint8_t type = 0;
    std::uint8_t sub = 0;
    const std::uint8_t *payload = nullptr;  // points into the packet (decode) or the caller's buffer (build)
    std::size_t size = 0;
};

// A packet is accepted when it holds the "K1G " magic with at least the sequence byte after it. A segment whose
// declared length runs past the end of the packet ends the parse: it and anything after it is dropped (clamping
// instead would let a truncated packet half-update navigation state). Returns the number of segments written to
// out (at most max); a packet without the magic, or shorter than 8 bytes, gives 0.
inline std::size_t decode(const std::uint8_t *data, std::size_t size, Segment *out, std::size_t max) {
    if (!data || !out || size < 8) return 0;
    std::size_t k = size;
    for (std::size_t i = 0; i + magic.size() < size; ++i) {
        if (data[i] == magic[0] && data[i + 1] == magic[1] && data[i + 2] == magic[2] && data[i + 3] == magic[3]) {
            k = i;
            break;
        }
    }
    if (k == size) return 0;
    std::size_t off = k + magic.size() + 1;  // past the magic and the sequence byte
    std::size_t count = 0;
    while (off + segment_header_size <= size && count < max) {
        const std::size_t len = (std::size_t{data[off + 2]} << 8) | data[off + 3];
        if (off + segment_header_size + len > size) break;
        out[count++] = Segment{data[off], data[off + 1], data + off + segment_header_size, len};
        off += segment_header_size + len;
    }
    return count;
}

// True when the packet carries the "K1G " magic with the sequence byte after it, whether or not it holds segments.
// The link monitor uses this: a bare packet with no segments still shows the phone is there.
inline bool has_magic(const std::uint8_t *data, std::size_t size) {
    if (!data || size < 8) return false;
    for (std::size_t i = 0; i + magic.size() < size; ++i)
        if (data[i] == magic[0] && data[i + 1] == magic[1] && data[i + 2] == magic[2] && data[i + 3] == magic[3]) return true;
    return false;
}

// Header check: the magic is present and the declared outer length equals the packet length. A packet with no
// segments (a bare heartbeat) is valid.
inline bool envelope_valid(const std::uint8_t *data, std::size_t size) {
    if (!data || size < header_size) return false;
    if (((std::size_t{data[0]} << 8) | data[1]) != size) return false;
    return data[12] == magic[0] && data[13] == magic[1] && data[14] == magic[2] && data[15] == magic[3];
}

inline std::uint8_t sequence_of(const std::uint8_t *data, std::size_t size) { return size >= header_size ? data[16] : 0; }

// Builds a packet: outer_len, seg_count = segments + 1 (a real dash is documented to drop packets that carry the true
// count), pad, the 02 01 00 05 marker, the magic, the sequence byte, then the segments. Returns the packet size, or 0
// if it does not fit in cap.
inline std::size_t build_envelope(const Segment *segments, std::size_t count, std::uint8_t seq, std::uint8_t *out,
                                  std::size_t cap) {
    std::size_t total = header_size;
    for (std::size_t i = 0; i < count; ++i) total += segment_header_size + segments[i].size;
    if (!out || total > cap || total > 0xFFFF) return 0;
    out[0] = static_cast<std::uint8_t>(total >> 8);
    out[1] = static_cast<std::uint8_t>(total);
    out[2] = static_cast<std::uint8_t>((count + 1) >> 8);
    out[3] = static_cast<std::uint8_t>(count + 1);
    out[4] = out[5] = out[6] = out[7] = 0;
    out[8] = 0x02;
    out[9] = 0x01;
    out[10] = 0x00;
    out[11] = 0x05;
    for (std::size_t i = 0; i < magic.size(); ++i) out[12 + i] = magic[i];
    out[16] = seq;
    std::size_t off = header_size;
    for (std::size_t i = 0; i < count; ++i) {
        const Segment &s = segments[i];
        out[off++] = s.type;
        out[off++] = s.sub;
        out[off++] = static_cast<std::uint8_t>(s.size >> 8);
        out[off++] = static_cast<std::uint8_t>(s.size);
        for (std::size_t b = 0; b < s.size; ++b) out[off++] = s.payload[b];
    }
    return total;
}

// The 17-byte reply a dash sends to a phone heartbeat: a single 01 01 segment holding "K1G" 00 and a counter. It has
// no "K1G " magic and no marker, so build_envelope does not apply.
inline std::size_t build_heartbeat_ack(std::uint8_t counter, std::uint8_t *out, std::size_t cap) {
    constexpr std::size_t size = 17;
    if (!out || cap < size) return 0;
    const std::uint8_t bytes[size] = {0x00, 0x11, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x01,
                                      0x01, 0x00, 0x05, 0x4B, 0x31, 0x47, 0x00, counter};
    for (std::size_t i = 0; i < size; ++i) out[i] = bytes[i];
    return size;
}

// ---- Handshake (phone request, board reply) ----------------------------------------------------------------

enum class Kind {
    other,           // anything not named below: ignored
    request_pubkey,  // 08 04: the phone asks for the dash's RSA public key
    session_key,     // 08 00: 128-byte RSA-PKCS1v1.5 ciphertext of the Wi-Fi name and a 32-byte AES key
    heartbeat,       // 06 04: the phone's battery record, sent about once a second; the dash acks it
    clock,           // 06 06: the phone's local time (HH MM SS, binary), in the connect burst
    charging,        // 06 0F: phone charging flag
    nav_info,        // 05 xx: navigation record, see apply(NavRecords&, ...)
    projection,      // 06 05: projection flag
    decimal_flag,    // 06 0D: decimal-notation flag
};

inline Kind classify(const Segment &s) {
    if (s.type == static_cast<std::uint8_t>(Type::session)) {
        if (s.sub == 0x04) return Kind::request_pubkey;
        if (s.sub == 0x00 && s.size == rsa_ciphertext_size) return Kind::session_key;
        return Kind::other;
    }
    if (s.type == static_cast<std::uint8_t>(Type::status)) {
        switch (s.sub) {
        case 0x04: return Kind::heartbeat;
        case 0x05: return Kind::projection;
        case 0x06: return Kind::clock;
        case 0x0D: return Kind::decimal_flag;
        case 0x0F: return Kind::charging;
        default: return Kind::other;
        }
    }
    if (s.type == static_cast<std::uint8_t>(Type::nav_info)) return Kind::nav_info;
    return Kind::other;
}

// Board replies: the RSA modulus (07 00) and exponent (07 03) segments, and the auth result (07 01).
inline Segment modulus_segment(const std::uint8_t *modulus, std::size_t size) {
    return Segment{static_cast<std::uint8_t>(Type::auth), 0x00, modulus, size};
}
inline Segment exponent_segment(const std::uint8_t *exponent, std::size_t size) {
    return Segment{static_cast<std::uint8_t>(Type::auth), 0x03, exponent, size};
}
inline Segment auth_result_segment(bool ok) {
    static const std::uint8_t yes = 1, no = 0;
    return Segment{static_cast<std::uint8_t>(Type::auth), 0x01, ok ? &yes : &no, 1};
}

// ---- Navigation records ------------------------------------------------------------------------------------

// Unit byte of a distance record, as sent on the wire (better-dash: the unit is written as a decimal number, so
// "10" is the byte 0x10).
inline constexpr std::uint8_t unit_km_tenths = 0x10;
inline constexpr std::uint8_t unit_mi_tenths = 0x20;
inline constexpr std::uint8_t unit_metres = 0x30;
inline constexpr std::uint8_t unit_feet = 0x50;

// Glyph codes 0x5A and above hide the bubble; 0xFF in the secondary slot means "no look-ahead".
inline constexpr std::uint8_t glyph_hidden_min = 0x5A;
inline constexpr std::uint8_t glyph_no_look_ahead = 0xFF;

// ETA, wall-clock hour and minute at the destination. In the phone's 12-hour mode the hour is 1..12 with no
// AM/PM (TripperDash++ behaviour, docs/research/v1-v2-integration/6-app-source.md); the record cannot tell them apart.
struct ClockHm {
    std::uint8_t hour = 0;
    std::uint8_t minute = 0;
    bool operator==(const ClockHm &o) const { return hour == o.hour && minute == o.minute; }
};
// Route time left, from the six ASCII digits DDHHMM.
struct Duration {
    std::uint8_t days = 0;
    std::uint8_t hours = 0;
    std::uint8_t minutes = 0;
    std::uint32_t total_minutes() const { return (std::uint32_t{days} * 24u + hours) * 60u + minutes; }
    bool operator==(const Duration &o) const { return days == o.days && hours == o.hours && minutes == o.minutes; }
};
// The phone's local time of day from the connect burst (06/06), hour, minute and second as binary bytes.
struct ClockHms {
    std::uint8_t hour = 0;
    std::uint8_t minute = 0;
    std::uint8_t second = 0;
    bool operator==(const ClockHms &o) const { return hour == o.hour && minute == o.minute && second == o.second; }
};

inline constexpr std::size_t next_stop_max = 60;  // the record is a NUL-terminated field of at most 60 bytes

// The navigation records of one packet. The phone resends its whole set in one packet every second, so one
// NavRecords is "the record set of a tick". A field is empty until a record sets it. Fields marked "optional" in the
// app's behaviour (ETA, time left, next-stop text) are simply absent in some ticks.
struct NavRecords {
    std::optional<std::uint8_t> primary_glyph;    // 05/02
    std::optional<std::uint8_t> secondary_glyph;  // 05/03, the look-ahead
    std::optional<std::uint16_t> primary_distance;    // 05/04
    std::optional<std::uint16_t> secondary_distance;  // 05/05
    std::optional<std::uint8_t> primary_unit;     // 05/06
    std::optional<std::uint8_t> secondary_unit;   // 05/07
    std::optional<ClockHm> eta;                   // 05/08
    std::optional<std::uint16_t> total_distance;  // 05/09, distance to the final destination
    std::optional<std::uint8_t> total_unit;       // 05/46
    std::optional<bool> comma_decimal;            // 05/0A: 0xAA comma, 0x55 point
    std::optional<Duration> time_left;            // 05/0B
    // 05/01 is "N min to <next stop>" text, ASCII, in a NUL-terminated field (not a street name). It is optional route
    // text: never log it.
    std::array<char, next_stop_max + 1> next_stop{};
    bool next_stop_set = false;

    // True when any record that describes guidance (a glyph, distance, unit, ETA, total or time left) is set. The next-stop
    // text and the decimal flag are not guidance: the route-card keep-alive does not carry them either.
    bool has_guidance_fields() const {
        return primary_glyph || secondary_glyph || primary_distance || secondary_distance || primary_unit ||
               secondary_unit || eta || total_distance || total_unit || time_left;
    }
};

// The phone-status records the board keeps: the connect-time clock, the battery and charging flags, and the two
// notation flags. Everything else in the 06/xx family (GPS, signal, cellular level, temperature) is ignored.
struct StatusRecords {
    std::optional<ClockHms> clock;                // 06/06
    std::optional<std::uint8_t> battery_percent;  // 06/04, 0..100 (the wire byte is percent + 100)
    std::optional<bool> charging;                 // 06/0F: 0x55 charging, 0xAA not
    std::optional<bool> projection_on;            // 06/05: 0x55 on, 0xAA off
    std::optional<bool> decimal_flag_on;          // 06/0D: 0x55 on, 0xAA off
};

namespace detail {
inline bool be16(const Segment &s, std::uint16_t &out) {
    if (s.size != 2) return false;
    out = static_cast<std::uint16_t>((std::uint16_t{s.payload[0]} << 8) | s.payload[1]);
    return true;
}
inline bool digit(std::uint8_t c) { return c >= '0' && c <= '9'; }
inline unsigned two_digits(const std::uint8_t *p) { return unsigned(p[0] - '0') * 10u + unsigned(p[1] - '0'); }
inline bool flag_55_aa(const Segment &s, bool &out) {
    if (s.size != 1 || (s.payload[0] != 0x55 && s.payload[0] != 0xAA)) return false;
    out = s.payload[0] == 0x55;
    return true;
}
}  // namespace detail

// Applies one navigation segment (type 05) to the record set. Returns true if the segment was a known record with a
// well-formed payload. Everything else, including call, message and music records (05/21 and others), returns false and
// changes nothing. Values outside the clock ranges (hour above 23, minute above 59) are rejected: the board never
// shows a time it cannot read as one.
inline bool apply(NavRecords &nav, const Segment &s) {
    if (s.type != static_cast<std::uint8_t>(Type::nav_info)) return false;
    std::uint16_t v = 0;
    switch (s.sub) {
    case 0x01: {  // next-stop text
        if (s.size == 0 || s.size > next_stop_max + 1) return false;
        nav.next_stop.fill(0);
        for (std::size_t i = 0; i < s.size && i < next_stop_max; ++i) {
            if (s.payload[i] == 0) break;
            nav.next_stop[i] = static_cast<char>(s.payload[i]);
        }
        nav.next_stop_set = true;
        return true;
    }
    case 0x02:
        if (s.size != 1) return false;
        nav.primary_glyph = s.payload[0];
        return true;
    case 0x03:
        if (s.size != 1) return false;
        nav.secondary_glyph = s.payload[0];
        return true;
    case 0x04:
        if (!detail::be16(s, v)) return false;
        nav.primary_distance = v;
        return true;
    case 0x05:
        if (!detail::be16(s, v)) return false;
        nav.secondary_distance = v;
        return true;
    case 0x06:
        if (s.size != 1) return false;
        nav.primary_unit = s.payload[0];
        return true;
    case 0x07:
        if (s.size != 1) return false;
        nav.secondary_unit = s.payload[0];
        return true;
    case 0x08: {  // ETA, ASCII HHMM
        if (s.size != 4) return false;
        for (std::size_t i = 0; i < 4; ++i)
            if (!detail::digit(s.payload[i])) return false;
        const unsigned h = detail::two_digits(s.payload), m = detail::two_digits(s.payload + 2);
        if (h > 23 || m > 59) return false;
        nav.eta = ClockHm{static_cast<std::uint8_t>(h), static_cast<std::uint8_t>(m)};
        return true;
    }
    case 0x09:
        if (!detail::be16(s, v)) return false;
        nav.total_distance = v;
        return true;
    case 0x0A: {
        bool point = false;
        if (!detail::flag_55_aa(s, point)) return false;
        nav.comma_decimal = !point;
        return true;
    }
    case 0x0B: {  // time left, ASCII DDHHMM
        if (s.size != 6) return false;
        for (std::size_t i = 0; i < 6; ++i)
            if (!detail::digit(s.payload[i])) return false;
        const unsigned d = detail::two_digits(s.payload), h = detail::two_digits(s.payload + 2),
                       m = detail::two_digits(s.payload + 4);
        if (h > 23 || m > 59) return false;
        nav.time_left = Duration{static_cast<std::uint8_t>(d), static_cast<std::uint8_t>(h), static_cast<std::uint8_t>(m)};
        return true;
    }
    case 0x46:
        if (s.size != 1) return false;
        nav.total_unit = s.payload[0];
        return true;
    default:
        return false;  // including 05/54 (ETA format flag) and 05/55 (time-left unit): no meaning for the board
    }
}

// Applies one status segment (type 06) to the status records. Same rule: true only for a known, well-formed record.
// 06/04 holds the battery percent plus 100 (TripperDash++ behaviour: 0xA2 is 62 %); a byte below 100 or above 200 is
// rejected. 06/06 holds hour, minute and second as three binary bytes.
inline bool apply(StatusRecords &st, const Segment &s) {
    if (s.type != static_cast<std::uint8_t>(Type::status)) return false;
    bool flag = false;
    switch (s.sub) {
    case 0x04:
        if (s.size != 1 || s.payload[0] < 100 || s.payload[0] > 200) return false;
        st.battery_percent = static_cast<std::uint8_t>(s.payload[0] - 100);
        return true;
    case 0x05:
        if (!detail::flag_55_aa(s, flag)) return false;
        st.projection_on = flag;
        return true;
    case 0x06:
        if (s.size != 3 || s.payload[0] > 23 || s.payload[1] > 59 || s.payload[2] > 59) return false;
        st.clock = ClockHms{s.payload[0], s.payload[1], s.payload[2]};
        return true;
    case 0x0D:
        if (!detail::flag_55_aa(s, flag)) return false;
        st.decimal_flag_on = flag;
        return true;
    case 0x0F:
        if (!detail::flag_55_aa(s, flag)) return false;
        st.charging = flag;
        return true;
    default:
        return false;
    }
}

}  // namespace mfd::k1g
