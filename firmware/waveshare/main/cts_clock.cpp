// Conversion of phone Current Time Service values to UTC, the explicit bench command that
// writes trusted phone time to the PCF85063A, and automatic setting (owner-approved
// 2026-11-30) through mfd::cts::AutoSync. Decisions come from mfd/cts.hpp.
#include "cts_bench.h"
#include "mfd/cts.hpp"
#include "rtc.hpp"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cinttypes>
#include <cstdio>
#include <cstring>

extern "C" bool mfd_lvgl_lock(int timeout_ms);
extern "C" void mfd_lvgl_unlock(void);

namespace {
using namespace mfd;

// The bench dashboard uses US Pacific rules; the phone's offset is compared, not adopted.
constexpr auto bench_rule = zones::us_pacific;
constexpr cts::Policy policy{rtc_minimum_unix_s};
// NXP PCF85063A data sheet Rev. 7.3: the first increment follows STOP release by
// 0.507813-0.507935 s. Releasing at 0.492 s into a UTC second lands the increment on the edge.
constexpr std::int64_t release_fraction_ms = 492;
constexpr std::int64_t fresh_timeout_ms = 5000;

portMUX_TYPE latest_lock = portMUX_INITIALIZER_UNLOCKED;
cts_capture latest{};
std::uint32_t captures = 0;
TaskHandle_t auto_task = nullptr;
volatile bool auto_enabled = true;

cts::CurrentTimeReading current_of(const cts_capture &c) {
    return cts::decode_current_time(c.current, c.current_size);
}

std::optional<cts::LocalTimeReading> local_of(const cts_capture &c) {
    if (!c.local_present) return std::nullopt;
    return cts::decode_local_time_information(c.local, c.local_size);
}

cts::Offsets offsets_of(const cts_capture &c) {
    return c.local_confirmed && !c.local_cached ? cts::Offsets::Confirmed : cts::Offsets::Unconfirmed;
}

cts::LinkSecurity link_of(const cts_capture &c) {
    return {c.link.encrypted, c.link.authenticated, c.link.bonded, c.link.key_size};
}

void iso(char *out, std::size_t size, std::int64_t unix_ms, bool utc) {
    const auto civil = civil_from_seconds(floor_div(unix_ms, 1000));
    std::snprintf(out, size, "%04lld-%02u-%02uT%02u:%02u:%02u.%03u%s", (long long)civil.year, civil.month, civil.day,
                  civil.hour, civil.minute, civil.second, unsigned(floor_mod(unix_ms, 1000)), utc ? "Z" : "");
}

void print_hex(const char *label, const std::uint8_t *data, std::size_t size, std::size_t capacity) {
    std::printf(" %s=", label);
    for (std::size_t i = 0; i < size && i < capacity; ++i) std::printf("%02x", data[i]);
    if (size > capacity) std::printf("+");
}

// UTC milliseconds on the trusted RTC at the moment the phone value was received.
std::optional<cts::Reference> rtc_reference(const RtcSample &sample, std::int64_t received_us) {
    if (sample.error != ESP_OK || sample.reading.state != pcf85063a::State::Synchronized || !sample.reading.unix_s)
        return std::nullopt;
    // The register holds whole seconds; take the middle of the second as the estimate.
    return cts::Reference{*sample.reading.unix_s * 1000 + 500 - (sample.monotonic_us - received_us) / 1000};
}

void print_rtc(const char *event, const RtcSample &sample) {
    const auto &r = sample.raw;
    std::printf("CTS %s state=%s error=%s unix=%lld raw=%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x us=%lld\n", event,
                pcf85063a::name(sample.reading.state).data(), esp_err_to_name(sample.error),
                (long long)sample.reading.unix_s.value_or(-1), r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8],
                r[9], r[10], (long long)sample.monotonic_us);
}
} // namespace

