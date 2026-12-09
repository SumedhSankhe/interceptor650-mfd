#pragma once
// v2 (local branch v2/wifi-nav, never merged to main): the dash side of the Tripper Dash's K1G control
// plane, as a phone sends it over UDP port 2000. Portable: no ESP-IDF, lwIP or mbedTLS dependency. The RSA
// handshake itself (key generation, PKCS#1 v1.5 decrypt) stays in the board code; this header only frames,
// classifies and decodes packets.
//
// Wire facts used here (envelope, TLV segments, handshake segment numbers, navigation records) were read
// from the protocol notes and the emulator in the open-source TripperDash++ project (a private local copy;
// its code is not copied and its licence does not allow copying it into this repository) and are NOT yet
// verified against a real phone or a real dash. Treat every layout below as a documented hypothesis until a
// capture or the TripperDash++ app on the bench confirms it.
//
// Scope (owner, 2026-12-08): navigation only. Joystick, call, message and music segments are never parsed,
// stored or logged: anything this header does not name is ignored.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace mfd::k1g {

// UDP ports and address of the dash access point.
inline constexpr std::uint16_t control_port = 2000;  // the dash listens here (phone -> dash)
inline constexpr std::uint16_t reply_port = 2002;    // the phone listens here (dash -> phone)
inline constexpr std::uint16_t video_port = 5000;    // RTP H.264 (not handled in this header)

inline constexpr std::size_t header_size = 17;  // outer_len, seg_count, pad, marker, "K1G ", seq
inline constexpr std::size_t segment_header_size = 4;
inline constexpr std::size_t max_segments = 24;
inline constexpr std::size_t rsa_ciphertext_size = 128;

inline constexpr std::array<std::uint8_t, 4> magic{0x4B, 0x31, 0x47, 0x20};  // "K1G "

// Segment families (type byte).
enum class Type : std::uint8_t {
    nav_info = 0x05,  // phone -> dash: navigation records
    status = 0x06,    // phone -> dash: status records
    auth = 0x07,      // dash -> phone: handshake replies
    session = 0x08,   // phone -> dash: handshake requests
};

struct Segment {
    std::uint8_t type = 0;
    std::uint8_t sub = 0;
    const std::uint8_t *payload = nullptr;  // points into the packet (decode) or the caller's buffer (build)
    std::size_t size = 0;
};

// A packet is accepted when it holds the "K1G " magic with at least the sequence byte after it. A segment
// whose declared length runs past the end of the packet ends the parse: it and anything after it is dropped
// (a reference emulator clamps instead; clamping would let a truncated packet half-update navigation state).
// Returns the number of segments written to out (at most max).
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

// Header check: the magic is present and the declared outer length equals the packet length. A packet with no
// segments (a bare heartbeat) is valid.
inline bool envelope_valid(const std::uint8_t *data, std::size_t size) {
    if (!data || size < header_size) return false;
    if (((std::size_t{data[0]} << 8) | data[1]) != size) return false;
    return data[12] == magic[0] && data[13] == magic[1] && data[14] == magic[2] && data[15] == magic[3];
}

inline std::uint8_t sequence_of(const std::uint8_t *data, std::size_t size) { return size >= header_size ? data[16] : 0; }

// Builds a packet: outer_len, seg_count = segments + 1 (the real dash is documented to drop packets that
// carry the true count), pad, the 02 01 00 05 marker, the magic, the sequence byte, then the segments.
// Returns the packet size, or 0 if it does not fit in cap.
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

// The 17-byte reply a dash sends to a phone heartbeat: a single 01 01 segment holding "K1G" 00 and a counter.
// It has no "K1G " magic and no marker, so build_envelope does not apply.
inline std::size_t build_heartbeat_ack(std::uint8_t counter, std::uint8_t *out, std::size_t cap) {
    constexpr std::size_t size = 17;
    if (!out || cap < size) return 0;
    const std::uint8_t bytes[size] = {0x00, 0x11, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x01,
                                      0x01, 0x00, 0x05, 0x4B, 0x31, 0x47, 0x00, counter};
    for (std::size_t i = 0; i < size; ++i) out[i] = bytes[i];
    return size;
}

// ---- Handshake (phone request, dash reply) -----------------------------------------------------------------

enum class Kind {
    other,           // anything not named below: ignored
    request_pubkey,  // 08 04: the phone asks for the dash's RSA public key
    session_key,     // 08 00: 128-byte RSA-PKCS1v1.5 ciphertext of the Wi-Fi name and a 32-byte AES key
    heartbeat,       // 06 04: the phone's battery record, sent about once a second; the dash acks it
    nav_info,        // 05 xx: navigation record, see apply()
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
        if (s.sub == 0x04) return Kind::heartbeat;
        if (s.sub == 0x05) return Kind::projection;
        if (s.sub == 0x0D) return Kind::decimal_flag;
        return Kind::other;
    }
    if (s.type == static_cast<std::uint8_t>(Type::nav_info)) return Kind::nav_info;
    return Kind::other;
}

