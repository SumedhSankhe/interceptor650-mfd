#include "mfd/cts.hpp"
#include <cassert>
#include <initializer_list>
#include <utility>
#include <iostream>
#include <vector>
using namespace mfd;
using namespace mfd::cts;

namespace {
using Bytes = std::vector<std::uint8_t>;

// 2026-11-01T00:00:00Z, the firmware floor used by the RTC bench.
constexpr std::int64_t floor_s = 1793491200;
constexpr Policy policy{floor_s};
constexpr LinkSecurity bonded{true, true, true, 16};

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

// Current Time bytes for a local civil time; Day of Week from the date unless overridden.
Bytes current(std::int64_t year, unsigned month, unsigned day, unsigned hour, unsigned minute, unsigned second,
              std::uint8_t fractions = 0, std::uint8_t reason = 0, int dow = -1) {
    const auto weekday = weekday_from_days(days_from_civil(year, month, day));
    const auto y = static_cast<unsigned>(year);
    return {std::uint8_t(y & 0xff), std::uint8_t(y >> 8), std::uint8_t(month), std::uint8_t(day),
            std::uint8_t(hour), std::uint8_t(minute), std::uint8_t(second),
            std::uint8_t(dow >= 0 ? dow : (weekday == 0 ? 7 : weekday)), fractions, reason};
}

CurrentTimeReading ct(const Bytes &bytes) { return decode_current_time(bytes.data(), bytes.size()); }
LocalTimeReading lti(std::int8_t zone, std::uint8_t dst) {
    const Bytes bytes{std::uint8_t(zone), dst};
    return decode_local_time_information(bytes.data(), bytes.size());
}

Conversion convert(const Bytes &time, std::int8_t zone, std::uint8_t dst, LinkSecurity link = bonded,
                   std::optional<Reference> reference = {}) {
    return to_utc(ct(time), lti(zone, dst), link, policy, reference, Offsets::Confirmed);
}

void test_current_time() {
    // 2026-11-30 10:15:30.5 local, Monday, no adjustment.
    const Bytes sample{0xea, 0x07, 0x0b, 0x1e, 0x0a, 0x0f, 0x1e, 0x01, 0x80, 0x00};
    const auto reading = ct(sample);
    assert(reading.status == CurrentTimeStatus::Ok && reading.value);
    assert(reading.value->local.year == 2026 && reading.value->local.month == 11 && reading.value->local.day == 30);
    assert(reading.value->local.hour == 10 && reading.value->local.minute == 15 && reading.value->local.second == 30);
    assert(reading.value->local.weekday == 1 && reading.value->day_of_week == 1);
    assert(reading.value->fractions256 == 128 && reading.value->adjust_reason == 0);

    // Day of Week unknown is accepted; Sunday is 7.
    assert(ct(current(2026, 11, 29, 12, 0, 0, 0, 0, 0)).status == CurrentTimeStatus::Ok);
    assert(ct(current(2026, 11, 29, 12, 0, 0)).value->day_of_week == 7);
    assert(ct(current(2026, 11, 29, 12, 0, 0, 0, 0, 1)).status == CurrentTimeStatus::WeekdayMismatch);
    assert(ct(current(2026, 11, 29, 12, 0, 0, 0, 0, 8)).status == CurrentTimeStatus::Invalid);

    // Adjust Reason is carried through, reserved bits included.
    const auto reasons = adjust::manual | adjust::external_reference | adjust::time_zone_change | adjust::dst_change;
    assert(ct(current(2026, 11, 30, 1, 2, 3, 0, std::uint8_t(reasons))).value->adjust_reason == reasons);
    assert(ct(current(2026, 11, 30, 1, 2, 3, 0, 0xf0)).value->adjust_reason == 0xf0);

    // Lengths and missing data.
    auto bytes = sample;
    assert(decode_current_time(nullptr, 10).status == CurrentTimeStatus::Length);
    assert(decode_current_time(bytes.data(), 9).status == CurrentTimeStatus::Length);
    bytes.push_back(0);
    assert(ct(bytes).status == CurrentTimeStatus::Length);
    assert(ct({}).status == CurrentTimeStatus::Length);

    // Unknown date fields.
    for (const auto field : {0, 2, 3}) {
        auto unknown = sample;
        unknown[field] = 0;
        if (field == 0) unknown[1] = 0;
        assert(ct(unknown).status == CurrentTimeStatus::DateUnknown);
    }

    // Out-of-range fields.
    assert(ct(current(2026, 13, 1, 0, 0, 0, 0, 0, 0)).status == CurrentTimeStatus::Invalid);
    assert(ct(current(2026, 11, 31, 0, 0, 0, 0, 0, 0)).status == CurrentTimeStatus::Invalid);
    assert(ct(current(2026, 2, 29, 0, 0, 0, 0, 0, 0)).status == CurrentTimeStatus::Invalid);
    assert(ct(current(2028, 2, 29, 0, 0, 0)).status == CurrentTimeStatus::Ok);
    assert(ct(current(2026, 11, 30, 24, 0, 0, 0, 0, 0)).status == CurrentTimeStatus::Invalid);
    assert(ct(current(2026, 11, 30, 0, 60, 0, 0, 0, 0)).status == CurrentTimeStatus::Invalid);
    assert(ct(current(2026, 11, 30, 0, 0, 60, 0, 0, 0)).status == CurrentTimeStatus::Invalid);
    assert(ct(current(1581, 12, 31, 0, 0, 0, 0, 0, 0)).status == CurrentTimeStatus::Invalid);
    assert(ct(current(10000, 1, 1, 0, 0, 0, 0, 0, 0)).status == CurrentTimeStatus::Invalid);
    assert(ct(current(1582, 1, 1, 0, 0, 0)).status == CurrentTimeStatus::Ok);
}

void test_local_time_information() {
    const auto pacific = lti(-32, 0);
    assert(pacific.status == LocalTimeStatus::Ok && pacific.value->zone_minutes == -480 &&
           pacific.value->dst_minutes == 0 && pacific.value->total() == -480);
    assert(lti(-32, 4).value->total() == -420);
    assert(lti(22, 0).value->total() == 330);    // India +5:30
    assert(lti(23, 0).value->total() == 345);    // Nepal +5:45
    assert(lti(42, 2).value->total() == 660);    // +10:30 with a half-hour DST
    assert(lti(51, 4).value->total() == 825);    // +12:45 with DST
    assert(lti(4, 8).value->total() == 180);     // double daylight time
    assert(lti(-48, 0).value->total() == -720);  // range limits
    assert(lti(56, 0).value->total() == 840);
    assert(lti(-128, 0).status == LocalTimeStatus::ZoneUnknown);
    assert(lti(0, 255).status == LocalTimeStatus::DstUnknown);
    assert(lti(-128, 255).status == LocalTimeStatus::ZoneUnknown);
    assert(lti(-49, 0).status == LocalTimeStatus::Invalid);
    assert(lti(57, 0).status == LocalTimeStatus::Invalid);
    for (const std::uint8_t dst : std::initializer_list<std::uint8_t>{1, 3, 5, 6, 7, 9, 16, 254}) assert(lti(0, dst).status == LocalTimeStatus::Invalid);
    const Bytes three{0, 0, 0};
    assert(decode_local_time_information(three.data(), 3).status == LocalTimeStatus::Length);
    assert(decode_local_time_information(three.data(), 1).status == LocalTimeStatus::Length);
    assert(decode_local_time_information(nullptr, 2).status == LocalTimeStatus::Length);
}

void test_conversion() {
    // PST: local 10:15:30.5 at -8:00 is 18:15:30.5Z.
    auto result = convert(current(2026, 11, 30, 10, 15, 30, 0x80), -32, 0);
    assert(result.reason == Reason::Trusted && result.quality() == ClockQuality::Trusted);
    assert(*result.unix_ms == utc(2026, 11, 30, 18, 15, 30) * 1000 + 500 && result.offset_minutes == -480);
    assert(result.timestamp().quality == ClockQuality::Trusted && !result.jump_ms);
    // Fractions are truncated to milliseconds.
    assert(*convert(current(2026, 11, 30, 10, 15, 30, 255), -32, 0).unix_ms % 1000 == 996);
    assert(*convert(current(2026, 11, 30, 10, 15, 30, 1), -32, 0).unix_ms % 1000 == 3);

    // The US Pacific repeated hour is disambiguated by the DST offset.
    assert(*convert(current(2026, 11, 1, 1, 30, 0), -32, 4).unix_ms == utc(2026, 11, 1, 8, 30) * 1000);
    assert(*convert(current(2026, 11, 1, 1, 30, 0), -32, 0).unix_ms == utc(2026, 11, 1, 9, 30) * 1000);

    // Day, month and year rollover in both directions.
    assert(*convert(current(2027, 1, 1, 0, 30, 0), 4, 0).unix_ms == utc(2026, 12, 31, 23, 30) * 1000);
    assert(*convert(current(2026, 12, 31, 20, 0, 0), -32, 0).unix_ms == utc(2027, 1, 1, 4, 0) * 1000);
    assert(*convert(current(2028, 3, 1, 5, 0, 0), 56, 0).unix_ms == utc(2028, 2, 29, 15, 0) * 1000);

    // Every representable zone and DST offset round-trips for several instants.
    for (const auto instant : {utc(2026, 11, 30, 18, 15, 30), utc(2027, 3, 14, 9, 59, 59), utc(2028, 2, 29, 23, 0),
                               utc(2099, 12, 31, 0, 0)}) {
        for (int zone = -48; zone <= 56; ++zone) {
            for (const std::uint8_t dst : std::initializer_list<std::uint8_t>{0, 2, 4, 8}) {
                const auto offset = zone * 15 + (dst == 2 ? 30 : dst == 4 ? 60 : dst == 8 ? 120 : 0);
                const auto local = civil_from_seconds(instant + offset * 60);
                const auto converted = convert(current(local.year, local.month, local.day, local.hour, local.minute,
                                                       local.second), std::int8_t(zone), dst);
                assert(converted.reason == Reason::Trusted && converted.offset_minutes == offset);
                assert(*converted.unix_ms == instant * 1000);
            }
        }
    }
}

void test_rejections() {
    const auto time = current(2026, 11, 30, 10, 15, 30);
    // Invalid Current Time never yields UTC, whatever the link.
    auto result = to_utc(ct(current(2026, 13, 1, 0, 0, 0, 0, 0, 0)), lti(-32, 0), bonded, policy);
    assert(result.reason == Reason::CurrentTimeInvalid && !result.unix_ms && result.quality() == ClockQuality::Unknown);
    assert(!result.timestamp().unix_ms && result.timestamp().quality == ClockQuality::Unknown);
    // Local time without its offsets is not UTC.
    result = to_utc(ct(time), std::nullopt, bonded, policy);
    assert(result.reason == Reason::LocalTimeMissing && !result.unix_ms);
    using Pair = std::pair<std::int8_t, std::uint8_t>;
    for (const auto &[zone, dst] : {Pair{std::int8_t(-128), std::uint8_t(0)}, Pair{std::int8_t(-32), std::uint8_t(255)},
                                    Pair{std::int8_t(-32), std::uint8_t(1)}, Pair{std::int8_t(57), std::uint8_t(0)}}) {
        result = convert(time, zone, dst);
        assert(result.reason == Reason::LocalTimeInvalid && !result.unix_ms);
    }
    const Bytes short_lti{0xe0};
    result = to_utc(ct(time), decode_local_time_information(short_lti.data(), 1), bonded, policy);
    assert(result.reason == Reason::LocalTimeInvalid);

    // Implausible instants.
    result = convert(current(2026, 10, 31, 16, 59, 59), -32, 4); // 2026-10-31T23:59:59Z
    assert(result.reason == Reason::BeforeMinimum && !result.unix_ms);
    result = convert(current(2026, 10, 31, 17, 0, 0), -32, 4);   // exactly the floor
    assert(result.reason == Reason::Trusted && *result.unix_ms == floor_s * 1000);
    result = convert(current(2000, 1, 1, 0, 0, 0), 0, 0);        // RTC power-on-reset value
    assert(result.reason == Reason::BeforeMinimum);
    result = convert(current(2099, 12, 31, 23, 59, 59), 0, 0);
    assert(result.reason == Reason::Trusted);
    result = convert(current(2100, 1, 1, 0, 0, 0), 0, 0);
    assert(result.reason == Reason::AfterMaximum && !result.unix_ms);
    result = convert(current(2100, 1, 1, 8, 59, 0), 56, 0);      // still 2099 in UTC
    assert(result.reason == Reason::Trusted);
}

void test_link_and_jumps() {
    const auto time = current(2026, 11, 30, 10, 15, 30);
    const auto expected = utc(2026, 11, 30, 18, 15, 30) * 1000;
    // Each missing security property leaves the value unverified, never trusted.
    for (const auto &link : {LinkSecurity{}, LinkSecurity{false, true, true, 16}, LinkSecurity{true, false, true, 16},
                             LinkSecurity{true, true, false, 16}, LinkSecurity{true, true, true, 7}}) {
        const auto result = convert(time, -32, 0, link);
        assert(result.reason == Reason::LinkNotTrusted && result.quality() == ClockQuality::Unverified);
        assert(*result.unix_ms == expected && result.timestamp().quality == ClockQuality::Unverified);
    }
    // A trusted reference within the limit keeps trust; beyond it, the value is unverified.
    auto result = convert(time, -32, 0, bonded, Reference{expected - 300000});
    assert(result.reason == Reason::Trusted && *result.jump_ms == 300000);
    result = convert(time, -32, 0, bonded, Reference{expected + 300000});
    assert(result.reason == Reason::Trusted && *result.jump_ms == -300000);
    result = convert(time, -32, 0, bonded, Reference{expected - 300001});
    assert(result.reason == Reason::JumpFromReference && result.quality() == ClockQuality::Unverified);
    result = convert(time, -32, 0, bonded, Reference{expected + 86400000});
    assert(result.reason == Reason::JumpFromReference && *result.jump_ms == -86400000);
    // An untrusted link is reported as such even when the jump is also large.
    result = convert(time, -32, 0, LinkSecurity{}, Reference{0});
    assert(result.reason == Reason::LinkNotTrusted && result.jump_ms);
}

void test_offsets_unconfirmed() {
    // Recorded on iOS 26.6.1 (2026-11-30): after a zone change from US Pacific to India the
    // Current Time notification carried the new local time while the last read offsets were
    // still -8:00. Pairing them gives a UTC 13.5 h late; it must never be trusted.
    const Bytes notified{0xea, 0x07, 0x0c, 0x01, 0x00, 0x19, 0x39, 0x02, 0x56, 0x02};
    const auto stale = to_utc(ct(notified), lti(-32, 0), bonded, policy, std::nullopt, Offsets::Unconfirmed);
    assert(stale.reason == Reason::OffsetsUnconfirmed && stale.quality() == ClockQuality::Unverified);
    assert(*stale.unix_ms == utc(2026, 12, 1, 8, 25, 57) * 1000 + 335);
    // The same value with the offsets read around it (zone +5:30) is the correct UTC.
    const auto fresh = to_utc(ct(notified), lti(22, 0), bonded, policy, std::nullopt, Offsets::Confirmed);
    // Without the confirmation flag the conversion fails safe.
    assert(to_utc(ct(notified), lti(22, 0), bonded, policy).reason == Reason::OffsetsUnconfirmed);
    assert(fresh.reason == Reason::Trusted && *fresh.unix_ms == utc(2026, 11, 30, 18, 55, 57) * 1000 + 335);
    // Unconfirmed offsets never become trusted, and a weaker link is still reported first.
    assert(convert(current(2026, 11, 30, 10, 15, 30), -32, 0).reason == Reason::Trusted);
    assert(to_utc(ct(notified), lti(22, 0), LinkSecurity{}, policy, std::nullopt, Offsets::Unconfirmed).reason ==
           Reason::LinkNotTrusted);
    const auto clock = display_clock(stale.timestamp(), ClockSettings{HourFormat::H24, zones::india});
    assert(clock.availability == ClockAvailability::Unverified && clock_text(clock) == "--:--");
}

void test_auto_sync() {
    const auto time = current(2026, 11, 30, 10, 15, 30);
    const auto expected = utc(2026, 11, 30, 18, 15, 30) * 1000;

    // Trusted RTC: correct only when the difference exceeds the RTC's one-second resolution.
    AutoSync sync;
    auto decision = sync.consider(convert(time, -32, 0, bonded, Reference{expected - 1000}), 5000);
    assert(decision.action == SyncAction::Skip && decision.reason == SyncReason::InSync);
    decision = sync.consider(convert(time, -32, 0, bonded, Reference{expected + 1001}), 5000);
    assert(decision.action == SyncAction::Set && decision.reason == SyncReason::Corrected);
    decision = sync.consider(convert(time, -32, 0, bonded, Reference{expected - 300000}), 5000);
    assert(decision.action == SyncAction::Set);
    decision = sync.consider(convert(time, -32, 0, bonded, Reference{expected - 300001}), 5000);
    assert(decision.action == SyncAction::Ignore && decision.reason == SyncReason::JumpRefused);

    // Untrusted or unconfirmed values never set anything.
    assert(sync.consider(convert(time, -32, 0, LinkSecurity{}), 0).action == SyncAction::Ignore);
    assert(sync.consider(to_utc(ct(time), lti(-32, 0), bonded, policy), 0).reason == SyncReason::NotTrusted);
    assert(sync.consider(Conversion{}, 0).action == SyncAction::Ignore);
    assert(!sync.holding());

    // No trusted RTC: the first value is held; a second read at least 60 s later on the same
    // timeline (within 1 s against the monotonic timer) sets the RTC.
    const auto at = [&](std::int64_t monotonic_ms, std::int64_t phone_error_ms = 0) {
        const auto local = civil_from_seconds(utc(2026, 11, 30, 18, 15, 30) + monotonic_ms / 1000 - 8 * 3600);
        auto value = convert(current(local.year, local.month, local.day, local.hour, local.minute, local.second),
                             -32, 0);
        *value.unix_ms += phone_error_ms;
        return value;
    };
    decision = sync.consider(at(0), 0);
    assert(decision.action == SyncAction::Hold && decision.reason == SyncReason::AwaitConfirmation &&
           *decision.wait_ms == 60000 && sync.holding());
    decision = sync.consider(at(30000), 30000);
    assert(decision.action == SyncAction::Hold && *decision.wait_ms == 30000);
    decision = sync.consider(at(60000, 999), 60000);
    assert(decision.action == SyncAction::Set && decision.reason == SyncReason::Confirmed && !sync.holding());

    // A phone clock that jumps between the reads (for example a manual change) restarts the wait.
    decision = sync.consider(at(0), 0);
    assert(decision.action == SyncAction::Hold);
    decision = sync.consider(at(61000, 3600000), 61000);
    assert(decision.action == SyncAction::Hold && decision.reason == SyncReason::ConfirmationMismatch);
    decision = sync.consider(at(122000, 3600000), 122000);
    assert(decision.action == SyncAction::Set && decision.reason == SyncReason::Confirmed);
    // ...which is the documented limit: a phone that stays wrong is accepted without a trusted RTC.

    // A stale candidate expires, and a trusted RTC reference clears any candidate.
    sync.consider(at(0), 0);
    decision = sync.consider(at(700000), 700000);
    assert(decision.action == SyncAction::Hold && decision.reason == SyncReason::AwaitConfirmation);
    sync.consider(convert(time, -32, 0, bonded, Reference{expected}), 700500);
    assert(!sync.holding());
    // A restarted monotonic timer cannot pair with an old candidate.
    sync.consider(at(50000), 50000);
    assert(sync.consider(at(10000), 10000).reason == SyncReason::AwaitConfirmation);

    assert(name(SyncAction::Set) == "set" && name(SyncReason::ConfirmationMismatch) == "confirmation-mismatch");
}

void test_zone_rule_and_display() {
    // Winter: phone -8:00 matches the configured US Pacific rule; summer +1 h DST also matches.
    auto winter = convert(current(2026, 11, 30, 10, 15, 30), -32, 0);
    assert(offset_matches(zones::us_pacific, *winter.unix_ms, winter.offset_minutes));
    auto summer = convert(current(2027, 7, 4, 12, 0, 0), -32, 4);
    assert(*summer.unix_ms == utc(2027, 7, 4, 19, 0) * 1000);
    assert(offset_matches(zones::us_pacific, *summer.unix_ms, summer.offset_minutes));
    // A phone in another zone disagrees with the rule; the UTC value itself is unaffected.
    auto travelling = convert(current(2026, 11, 30, 23, 45, 30), 22, 0);
    assert(*travelling.unix_ms == utc(2026, 11, 30, 18, 15, 30) * 1000);
    assert(!offset_matches(zones::us_pacific, *travelling.unix_ms, travelling.offset_minutes));
    assert(offset_matches(zones::india, *travelling.unix_ms, travelling.offset_minutes));
    assert(!offset_matches(TimeZone{15 * 60}, *travelling.unix_ms, 900));

    // Trusted phone time becomes rider digits through the existing clock rules.
    const ClockSettings settings{HourFormat::H24, zones::us_pacific};
    assert(clock_text(display_clock(winter.timestamp(), settings)) == "10:15");
    assert(clock_text(display_clock(summer.timestamp(), settings)) == "12:00");
    // Unverified phone time stays hidden.
    const auto unlinked = convert(current(2026, 11, 30, 10, 15, 30), -32, 0, LinkSecurity{});
    const auto hidden = display_clock(unlinked.timestamp(), settings);
    assert(hidden.availability == ClockAvailability::Unverified && clock_text(hidden) == "--:--");
    assert(display_clock(Conversion{}.timestamp(), settings).availability == ClockAvailability::Unknown);

    // The converted UTC encodes into the RTC registers through the existing set path.
    const auto registers = pcf85063a::encode(*winter.unix_ms / 1000);
    assert(registers && (*registers)[0] == 0x30 && (*registers)[1] == 0x15 && (*registers)[2] == 0x18);
}

void test_names() {
    assert(name(CurrentTimeStatus::WeekdayMismatch) == "weekday-mismatch");
    assert(name(LocalTimeStatus::DstUnknown) == "dst-unknown");
    assert(name(Reason::JumpFromReference) == "jump-from-reference");
    assert(name(Reason::AfterMaximum) == "after-maximum");
    assert(name(Reason::OffsetsUnconfirmed) == "offsets-unconfirmed");
}
} // namespace

int main() {
    test_current_time();
    test_local_time_information();
    test_conversion();
    test_rejections();
    test_link_and_jumps();
    test_offsets_unconfirmed();
    test_auto_sync();
    test_zone_rule_and_display();
    test_names();
    std::cout << "cts tests passed\n";
}
