#pragma once
#include "mfd/clock.hpp"
#include "esp_err.h"

// PCF85063A on I2C port 0 (GPIO47 SDA, GPIO48 SCL), shared with the FT3168 touch
// controller and QMI8658 IMU. Callers hold the LVGL lock, which also serializes
// the touch read callback, so no additional task or bus mutex is required.
struct RtcSample {
    esp_err_t error = ESP_FAIL;
    mfd::pcf85063a::Registers raw{};
    mfd::pcf85063a::Reading reading{};
    std::int64_t monotonic_us = 0; // esp_timer time when the transfer completed
};

// Earliest plausible time for this firmware lineage: 2026-11-01T00:00:00Z.
constexpr std::int64_t rtc_minimum_unix_s = 1793491200;

RtcSample rtc_read();
esp_err_t rtc_read_seconds(std::uint8_t &seconds);
// Stops the prescaler, writes UTC and the trusted marker, then releases STOP.
// The data sheet places the first increment 0.507813-0.507935 s after release.
esp_err_t rtc_set(std::int64_t unix_s);
esp_err_t rtc_write_register(std::uint8_t reg, std::uint8_t value);

// Implemented by the dashboard: reread the RTC and re-anchor the displayed clock.
void dashboard_reload_clock();
