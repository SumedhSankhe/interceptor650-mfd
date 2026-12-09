// v2's board lines in the ride log, the same two lines v1's board_health.cpp writes (format: mfd/health_log.hpp), so
// tools/bike/fetch.py and summarize.py read a v2 log like a v1 one:
//   health reset_reason=<n> reset_name=<name> boot_id=<8 hex>      once per boot (ADR-019: pairs the files of one boot)
//   health uptime_ms=... int_free=... chip_temp_c=... sd=... obd=...   every 10 s
// Nothing here acts on a value. The phone link (v1's Bluetooth one) does not exist in v2, so it prints as unknown.
#include <cstdio>
#include "driver/temperature_sensor.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mfd/health_log.hpp"
#include "../../waveshare/main/sd_log.h"
#include "ble_scan.hpp"

static const char *TAG = "health";
using namespace mfd::health;

namespace {
temperature_sensor_handle_t tsens;
char line[kMaxLine + 1];

Heap heap_of(uint32_t caps) {
    multi_heap_info_t info;
    heap_caps_get_info(&info, caps);
    return {static_cast<std::uint32_t>(info.total_free_bytes), static_cast<std::uint32_t>(info.minimum_free_bytes),
            static_cast<std::uint32_t>(info.largest_free_block)};
}
}  // namespace

extern "C" uint32_t board_boot_id(void) {
    static const uint32_t id = esp_random();
    return id;
}

extern "C" void v2_board_health_boot(void) {
    const temperature_sensor_config_t config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 100);
    if (temperature_sensor_install(&config, &tsens) != ESP_OK || temperature_sensor_enable(tsens) != ESP_OK) tsens = nullptr;
    format_reset_line(line, sizeof line, static_cast<int>(esp_reset_reason()), board_boot_id());
    ESP_LOGI(TAG, "%s", line);
}

// Called from the health task every kIntervalMs (v1's interval). Not re-entrant: that task is the only caller.
extern "C" void v2_board_health_sample(void) {
    Sample s;
    s.uptime_ms = static_cast<std::uint64_t>(esp_timer_get_time() / 1000);
    s.internal = heap_of(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s.psram = heap_of(MALLOC_CAP_SPIRAM);
    float celsius = 0;
    if (tsens && temperature_sensor_get_celsius(tsens, &celsius) == ESP_OK) {
        const float tenths = celsius * 10.0f;
        s.chip_temp_decic = static_cast<int>(tenths < 0 ? tenths - 0.5f : tenths + 0.5f);
    }
    struct sd_log_health h;
    sd_log_health(&h);
    s.sd.state = h.state == 1 ? CardState::On : h.state == 2 ? CardState::Off : CardState::Unknown;
    if (h.state == 1) {
        s.sd.write_errors = h.write_errors;
        if (h.slowest_write_valid) s.sd.slowest_write_ms = h.slowest_write_ms;
        if (h.free_valid) s.sd.free_kb = h.free_kb;
    }
    unsigned disconnects;
    bool up, rssi_valid;
    int rssi;
    if (ble_obd_health(&disconnects, &up, &rssi_valid, &rssi)) {
        s.obd.state = up ? LinkState::Up : LinkState::Down;
        s.obd.disconnects = disconnects;
        if (up && rssi_valid) s.obd.rssi_dbm = rssi;
    }
    format_line(line, sizeof line, s);
    ESP_LOGI(TAG, "%s", line);
}
