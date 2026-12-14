// Board health logging (issue #151, logging only; build option MFD_HEALTH_LOG, default OFF, on in `live`).
//
// Prints, through the console (so into the SD ride log, sd_log.c):
//   * once per boot, the reset reason as the raw esp_reset_reason() value and a name;
//   * every mfd::health::kIntervalMs, one line of board indicators (field order and units: mfd/health_log.hpp).
// Nothing here acts on a value: no limit, no threshold, no display, no change of behaviour.
//
// Independence: the sampler is one task at priority 1 (the SD writer's and the heap monitor's), not pinned. It takes no
// lock that rendering, OBD acquisition or the pod path holds for long. Per sample it does: two heap_caps_get_info walks
// (each holds that heap's lock for the walk), the temperature sensor register read, a few loads of counters other
// modules keep anyway, and for each link that is up one ble_gap_conn_rssi, which sends an HCI Read RSSI to the local
// controller (the controller reports the RSSI it already measured on received packets; no packet goes to the adapter or
// the phone). No OBD request of any kind is made. The run-time cost of all of this is not measured
// (docs/verification-health-log.md).
#include "board_health.h"

#include <cstdio>

#include "driver/temperature_sensor.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "coredump_save.h"
#include "mfd/health_log.hpp"
#include "sd_log.h"

// The names in mfd/health_log.hpp are written for these numbers; a renumbering in the SDK must fail the build.
static_assert(ESP_RST_UNKNOWN == 0 && ESP_RST_POWERON == 1 && ESP_RST_EXT == 2 && ESP_RST_SW == 3 &&
                  ESP_RST_PANIC == 4 && ESP_RST_INT_WDT == 5 && ESP_RST_TASK_WDT == 6 && ESP_RST_WDT == 7 &&
                  ESP_RST_DEEPSLEEP == 8 && ESP_RST_BROWNOUT == 9 && ESP_RST_SDIO == 10 && ESP_RST_USB == 11 &&
                  ESP_RST_JTAG == 12 && ESP_RST_EFUSE == 13 && ESP_RST_PWR_GLITCH == 14 && ESP_RST_CPU_LOCKUP == 15,
              "esp_reset_reason_t changed: update mfd::health::reset_reason_name");

#ifdef MFD_MAPNAV
extern "C" void load_log_sample(void);  // load_log.cpp: the LOAD line (per-core CPU load and memory)
#endif
extern "C" bool vgate_link_health(struct board_link_health *out);
extern "C" bool cts_phone_health(struct board_link_health *out);

namespace {
const char *TAG = "health";
using namespace mfd::health;

temperature_sensor_handle_t tsens;

// The sensor's measurement range is a driver setting (it picks the calibration closest to the range), not a limit of
// any kind; readings outside it are less accurate. 20 to 100 degC is the driver documentation's example range.
void temperature_init() {
    const temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 100);
    if (temperature_sensor_install(&config, &tsens) != ESP_OK) {
        tsens = nullptr;
        return;
    }
    if (temperature_sensor_enable(tsens) != ESP_OK) {
        temperature_sensor_uninstall(tsens);
        tsens = nullptr;
    }
}

std::optional<int> chip_temperature_decic() {
    float celsius = 0;
    if (!tsens || temperature_sensor_get_celsius(tsens, &celsius) != ESP_OK)
        return std::nullopt;
    const float tenths = celsius * 10.0f;
    return static_cast<int>(tenths < 0 ? tenths - 0.5f : tenths + 0.5f);
}

Heap heap_of(uint32_t caps) {
    multi_heap_info_t info;
    heap_caps_get_info(&info, caps);
    return {static_cast<std::uint32_t>(info.total_free_bytes), static_cast<std::uint32_t>(info.minimum_free_bytes),
            static_cast<std::uint32_t>(info.largest_free_block)};
}

Link link_of(bool (*read)(struct board_link_health *)) {
    board_link_health h = {};
    Link link;
    if (!read(&h))
        return link; // state unknown
    link.state = h.up ? LinkState::Up : LinkState::Down;
    link.disconnects = h.disconnects;
    if (h.up && h.rssi_valid)
        link.rssi_dbm = h.rssi_dbm;
    return link;
}

Card card_of() {
    struct sd_log_health s;
    sd_log_health(&s);
    Card card;
    card.state = s.state == 1 ? CardState::On : s.state == 2 ? CardState::Off : CardState::Unknown;
    if (s.state == 1) { // with no file open the counters describe nothing
        card.write_errors = s.write_errors;
        if (s.slowest_write_valid)
            card.slowest_write_ms = s.slowest_write_ms;
        if (s.free_valid)
            card.free_kb = s.free_kb;
    }
    return card;
}

char line[kMaxLine + 1];
} // namespace

// One 32-bit esp_random() word per boot, drawn on first use and then fixed (ADR-019). The reset-reason line prints it and
// the IMU sidecar header and digest repeat it, so the files of one boot can be paired. Any task.
extern "C" uint32_t board_boot_id(void) {
    static const uint32_t id = esp_random();
    return id;
}

namespace {

void health_task(void *) {
    temperature_init();
    TickType_t wake = xTaskGetTickCount();
    unsigned samples = 0;
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(kIntervalMs));
        Sample s;
        s.uptime_ms = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
        s.internal = heap_of(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        s.psram = heap_of(MALLOC_CAP_SPIRAM);
        s.chip_temp_decic = chip_temperature_decic();
        s.sd = card_of();
        s.obd = link_of(vgate_link_health);
        s.phone = link_of(cts_phone_health);
        format_line(line, sizeof(line), s);
        ESP_LOGI(TAG, "%s", line);
#ifdef MFD_MAPNAV
        load_log_sample();  // the per-core load and memory line, in the same interval (MFD_MAPNAV)
#endif
        // Evidence for the 4,096 B stack: the task's own high-water mark, once a minute.
        if (++samples % 6 == 0)
            ESP_LOGI(TAG, "health stack_hwm_bytes=%u", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    }
}
} // namespace

extern "C" void board_health_boot(void) {
    const int reason = static_cast<int>(esp_reset_reason());
    format_reset_line(line, sizeof(line), reason, board_boot_id());
    ESP_LOGI(TAG, "%s", line);
}

extern "C" void board_health_start(void) {
#ifdef MFD_MAPNAV
    // The health task also runs the LOAD sample (task status arrays and a 300 byte line): 1 KB more than the 4,096 B that left a margin of
    // 912 B. The "health stack_hwm_bytes" line logs the margin once a minute.
    constexpr uint32_t stack_bytes = 5120;
#else
    constexpr uint32_t stack_bytes = 4096;
#endif
    xTaskCreate(health_task, "health", stack_bytes, nullptr, 1, nullptr);
    coredump_save_start(); // a dump left by the previous boot goes to the card (coredump_save.cpp)
}
