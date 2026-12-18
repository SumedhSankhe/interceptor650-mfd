#pragma once
// Synthetic motorcycle IMU streams for the radar's host tests and renders (firmware/test/radar_test.cpp,
// tools/render/gen3_render.cpp). NOT a measurement and not a model of a bike's dynamics: a rigid body that rolls, pitches
// and yaws on command, with a coordinated turn (the lateral acceleration the turn needs is the speed times the yaw rate), a
// forward acceleration on command, sensor noise and a gyro bias. The ground truth (lean and pitch from the body's
// orientation) comes out beside every sample so a test can score the filter.
//
// Frames: housing frame x forward, y left, z up (mfd/radar_axes.hpp); world X, Y, Z up. The body's rotation matrix is
// kept as three columns (the body axes in world coordinates).
#include "mfd/imu.hpp"
#include "mfd/radar_axes.hpp"
#include <array>
#include <cmath>
#include <cstdint>

namespace radar_sim {

using mfd::radar::Vec3;

struct V {
    double x = 0, y = 0, z = 0;
};
inline V add(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V mul(V a, double k) { return {a.x * k, a.y * k, a.z * k}; }
inline double dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline V unit(V a) { const double n = std::sqrt(dot(a, a)); return n > 0 ? mul(a, 1 / n) : a; }
inline V rotate(V v, V axis_angle) {  // Rodrigues: rotate v about axis_angle's direction by its length
    const double a = std::sqrt(dot(axis_angle, axis_angle));
    if (a < 1e-12) return v;
    const V k = mul(axis_angle, 1 / a);
    return add(add(mul(v, std::cos(a)), mul(cross(k, v), std::sin(a))), mul(k, dot(k, v) * (1 - std::cos(a))));
}

// A small deterministic noise source (sum of uniforms, close enough to Gaussian for these tests).
struct Noise {
    std::uint32_t s = 12345;
    double uniform() { s = s * 1664525u + 1013904223u; return (s >> 8) / double(1 << 24); }
    double gauss() { double a = 0; for (int i = 0; i < 12; ++i) a += uniform(); return a - 6.0; }
};

struct Truth {
    double lean_deg = 0;   // right positive
    double pitch_deg = 0;  // nose up positive
    double long_g = 0;
    double lat_g = 0;
};

constexpr double g_ms2 = 9.80665;

struct Sensors {
    Vec3 acc;       // housing frame, g
    Vec3 gyr;       // housing frame, dps
    Truth truth;
};

class Body {
public:
    // The sensor numbers measured at rest on 2026-12-06 (docs/verification/board/imu.md): gyro bias in the SENSOR frame
    // (-0.075, +0.70, -0.22 dps), noise sigma 0.001 g and 0.08 dps. Here they are applied in the housing frame, which only
    // moves them between axes.
    Vec3 gyro_bias{0.15f, -0.20f, -0.70f};
    double acc_sigma_g = 0.001, gyr_sigma_dps = 0.08;
    // Engine vibration on top of the accelerometer (a placeholder amplitude; none was measured on a mounted board).
    double vibration_g = 0.0;

    Body() { x_ = {1, 0, 0}; y_ = {0, 1, 0}; z_ = {0, 0, 1}; }

    // Advance dt seconds. roll_dps: rotation about the forward axis, right positive. pitch_dps: nose up positive. coordinated:
    // yaw rate of a coordinated turn at the current lean and speed (the bike's own turn), else yaw_dps. long_g: forward
    // acceleration along the heading.
    Sensors step(double dt, double roll_dps, double pitch_dps, bool coordinated, double yaw_dps, double long_g, double speed_ms) {
        const double d2r = 3.14159265358979323846 / 180.0;
        const V up_b = {dot({0, 0, 1}, x_), dot({0, 0, 1}, y_), dot({0, 0, 1}, z_)};  // true up seen from the body
        const double phi = std::atan2(up_b.y, up_b.z);
        double wz = yaw_dps * d2r;
        if (coordinated) wz = -g_ms2 * std::tan(phi) / (speed_ms > 1 ? speed_ms : 1);  // right lean: turn right: negative yaw
        // Body angular velocity: roll about x (right positive: +x rotation tips z toward -y), pitch (nose up = -rotation about y),
        // plus the world yaw seen from the body.
        const V w_world = {0, 0, wz};
        const V w_yaw_b = {dot(w_world, x_), dot(w_world, y_), dot(w_world, z_)};
        const V w_b = add(add({roll_dps * d2r, 0, 0}, {0, -pitch_dps * d2r, 0}), w_yaw_b);
        // Heading: the horizontal part of the forward axis.
        V h = unit({x_.x, x_.y, 0});
        // World acceleration: along-track plus the turn's centripetal term (omega x v).
        const V a_w = add(mul(h, long_g * g_ms2), cross(w_world, mul(h, speed_ms)));
        const V f_w = add(a_w, {0, 0, g_ms2});
        Sensors out;
        out.acc = {float(dot(f_w, x_) / g_ms2), float(dot(f_w, y_) / g_ms2), float(dot(f_w, z_) / g_ms2)};
        out.gyr = {float(w_b.x / d2r), float(w_b.y / d2r), float(w_b.z / d2r)};
        const V up_now = {dot({0, 0, 1}, x_), dot({0, 0, 1}, y_), dot({0, 0, 1}, z_)};
        out.truth.lean_deg = std::atan2(up_now.y, up_now.z) / d2r;
        out.truth.pitch_deg = std::asin(up_now.x) / d2r;
        out.truth.long_g = long_g;
        // Lateral acceleration in the body frame, gravity removed (the quantity the filter calls lat_g).
        const V a_b = {dot(a_w, x_), dot(a_w, y_), dot(a_w, z_)};
        out.truth.lat_g = a_b.y / g_ms2;
        // Sensor errors.
        out.acc = out.acc + Vec3{float(noise_.gauss() * acc_sigma_g), float(noise_.gauss() * acc_sigma_g), float(noise_.gauss() * acc_sigma_g)};
        if (vibration_g > 0) {
            phase_ += 2 * 3.14159265358979323846 * 37.0 * dt;  // a 37 Hz buzz, below the 55 Hz Nyquist
            out.acc.z += float(vibration_g * std::sin(phase_));
            out.acc.y += float(0.5 * vibration_g * std::sin(1.7 * phase_));
            out.acc.x += float(0.5 * vibration_g * std::cos(1.3 * phase_));
        }
        out.gyr = out.gyr + gyro_bias + Vec3{float(noise_.gauss() * gyr_sigma_dps), float(noise_.gauss() * gyr_sigma_dps), float(noise_.gauss() * gyr_sigma_dps)};
        // Rotate the body by w_b * dt (body-frame rotation vector, expressed in world through the axes).
        const V rv_world = add(add(mul(x_, w_b.x * dt), mul(y_, w_b.y * dt)), mul(z_, w_b.z * dt));
        x_ = unit(rotate(x_, rv_world));
        y_ = unit(rotate(y_, rv_world));
        z_ = unit(rotate(z_, rv_world));
        return out;
    }

private:
    V x_, y_, z_;
    Noise noise_;
    double phase_ = 0;
};

// Housing-frame vectors back to the sensor's own axes (the inverse of mfd::radar::sensor_to_housing).
inline std::array<double, 3> housing_to_sensor(const Vec3 &h, int rotation_deg) {
    const double t = rotation_deg * 3.14159265358979323846 / 180.0;
    const double s = std::sin(t), c = std::cos(t);
    return {-s * h.y - c * h.z, c * h.y - s * h.z, h.x};
}

// A raw sample (counts) the board would report for these housing-frame readings, at the default ranges.
inline mfd::imu::Sample raw_sample(const Sensors &s, int rotation_deg, std::int64_t acquired_us, std::uint32_t sequence) {
    using namespace mfd::imu;
    const auto a = housing_to_sensor(s.acc, rotation_deg);
    const auto g = housing_to_sensor(s.gyr, rotation_deg);
    Sample out;
    for (int i = 0; i < 3; ++i) {
        out.raw.acc[i] = static_cast<std::int16_t>(std::lround(a[i] * acc_lsb_per_g(default_config.acc_range)));
        out.raw.gyr[i] = static_cast<std::int16_t>(std::lround(g[i] * gyr_lsb_per_dps(default_config.gyr_range)));
    }
    out.acquired_us = acquired_us;
    out.sequence = sequence;
    return out;
}

constexpr std::int64_t sample_period_us = 9025;  // 110.8 sets/s, the measured rate

}  // namespace radar_sim
