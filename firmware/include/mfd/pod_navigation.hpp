#pragma once
// Tripper pod navigation frames, as the official Royal Enfield app writes them to the pod, translated to the
// project's v1 navigation frame (docs/protocol/navigation-ble.md) for Application::ingest(NavigationEvent).
// Portable: no ESP-IDF or NimBLE dependency.
//
// Sources (docs/verification/phone/tripper-pod.md):
// - Measured on the owner's pod and iPhone, 2026-12-02: every frame is 20 bytes, 18 payload bytes then
//   CRC-16/CCITT-FALSE over bytes 0-17, big-endian in bytes 18-19; navigation frames start with 0x10 and arrive
//   every 1.3-1.4 s while a route is active.
// - Community-documented (owner decision 2026-12-03: use as the working default and correct only what a capture
//   contradicts): the field layout and icon codes from wazetripper docs/PROTOCOL.md (Apache-2.0, sections
//   "Navigation" and "6. Icon codes"), left-hand roundabout exit codes 0x0B-0x13 as photographed by OpenTripper,
//   and the mile and foot units listed by Cruizer. Facts only; no code is copied.
//
// Only meanings listed in an Interpretation are used: an icon or unit that is not listed gives "unavailable",
// never a guessed maneuver. The v1 frame has 10 maneuver values, and the extended values 10-19 (ADR-020, proposed)
// add sharp turns, direction-specific U-turns and roundabouts, merges and exits. Icons with no extended value still
// map to the nearest arrow; the mapping is documented in community_icons below.
#include "mfd/navigation.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <cstdio>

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

// Guidance: an arrow with a distance. Destination: guidance while far, "arrived" at distance 0. Rerouting: the
// app is computing a new route; no arrow or distance.
enum class IconKind : std::uint8_t { Guidance, Destination, Rerouting };

struct IconMeaning {
    std::uint8_t icon;
    Maneuver maneuver;          // never Maneuver::Unknown, except for IconKind::Rerouting
    std::uint8_t exit_number;   // nonzero only for a roundabout (is_roundabout)
    IconKind kind = IconKind::Guidance;
};

