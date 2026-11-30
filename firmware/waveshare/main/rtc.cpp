#include "rtc.hpp"
#include "driver/i2c.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <algorithm>
#include <array>

namespace {
using namespace mfd;
constexpr i2c_port_t port = I2C_NUM_0;
constexpr TickType_t timeout = pdMS_TO_TICKS(20);
constexpr std::uint8_t stop_bit = 0x20;
// Clear EXT_TEST, STOP, SR and 12_24; keep CIE and the CAP_SEL load-capacitance choice.
constexpr std::uint8_t preserved_control = 0x05;
}

RtcSample rtc_read() {
    RtcSample sample;
    const std::uint8_t reg = pcf85063a::first_register;
    // One read access keeps the time counters frozen for the whole transfer.
    sample.error = i2c_master_write_read_device(port, pcf85063a::address, &reg, 1, sample.raw.data(),
                                                sample.raw.size(), timeout);
    sample.monotonic_us = esp_timer_get_time();
    if (sample.error == ESP_OK) sample.reading = pcf85063a::decode(sample.raw, rtc_minimum_unix_s);
    return sample;
}

esp_err_t rtc_read_seconds(std::uint8_t &seconds) {
    const std::uint8_t reg = pcf85063a::seconds_register;
    return i2c_master_write_read_device(port, pcf85063a::address, &reg, 1, &seconds, 1, timeout);
}

esp_err_t rtc_write_register(std::uint8_t reg, std::uint8_t value) {
    const std::uint8_t data[]{reg, value};
    return i2c_master_write_to_device(port, pcf85063a::address, data, sizeof(data), timeout);
}

esp_err_t rtc_set(std::int64_t unix_s) {
    const auto time = pcf85063a::encode(unix_s);
    if (!time) return ESP_ERR_INVALID_ARG;
    std::uint8_t control = 0;
    const std::uint8_t reg = pcf85063a::first_register;
    if (auto error = i2c_master_write_read_device(port, pcf85063a::address, &reg, 1, &control, 1, timeout))
        return error;
    control &= preserved_control;
    if (auto error = rtc_write_register(pcf85063a::first_register, control | stop_bit)) return error;
    // RAM_byte through Years in one write access.
    std::array<std::uint8_t, 2 + std::tuple_size_v<pcf85063a::TimeRegisters>> data{
        pcf85063a::ram_register, pcf85063a::trusted_marker};
    std::copy(time->begin(), time->end(), data.begin() + 2);
    const auto written = i2c_master_write_to_device(port, pcf85063a::address, data.data(), data.size(), timeout);
    // Always release STOP, even after a failed write, so the oscillator divider runs.
    const auto released = rtc_write_register(pcf85063a::first_register, control);
    return written != ESP_OK ? written : released;
}
