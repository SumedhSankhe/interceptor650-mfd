#pragma once
// Tripper pod navigation frames, as the official Royal Enfield app writes them to the pod, translated to the
// project's v1 navigation frame (docs/protocol/navigation-ble.md) for Application::ingest(NavigationEvent).
// Portable: no ESP-IDF or NimBLE dependency.
//
// Facts and hypotheses (docs/verification-tripper-pod.md):
// - Measured on the owner's pod and iPhone, 2026-12-02: every frame is 20 bytes, 18 payload bytes then
//   CRC-16/CCITT-FALSE over bytes 0-17, big-endian in bytes 18-19; navigation frames start with 0x10 and arrive
//   every 1.3-1.4 s while a route is active.
// - Hypotheses from public projects, not yet confirmed by a capture with real turns: the field layout named in
//   PodNavFields, every icon value's meaning and every unit's scale.
//
// Only meanings listed in an Interpretation are used. `confirmed_interpretation` holds what the owner's captures
// support, and is empty today: no icon has been seen with its maneuver and no non-zero distance has been seen
// with its unit. So every navigation frame translates to "unavailable", never to a guessed maneuver. A capture
// adds entries there, with its evidence in the verification record.
#include "mfd/navigation.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace mfd::pod {
inline constexpr std::size_t frame_size = 20;
inline constexpr std::size_t payload_size = 18;
inline constexpr std::uint8_t op_navigation = 0x10;

// CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no final XOR.
inline std::uint16_t crc16(const std::uint8_t *data, std::size_t size) {
    std::uint16_t crc = 0xFFFF;
    for (std::size_t i = 0; i < size; ++i) {
        crc = static_cast<std::uint16_t>(crc ^ (std::uint16_t{data[i]} << 8));
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc & 0x8000) ? static_cast<std::uint16_t>((crc << 1) ^ 0x1021) : static_cast<std::uint16_t>(crc << 1);
    }
    return crc;
}

inline bool frame_valid(const std::uint8_t *frame, std::size_t size) {
    return frame && size == frame_size &&
           crc16(frame, payload_size) == static_cast<std::uint16_t>((std::uint16_t{frame[18]} << 8) | frame[19]);
}

// A raw split of a navigation frame. Names follow the public projects' layout (hypothesis); nothing here is
// interpreted. Two-byte fields are read big-endian.
struct PodNavFields {
    std::uint8_t b1 = 0;             // 0x45 on the owner's app, 0x11 in the public projects; meaning unknown
    std::uint8_t icon = 0;           // main maneuver icon
    std::uint16_t distance = 0;      // bytes 3-4
    std::uint8_t unit = 0;           // byte 5
    std::uint8_t b6 = 0;
    std::uint8_t next_icon = 0;      // byte 7
    std::uint16_t b8_9 = 0;
    std::uint8_t b10 = 0;
    std::array<std::uint8_t, 3> bottom{};  // bytes 11-13
};

// A CRC-valid navigation frame (opcode 0x10), or nothing.
inline std::optional<PodNavFields> split_navigation(const std::uint8_t *frame, std::size_t size) {
    if (!frame_valid(frame, size) || frame[0] != op_navigation) return std::nullopt;
    auto be16 = [frame](std::size_t at) {
        return static_cast<std::uint16_t>((std::uint16_t{frame[at]} << 8) | frame[at + 1]);
    };
    PodNavFields f;
    f.b1 = frame[1];
    f.icon = frame[2];
    f.distance = be16(3);
    f.unit = frame[5];
    f.b6 = frame[6];
    f.next_icon = frame[7];
    f.b8_9 = be16(8);
    f.b10 = frame[10];
    f.bottom = {frame[11], frame[12], frame[13]};
    return f;
}

struct IconMeaning {
    std::uint8_t icon;
    Maneuver maneuver;          // never Maneuver::Unknown
    std::uint8_t exit_number;   // nonzero only for Maneuver::Roundabout
};

struct UnitMeaning {
    std::uint8_t unit;
    std::uint32_t metres_per_count;  // nonzero
};

struct Interpretation {
    const IconMeaning *icons = nullptr;
    std::size_t icon_count = 0;
    const UnitMeaning *units = nullptr;
    std::size_t unit_count = 0;

    const IconMeaning *icon(std::uint8_t value) const {
        for (std::size_t i = 0; i < icon_count; ++i)
            if (icons[i].icon == value) return &icons[i];
        return nullptr;
    }
    const UnitMeaning *unit(std::uint8_t value) const {
        for (std::size_t i = 0; i < unit_count; ++i)
            if (units[i].unit == value) return &units[i];
        return nullptr;
    }
};

// What the owner's captures support (see the header comment). Empty as of 2026-12-02.
inline constexpr Interpretation confirmed_interpretation{};

using V1Frame = std::array<std::uint8_t, navigation_frame_size>;

// Builds v1 frames for one phone link: one session id per link, sequence from 1. Feed it every CRC-valid frame
// the app writes; it answers only navigation frames. A recognised maneuver with a recognised unit gives an
// active snapshot; anything else gives an explicit "unavailable" snapshot, which keeps the board's freshness
// tied to the app's own resend cadence.
class Translator {
public:
    explicit Translator(Interpretation interpretation = confirmed_interpretation) : meaning_(interpretation) {}

    // A new link. The session id must differ from the previous link's (Navigation refuses a reused one).
    void begin(std::uint32_t session_id) {
        session_ = session_id;
        sequence_ = 0;
        open_ = true;
    }
    void end() { open_ = false; }

    std::optional<V1Frame> translate(const std::uint8_t *frame, std::size_t size) {
        if (!open_ || sequence_ == std::numeric_limits<std::uint32_t>::max()) return std::nullopt;
        const auto fields = split_navigation(frame, size);
        if (!fields) return std::nullopt;
        V1Frame out{};
        out[0] = 1;  // version
        out[1] = static_cast<std::uint8_t>(NavState::Unavailable);
        put32(out, 4, session_);
        put32(out, 8, ++sequence_);
        const auto *icon = meaning_.icon(fields->icon);
        const auto *unit = meaning_.unit(fields->unit);
        if (icon && unit && icon->maneuver != Maneuver::Unknown && unit->metres_per_count &&
            (icon->exit_number == 0 || icon->maneuver == Maneuver::Roundabout) &&
            fields->distance <= std::numeric_limits<std::uint32_t>::max() / unit->metres_per_count) {
            out[1] = static_cast<std::uint8_t>(NavState::Active);
            out[2] = static_cast<std::uint8_t>(icon->maneuver);
            out[3] = static_cast<std::uint8_t>(1u | (icon->exit_number ? 2u : 0u));
            put32(out, 12, std::uint32_t{fields->distance} * unit->metres_per_count);
            out[16] = icon->exit_number;
        }
        return out;
    }

    std::uint32_t sequence() const { return sequence_; }

private:
    static void put32(V1Frame &frame, std::size_t at, std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) frame[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }

    Interpretation meaning_;
    std::uint32_t session_ = 0;
    std::uint32_t sequence_ = 0;
    bool open_ = false;
};
} // namespace mfd::pod
