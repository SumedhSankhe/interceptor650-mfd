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

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "driver/temperature_sensor.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "coredump_save.h"
#include "mfd/health_log.hpp"
#ifdef MFD_THERMAL_DERATE
#include "mfd/thermal_derate.hpp"
#endif
#include "sd_log.h"

// The names in mfd/health_log.hpp are written for these numbers; a renumbering in the SDK must fail the build.
static_assert(ESP_RST_UNKNOWN == 0 && ESP_RST_POWERON == 1 && ESP_RST_EXT == 2 && ESP_RST_SW == 3 &&
                  ESP_RST_PANIC == 4 && ESP_RST_INT_WDT == 5 && ESP_RST_TASK_WDT == 6 && ESP_RST_WDT == 7 &&
                  ESP_RST_DEEPSLEEP == 8 && ESP_RST_BROWNOUT == 9 && ESP_RST_SDIO == 10 && ESP_RST_USB == 11 &&
                  ESP_RST_JTAG == 12 && ESP_RST_EFUSE == 13 && ESP_RST_PWR_GLITCH == 14 && ESP_RST_CPU_LOCKUP == 15,
              "esp_reset_reason_t changed: update mfd::health::reset_reason_name");

extern "C" bool vgate_link_health(struct board_link_health *out);
extern "C" bool cts_phone_health(struct board_link_health *out);
#ifdef MFD_THERMAL_DERATE
extern "C" bool mfd_panel_set_brightness(uint8_t reg); // panel.c
#endif

namespace {
const char *TAG = "health";
using namespace mfd::health;

temperature_sensor_handle_t tsens;
// The health task (every 10 s) and, with MFD_THERMAL_DERATE, the thermal task (every second) both read the one handle;
// the lock keeps the two reads from overlapping. Created in board_health_start, before either task.
SemaphoreHandle_t tsens_lock;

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
    if (!tsens || !tsens_lock)
        return std::nullopt;
    xSemaphoreTake(tsens_lock, portMAX_DELAY);
    const bool ok = temperature_sensor_get_celsius(tsens, &celsius) == ESP_OK;
    xSemaphoreGive(tsens_lock);
    if (!ok)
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
        // Evidence for the 4,096 B stack: the task's own high-water mark, once a minute.
        if (++samples % 6 == 0)
            ESP_LOGI(TAG, "health stack_hwm_bytes=%u", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    }
}
#ifdef MFD_THERMAL_DERATE
// V1 thermal brightness derate (docs/verification-thermal-derate.md; logic and tests: mfd/thermal_derate.hpp). One task, a
// 50 ms tick: every kSamplePeriodMs it reads the die temperature (the sensor the health line uses), averages it, and lets
// mfd::thermal::Derate decide; between samples it steps a fade. A trip (the drop to 25 %) is one write; recovery steps
// fade over kFadeMs. Every change of level is one THERMAL line. It takes no lock but the sensor's and, per write, the LVGL
// lock (mfd_panel_set_brightness); it never blocks rendering for longer than one panel register write.
#ifdef MFD_THERMAL_TEST
// Bench hook (docs/verification-thermal-derate.md, Stage 1): a simulated averaged temperature replaces the sensor input of
// the state machine (no averaging), for at most mfd::thermal::kSimExpiryS. The console task writes sim_*; the thermal task
// reads them and publishes the rest for `thermal status`.
constexpr int kNoSim = -1;
std::atomic<int> sim_decic{kNoSim};
std::atomic<std::int64_t> sim_until_us{0};
std::atomic<int> pub_avg_decic{kNoSim}; // last value given to the state machine (kNoSim: none)
std::atomic<int> pub_level{mfd::thermal::kMaxPercent};
std::atomic<int> pub_reg{255};
std::atomic<bool> pub_fading{false};
#endif

