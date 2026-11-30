// Bench-only RTC qualification console over USB Serial/JTAG. Built with -DMFD_RTC_BENCH=ON.
// Commands (one per line): get | set <unix_s> | edge | poke <reg_hex> <value_hex> | restart
// Every reply starts with "RTC " so tools/rtc/bench.py can parse it from the log stream.
#include "rtc.hpp"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" bool mfd_lvgl_lock(int timeout_ms);
extern "C" void mfd_lvgl_unlock(void);

namespace {
using namespace mfd;

// All bus access shares the LVGL lock with the touch read callback.
template <typename Function>
auto locked(Function function) {
    mfd_lvgl_lock(-1);
    const auto result = function();
    mfd_lvgl_unlock();
    return result;
}

void report(const char *event) {
    const auto sample = locked([] {
        dashboard_reload_clock();
        return rtc_read();
    });
    const auto &r = sample.raw;
    std::printf("RTC %s state=%s error=%s unix=%lld raw=%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x us=%lld\n",
                event, pcf85063a::name(sample.reading.state).data(), esp_err_to_name(sample.error),
                (long long)sample.reading.unix_s.value_or(-1), r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7],
                r[8], r[9], r[10], (long long)sample.monotonic_us);
}

// Poll the seconds register every millisecond and timestamp its first change. The LVGL
// lock is held for the whole window (at most 1.5 s) so a dashboard render cannot delay
// detection; the panel pauses briefly during each measurement.
void edge() {
    std::uint8_t first = 0, now = 0;
    unsigned polls = 0;
    std::int64_t detected = 0;
    mfd_lvgl_lock(-1);
    auto error = rtc_read_seconds(first);
    const auto start = esp_timer_get_time();
    while (error == ESP_OK && esp_timer_get_time() - start < 1'500'000) {
        ++polls;
        error = rtc_read_seconds(now);
        detected = esp_timer_get_time();
        if (error == ESP_OK && now != first) break;
        vTaskDelay(1);
    }
    const auto sample = rtc_read();
    mfd_lvgl_unlock();
    if (error != ESP_OK || now == first) {
        std::printf("RTC edge error=%s polls=%u\n", error != ESP_OK ? esp_err_to_name(error) : "timeout", polls);
        return;
    }
    std::printf("RTC edge state=%s unix=%lld us=%lld polls=%u\n", pcf85063a::name(sample.reading.state).data(),
                (long long)sample.reading.unix_s.value_or(-1), (long long)detected, polls);
}

void handle(char *line) {
    char *argument = std::strchr(line, ' ');
    if (argument) *argument++ = '\0';
    if (!std::strcmp(line, "get")) {
        report("get");
    } else if (!std::strcmp(line, "set") && argument) {
        const long long unix_s = std::strtoll(argument, nullptr, 10);
        const auto released = esp_timer_get_time();
        const auto error = locked([&] { return rtc_set(unix_s); });
        std::printf("RTC set unix=%lld error=%s us=%lld\n", unix_s, esp_err_to_name(error), (long long)released);
        report("after-set");
    } else if (!std::strcmp(line, "edge")) {
        edge();
    } else if (!std::strcmp(line, "poke") && argument) {
        char *end = nullptr;
        const auto reg = std::strtoul(argument, &end, 16);
        const auto value = std::strtoul(end, nullptr, 16);
        if (reg > 0x0a || value > 0xff) {
            std::printf("RTC poke error=range\n");
            return;
        }
        const auto error = locked([&] { return rtc_write_register(std::uint8_t(reg), std::uint8_t(value)); });
        std::printf("RTC poke reg=%02lx value=%02lx error=%s\n", reg, value, esp_err_to_name(error));
        report("after-poke");
    } else if (!std::strcmp(line, "restart")) {
        std::printf("RTC restart\n");
        std::fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_restart();
    } else {
        std::printf("RTC error=unknown-command\n");
    }
}

void console(void *) {
    char line[64];
    std::size_t length = 0;
    report("boot");
    for (;;) {
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1) continue;
        if (ch == '\r') continue;
        if (ch != '\n') {
            if (length + 1 < sizeof(line)) line[length++] = ch;
            continue;
        }
        line[length] = '\0';
        length = 0;
        handle(line);
        std::fflush(stdout);
    }
}
} // namespace

extern "C" void rtc_bench_start(void) {
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    usb_serial_jtag_vfs_use_driver();
    xTaskCreate(console, "rtc_bench", 4096, nullptr, 1, nullptr);
}