// Dash replies: the RSA modulus (07 00) and exponent (07 03) segments, and the auth result (07 01).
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

// Unit byte of a distance record (as sent on the wire).
inline constexpr std::uint8_t unit_km_tenths = 0x10;
inline constexpr std::uint8_t unit_mi_tenths = 0x20;
inline constexpr std::uint8_t unit_metres = 0x30;
inline constexpr std::uint8_t unit_feet = 0x50;

struct Distance {
    std::uint16_t value = 0;  // big-endian on the wire; its unit is in the matching unit byte
    std::uint8_t unit = 0;
};

// What the phone has told the board about the active route. Every field is "unknown" until a record sets it;
// a record the phone stops sending is not cleared here: the owner of this struct applies staleness by time.
struct ActiveNav {
    std::optional<std::uint8_t> primary_maneuver;    // glyph code; 0x5A..0xFF hide the bubble
    std::optional<std::uint8_t> secondary_maneuver;  // look-ahead glyph; 0xFF hides it
    std::optional<std::uint16_t> primary_distance;
    std::optional<std::uint8_t> primary_unit;
    std::optional<std::uint16_t> secondary_distance;
    std::optional<std::uint8_t> secondary_unit;
    std::optional<std::uint16_t> total_distance;
    std::optional<std::uint8_t> total_unit;
    std::optional<std::array<char, 4>> eta;        // ASCII digits HHMM
    std::optional<std::array<char, 6>> remaining;  // ASCII digits DDHHMM
    std::optional<std::uint8_t> projection;        // 0x55 on, 0xAA off
    std::optional<std::uint8_t> decimal_flag;      // 0x55 on, 0xAA off
    std::array<char, 61> road{};                   // NUL-terminated, at most 60 bytes
    bool road_set = false;
    std::optional<bool> comma_decimal;  // 0xAA comma, 0x55 point
};

inline bool be16(const Segment &s, std::uint16_t &out) {
    if (s.size != 2) return false;
    out = static_cast<std::uint16_t>((std::uint16_t{s.payload[0]} << 8) | s.payload[1]);
    return true;
}

// Applies one navigation or status segment to the state. Returns true if the segment was a known record with
// a well-formed payload. Everything else, including call, message and music records, returns false and
// changes nothing.
inline bool apply(ActiveNav &nav, const Segment &s) {
    std::uint16_t v = 0;
    if (s.type == static_cast<std::uint8_t>(Type::nav_info)) {
        switch (s.sub) {
        case 0x01:  // road name, ASCII, NUL terminated
            if (s.size == 0 || s.size > 61) return false;
            for (std::size_t i = 0; i < nav.road.size(); ++i) nav.road[i] = 0;
            for (std::size_t i = 0; i < s.size && i < 60; ++i) {
                if (s.payload[i] == 0) break;
                nav.road[i] = static_cast<char>(s.payload[i]);
            }
            nav.road_set = true;
            return true;
        case 0x02:
            if (s.size != 1) return false;
            nav.primary_maneuver = s.payload[0];
            return true;
        case 0x03:
            if (s.size != 1) return false;
            nav.secondary_maneuver = s.payload[0];
            return true;
        case 0x04:
            if (!be16(s, v)) return false;
            nav.primary_distance = v;
            return true;
        case 0x05:
            if (!be16(s, v)) return false;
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
        case 0x08: {
            if (s.size != 4) return false;
            std::array<char, 4> t{};
            for (std::size_t i = 0; i < 4; ++i) t[i] = static_cast<char>(s.payload[i]);
            nav.eta = t;
            return true;
        }
        case 0x09:
            if (!be16(s, v)) return false;
            nav.total_distance = v;
            return true;
        case 0x0A:
            if (s.size != 1 || (s.payload[0] != 0x55 && s.payload[0] != 0xAA)) return false;
            nav.comma_decimal = s.payload[0] == 0xAA;
            return true;
        case 0x0B: {
            if (s.size != 6) return false;
            std::array<char, 6> t{};
            for (std::size_t i = 0; i < 6; ++i) t[i] = static_cast<char>(s.payload[i]);
            nav.remaining = t;
            return true;
        }
        case 0x46:
            if (s.size != 1) return false;
            nav.total_unit = s.payload[0];
            return true;
        default:
            return false;  // including 0x54 (ETA format flag) and 0x55 (remaining-time unit): no meaning for the board
        }
    }
    if (s.type == static_cast<std::uint8_t>(Type::status)) {
        if (s.sub == 0x05 && s.size == 1) {
            nav.projection = s.payload[0];
            return true;
        }
        if (s.sub == 0x0D && s.size == 1) {
            nav.decimal_flag = s.payload[0];
            return true;
        }
    }
    return false;
}

}  // namespace mfd::k1g