extern "C" void cts_evaluate(const cts_capture *capture) {
    const auto current = current_of(*capture);
    const auto local = local_of(*capture);
    const auto result = cts::to_utc(current, local, link_of(*capture), policy, std::nullopt, offsets_of(*capture));
    flockfile(stdout); // one line, never spliced by other tasks' logging
    std::printf("CTS result source=%s", capture->source ? capture->source : "?");
    print_hex("ct_raw", capture->current, capture->current_size, sizeof(capture->current));
    if (capture->local_present) {
        print_hex("lti_raw", capture->local, capture->local_size, sizeof(capture->local));
    } else {
        std::printf(" lti_raw=absent");
    }
    std::printf(" ct=%s lti=%s lti_cached=%d offsets_confirmed=%d", cts::name(current.status).data(),
                local ? cts::name(local->status).data() : "absent", capture->local_cached, capture->local_confirmed);
    if (current.value) {
        const auto &t = *current.value;
        std::printf(" local=%04lld-%02u-%02uT%02u:%02u:%02u+%u/256 dow=%u adjust=0x%02x", (long long)t.local.year,
                    t.local.month, t.local.day, t.local.hour, t.local.minute, t.local.second, t.fractions256,
                    t.day_of_week, t.adjust_reason);
    }
    if (local && local->value)
        std::printf(" zone_min=%ld dst_min=%ld", long(local->value->zone_minutes), long(local->value->dst_minutes));
    if (result.unix_ms) {
        char text[64]; // room for any field values, which keeps format-truncation checks quiet
        iso(text, sizeof(text), *result.unix_ms, true);
        const auto rule = utc_offset_minutes(bench_rule, floor_div(*result.unix_ms, 1000));
        std::printf(" offset_min=%ld utc=%s unix_ms=%lld bench_rule_offset_min=%ld rule_match=%d", long(result.offset_minutes),
                    text, (long long)*result.unix_ms, long(rule),
                    cts::offset_matches(bench_rule, *result.unix_ms, result.offset_minutes));
    }
    std::printf(" reason=%s quality=%s enc=%u auth=%u bonded=%u keysize=%u us=%lld\n", cts::name(result.reason).data(),
                result.quality() == ClockQuality::Trusted       ? "trusted"
                : result.quality() == ClockQuality::Unverified ? "unverified"
                                                               : "unknown",
                capture->link.encrypted, capture->link.authenticated, capture->link.bonded, capture->link.key_size,
                (long long)capture->received_us);
    std::fflush(stdout);
    funlockfile(stdout);
    // Only directly read values (not notifications with cached offsets) are kept for "rtc".
    if (std::strcmp(capture->source ? capture->source : "", "read") == 0) {
        portENTER_CRITICAL(&latest_lock);
        latest = *capture;
        ++captures;
        portEXIT_CRITICAL(&latest_lock);
        if (auto_task) xTaskNotifyGive(auto_task);
    }
}

extern "C" uint32_t cts_capture_count(void) {
    portENTER_CRITICAL(&latest_lock);
    const auto count = captures;
    portEXIT_CRITICAL(&latest_lock);
    return count;
}

extern "C" esp_err_t cts_print_rtc(void) {
    mfd_lvgl_lock(-1);
    const auto sample = rtc_read();
    mfd_lvgl_unlock();
    print_rtc("clock", sample);
    return sample.error;
}

