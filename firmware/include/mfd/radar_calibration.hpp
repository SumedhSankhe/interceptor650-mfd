#pragma once
// The record of one tilt calibration (mfd/radar_axes.hpp TiltCalibrator, mfd/radar_state.hpp Radar) and its one-line text form, for the
// separate calibration log on the card (LOGTILT.TXT, owner 2026-12-14): what the sensor read during the still second, in its own axes
// and in the housing's, and what came out, so the axis map and the thresholds can be changed from real numbers. Portable.
#include "mfd/radar_axes.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace mfd::radar {

enum class CalResult : std::uint8_t { Ok, Rejected, Timeout, Unavailable };

inline const char *cal_result_name(CalResult r) {
    switch (r) {
    case CalResult::Ok: return "ok";
    case CalResult::Rejected: return "rejected";
    case CalResult::Timeout: return "timeout";
    case CalResult::Unavailable: return "unavailable";
    }
    return "unavailable";
}

struct CalReport {
    CalResult result = CalResult::Unavailable;
    unsigned samples = 0;      // samples collected (TiltCalibrator::needed when complete)
    int rotation_deg = 0;      // MFD_DISPLAY_ROTATION_DEG used for the axis map
    Vec3 acc_sensor{}, gyr_sensor{};    // mean over the stretch in the sensor's own axes (g, dps)
    Vec3 acc_housing{}, gyr_housing{};  // the same after the axis rotation, before any tilt
    Vec3 acc_spread{}, gyr_spread{};    // largest minus smallest value in the housing frame (raw: includes vibration)
    Vec3 acc_std{}, gyr_std{};          // standard deviation per axis: the vibration, to compare engine off and engine on
    Vec3 acc_block_spread{}, gyr_block_spread{};  // largest minus smallest one-second mean: how much it moved (what is judged)
    float pitch_deg = 0, roll_deg = 0;  // the calibration, when result is Ok
    bool stored = false;                // written to NVS
    int store_err = 0;                  // the esp_err_t of that write (0 when stored or not attempted)
};

// One line, no newline inside, ends with "\n". Returns the length written (0 when `n` is too small). The fields are key=value, as the
// ride log's lines are (docs/adr ADR-019); vectors are x,y,z.
inline int format_cal_record(const CalReport &r, const char *source, const char *app, std::uint32_t uptime_ms, char *out, std::size_t n) {
    const float mag = norm(r.acc_housing);
    const int len = std::snprintf(
        out, n,
        "TILTCAL uptime_ms=%u app=%s src=%s result=%s n=%u rot_deg=%d pitch_deg=%.2f roll_deg=%.2f stored=%d err=%d mag_g=%.4f "
        "acc_sensor_g=%.4f,%.4f,%.4f gyr_sensor_dps=%.3f,%.3f,%.3f acc_housing_g=%.4f,%.4f,%.4f gyr_housing_dps=%.3f,%.3f,%.3f "
        "acc_spread_g=%.4f,%.4f,%.4f gyr_spread_dps=%.3f,%.3f,%.3f acc_std_g=%.5f,%.5f,%.5f gyr_std_dps=%.4f,%.4f,%.4f "
        "acc_block_spread_g=%.5f,%.5f,%.5f gyr_block_spread_dps=%.4f,%.4f,%.4f\n",
        static_cast<unsigned>(uptime_ms), app ? app : "?", source ? source : "?", cal_result_name(r.result), r.samples, r.rotation_deg,
        static_cast<double>(r.pitch_deg), static_cast<double>(r.roll_deg), r.stored ? 1 : 0, r.store_err, static_cast<double>(mag),
        static_cast<double>(r.acc_sensor.x), static_cast<double>(r.acc_sensor.y), static_cast<double>(r.acc_sensor.z),
        static_cast<double>(r.gyr_sensor.x), static_cast<double>(r.gyr_sensor.y), static_cast<double>(r.gyr_sensor.z),
        static_cast<double>(r.acc_housing.x), static_cast<double>(r.acc_housing.y), static_cast<double>(r.acc_housing.z),
        static_cast<double>(r.gyr_housing.x), static_cast<double>(r.gyr_housing.y), static_cast<double>(r.gyr_housing.z),
        static_cast<double>(r.acc_spread.x), static_cast<double>(r.acc_spread.y), static_cast<double>(r.acc_spread.z),
        static_cast<double>(r.gyr_spread.x), static_cast<double>(r.gyr_spread.y), static_cast<double>(r.gyr_spread.z),
        static_cast<double>(r.acc_std.x), static_cast<double>(r.acc_std.y), static_cast<double>(r.acc_std.z), static_cast<double>(r.gyr_std.x),
        static_cast<double>(r.gyr_std.y), static_cast<double>(r.gyr_std.z), static_cast<double>(r.acc_block_spread.x),
        static_cast<double>(r.acc_block_spread.y), static_cast<double>(r.acc_block_spread.z), static_cast<double>(r.gyr_block_spread.x),
        static_cast<double>(r.gyr_block_spread.y), static_cast<double>(r.gyr_block_spread.z));
    return len > 0 && static_cast<std::size_t>(len) < n ? len : 0;
}

}  // namespace mfd::radar