// One distance count is millimetres_num / millimetres_den mm.
struct UnitMeaning {
    std::uint8_t unit;
    std::uint32_t millimetres_num;  // nonzero
    std::uint32_t millimetres_den;  // nonzero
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

// Community-documented icons (wazetripper section 6 unless noted), mapped to the nearest v1 maneuver. Values 10-19
// are the extended maneuvers (ADR-020, proposed); they are used only where the community meaning is clear.
inline constexpr IconMeaning community_icons[] = {
    {0x00, Maneuver::Straight, 0, IconKind::Destination},  // destination ahead
    {0x01, Maneuver::Left, 0, IconKind::Destination},      // destination on the left
    {0x02, Maneuver::Right, 0, IconKind::Destination},     // destination on the right
    {0x03, Maneuver::MergeRight, 0},    // merge right
    {0x04, Maneuver::MergeLeft, 0},     // merge left
    {0x05, Maneuver::KeepRight, 0},     // fork right
    {0x06, Maneuver::KeepLeft, 0},      // fork left
    {0x07, Maneuver::ExitRight, 0},     // off-ramp right
    {0x08, Maneuver::ExitLeft, 0},      // off-ramp left
    {0x09, Maneuver::Straight, 0},
    {0x0A, Maneuver::RoundaboutClockwise, 0},    // roundabout (clockwise), base
    // Left-hand traffic roundabout exits 1-9: 0x0B + (exit - 1) (wazetripper; photographed by OpenTripper).
    {0x0B, Maneuver::RoundaboutClockwise, 1}, {0x0C, Maneuver::RoundaboutClockwise, 2},
    {0x0D, Maneuver::RoundaboutClockwise, 3}, {0x0E, Maneuver::RoundaboutClockwise, 4},
    {0x0F, Maneuver::RoundaboutClockwise, 5}, {0x10, Maneuver::RoundaboutClockwise, 6},
    {0x11, Maneuver::RoundaboutClockwise, 7}, {0x12, Maneuver::RoundaboutClockwise, 8},
    {0x13, Maneuver::RoundaboutClockwise, 9},
    {0x14, Maneuver::Left, 0},
    {0x15, Maneuver::Right, 0},
    {0x16, Maneuver::SharpLeft, 0},     // sharp left
    {0x17, Maneuver::SharpRight, 0},    // sharp right
    {0x18, Maneuver::SlightLeft, 0},    // slight left / keep left
    {0x19, Maneuver::SlightRight, 0},   // slight right / keep right
    {0x1A, Maneuver::UTurnClockwise, 0},         // U-turn (clockwise)
    {0x1B, Maneuver::Straight, 0},      // merge
    {0x1C, Maneuver::Unknown, 0, IconKind::Rerouting},  // re-routing (some sources disagree)
    {0x1D, Maneuver::Right, 0},         // on-ramp right
    {0x1E, Maneuver::Left, 0},          // on-ramp left (some sources disagree)
    {0x1F, Maneuver::SlightRight, 0},   // on-ramp slight right (some sources disagree)
    {0x20, Maneuver::SlightLeft, 0},    // on-ramp slight left
    {0x21, Maneuver::Right, 0},         // on-ramp sharp right
    {0x22, Maneuver::Left, 0},          // on-ramp sharp left
    {0x27, Maneuver::KeepRight, 0},     // exit/keep right (soft)
    {0x28, Maneuver::KeepLeft, 0},      // exit/keep left (soft)
    {0x2B, Maneuver::KeepLeft, 0},      // keep lane, highlight left
    {0x2C, Maneuver::KeepRight, 0},     // keep lane, highlight right
    {0x2D, Maneuver::ExitRight, 0},     // off-ramp slight right (sharp exit)
    {0x2E, Maneuver::ExitLeft, 0},      // off-ramp slight left (sharp exit)
    {0x2F, Maneuver::KeepRight, 0},     // off-ramp keep/sharp right
    {0x30, Maneuver::KeepLeft, 0},      // off-ramp keep/sharp left
    {0x31, Maneuver::RoundaboutCounterClockwise, 0},    // roundabout (counter-clockwise), base
    // Right-hand traffic roundabout exits 1-9: 0x32 + (exit - 1).
    {0x32, Maneuver::RoundaboutCounterClockwise, 1}, {0x33, Maneuver::RoundaboutCounterClockwise, 2},
    {0x34, Maneuver::RoundaboutCounterClockwise, 3}, {0x35, Maneuver::RoundaboutCounterClockwise, 4},
    {0x36, Maneuver::RoundaboutCounterClockwise, 5}, {0x37, Maneuver::RoundaboutCounterClockwise, 6},
    {0x38, Maneuver::RoundaboutCounterClockwise, 7}, {0x39, Maneuver::RoundaboutCounterClockwise, 8},
    {0x3A, Maneuver::RoundaboutCounterClockwise, 9},
    {0x3C, Maneuver::Straight, 0},      // depart (seen on the owner's capture)
    {0x3D, Maneuver::UTurnCounterClockwise, 0},  // U-turn (counter-clockwise)
    // Not mapped, so "unavailable": 0x3E/0x3F ferry, 0x42 no mobile data, 0x44 low battery, 0xFF blank.
};

// Units: 1 metres and 2 "km x 10" (wazetripper); 3 "mi x 10" and 4 feet (Cruizer).
inline constexpr UnitMeaning community_units[] = {
    {0x01, 1000, 1},
    {0x02, 100000, 1},
    {0x03, 1609344, 10},
    {0x04, 3048, 10},
};

inline constexpr Interpretation community_interpretation{community_icons,
                                                         sizeof community_icons / sizeof community_icons[0],
                                                         community_units,
                                                         sizeof community_units / sizeof community_units[0]};

// ---- Gen3 extras ---------------------------------------------------------------------------------------------------
// What the gen3 Navigation and Hybrid screens draw beyond the v1 frame (docs/research/mfd-hmi-gen3.md). The v1 frame
// has no field for any of it, so the board keeps it beside the navigation store. Meanings follow the 2026-12-03 ride
// (docs/verification/phone/tripper-pod.md, "First ride with the unified image") and remain hypotheses where marked.
// "No distance": the app marks a depart step that has no real distance with a count near 0xFFFF (negative as a signed
// 16-bit value). Seen: 0xFFF6 in metres after reroutes (2026-12-03 ride) and 0xFFE0 in feet at route starts and
// restarts (2026-12-05 walk). Real counts stay small because the app changes unit first (metres to km x 10 below
// 1000 m, feet to mi x 10 near 0.1 mi; largest real counts seen: 950 m and 492 ft), and a count of 0xFF00 in the
// largest units would be about 6,500 km or mi. So every count from 0xFF00 up is treated as "none", in any unit.
inline constexpr std::uint16_t distance_none_min = 0xFF00;
inline constexpr bool distance_is_none(std::uint16_t count) { return count >= distance_none_min; }
inline constexpr std::uint8_t icon_no_mobile_data = 0x42, icon_phone_battery_low = 0x44;  // community notes

enum class PhoneWarning : std::uint8_t { None, NoMobileData, PhoneBatteryLow };

// The unit the app sent a distance in (owner decision 2026-12-12: the face shows the app's own unit). Unit codes 1-4
// are the community table above; Unknown is any other code, and then the board's own formatting applies.
enum class AppUnit : std::uint8_t { Unknown, Metres, KmTenths, MilesTenths, Feet };
inline constexpr AppUnit app_unit_of(std::uint8_t code) {
    switch (code) {
    case 0x01: return AppUnit::Metres;
    case 0x02: return AppUnit::KmTenths;
    case 0x03: return AppUnit::MilesTenths;
    case 0x04: return AppUnit::Feet;
    default: return AppUnit::Unknown;
    }
}

// A distance as the app sent it: the raw count with its unit.
struct AppDistance {
    std::uint16_t count = 0;
    AppUnit unit = AppUnit::Unknown;
};

// Text for an app distance, in the app's own unit. Measured on the 2026-12-12 night ride (LOG00074): miles come as
// tenths ("0.4 mi") down to 0.1 mi, then feet from 492 ft in steps of about 33 ft (10 m). Feet are rounded to 10 ft
// (492 -> "490 ft", 459 -> "460 ft") and shown exactly below 10 ft. Metres and tenths of km follow the same
// pattern ("950 m", "1.2 km"). Returns an empty string for an unknown unit, so the caller keeps the board's formatting.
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

struct Extras {
    std::optional<Maneuver> then;                 // byte 7: the maneuver after this one, when the app sends one
    std::uint8_t then_exit = 0;                   // its roundabout exit, 0 when none
    std::uint8_t proximity = 0;                   // byte 6: 0 far, then 1..5 at about 90, 70, 50, 30, 10 m (hypothesis)
    std::optional<std::uint32_t> remaining_m;     // bytes 11-13: route distance remaining (ride record), in metres
    bool distance_missing = false;                // the main distance is a "none" marker (0xFF00 and up): draw a dash
    bool imperial = false;                        // the app sends miles or feet (units 3 and 4)
    AppDistance distance;                         // bytes 3-5: the main distance as the app sent it (not a "none" marker)
    AppDistance remaining;                        // bytes 11-13: the route distance remaining as the app sent it
    PhoneWarning warning = PhoneWarning::None;    // the frame is a phone warning, not guidance (hypothesis)
};

namespace detail {
inline std::optional<std::uint32_t> to_metres(std::uint32_t count, const UnitMeaning *unit) {
    if (!unit || !unit->millimetres_num || !unit->millimetres_den) return std::nullopt;
    const std::uint64_t mm = std::uint64_t{count} * unit->millimetres_num / unit->millimetres_den;
    return static_cast<std::uint32_t>((mm + 500) / 1000);
}
} // namespace detail

inline Extras extras_from(const PodNavFields &f, const Interpretation &meaning = community_interpretation) {
    Extras e;
    if (f.icon == icon_no_mobile_data) e.warning = PhoneWarning::NoMobileData;
    if (f.icon == icon_phone_battery_low) e.warning = PhoneWarning::PhoneBatteryLow;
    if (f.next_icon != 0xFF) {
        if (const auto *next = meaning.icon(f.next_icon); next && next->maneuver != Maneuver::Unknown) {
            e.then = next->maneuver;
            e.then_exit = next->exit_number;
        }
    }
    const unsigned step = f.b6 >> 4;
    e.proximity = step <= 4 ? static_cast<std::uint8_t>(step + 1) : 0;
    const std::uint16_t remaining = static_cast<std::uint16_t>((std::uint16_t{f.bottom[0]} << 8) | f.bottom[1]);
    e.remaining_m = detail::to_metres(remaining, meaning.unit(f.bottom[2]));
    e.distance_missing = distance_is_none(f.distance);
    e.imperial = f.unit == 3 || f.unit == 4;
    e.distance = {f.distance, app_unit_of(f.unit)};
    e.remaining = {remaining, app_unit_of(f.bottom[2])};
    return e;
}

using V1Frame = std::array<std::uint8_t, navigation_frame_size>;

// Builds v1 frames for one phone link: one session id per link, sequence from 1. Feed it every CRC-valid frame
// the app writes; it answers only navigation frames. A recognised maneuver with a recognised unit gives an
// active snapshot; anything else gives an explicit "unavailable" snapshot, which keeps the board's freshness
// tied to the app's own resend cadence.
class Translator {
public:
    explicit Translator(Interpretation interpretation = community_interpretation) : meaning_(interpretation) {}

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
        // A phone warning frame carries no guidance (hypothesis): it changes nothing, so the last guidance stays.
        if (fields->icon == icon_no_mobile_data || fields->icon == icon_phone_battery_low) {
            --sequence_;
            return std::nullopt;
        }
        const auto *icon = meaning_.icon(fields->icon);
        const auto *unit = meaning_.unit(fields->unit);
        if (icon && icon->kind == IconKind::Rerouting) {
            out[1] = static_cast<std::uint8_t>(NavState::Rerouting);
            return out;
        }
        if (icon && icon->kind == IconKind::Destination && fields->distance == 0) {
            out[1] = static_cast<std::uint8_t>(NavState::Arrived);
            return out;
        }
        if (icon && unit && icon->maneuver != Maneuver::Unknown && unit->millimetres_num && unit->millimetres_den &&
            (icon->exit_number == 0 || is_roundabout(icon->maneuver))) {
            const std::uint64_t mm = std::uint64_t{fields->distance} * unit->millimetres_num / unit->millimetres_den;
            const std::uint64_t metres = (mm + 500) / 1000;
            if (metres <= std::numeric_limits<std::uint32_t>::max()) {
                out[1] = static_cast<std::uint8_t>(NavState::Active);
                out[2] = static_cast<std::uint8_t>(icon->maneuver);
                out[3] = static_cast<std::uint8_t>(1u | (icon->exit_number ? 2u : 0u));
                put32(out, 12, static_cast<std::uint32_t>(metres));
                out[16] = icon->exit_number;
            }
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
