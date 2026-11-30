#pragma once
// Portable decoding of the Bluetooth SIG Current Time Service (CTS 1.1, service 0x1805)
// as served by a phone, and the trust decision for converting it to UTC.
// No I/O and no allocation. Byte layouts follow the GATT Specification Supplement:
// Current Time (0x2A2B) and Local Time Information (0x2A0F).
#include "mfd/clock.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace mfd::cts {
constexpr std::uint16_t service_uuid = 0x1805;
constexpr std::uint16_t current_time_uuid = 0x2a2b;
constexpr std::uint16_t local_time_information_uuid = 0x2a0f;
constexpr std::size_t current_time_size = 10;
constexpr std::size_t local_time_information_size = 2;

// Adjust Reason bit field (bits 4-7 reserved for future use).
namespace adjust {
constexpr std::uint8_t manual = 0x01;
constexpr std::uint8_t external_reference = 0x02;
constexpr std::uint8_t time_zone_change = 0x04;
constexpr std::uint8_t dst_change = 0x08;
} // namespace adjust

// Current Time = Exact Time 256 (Day Date Time + Fractions256) + Adjust Reason.
// The date and time are the server's local time.
struct CurrentTime {
    CivilTime local;           // weekday derived from the date (0 = Sunday)
    unsigned day_of_week = 0;  // as received: 1 = Monday ... 7 = Sunday, 0 = unknown
    unsigned fractions256 = 0; // 1/256 s
    std::uint8_t adjust_reason = 0;
};

enum class CurrentTimeStatus { Ok, Length, DateUnknown, Invalid, WeekdayMismatch };

inline std::string_view name(CurrentTimeStatus status) {
    constexpr std::array names{"ok", "length", "date-unknown", "invalid", "weekday-mismatch"};
    return names.at(static_cast<unsigned>(status));
}

struct CurrentTimeReading {
    CurrentTimeStatus status = CurrentTimeStatus::Length;
    std::optional<CurrentTime> value;
};

// Year 1582-9999 and month/day 1-based; 0 in year, month or day means "not known".
inline CurrentTimeReading decode_current_time(const std::uint8_t *data, std::size_t size) {
    if (!data || size != current_time_size) return {CurrentTimeStatus::Length, {}};
    const unsigned year = data[0] | static_cast<unsigned>(data[1]) << 8;
    const unsigned month = data[2], day = data[3], hour = data[4], minute = data[5], second = data[6];
    if (year == 0 || month == 0 || day == 0) return {CurrentTimeStatus::DateUnknown, {}};
    if (year < 1582 || year > 9999 || month > 12 || day > days_in_month(year, month) || hour > 23 ||
        minute > 59 || second > 59 || data[7] > 7) {
        return {CurrentTimeStatus::Invalid, {}};
    }
    CurrentTime time;
    time.local.year = year;
    time.local.month = month;
    time.local.day = day;
    time.local.hour = hour;
    time.local.minute = minute;
    time.local.second = second;
    time.local.weekday = weekday_from_days(days_from_civil(year, month, day));
    time.day_of_week = data[7];
    time.fractions256 = data[8];
    time.adjust_reason = data[9];
    // A known Day of Week (1 = Monday ... 7 = Sunday) must agree with the date.
    if (time.day_of_week != 0 && time.day_of_week % 7 != time.local.weekday)
        return {CurrentTimeStatus::WeekdayMismatch, {}};
    return {CurrentTimeStatus::Ok, time};
}

enum class LocalTimeStatus { Ok, Length, ZoneUnknown, DstUnknown, Invalid };

inline std::string_view name(LocalTimeStatus status) {
    constexpr std::array names{"ok", "length", "zone-unknown", "dst-unknown", "invalid"};
    return names.at(static_cast<unsigned>(status));
}

// Offsets in minutes east of UTC.
struct LocalTimeInformation {
    std::int32_t zone_minutes = 0; // standard offset, 15-minute steps, -720..+840
    std::int32_t dst_minutes = 0;  // 0, 30, 60 or 120
    std::int32_t total() const { return zone_minutes + dst_minutes; }
};

struct LocalTimeReading {
    LocalTimeStatus status = LocalTimeStatus::Length;
    std::optional<LocalTimeInformation> value;
};

// Time Zone: sint8, 15-minute units, -48..+56, -128 = unknown.
// DST Offset: 0 standard, 2 half-hour, 4 daylight (+1 h), 8 double (+2 h), 255 = unknown.
inline LocalTimeReading decode_local_time_information(const std::uint8_t *data, std::size_t size) {
    if (!data || size != local_time_information_size) return {LocalTimeStatus::Length, {}};
    const auto zone = static_cast<std::int8_t>(data[0]);
    if (zone == -128) return {LocalTimeStatus::ZoneUnknown, {}};
    if (data[1] == 255) return {LocalTimeStatus::DstUnknown, {}};
    if (zone < -48 || zone > 56) return {LocalTimeStatus::Invalid, {}};
    std::int32_t dst = 0;
    switch (data[1]) {
    case 0: dst = 0; break;
    case 2: dst = 30; break;
    case 4: dst = 60; break;
    case 8: dst = 120; break;
    default: return {LocalTimeStatus::Invalid, {}};
    }
    return {LocalTimeStatus::Ok, LocalTimeInformation{zone * 15, dst}};
}

