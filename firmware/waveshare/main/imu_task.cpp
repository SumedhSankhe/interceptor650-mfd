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
#include "imu_mem.h"
#include "mfd/imu.hpp"
#include "mfd/radar_state.hpp"
#include "nvs.h"
#include <array>
#include <cstdio>
#include <cstring>

#ifdef MFD_IMU_LOG
void imu_log_start(void); // imu_log_task.cpp
#endif

namespace {
using namespace mfd::imu;
constexpr const char *TAG = "imu";
constexpr i2c_port_t port = I2C_NUM_0;
constexpr TickType_t transfer_timeout = pdMS_TO_TICKS(20);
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

// ---- IMU radar (mfd/radar_state.hpp) ----
// The radar and its published view live in one PSRAM block, allocated by imu_start(); internal RAM holds only the pointer and the
// flags below. The sampler is the only user of the Radar object. Other tasks reach it through atomics (the engine flag, the
// calibration request, a calibration state) and one-slot mailboxes, and read the view through the seqlock. No I2C is added: the
// radar consumes the samples the sampler already reads.
struct RadarBlock {
    mfd::radar::Radar radar;
    mfd::radar::SeqLock<mfd::radar::RadarView> published;
    mfd::radar::RadarView scratch;  // filled from the radar, then published; here so it is not a 216-byte local on the task's stack
};
RadarBlock *radar_block = nullptr;
std::atomic<bool> radar_engine{false};
std::atomic<bool> radar_cal_request{false};
std::atomic<int> radar_cal_state{0};  // mfd::radar::Radar::CalState (Idle, Running, Done, Rejected), mirrored from the sampler
std::atomic<bool> radar_tilt_clear{false};

// A tilt blob handed from one task to another: written once, then `full` is released; the reader takes it and clears `full`.
struct TiltMailbox {
    std::array<std::uint8_t, mfd::radar::tilt_blob_size> blob{};
    std::atomic<bool> full{false};
    void put(const std::array<std::uint8_t, mfd::radar::tilt_blob_size> &b) {
        blob = b;
        full.store(true, std::memory_order_release);
    }
    bool take(std::array<std::uint8_t, mfd::radar::tilt_blob_size> &out) {
        if (!full.load(std::memory_order_acquire)) return false;
        out = blob;
        full.store(false, std::memory_order_release);
        return true;
    }
};
TiltMailbox tilt_in;   // NVS to the sampler
TiltMailbox tilt_out;  // the sampler to the console command, after a calibration
constexpr const char *radar_nvs_ns = "radar";
constexpr const char *radar_nvs_key = "tilt";
constexpr int64_t radar_publish_us = 50 * 1000;

// Reads the stored tilt blob. ESP_OK: found. ESP_ERR_NVS_NOT_FOUND: NVS is up and holds none. Anything else: NVS is not ready yet.
esp_err_t radar_nvs_read(std::array<std::uint8_t, mfd::radar::tilt_blob_size> &blob) {
    nvs_handle_t h;
    esp_err_t e = nvs_open(radar_nvs_ns, NVS_READONLY, &h);
    if (e != ESP_OK) return e == ESP_ERR_NVS_NOT_FOUND ? ESP_ERR_NVS_NOT_FOUND : e;
    std::size_t n = blob.size();
    e = nvs_get_blob(h, radar_nvs_key, blob.data(), &n);
    nvs_close(h);
    return e == ESP_OK && n != blob.size() ? ESP_ERR_NVS_NOT_FOUND : e;
}

Probe probe_result;
std::atomic<int> probe_state{ImuProbePending};

// One transaction per call, each under the shared-bus lock (i2c_bus.h).
class EspBus final : public Bus {
public:
    bool read(std::uint8_t address, std::uint8_t reg_, std::uint8_t *out, std::size_t length) override {
        const std::uint32_t t_wait = mfd_i2c_now_us();
        if (!mfd_i2c_lock(bus_wait_ms)) {
            mfd_i2c_stat_lock_fail(MFD_I2C_IMU, mfd_i2c_now_us() - t_wait);
            return false;
        }
        const std::uint32_t t0 = mfd_i2c_now_us();
        const esp_err_t e = i2c_master_write_read_device(port, address, &reg_, 1, out, length, transfer_timeout);
        const std::uint32_t t1 = mfd_i2c_now_us();
        mfd_i2c_unlock();
        mfd_i2c_stat_transfer(MFD_I2C_IMU, mfd_i2c_outcome(e), t1 - t0, t0 - t_wait);  // counters only (i2c_bus.h)
        return e == ESP_OK;
    }
    bool write(std::uint8_t address, std::uint8_t reg_, std::uint8_t value) override {
        const std::uint8_t data[]{reg_, value};
        const std::uint32_t t_wait = mfd_i2c_now_us();
        if (!mfd_i2c_lock(bus_wait_ms)) {
            mfd_i2c_stat_lock_fail(MFD_I2C_IMU, mfd_i2c_now_us() - t_wait);
            return false;
        }
        const std::uint32_t t0 = mfd_i2c_now_us();
        const esp_err_t e = i2c_master_write_to_device(port, address, data, sizeof(data), transfer_timeout);
        const std::uint32_t t1 = mfd_i2c_now_us();
        mfd_i2c_unlock();
        mfd_i2c_stat_transfer(MFD_I2C_IMU, mfd_i2c_outcome(e), t1 - t0, t0 - t_wait);
        return e == ESP_OK;
    }
    void delay_ms(unsigned ms) override { vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1); }
};

