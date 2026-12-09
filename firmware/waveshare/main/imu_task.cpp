// QMI8658 sampler (MFD_IMU, #150). Read-only: the part is configured once and then only read. Independent of
// rendering and logging: it never takes the LVGL lock, never touches the SD card, and hands samples to the writer
// through a ring. If the sensor does not answer, the task ends and the image carries on, the IMU state "missing".
// Register facts and their sources: include/mfd/imu.hpp. Bus rules: i2c_bus.h.
#include "imu_task.hpp"
#include <atomic>
#include <new>
#include <cinttypes>
#include "driver/i2c.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "i2c_bus.h"
#include "task_psram.h"
#include "imu_mem.h"
#include "mfd/imu.hpp"
#include <cstring>

#ifdef MFD_IMU_LOG
void imu_log_start(void); // imu_log_task.cpp
#endif

namespace {
using namespace mfd::imu;
constexpr const char *TAG = "imu";
constexpr i2c_port_t port = I2C_NUM_0;
// v2 raises the I2C transfer timeout: a timed-out transfer makes the IDF driver reset the controller while its interrupt handler is
// still running, which panicked core 0 (interrupt watchdog, 2026-12-09). An ordinary transfer takes well under a millisecond.
#ifndef MFD_IMU_I2C_TIMEOUT_MS
#define MFD_IMU_I2C_TIMEOUT_MS 20
#endif
constexpr TickType_t transfer_timeout = pdMS_TO_TICKS(MFD_IMU_I2C_TIMEOUT_MS);
#ifndef MFD_IMU_PRIORITY
#define MFD_IMU_PRIORITY 3
#endif
constexpr int bus_wait_ms = 20;
constexpr unsigned probe_attempts = 3;
constexpr unsigned probe_gap_ms = 200;
constexpr int64_t status_period_us = 60LL * 1000000;

#ifdef MFD_IMU_LOG
#if !MFD_IMU_PSRAM_DATA
ImuRing ring_static; // internal RAM, as in the first slice
#endif
ImuRing *ring = nullptr; // only the raw writer reads it; allocated in PSRAM by imu_start(), so an image without MFD_IMU_LOG carries none
#endif
Probe probe_result;
std::atomic<int> probe_state{ImuProbePending};

// One transaction per call, each under the shared-bus lock (i2c_bus.h).
class EspBus final : public Bus {
public:
    bool read(std::uint8_t address, std::uint8_t reg_, std::uint8_t *out, std::size_t length) override {
        if (!mfd_i2c_lock(bus_wait_ms)) return false;
        const esp_err_t e = i2c_master_write_read_device(port, address, &reg_, 1, out, length, transfer_timeout);
        mfd_i2c_unlock();
        return e == ESP_OK;
    }
    bool write(std::uint8_t address, std::uint8_t reg_, std::uint8_t value) override {
        const std::uint8_t data[]{reg_, value};
        if (!mfd_i2c_lock(bus_wait_ms)) return false;
        const esp_err_t e = i2c_master_write_to_device(port, address, data, sizeof(data), transfer_timeout);
        mfd_i2c_unlock();
        return e == ESP_OK;
    }
    void delay_ms(unsigned ms) override { vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1); }
};

