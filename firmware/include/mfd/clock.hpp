#pragma once
// Portable rider clock: UTC civil-time arithmetic, POSIX-style daylight-saving
// rules, minute-resolution presentation and PCF85063A register decoding.
// No I/O, allocation-free except for short strings within small-string storage.
#include "mfd/record_format.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

namespace mfd {
enum class HourFormat { H24, H12 };

struct CivilTime {
    std::int64_t year = 1970;
    unsigned month = 1, day = 1, hour = 0, minute = 0, second = 0;
    unsigned weekday = 4; // 0 = Sunday; 1970-01-01 was a Thursday.
};

constexpr std::int64_t floor_div(std::int64_t value, std::int64_t divisor) {
    const auto quotient = value / divisor;
    return quotient * divisor > value ? quotient - 1 : quotient;
}

constexpr std::int64_t floor_mod(std::int64_t value, std::int64_t divisor) {
    return value - floor_div(value, divisor) * divisor;
}

// Proleptic Gregorian day count relative to 1970-01-01 (H. Hinnant's algorithm).
constexpr std::int64_t days_from_civil(std::int64_t year, unsigned month, unsigned day) {
    year -= month <= 2;
    const auto era = floor_div(year, 400);
    const auto yoe = static_cast<unsigned>(year - era * 400);
    const unsigned doy = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

constexpr unsigned weekday_from_days(std::int64_t days) {
    return static_cast<unsigned>(floor_mod(days + 4, 7));
}

constexpr bool leap_year(std::int64_t year) {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

constexpr unsigned days_in_month(std::int64_t year, unsigned month) {
    constexpr unsigned lengths[]{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && leap_year(year) ? 29 : lengths[month - 1];
}

constexpr CivilTime civil_from_seconds(std::int64_t unix_s) {
    const auto days = floor_div(unix_s, 86400);
    const auto seconds = static_cast<unsigned>(unix_s - days * 86400);
    const auto z = days + 719468;
    const auto era = floor_div(z, 146097);
    const auto doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned day = doy - (153 * mp + 2) / 5 + 1;
    const unsigned month = mp < 10 ? mp + 3 : mp - 9;
    CivilTime civil;
    civil.year = static_cast<std::int64_t>(yoe) + era * 400 + (month <= 2);
    civil.month = month;
    civil.day = day;
    civil.hour = seconds / 3600;
    civil.minute = seconds / 60 % 60;
    civil.second = seconds % 60;
    civil.weekday = weekday_from_days(days);
    return civil;
}

constexpr std::int64_t seconds_from_civil(const CivilTime &civil) {
    return days_from_civil(civil.year, civil.month, civil.day) * 86400 +
        civil.hour * 3600 + civil.minute * 60 + civil.second;
}

// POSIX "Mm.w.d/time": week 1-4 selects the nth weekday, 5 the last one in the month.
// The minute is local wall-clock time currently in effect before the transition.
struct DstTransition {
    unsigned month = 0, week = 0, weekday = 0, minute = 0;
};

// Offsets are minutes east of UTC. A zone without daylight saving ignores the rules.
struct TimeZone {
    std::int32_t standard_minutes = 0;
    std::int32_t daylight_minutes = 0;
    bool daylight = false;
    DstTransition start{}, end{};
};

constexpr bool valid(const DstTransition &rule) {
    return rule.month >= 1 && rule.month <= 12 && rule.week >= 1 && rule.week <= 5 &&
        rule.weekday <= 6 && rule.minute < 24 * 60;
}

constexpr bool valid(const TimeZone &zone) {
    constexpr std::int32_t west = -12 * 60, east = 14 * 60;
    const auto in_range = [](std::int32_t offset) { return offset >= west && offset <= east; };
    if (!in_range(zone.standard_minutes)) return false;
    if (!zone.daylight) return true;
    return in_range(zone.daylight_minutes) && zone.daylight_minutes != zone.standard_minutes &&
        valid(zone.start) && valid(zone.end) && zone.start.month != zone.end.month;
}

// Rule sets current in 2026 for deterministic tests and the bench build. They are not a tz database.
namespace zones {
constexpr TimeZone utc{};
// POSIX PST8PDT,M3.2.0,M11.1.0 (US Pacific since 2007).
constexpr TimeZone us_pacific{-480, -420, true, {3, 2, 0, 120}, {11, 1, 0, 120}};
// POSIX CET-1CEST,M3.5.0,M10.5.0/3 (EU transitions at 01:00 UTC).
constexpr TimeZone central_europe{60, 120, true, {3, 5, 0, 120}, {10, 5, 0, 180}};
// POSIX AEST-10AEDT,M10.1.0,M4.1.0/3 (southern hemisphere; DST spans the new year).
constexpr TimeZone australia_east{600, 660, true, {10, 1, 0, 120}, {4, 1, 0, 180}};
// POSIX IST-5:30 (fractional hour, no DST).
constexpr TimeZone india{330};
} // namespace zones

constexpr std::int64_t transition_local_seconds(std::int64_t year, const DstTransition &rule) {
    const auto first = days_from_civil(year, rule.month, 1);
    auto day = static_cast<std::int64_t>((rule.weekday + 7 - weekday_from_days(first)) % 7 + (rule.week - 1) * 7);
    while (day >= static_cast<std::int64_t>(days_in_month(year, rule.month))) day -= 7;
    return (first + day) * 86400 + rule.minute * 60;
}

constexpr std::int32_t utc_offset_minutes(const TimeZone &zone, std::int64_t unix_s) {
    if (!zone.daylight) return zone.standard_minutes;
    const auto year = civil_from_seconds(unix_s + zone.standard_minutes * 60).year;
    const auto start = transition_local_seconds(year, zone.start) - zone.standard_minutes * 60;
    const auto end = transition_local_seconds(year, zone.end) - zone.daylight_minutes * 60;
    const bool daylight = start < end ? unix_s >= start && unix_s < end : unix_s >= start || unix_s < end;
    return daylight ? zone.daylight_minutes : zone.standard_minutes;
}

struct ClockSettings {
    HourFormat format = HourFormat::H24;
    // No zone means the rider-local time is unknown even when UTC is trusted.
    std::optional<TimeZone> zone;
};

enum class ClockAvailability { Shown, Unknown, Unverified, NoTimeZone };

inline std::string_view name(ClockAvailability availability) {
    constexpr std::array names{"shown", "unknown", "unverified", "no-time-zone"};
    return names.at(static_cast<unsigned>(availability));
}

struct ClockDisplay {
    std::string text = "--:--";
    std::string suffix;
    ClockAvailability availability = ClockAvailability::Unknown;
    std::optional<CivilTime> local;
    std::int32_t offset_minutes = 0;
};

// Only trusted UTC with a configured zone becomes rider-facing digits. Unverified
// time (for example a factory default) stays unavailable rather than looking current.
inline ClockDisplay display_clock(const Timestamp &time, const ClockSettings &settings) {
    ClockDisplay display;
    if (!time.unix_ms || time.quality == ClockQuality::Unknown) return display;
    if (time.quality != ClockQuality::Trusted) {
        display.availability = ClockAvailability::Unverified;
        return display;
    }
    if (!settings.zone || !valid(*settings.zone)) {
        display.availability = ClockAvailability::NoTimeZone;
        return display;
    }
    const auto unix_s = floor_div(*time.unix_ms, 1000);
    display.offset_minutes = utc_offset_minutes(*settings.zone, unix_s);
    const auto local = civil_from_seconds(unix_s + display.offset_minutes * 60);
    char text[24]; // Room for any unsigned values, which keeps format-truncation checks quiet.
    if (settings.format == HourFormat::H24) {
        std::snprintf(text, sizeof(text), "%02u:%02u", local.hour, local.minute);
    } else {
        const unsigned hour = local.hour % 12 == 0 ? 12 : local.hour % 12;
        std::snprintf(text, sizeof(text), "%u:%02u", hour, local.minute);
        display.suffix = local.hour < 12 ? "AM" : "PM";
    }
    display.text = text;
    display.availability = ClockAvailability::Shown;
    display.local = local;
    return display;
}

inline std::string clock_text(const ClockDisplay &display) {
    return display.suffix.empty() ? display.text : display.text + ' ' + display.suffix;
}

// Delay until the next UTC (and, for whole-minute offsets, local) minute boundary.
constexpr std::int64_t ms_until_next_minute(std::int64_t unix_ms) {
    return 60000 - floor_mod(unix_ms, 60000);
}

// NXP PCF85063A data sheet Rev. 7.3 (14 July 2026). Registers 00h-0Ah are read
// in one access so that the time counters stay frozen for the transfer.
namespace pcf85063a {
constexpr std::uint8_t address = 0x51;          // A2h write / A3h read
constexpr std::uint8_t first_register = 0x00;   // Control_1
constexpr std::uint8_t ram_register = 0x03;     // RAM_byte, reset value 00h
constexpr std::uint8_t seconds_register = 0x04;
constexpr std::size_t block_size = 11;          // Control_1 through Years
constexpr std::uint8_t software_reset = 0x58;
// Written to RAM_byte only after time is set from a trusted reference. RAM_byte
// returns to 00h with a power-on reset, which also sets the oscillator-stop flag.
constexpr std::uint8_t trusted_marker = 0xa7;
// Two-digit year register; leap-year compensation is valid for 2000-2099.
constexpr std::int64_t first_year = 2000, last_year = 2099;

using Registers = std::array<std::uint8_t, block_size>;
using TimeRegisters = std::array<std::uint8_t, 7>; // Seconds through Years

enum class State { BusError, TestMode, Stopped, OscillatorStopped, Invalid, BeforeMinimum, Unsynchronized, Synchronized };

inline std::string_view name(State state) {
    constexpr std::array names{"bus-error", "test-mode", "stopped", "oscillator-stopped", "invalid",
                               "before-minimum", "unsynchronized", "synchronized"};
    return names.at(static_cast<unsigned>(state));
}

struct Reading {
    State state = State::BusError;
    std::optional<std::int64_t> unix_s; // Decoded registers, present even when untrusted.

    ClockQuality quality() const {
        if (state == State::Synchronized) return ClockQuality::Trusted;
        if (state == State::Unsynchronized) return ClockQuality::Unverified;
        return ClockQuality::Unknown;
    }

    Timestamp timestamp() const {
        const auto q = quality();
        if (q == ClockQuality::Unknown || !unix_s) return {};
        return {*unix_s * 1000, q};
    }
};

constexpr std::optional<unsigned> bcd(std::uint8_t value, std::uint8_t mask, unsigned minimum, unsigned maximum) {
    value &= mask;
    if ((value & 0x0f) > 9 || (value >> 4) > 9) return {};
    const unsigned decoded = (value >> 4) * 10 + (value & 0x0f);
    if (decoded < minimum || decoded > maximum) return {};
    return decoded;
}

constexpr std::uint8_t to_bcd(unsigned value) {
    return static_cast<std::uint8_t>((value / 10) << 4 | value % 10);
}

// minimum_unix_s rejects implausible times, such as values earlier than the firmware build.
inline Reading decode(const Registers &r, std::int64_t minimum_unix_s) {
    const auto control = r[0];
    if (control & 0x80) return {State::TestMode, {}};
    const bool stopped = control & 0x20;
    const bool twelve_hour = control & 0x02;
    const auto seconds = bcd(r[4], 0x7f, 0, 59);
    const auto minutes = bcd(r[5], 0x7f, 0, 59);
    std::optional<unsigned> hours;
    if (twelve_hour) {
        if (const auto h = bcd(r[6], 0x1f, 1, 12)) hours = *h % 12 + (r[6] & 0x20 ? 12 : 0);
    } else {
        hours = bcd(r[6], 0x3f, 0, 23);
    }
    const auto days = bcd(r[7], 0x3f, 1, 31);
    const auto weekday = bcd(r[8], 0x07, 0, 6);
    const auto months = bcd(r[9], 0x1f, 1, 12);
    const auto years = bcd(r[10], 0xff, 0, 99);
    const bool unused_clear = !(r[5] & 0x80) && !(r[6] & 0xc0) && !(r[7] & 0xc0) && !(r[8] & 0xf8) && !(r[9] & 0xe0);
    if (!seconds || !minutes || !hours || !days || !weekday || !months || !years || !unused_clear ||
        *days > days_in_month(first_year + *years, *months)) {
        return {State::Invalid, {}};
    }
    CivilTime civil;
    civil.year = first_year + *years;
    civil.month = *months;
    civil.day = *days;
    civil.hour = *hours;
    civil.minute = *minutes;
    civil.second = *seconds;
    const auto unix_s = seconds_from_civil(civil);
    if (stopped) return {State::Stopped, unix_s};
    if (r[4] & 0x80) return {State::OscillatorStopped, unix_s};
    if (unix_s < minimum_unix_s) return {State::BeforeMinimum, unix_s};
    return {r[3] == trusted_marker ? State::Synchronized : State::Unsynchronized, unix_s};
}

// 24-hour BCD encoding for one write of Seconds through Years; writing OS = 0 clears the flag.
inline std::optional<TimeRegisters> encode(std::int64_t unix_s) {
    const auto civil = civil_from_seconds(unix_s);
    if (civil.year < first_year || civil.year > last_year) return {};
    return TimeRegisters{to_bcd(civil.second), to_bcd(civil.minute), to_bcd(civil.hour), to_bcd(civil.day),
                         static_cast<std::uint8_t>(civil.weekday), to_bcd(civil.month),
                         to_bcd(static_cast<unsigned>(civil.year - first_year))};
}
} // namespace pcf85063a
} // namespace mfd