#if defined(CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS) && defined(CONFIG_FREERTOS_USE_TRACE_FACILITY)
// Only in the -cpu variants (sdkconfig.resource-monitor.defaults): the share of one core's time used by the imu and
// imu_log tasks since the previous call, from FreeRTOS run-time statistics.
void log_task_cpu() {
    static TaskStatus_t tasks[48];
    static uint32_t last_imu, last_log, last_total;
    uint32_t total = 0;
    const UBaseType_t n = uxTaskGetSystemState(tasks, 48, &total);
    uint32_t imu = 0, log = 0, idle0 = 0, idle1 = 0;
    static uint32_t last_idle0, last_idle1;
    for (UBaseType_t i = 0; i < n; ++i) {
        if (!strcmp(tasks[i].pcTaskName, "imu")) imu = tasks[i].ulRunTimeCounter;
        else if (!strcmp(tasks[i].pcTaskName, "imu_log")) log = tasks[i].ulRunTimeCounter;
        else if (!strcmp(tasks[i].pcTaskName, "IDLE0")) idle0 = tasks[i].ulRunTimeCounter;
        else if (!strcmp(tasks[i].pcTaskName, "IDLE1")) idle1 = tasks[i].ulRunTimeCounter;
    }
    const uint32_t dt = total - last_total;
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
    int64_t next_radar_publish = 0, next_tilt_try = 0;
    unsigned tilt_tries = 0;
    bool tilt_settled = false;
    for (;;) {
        vTaskDelayUntil(&wake, period);
        const int64_t now = esp_timer_get_time();
        Sample s;
        switch (driver.poll(now, s)) {
        case PollStatus::Sample: {
            monitor.on_sample(s);
            ++samples;
            if (radar_block) {  // the radar reads the sample the sampler already has: no bus traffic of its own
                auto &rb = *radar_block;
                if (!tilt_settled && now >= next_tilt_try) {  // the stored tilt, once NVS is up (it starts in another task)
                    std::array<std::uint8_t, mfd::radar::tilt_blob_size> blob{};
                    const esp_err_t e = radar_nvs_read(blob);
                    if (e == ESP_OK) {
                        const auto t = mfd::radar::decode_tilt(blob.data(), blob.size());
                        if (t.valid) rb.radar.set_tilt(t);
                        ESP_LOGI(TAG, "radar tilt from nvs valid=%d pitch_deg=%.2f roll_deg=%.2f", t.valid ? 1 : 0,
                                 static_cast<double>(t.pitch_rad * mfd::radar::rad_to_deg), static_cast<double>(t.roll_rad * mfd::radar::rad_to_deg));
                        tilt_settled = true;
                    } else if (e == ESP_ERR_NVS_NOT_FOUND || ++tilt_tries >= 30) {
                        ESP_LOGI(TAG, "radar tilt not stored (%s): uncalibrated", esp_err_to_name(e));
                        tilt_settled = true;
                    }
                    next_tilt_try = now + 2000000;
                }
                if (radar_tilt_clear.exchange(false)) rb.radar.set_tilt(mfd::radar::Tilt{});
                rb.radar.set_engine(radar_engine.load(std::memory_order_relaxed), static_cast<std::uint64_t>(now / 1000));
                if (radar_cal_request.exchange(false)) rb.radar.start_calibration();
                rb.radar.on_sample(s);
                const int cs = static_cast<int>(rb.radar.calibration_state());
                if (cs != radar_cal_state.load(std::memory_order_relaxed)) {
                    if (cs == static_cast<int>(mfd::radar::Radar::CalState::Done)) tilt_out.put(mfd::radar::encode_tilt(rb.radar.tilt()));
                    radar_cal_state.store(cs, std::memory_order_release);
                }
                if (now >= next_radar_publish) {
                    next_radar_publish = now + radar_publish_us;
                    rb.radar.fill_view(rb.scratch, static_cast<std::uint64_t>(now / 1000));
                    rb.published.write(rb.scratch);
                }
            }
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
    // The radar's state in PSRAM, not internal RAM (about 0.7 KB); without it the face shows the radar as "no IMU".
    if (void *p = heap_caps_malloc(sizeof(RadarBlock), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) radar_block = new (p) RadarBlock();
    else ESP_LOGW(TAG, "radar block not allocated in PSRAM; radar off");
    // 4096 B before the radar; +512 B for its filter and trigonometry on this stack (the 60 s status line logs stack_hwm_bytes).
    if (xTaskCreate(sampler, "imu", 4608, nullptr, 3, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "state=missing sampler task not created");
        probe_state.store(ImuProbeMissing);
        return;
    }
#ifdef MFD_IMU_LOG
    if (ring) imu_log_start();
#endif
    mem_line("imu_start:after");
}

bool imu_radar_view(std::uint64_t now_ms, mfd::radar::RadarView &out) {
    if (!radar_block || !radar_block->published.read(out)) {
        out = mfd::radar::RadarView{};
        return false;
    }
    // The stored state is the one at publish time; ageing is decided here, at the caller's now.
    out.state = !out.dot_valid ? mfd::radar::ViewState::Missing
                : now_ms > out.acquired_ms + mfd::radar::Config{}.stale_ms ? mfd::radar::ViewState::Stale
                                                                           : mfd::radar::ViewState::Ok;
    return true;
}

void imu_radar_set_engine(bool running) { radar_engine.store(running, std::memory_order_relaxed); }

extern "C" int imu_tilt_command(const char *argument) {
    using mfd::radar::Radar;
    std::array<std::uint8_t, mfd::radar::tilt_blob_size> blob{};
    if (!argument || !*argument) {
        const esp_err_t e = radar_nvs_read(blob);
        const auto t = e == ESP_OK ? mfd::radar::decode_tilt(blob.data(), blob.size()) : mfd::radar::Tilt{};
        mfd::radar::RadarView v;
        const bool have = imu_radar_view(static_cast<std::uint64_t>(esp_timer_get_time() / 1000), v);
        std::printf("TILT radar=%d in_use=%d stored=%d pitch_deg=%.2f roll_deg=%.2f nvs=%s\n", radar_block ? 1 : 0, have && v.calibrated ? 1 : 0,
                    t.valid ? 1 : 0, static_cast<double>(t.pitch_rad * mfd::radar::rad_to_deg),
                    static_cast<double>(t.roll_rad * mfd::radar::rad_to_deg), esp_err_to_name(e));
        return ESP_OK;
    }
    if (!radar_block || imu_probe_state() != ImuProbeOk) {
        std::printf("TILT cal=unavailable (no IMU)\n");
        return ESP_ERR_INVALID_STATE;
    }
    if (!strcmp(argument, "clear")) {
        radar_tilt_clear.store(true);
        nvs_handle_t h;
        esp_err_t e = nvs_open(radar_nvs_ns, NVS_READWRITE, &h);
        if (e == ESP_OK) {
            e = nvs_erase_key(h, radar_nvs_key);
            if (e == ESP_ERR_NVS_NOT_FOUND) e = ESP_OK;
            if (e == ESP_OK) e = nvs_commit(h);
            nvs_close(h);
        }
        std::printf("TILT clear=%s\n", esp_err_to_name(e));
        return e;
    }
    if (strcmp(argument, "cal")) return ESP_ERR_INVALID_ARG;
    // About one second of samples with the bike upright and still (side stand excluded: the lean it gives is then the zero).
    radar_cal_state.store(static_cast<int>(Radar::CalState::Running));
    radar_cal_request.store(true);
    int state = static_cast<int>(Radar::CalState::Running);
    for (int waited = 0; waited < 5000 && state == static_cast<int>(Radar::CalState::Running); waited += 50) {
        vTaskDelay(pdMS_TO_TICKS(50));
        state = radar_cal_state.load(std::memory_order_acquire);
    }
    if (state == static_cast<int>(Radar::CalState::Done) && tilt_out.take(blob)) {
        const auto t = mfd::radar::decode_tilt(blob.data(), blob.size());
        nvs_handle_t h;
        esp_err_t e = nvs_open(radar_nvs_ns, NVS_READWRITE, &h);
        if (e == ESP_OK) {
            e = nvs_set_blob(h, radar_nvs_key, blob.data(), blob.size());
            if (e == ESP_OK) e = nvs_commit(h);
            nvs_close(h);
        }
        std::printf("TILT cal=ok pitch_deg=%.2f roll_deg=%.2f stored=%s\n", static_cast<double>(t.pitch_rad * mfd::radar::rad_to_deg),
                    static_cast<double>(t.roll_rad * mfd::radar::rad_to_deg), esp_err_to_name(e));
        return e;
    }
    std::printf("TILT cal=%s\n", state == static_cast<int>(Radar::CalState::Rejected) ? "rejected (moving, or more than 30 degrees from upright)" : "timeout");
    return ESP_FAIL;
}
