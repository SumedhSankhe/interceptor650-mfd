#include "rtc.hpp"
#include "driver/i2c.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "i2c_bus.h"
#include <algorithm>
#include <array>

namespace {
using namespace mfd;
constexpr i2c_port_t port = I2C_NUM_0;
constexpr TickType_t timeout = pdMS_TO_TICKS(20);
constexpr std::uint8_t stop_bit = 0x20;
// Clear EXT_TEST, STOP, SR and 12_24; keep CIE and the CAP_SEL load-capacitance choice.
constexpr std::uint8_t preserved_control = 0x05;

// The shared-bus lock (i2c_bus.h), held for one public call. Without MFD_IMU it is a no-op that always succeeds,
// and the callers' LVGL lock remains the only serialization, as before. Waiting is bounded.
constexpr int bus_wait_ms = 50;
// Also the bus counters' timing (i2c_bus.h): the wait for the lock, and a lock failure.
struct BusGuard {
    const std::uint32_t t_wait = mfd_i2c_now_us();
    bool held = mfd_i2c_lock(bus_wait_ms);
    const std::uint32_t t_lock = mfd_i2c_now_us();
    BusGuard() {
        if (!held) mfd_i2c_stat_lock_fail(MFD_I2C_RTC, t_lock - t_wait);
    }
    ~BusGuard() {
        if (held) mfd_i2c_unlock();
    }
    BusGuard(const BusGuard &) = delete;
    BusGuard &operator=(const BusGuard &) = delete;
};

// One driver transfer under the guard, counted (i2c_bus.h). The result is the driver's, unchanged.
template <class Transfer>
esp_err_t counted(const BusGuard &bus, Transfer transfer) {
    const std::uint32_t t0 = mfd_i2c_now_us();
    const esp_err_t error = transfer();
    mfd_i2c_stat_transfer(MFD_I2C_RTC, mfd_i2c_outcome(error), mfd_i2c_now_us() - t0, bus.t_lock - bus.t_wait);
    return error;
}

esp_err_t write_register(const BusGuard &bus, std::uint8_t reg, std::uint8_t value) {
    const std::uint8_t data[]{reg, value};
    return counted(bus, [&] { return i2c_master_write_to_device(port, pcf85063a::address, data, sizeof(data), timeout); });
}
}

RtcSample rtc_read() {
    RtcSample sample;
    BusGuard bus;
    if (!bus.held) {
        sample.error = ESP_ERR_TIMEOUT;
        sample.monotonic_us = esp_timer_get_time();
        return sample;
    }
    const std::uint8_t reg = pcf85063a::first_register;
    // One read access keeps the time counters frozen for the whole transfer.
    sample.error = counted(bus, [&] {
        return i2c_master_write_read_device(port, pcf85063a::address, &reg, 1, sample.raw.data(), sample.raw.size(), timeout);
    });
    sample.monotonic_us = esp_timer_get_time();
    if (sample.error == ESP_OK) sample.reading = pcf85063a::decode(sample.raw, rtc_minimum_unix_s);
    return sample;
}

esp_err_t rtc_read_seconds(std::uint8_t &seconds) {
    BusGuard bus;
    if (!bus.held) return ESP_ERR_TIMEOUT;
    const std::uint8_t reg = pcf85063a::seconds_register;
    return counted(bus, [&] { return i2c_master_write_read_device(port, pcf85063a::address, &reg, 1, &seconds, 1, timeout); });
}

esp_err_t rtc_write_register(std::uint8_t reg, std::uint8_t value) {
    BusGuard bus;
    if (!bus.held) return ESP_ERR_TIMEOUT;
    return write_register(bus, reg, value);
}

esp_err_t rtc_set(std::int64_t unix_s) {
    const auto time = pcf85063a::encode(unix_s);
    if (!time) return ESP_ERR_INVALID_ARG;
    // One lock for the whole sequence: the oscillator is stopped between its steps, so the bus is not shared out
    // between them.
    BusGuard bus;
    if (!bus.held) return ESP_ERR_TIMEOUT;
    std::uint8_t control = 0;
    const std::uint8_t reg = pcf85063a::first_register;
    if (auto error = counted(bus, [&] { return i2c_master_write_read_device(port, pcf85063a::address, &reg, 1, &control, 1, timeout); }))
        return error;
    control &= preserved_control;
    if (auto error = write_register(bus, pcf85063a::first_register, control | stop_bit)) return error;
    // RAM_byte through Years in one write access.
    std::array<std::uint8_t, 2 + std::tuple_size_v<pcf85063a::TimeRegisters>> data{
        pcf85063a::ram_register, pcf85063a::trusted_marker};
    std::copy(time->begin(), time->end(), data.begin() + 2);
    const auto written = counted(bus, [&] { return i2c_master_write_to_device(port, pcf85063a::address, data.data(), data.size(), timeout); });
    // Always release STOP, even after a failed write, so the oscillator divider runs.
    const auto released = write_register(bus, pcf85063a::first_register, control);
    return written != ESP_OK ? written : released;
}