#if defined(CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS) && defined(CONFIG_FREERTOS_USE_TRACE_FACILITY)
// Only in the -cpu variants (sdkconfig.resource-monitor.defaults): the share of one core's time used by the imu and
// imu_log tasks since the previous call, from FreeRTOS run-time statistics.
void log_task_cpu() {
    static TaskStatus_t tasks[48];
    using rt_t = configRUN_TIME_COUNTER_TYPE;  // 32 bit in v1, 64 bit where CONFIG_FREERTOS_RUN_TIME_COUNTER_TYPE_U64 is set (v2)
    static rt_t last_imu, last_log, last_total;
    rt_t total = 0;
    const UBaseType_t n = uxTaskGetSystemState(tasks, 48, &total);
    rt_t imu = 0, log = 0, idle0 = 0, idle1 = 0;
    static rt_t last_idle0, last_idle1;
    for (UBaseType_t i = 0; i < n; ++i) {
        if (!strcmp(tasks[i].pcTaskName, "imu")) imu = tasks[i].ulRunTimeCounter;
        else if (!strcmp(tasks[i].pcTaskName, "imu_log")) log = tasks[i].ulRunTimeCounter;
        else if (!strcmp(tasks[i].pcTaskName, "IDLE0")) idle0 = tasks[i].ulRunTimeCounter;
        else if (!strcmp(tasks[i].pcTaskName, "IDLE1")) idle1 = tasks[i].ulRunTimeCounter;
    }
    const rt_t dt = total - last_total;
    if (dt) ESP_LOGI(TAG, "cpu imu_permille_of_one_core=%u imu_log_permille_of_one_core=%u idle0_permille=%u idle1_permille=%u window_us=%u",
                     static_cast<unsigned>(1000ULL * (imu - last_imu) / dt), static_cast<unsigned>(1000ULL * (log - last_log) / dt),
                     static_cast<unsigned>(1000ULL * (idle0 - last_idle0) / dt), static_cast<unsigned>(1000ULL * (idle1 - last_idle1) / dt),
                     static_cast<unsigned>(dt));
    last_imu = imu; last_log = log; last_idle0 = idle0; last_idle1 = idle1; last_total = total;
}
#endif

