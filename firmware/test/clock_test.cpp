#include "mfd/application.hpp"
#include "mfd/clock.hpp"
#include <cassert>
#include <iostream>
using namespace mfd;

namespace {
std::int64_t utc(std::int64_t year, unsigned month, unsigned day, unsigned hour = 0, unsigned minute = 0,
                 unsigned second = 0) {
    CivilTime civil;
    civil.year = year;
    civil.month = month;
    civil.day = day;
    civil.hour = hour;
    civil.minute = minute;
    civil.second = second;
    return seconds_from_civil(civil);
}

Timestamp trusted(std::int64_t unix_s) { return {unix_s * 1000, ClockQuality::Trusted}; }

std::string shown(std::int64_t unix_s, TimeZone zone, HourFormat format = HourFormat::H24) {
    const auto display = display_clock(trusted(unix_s), {format, zone});
    assert(display.availability == ClockAvailability::Shown);
    return clock_text(display);
}

void test_civil() {
    assert(utc(1970, 1, 1) == 0);
    assert(utc(2000, 1, 1) == 946684800);
    assert(utc(2026, 11, 30) == 1795996800);
    assert(civil_from_seconds(-1).year == 1969 && civil_from_seconds(-1).hour == 23);
    assert(civil_from_seconds(utc(2026, 11, 30)).weekday == 1); // Monday
    assert(civil_from_seconds(utc(2000, 1, 1)).weekday == 6);   // Saturday, the PCF85063A reset weekday
    assert(leap_year(2000) && leap_year(2024) && !leap_year(2026) && !leap_year(2100));
    assert(days_in_month(2024, 2) == 29 && days_in_month(2026, 2) == 28);
    // Every day of the RTC's representable century plus margins round-trips.
    for (auto day = days_from_civil(1999, 1, 1); day <= days_from_civil(2101, 12, 31); ++day) {
        const auto civil = civil_from_seconds(day * 86400 + 43199);
        assert(days_from_civil(civil.year, civil.month, civil.day) == day);
        assert(civil.hour == 11 && civil.minute == 59 && civil.second == 59);
        assert(civil.weekday == weekday_from_days(day));
    }
    assert(floor_div(-1, 60) == -1 && floor_mod(-1, 60) == 59);
}

void test_zones() {
    for (const auto &zone : {zones::utc, zones::us_pacific, zones::central_europe, zones::australia_east, zones::india})
        assert(valid(zone));
    auto broken = zones::us_pacific;
    broken.start.week = 6;
    assert(!valid(broken));
    broken = zones::us_pacific;
    broken.daylight_minutes = broken.standard_minutes;
    assert(!valid(broken));
    assert(!valid(TimeZone{15 * 60}));

    // US Pacific 2026: spring forward 2026-03-08 10:00 UTC, fall back 2026-11-01 09:00 UTC.
    const auto spring = utc(2026, 3, 8, 10);
    assert(utc_offset_minutes(zones::us_pacific, spring - 1) == -480);
    assert(utc_offset_minutes(zones::us_pacific, spring) == -420);
    assert(shown(spring - 60, zones::us_pacific) == "01:59");
    assert(shown(spring, zones::us_pacific) == "03:00");
    const auto fall = utc(2026, 11, 1, 9);
    assert(utc_offset_minutes(zones::us_pacific, fall - 1) == -420);
    assert(utc_offset_minutes(zones::us_pacific, fall) == -480);
    assert(shown(fall - 60, zones::us_pacific) == "01:59");
    assert(shown(fall, zones::us_pacific) == "01:00"); // Repeated local hour.
    assert(shown(utc(2026, 11, 30, 20, 5), zones::us_pacific, HourFormat::H12) == "12:05 PM");

    // Central Europe 2026: last Sundays of March and October at 01:00 UTC.
    assert(utc_offset_minutes(zones::central_europe, utc(2026, 3, 29, 1) - 1) == 60);
    assert(utc_offset_minutes(zones::central_europe, utc(2026, 3, 29, 1)) == 120);
    assert(utc_offset_minutes(zones::central_europe, utc(2026, 10, 25, 1) - 1) == 120);
    assert(utc_offset_minutes(zones::central_europe, utc(2026, 10, 25, 1)) == 60);

    // Southern hemisphere: daylight time spans the new year.
    assert(utc_offset_minutes(zones::australia_east, utc(2026, 1, 15)) == 660);
    assert(utc_offset_minutes(zones::australia_east, utc(2026, 4, 4, 16) - 1) == 660);
    assert(utc_offset_minutes(zones::australia_east, utc(2026, 4, 4, 16)) == 600);
    assert(utc_offset_minutes(zones::australia_east, utc(2026, 10, 3, 16) - 1) == 600);
    assert(utc_offset_minutes(zones::australia_east, utc(2026, 10, 3, 16)) == 660);
    assert(utc_offset_minutes(zones::australia_east, utc(2026, 12, 31, 23)) == 660);

    assert(shown(utc(2026, 11, 30), zones::india) == "05:30");
}

void test_display() {
    const ClockSettings utc24{HourFormat::H24, zones::utc};
    const ClockSettings utc12{HourFormat::H12, zones::utc};
    const auto day = utc(2026, 11, 30);
    assert(clock_text(display_clock(trusted(day), utc24)) == "00:00");
    assert(clock_text(display_clock(trusted(day), utc12)) == "12:00 AM");
    assert(clock_text(display_clock(trusted(day + 59), utc12)) == "12:00 AM");
    assert(clock_text(display_clock(trusted(day + 60), utc12)) == "12:01 AM");
    assert(clock_text(display_clock(trusted(day + 11 * 3600 + 59 * 60), utc12)) == "11:59 AM");
    assert(clock_text(display_clock(trusted(day + 12 * 3600), utc12)) == "12:00 PM");
    assert(clock_text(display_clock(trusted(day + 12 * 3600), utc24)) == "12:00");
    assert(clock_text(display_clock(trusted(day + 13 * 3600 + 5 * 60), utc12)) == "1:05 PM");
    assert(clock_text(display_clock(trusted(day + 13 * 3600 + 5 * 60), utc24)) == "13:05");
    assert(clock_text(display_clock(trusted(day + 23 * 3600 + 59 * 60 + 59), utc12)) == "11:59 PM");
    // Sub-second values truncate toward the earlier minute, including before 1970.
    assert(display_clock({day * 1000 + 59999, ClockQuality::Trusted}, utc24).text == "00:00");
    assert(display_clock({-1, ClockQuality::Trusted}, utc24).text == "23:59");

    // Date rollover in UTC and in a negative-offset rider zone.
    const auto new_year = utc(2027, 1, 1);
    const auto before = *display_clock(trusted(new_year - 1), utc24).local;
    const auto after = *display_clock(trusted(new_year), utc24).local;
    assert(before.year == 2026 && before.month == 12 && before.day == 31 && after.year == 2027 && after.day == 1);
    const ClockSettings pacific{HourFormat::H24, zones::us_pacific};
    assert(display_clock(trusted(new_year), pacific).local->day == 31);
    assert(display_clock(trusted(new_year + 8 * 3600), pacific).local->year == 2027);
    assert(display_clock(trusted(new_year + 8 * 3600), pacific).text == "00:00");

    // Untrusted, unknown or unzoned time never shows digits.
    const ClockDisplay unknown = display_clock({}, utc24);
    assert(unknown.text == "--:--" && unknown.suffix.empty() && unknown.availability == ClockAvailability::Unknown);
    assert(display_clock({day * 1000, ClockQuality::Unknown}, utc24).availability == ClockAvailability::Unknown);
    const auto unverified = display_clock({day * 1000, ClockQuality::Unverified}, utc12);
    assert(clock_text(unverified) == "--:--" && unverified.availability == ClockAvailability::Unverified);
    assert(!unverified.local);
    const auto no_zone = display_clock(trusted(day), {HourFormat::H24, std::nullopt});
    assert(no_zone.text == "--:--" && no_zone.availability == ClockAvailability::NoTimeZone);
    assert(display_clock(trusted(day), {HourFormat::H24, TimeZone{15 * 60}}).availability == ClockAvailability::NoTimeZone);
    assert(name(ClockAvailability::NoTimeZone) == "no-time-zone");

    assert(ms_until_next_minute(0) == 60000);
    assert(ms_until_next_minute(59999) == 1);
    assert(ms_until_next_minute(60000) == 60000);
    assert(ms_until_next_minute(-1) == 1);
}

pcf85063a::Registers registers(pcf85063a::TimeRegisters time, std::uint8_t ram = 0, std::uint8_t control = 0) {
    pcf85063a::Registers r{};
    r[0] = control;
    r[3] = ram;
    for (unsigned i = 0; i < time.size(); ++i) r[4 + i] = time[i];
    return r;
}

void test_rtc() {
    using namespace pcf85063a;
    const auto minimum = utc(2026, 11, 1);
    // Power-on reset: 2000-01-01 00:00:00 Saturday with the oscillator-stop flag set.
    const auto reset = decode(registers({0x80, 0, 0, 0x01, 6, 0x01, 0x00}), minimum);
    assert(reset.state == State::OscillatorStopped && reset.unix_s == utc(2000, 1, 1));
    assert(reset.quality() == ClockQuality::Unknown && !reset.timestamp().unix_ms);
    // The factory application writes 2024-09-01 09:58:50 on every boot without a marker.
    const TimeRegisters factory{0x50, 0x58, 0x09, 0x01, 0x00, 0x09, 0x24};
    assert(decode(registers(factory), minimum).state == State::BeforeMinimum);
    const auto unverified = decode(registers(factory), 0);
    assert(unverified.state == State::Unsynchronized && unverified.quality() == ClockQuality::Unverified);
    assert(unverified.timestamp().unix_ms == utc(2024, 9, 1, 9, 58, 50) * 1000);
    assert(display_clock(unverified.timestamp(), {HourFormat::H24, zones::utc}).text == "--:--");
    // A stale marker with a stopped oscillator is still untrusted.
    assert(decode(registers({0x80, 0x58, 0x09, 0x01, 0x00, 0x09, 0x26}, trusted_marker), 0).state ==
           State::OscillatorStopped);
    assert(decode(registers(factory, trusted_marker, 0x20), 0).state == State::Stopped);
    assert(decode(registers(factory, trusted_marker, 0x80), 0).state == State::TestMode);
    // CAP_SEL and interrupt configuration do not affect decoding.
    assert(decode(registers(factory, trusted_marker, 0x05), 0).state == State::Synchronized);

    // Invalid BCD, impossible dates and nonzero unused bits.
    assert(decode(registers({0x5a, 0x58, 0x09, 0x01, 0, 0x09, 0x26}), 0).state == State::Invalid);
    assert(decode(registers({0x00, 0x60, 0x09, 0x01, 0, 0x09, 0x26}), 0).state == State::Invalid);
    assert(decode(registers({0x00, 0x00, 0x24, 0x01, 0, 0x09, 0x26}), 0).state == State::Invalid);
    assert(decode(registers({0x00, 0x00, 0x00, 0x30, 0, 0x02, 0x26}), 0).state == State::Invalid);
    assert(decode(registers({0x00, 0x00, 0x00, 0x29, 0, 0x02, 0x26}), 0).state == State::Invalid);
    assert(decode(registers({0x00, 0x00, 0x00, 0x29, 4, 0x02, 0x24}), 0).state == State::Unsynchronized);
    assert(decode(registers({0x00, 0x00, 0x00, 0x01, 7, 0x09, 0x26}), 0).state == State::Invalid);
    assert(decode(registers({0x00, 0x00, 0x00, 0x01, 0, 0x89, 0x26}), 0).state == State::Invalid);
    assert(decode(registers({0x00, 0x00, 0x00, 0x00, 0, 0x09, 0x26}), 0).state == State::Invalid);

    // 12-hour register mode: 12 AM is midnight and 12 PM is noon.
    assert(decode(registers({0, 0, 0x12, 0x30, 1, 0x11, 0x26}, trusted_marker, 0x02), 0).unix_s ==
           utc(2026, 11, 30, 0));
    assert(decode(registers({0, 0, 0x32, 0x30, 1, 0x11, 0x26}, trusted_marker, 0x02), 0).unix_s ==
           utc(2026, 11, 30, 12));
    assert(decode(registers({0, 0, 0x21, 0x30, 1, 0x11, 0x26}, trusted_marker, 0x02), 0).unix_s ==
           utc(2026, 11, 30, 13));

    // Encoding writes OS = 0 and a Sunday-based weekday; it round-trips across the century.
    const auto encoded = encode(utc(2026, 11, 30, 21, 7, 9));
    assert(encoded && *encoded == (TimeRegisters{0x09, 0x07, 0x21, 0x30, 0x01, 0x11, 0x26}));
    for (auto t = utc(2000, 1, 1); t < utc(2100, 1, 1); t += 86400 * 7 + 3671) {
        const auto r = decode(registers(*encode(t), trusted_marker), minimum);
        assert(r.unix_s == t);
        assert(r.state == (t < minimum ? State::BeforeMinimum : State::Synchronized));
    }
    assert(decode(registers(*encode(utc(2099, 12, 31, 23, 59, 59)), trusted_marker), 0).unix_s ==
           utc(2099, 12, 31, 23, 59, 59));
    assert(!encode(utc(2000, 1, 1) - 1) && !encode(utc(2100, 1, 1)));
    assert(name(State::OscillatorStopped) == "oscillator-stopped");
}

void test_application() {
    const ClockSettings pacific12{HourFormat::H12, zones::us_pacific};
    Application app(1000);
    // Boot without an RTC reading: unknown, unavailable on the display.
    assert(display_clock(app.latest().timestamp, app.latest().clock).availability == ClockAvailability::Unknown);
    assert(app.apply_clock_settings(pacific12, 1000));
    assert(app.latest().clock.format == HourFormat::H12 && app.latest().clock.zone);
    const auto noon = utc(2026, 11, 30, 19, 59, 30); // 11:59:30 AM Pacific standard time.
    assert(app.set_clock(trusted(noon), 1000));
    app.publish();
    assert(clock_text(display_clock(app.latest().timestamp, app.latest().clock)) == "11:59 AM");
    // The snapshot advances on the monotonic clock and crosses noon without another RTC read.
    assert(app.tick(1000 + 29900)); // Snapshots publish at most every 100 ms.
    assert(clock_text(display_clock(app.latest().timestamp, app.latest().clock)) == "11:59 AM");
    assert(app.tick(1000 + 30000));
    assert(clock_text(display_clock(app.latest().timestamp, app.latest().clock)) == "12:00 PM");
    // A regressing monotonic source is rejected and does not change the clock.
    assert(!app.apply_clock_settings({}, 0));
    assert(app.latest().clock.format == HourFormat::H12);
    // Losing trust clears the rider display.
    assert(app.set_clock({}, 40000));
    app.publish();
    assert(display_clock(app.latest().timestamp, app.latest().clock).text == "--:--");
    // A fresh boot after power loss does not resurrect the previous time.
    Application reboot(0, {}, SettingsRecovery::Restored);
    assert(!reboot.latest().timestamp.unix_ms && !reboot.latest().clock.zone);
}
} // namespace

int main() {
    test_civil();
    test_zones();
    test_display();
    test_rtc();
    test_application();
    std::cout << "clock tests passed\n";
}