// Security of the link at the time the value was received.
struct LinkSecurity {
    bool encrypted = false;
    bool authenticated = false; // MITM-protected pairing
    bool bonded = false;
    unsigned key_size = 0;
};

constexpr bool trusted_link(const LinkSecurity &link) {
    return link.encrypted && link.authenticated && link.bonded && link.key_size == 16;
}

enum class Reason {
    Trusted,
    // Unverified: UTC is computed but must not set the trusted clock.
    LinkNotTrusted,
    OffsetsUnconfirmed,
    JumpFromReference,
    // Rejected: no UTC is produced.
    CurrentTimeInvalid,
    LocalTimeMissing,
    LocalTimeInvalid,
    BeforeMinimum,
    AfterMaximum,
};

inline std::string_view name(Reason reason) {
    constexpr std::array names{"trusted", "link-not-trusted", "offsets-unconfirmed", "jump-from-reference", "current-time-invalid",
                               "local-time-missing", "local-time-invalid", "before-minimum", "after-maximum"};
    return names.at(static_cast<unsigned>(reason));
}

struct Policy {
    std::int64_t minimum_unix_s = 0;                         // firmware floor
    std::int64_t maximum_unix_s = 4102444799;                // 2099-12-31T23:59:59Z, the RTC's last year
    std::int64_t max_unexplained_jump_ms = 300 * 1000;       // against a trusted reference
};

// An independent UTC estimate for the same instant, for example a trusted RTC advanced
// by the monotonic timer.
struct Reference {
    std::int64_t unix_ms = 0;
};

struct Conversion {
    Reason reason = Reason::CurrentTimeInvalid;
    std::optional<std::int64_t> unix_ms;   // UTC; present for trusted and unverified results
    std::int32_t offset_minutes = 0;       // zone + DST applied
    std::optional<std::int64_t> jump_ms;   // UTC minus reference, when a reference was given

    ClockQuality quality() const {
        if (!unix_ms) return ClockQuality::Unknown;
        return reason == Reason::Trusted ? ClockQuality::Trusted : ClockQuality::Unverified;
    }

    Timestamp timestamp() const {
        if (!unix_ms) return {};
        return {*unix_ms, quality()};
    }
};

// Whether the Local Time Information belongs to the same instant as the Current Time.
// Current Time and Local Time Information are separate characteristics, so a zone change
// can fall between reading them, and a Current Time notification carries no offsets at all.
// Confirmed means the offsets were read immediately before and after the Current Time and
// both reads were identical. Anything else (cached offsets, a single read, a mismatch) can
// pair a new local time with an old offset and give a UTC that is hours wrong.
enum class Offsets { Confirmed, Unconfirmed };

// UTC = local - (zone + DST). Never produces a time from an unknown or invalid field, and
// never trusts a conversion whose offsets are not confirmed for that instant.
inline Conversion to_utc(const CurrentTimeReading &current, const std::optional<LocalTimeReading> &local,
                         const LinkSecurity &link, const Policy &policy,
                         const std::optional<Reference> &reference = {}, Offsets offsets = Offsets::Unconfirmed) {
    Conversion result;
    if (current.status != CurrentTimeStatus::Ok || !current.value) return result;
    if (!local) {
        result.reason = Reason::LocalTimeMissing;
        return result;
    }
    if (local->status != LocalTimeStatus::Ok || !local->value) {
        result.reason = Reason::LocalTimeInvalid;
        return result;
    }
    result.offset_minutes = local->value->total();
    const auto utc_s = seconds_from_civil(current.value->local) - std::int64_t{result.offset_minutes} * 60;
    if (utc_s < policy.minimum_unix_s) {
        result.reason = Reason::BeforeMinimum;
        return result;
    }
    if (utc_s > policy.maximum_unix_s) {
        result.reason = Reason::AfterMaximum;
        return result;
    }
    // Truncate the 1/256 s fraction to whole milliseconds.
    const auto unix_ms = utc_s * 1000 + std::int64_t{current.value->fractions256} * 1000 / 256;
    result.unix_ms = unix_ms;
    if (reference) result.jump_ms = unix_ms - reference->unix_ms;
    if (!trusted_link(link)) {
        result.reason = Reason::LinkNotTrusted;
    } else if (offsets != Offsets::Confirmed) {
        result.reason = Reason::OffsetsUnconfirmed;
    } else if (result.jump_ms && (*result.jump_ms > policy.max_unexplained_jump_ms ||
                                  *result.jump_ms < -policy.max_unexplained_jump_ms)) {
        result.reason = Reason::JumpFromReference;
    } else {
        result.reason = Reason::Trusted;
    }
    return result;
}

// Whether the phone's current offset agrees with a configured zone rule at that instant.
// A disagreement means the rider zone setting and the phone differ; it does not by itself
// make the UTC value wrong.
inline bool offset_matches(const TimeZone &zone, std::int64_t unix_ms, std::int32_t offset_minutes) {
    return valid(zone) && utc_offset_minutes(zone, floor_div(unix_ms, 1000)) == offset_minutes;
}
} // namespace mfd::cts