namespace {
// Writes a trusted conversion to the RTC with the caller holding the display/I2C lock, which is
// released here. Phone UTC now = received value + elapsed monotonic time; the lock keeps a render
// from delaying the release of STOP at the chosen fraction of a second.
esp_err_t write_aligned(const cts::Conversion &result, const cts_capture &capture, bool reference,
                        const char *event) {
    const auto phone_now = [&] { return *result.unix_ms + (esp_timer_get_time() - capture.received_us) / 1000; };
    const auto wait_ms = floor_mod(release_fraction_ms - floor_mod(phone_now(), 1000), 1000);
    if (wait_ms) vTaskDelay(pdMS_TO_TICKS(wait_ms));
    const auto release_ms = phone_now();
    const auto unix_s = floor_div(release_ms, 1000);
    const auto error = rtc_set(unix_s);
    dashboard_reload_clock();
    const auto after = rtc_read();
    mfd_lvgl_unlock();
    char text[64]; // room for any field values, which keeps format-truncation checks quiet
    iso(text, sizeof(text), release_ms, true);
    std::printf("CTS %s set unix=%lld phone_utc=%s age_ms=%lld jump_ms=%lld reference=%d error=%s\n", event,
                (long long)unix_s, text, (long long)(release_ms - *result.unix_ms),
                (long long)result.jump_ms.value_or(0), reference, esp_err_to_name(error));
    print_rtc(std::strcmp(event, "rtc") ? "auto-after" : "rtc-after", after);
    return error;
}

cts_capture copy_latest() {
    portENTER_CRITICAL(&latest_lock);
    const auto capture = latest;
    portEXIT_CRITICAL(&latest_lock);
    return capture;
}

// Automatic setting: every fresh read result is offered to AutoSync. A held first value
// schedules a confirming read when the wait has passed.
void auto_loop(void *) {
    cts::AutoSync sync;
    std::uint32_t seen = cts_capture_count();
    std::int64_t confirm_at_us = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        if (confirm_at_us && esp_timer_get_time() >= confirm_at_us) {
            confirm_at_us = 0;
            if (auto_enabled) cts_request_read();
        }
        const auto count = cts_capture_count();
        if (count == seen) continue;
        seen = count;
        if (!auto_enabled) {
            sync.reset();
            confirm_at_us = 0;
            continue;
        }
        const auto capture = copy_latest();
        mfd_lvgl_lock(-1);
        const auto sample = rtc_read();
        const auto reference = rtc_reference(sample, capture.received_us);
        const auto result = cts::to_utc(current_of(capture), local_of(capture), link_of(capture), policy, reference,
                                        offsets_of(capture));
        const auto decision = sync.consider(result, capture.received_us / 1000);
        std::printf("CTS auto action=%s reason=%s rtc=%s jump_ms=%lld wait_ms=%lld\n", cts::name(decision.action).data(),
                    cts::name(decision.reason).data(), pcf85063a::name(sample.reading.state).data(),
                    (long long)result.jump_ms.value_or(0), (long long)decision.wait_ms.value_or(0));
        if (decision.action == cts::SyncAction::Set) {
            write_aligned(result, capture, reference.has_value(), "auto");
        } else {
            mfd_lvgl_unlock();
            if (decision.action == cts::SyncAction::Hold && decision.wait_ms)
                confirm_at_us = esp_timer_get_time() + (*decision.wait_ms + 1000) * 1000;
        }
        std::fflush(stdout);
    }
}
} // namespace

extern "C" void cts_auto_start(void) {
    if (!auto_task && xTaskCreate(auto_loop, "cts_auto", 4096, nullptr, 1, &auto_task) != pdPASS)
        std::printf("CTS auto-error=1\n");
}

extern "C" void cts_set_auto(bool enabled) { auto_enabled = enabled; }

extern "C" bool cts_auto_enabled(void) { return auto_enabled; }

// Explicit bench command: read the phone again, and write the RTC only if the fresh value is
// trusted (secure bonded link, valid fields, within policy, and no unexplained jump from an
// already trusted RTC). Automatic setting is separate (auto_loop).
extern "C" esp_err_t cts_commit_rtc(void) {
    const auto before = cts_capture_count();
    const auto requested = esp_timer_get_time();
    cts_request_read();
    while (cts_capture_count() == before && esp_timer_get_time() - requested < fresh_timeout_ms * 1000)
        vTaskDelay(pdMS_TO_TICKS(20));
    cts_capture capture{};
    portENTER_CRITICAL(&latest_lock);
    const bool fresh = captures != before;
    capture = latest;
    portEXIT_CRITICAL(&latest_lock);
    if (!fresh || capture.received_us < requested) {
        std::printf("CTS rtc refused=no-fresh-read\n");
        return ESP_ERR_TIMEOUT;
    }

    mfd_lvgl_lock(-1);
    const auto before_set = rtc_read();
    const auto reference = rtc_reference(before_set, capture.received_us);
    const auto result =
        cts::to_utc(current_of(capture), local_of(capture), link_of(capture), policy, reference, offsets_of(capture));
    print_rtc("rtc-before", before_set);
    if (result.reason != cts::Reason::Trusted || !result.unix_ms) {
        mfd_lvgl_unlock();
        std::printf("CTS rtc refused=%s jump_ms=%lld\n", cts::name(result.reason).data(),
                    (long long)result.jump_ms.value_or(0));
        return ESP_ERR_INVALID_STATE;
    }
    return write_aligned(result, capture, reference.has_value(), "rtc");
}