// Internal-heap checkpoint (#150 memory work): free, lifetime low-water and largest block.
void mem_line(const char *where) {
    ESP_LOGI(TAG, "mem %s int_free=%u int_min=%u int_largest=%u", where,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

const char *state_name(State s) { return s == State::Ok ? "ok" : s == State::Stale ? "stale" : "missing"; }

void sampler(void *) {
    EspBus bus;
    Qmi8658 driver(bus);
    Monitor monitor;
    monitor.set_source(Source::Sensor);

    // The sensor's power-up time is not given in the sources used (docs/verification-imu.md), so a failed probe is
    // retried a few times before the state is settled as missing.
    Probe probe;
    for (unsigned attempt = 0; attempt < probe_attempts && !probe.ok; ++attempt) {
        if (attempt) vTaskDelay(pdMS_TO_TICKS(probe_gap_ms));
        probe = driver.probe_and_configure(default_config);
    }
    monitor.on_probe(probe);
    probe_result = probe;
    if (!probe.ok) {
        if (probe.who_am_i == 0)
            ESP_LOGW(TAG, "state=missing no device answered at 0x%02x or 0x%02x; image continues without it", address_low,
                     address_high);
        else
            ESP_LOGW(TAG, "state=missing a device answered WHO_AM_I 0x%02x, not 0x%02x; image continues without it",
                     probe.who_am_i, who_am_i_value);
        probe_state.store(ImuProbeMissing);
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "probe ok address=0x%02x who_am_i=0x%02x revision=0x%02x acc=+-%ug gyr=+-%udps odr=%gHz verified=%d "
                  "ctrl1=0x%02x ctrl2=0x%02x ctrl3=0x%02x ctrl5=0x%02x ctrl7=0x%02x",
             probe.address, probe.who_am_i, probe.revision, acc_full_scale_g(probe.config.acc_range),
             gyr_full_scale_dps(probe.config.gyr_range), odr_hz(probe.config.odr), probe.config_verified ? 1 : 0,
             probe.readback[0], probe.readback[1], probe.readback[2], probe.readback[3], probe.readback[4]);
    probe_state.store(ImuProbeOk);

    // Poll twice per output period so a sample is read within half a period of becoming ready; the sensor's clock
    // and the MCU's are not synchronised, and one poll per period would sooner or later skip a sample. Whether
    // reading the data clears the ready flag is not stated in the sources used: if it does not, the extra poll logs a
    // re-read of the same sample, which tools/imu/decode_imu_log.py reports (a host rate above the declared one and
    // identical consecutive samples). Nothing is filtered out here; the record keeps what was read.
    const TickType_t poll_ticks = pdMS_TO_TICKS(static_cast<unsigned>(probe.config.period_us() / 2000.0));
    const TickType_t period = poll_ticks ? poll_ticks : 1;
    TickType_t wake = xTaskGetTickCount();
    State last_state = State::Missing;
    int64_t next_status = esp_timer_get_time() + status_period_us;
    std::uint32_t samples = 0;
    for (;;) {
        vTaskDelayUntil(&wake, period);
        const int64_t now = esp_timer_get_time();
        Sample s;
        switch (driver.poll(now, s)) {
        case PollStatus::Sample: {
            monitor.on_sample(s);
            ++samples;
#ifdef MFD_IMU_LOG
            LogSample out;
            out.raw = s.raw;
            out.host_ms = static_cast<std::uint32_t>(now / 1000);
            if (ring) ring->push(out); // a full ring counts the drop; the sampler never waits for the writer
#endif
            break;
        }
        case PollStatus::Error:
            monitor.on_error();
            break;
        case PollStatus::NoData:
            break;
        }
        const Reading r = monitor.reading(now);
        if (r.state != last_state) {
            ESP_LOGI(TAG, "state=%s samples=%" PRIu32 " errors=%" PRIu32, state_name(r.state), samples,
                     monitor.total_errors());
            last_state = r.state;
        }
        if (now >= next_status) {
            next_status += status_period_us;
            ESP_LOGI(TAG, "status state=%s samples=%" PRIu32 " errors=%" PRIu32 " stack_hwm_bytes=%u", state_name(r.state), samples,
                     monitor.total_errors(), static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
#if defined(CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS) && defined(CONFIG_FREERTOS_USE_TRACE_FACILITY)
            log_task_cpu();
#endif
        }
    }
}
} // namespace

ImuProbeState imu_probe_state() { return static_cast<ImuProbeState>(probe_state.load()); }
const Probe &imu_probe_result() { return probe_result; }
#ifdef MFD_IMU_LOG
ImuRing *imu_ring() { return ring; }
#endif

extern "C" void imu_start(void) {
    mem_line("imu_start:before");
#ifdef MFD_IMU_LOG
    // The 256-sample ring is only touched at 125 Hz by the sampler and every 100 ms by the writer, and needs neither
    // DMA nor interrupt-safe memory, so it lives in PSRAM, not in internal RAM that the Bluetooth and display need.
#if MFD_IMU_PSRAM_DATA
    if (void *p = heap_caps_malloc(sizeof(ImuRing), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) ring = new (p) ImuRing();
    else ESP_LOGE(TAG, "ring not allocated in PSRAM; raw log off");
#else
    ring = &ring_static;
#endif
#endif
    ESP_LOGI(TAG, "config delay_start=%d psram_data=%d psram_iobuf=%d", MFD_IMU_DELAY_START, MFD_IMU_PSRAM_DATA, MFD_IMU_PSRAM_IOBUF);
    // Priority 3, as the Bluetooth workers; the task blocks on the I2C driver, so its CPU time is short bursts.
    // The sampler's stack is in internal RAM in every image, v2 included. It is the one task that calls the IDF I2C driver, whose interrupt
    // handler and recovery path then ran against a PSRAM stack: with that stack in PSRAM, core 0 took interrupt-watchdog panics inside the
    // I2C interrupt handler (twice in 7 minutes on 2026-12-09, v1 saw one in two runs on 2026-12-07). Only the writer's stack is in PSRAM.
    constexpr uint32_t sampler_stack = 4096;
#ifdef MFD_IMU_CORE
    // v2: pinned and above the video decoder's priority (5), so the decoder cannot hold the sampler off and make it miss samples.
    if (xTaskCreatePinnedToCore(sampler, "imu", sampler_stack, nullptr, MFD_IMU_PRIORITY, nullptr, MFD_IMU_CORE) != pdPASS) {
#else
    if (xTaskCreate(sampler, "imu", sampler_stack, nullptr, MFD_IMU_PRIORITY, nullptr) != pdPASS) {
#endif
        ESP_LOGE(TAG, "state=missing sampler task not created");
        probe_state.store(ImuProbeMissing);
        return;
    }
#ifdef MFD_IMU_LOG
    if (ring) imu_log_start();
#endif
    mem_line("imu_start:after");
}