void thermal_task(void *) {
    using namespace mfd::thermal;
    Averager avg;
    Derate derate;
    int shown = register_for_percent(kMaxPercent); // the panel starts at 0xFF (panel.c init lists)
    int fade_from = shown, fade_to = shown, fade_i = kFadeSteps;
    constexpr int kTicksPerSample = kSamplePeriodMs / kFadeStepMs;
    int tick = kTicksPerSample - 1; // first sample on the first tick
#ifdef MFD_THERMAL_TEST
    bool was_sim = false;
#endif
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(kFadeStepMs));
        if (++tick >= kTicksPerSample) {
            tick = 0;
#ifdef MFD_THERMAL_TEST
            int sim = sim_decic.load();
            if (sim != kNoSim && esp_timer_get_time() >= sim_until_us.load()) {
                if (sim_decic.compare_exchange_strong(sim, kNoSim))
                    ESP_LOGI(TAG, "THERMAL sim=expired src=sensor");
                sim = kNoSim;
            }
            const bool simulating = sim != kNoSim;
            if (was_sim && !simulating)
                avg = Averager(); // back to the sensor: start a fresh window
            was_sim = simulating;
            if (!simulating)
                avg.push(chip_temperature_decic());
            const std::optional<int> input = simulating ? std::optional<int>(sim) : avg.average();
            const Change c = derate.update(input);
            pub_avg_decic = input ? *input : kNoSim;
            pub_level = derate.percent();
#else
            avg.push(chip_temperature_decic());
            const Change c = derate.update(avg.average());
#endif
            if (c.reason != Reason::None) {
                char buf[96];
                format_line(buf, sizeof(buf), c);
#ifdef MFD_THERMAL_TEST
                if (simulating)
                    std::strncat(buf, " src=sim", sizeof(buf) - std::strlen(buf) - 1);
#endif
                ESP_LOGI(TAG, "%s", buf);
                if (c.reason != Reason::SensorLost) {
                    const int target = register_for_percent(c.percent);
                    fade_from = shown;
                    fade_to = target;
                    fade_i = (c.reason == Reason::Recover) ? 0 : kFadeSteps; // a trip is one step
                }
            }
        }
        if (shown != fade_to) { // a failed write (lock timeout) is retried on the next tick
            if (fade_i < kFadeSteps)
                ++fade_i;
            const int v = fade_value(fade_from, fade_to, fade_i, kFadeSteps);
            if (mfd_panel_set_brightness(static_cast<uint8_t>(v)))
                shown = v;
        }
#ifdef MFD_THERMAL_TEST
        pub_reg = shown;
        pub_fading = shown != fade_to;
#endif
    }
}
#endif
} // namespace

#ifdef MFD_THERMAL_TEST
// USB console `thermal ...` (cts_bench.c command()): `thermal sim <C>` (0 to 120, one decimal), `thermal sim off`,
// `thermal status`. Console task. Returns 0 on success, nonzero for a refused argument.
extern "C" int mfd_thermal_command(const char *argument) {
    using namespace mfd::thermal;
    if (argument && !std::strncmp(argument, "sim ", 4)) {
        const char *value = argument + 4;
        if (!std::strcmp(value, "off")) {
            sim_decic = kNoSim;
            ESP_LOGI(TAG, "THERMAL sim=off src=sensor");
            return 0;
        }
        const std::optional<int> decic = parse_sim_temp(value);
        if (!decic)
            return 1;
        sim_until_us = esp_timer_get_time() + static_cast<std::int64_t>(kSimExpiryS) * 1000000;
        sim_decic = *decic;
        ESP_LOGI(TAG, "THERMAL sim=%d.%d expires_s=%d", *decic / 10, *decic % 10, kSimExpiryS);
        return 0;
    }
    if (argument && !std::strcmp(argument, "status")) {
        const int t = pub_avg_decic.load();
        char temp[24] = "-";
        if (t != kNoSim)
            std::snprintf(temp, sizeof(temp), "%d.%d", t / 10, t % 10);
        ESP_LOGI(TAG, "THERMAL status source=%s temp_c=%s level=%d reg=0x%02X fade=%s",
                 sim_decic.load() != kNoSim ? "sim" : "sensor", temp, pub_level.load(),
                 static_cast<unsigned>(pub_reg.load()), pub_fading.load() ? "fading" : "idle");
        return 0;
    }
    return 1;
}
#endif

extern "C" void board_health_boot(void) {
    const int reason = static_cast<int>(esp_reset_reason());
    format_reset_line(line, sizeof(line), reason, board_boot_id());
    ESP_LOGI(TAG, "%s", line);
}

extern "C" void board_health_start(void) {
    tsens_lock = xSemaphoreCreateMutex();
    temperature_init();
#ifdef MFD_THERMAL_DERATE
    xTaskCreate(thermal_task, "thermal", 3072, nullptr, 1, nullptr);
#endif
    xTaskCreate(health_task, "health", 4096, nullptr, 1, nullptr);
    coredump_save_start(); // a dump left by the previous boot goes to the card (coredump_save.cpp)
}
