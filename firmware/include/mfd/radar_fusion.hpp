#pragma once
// IMU "radar", part 2: lean and longitudinal acceleration from accelerometer and gyro (owner decision 2026-12-13: lean
// must come from sensor fusion). Portable, float only (the board has a single-precision FPU), no allocation.
//
// WHY FUSION. In a steady corner the specific force the accelerometer reads points along the bike's own up axis, because
// the lateral acceleration is balanced by the lean: its lateral component is about 0 whatever the lean angle. So the
// accelerometer alone reads "upright" in a corner. The direction of true vertical in the housing frame is instead
// carried by the gyro: this filter integrates the rotation of that direction from the gyro and lets the accelerometer pull
// it back only when the accelerometer can be trusted.
//
// THE FILTER (a complementary filter on the unit vector `up`, the true vertical seen from the housing):
//   * Propagate: up' = rotate(up, -omega * dt) with the bias removed (the vertical turns the opposite way to the body).
//   * Correct: pull `up` toward the accelerometer direction by k = dt / tau times a weight. The weight is the product of
//     two Gaussians, one on the angle between the accelerometer direction and `up` (sigma_deg) and one on the distance of
//     the specific-force magnitude from 1 g (sigma_mag_g). In a corner, braking or acceleration the accelerometer
//     direction is far from `up` and the weight is near 0; in a steady corner |f| = 1/cos(lean) also exceeds 1 g.
//   * Still (low rate, quiet accelerometer, about 1 g, for still_s): tau drops to tau_still_s so the filter locks to
//     gravity quickly, and the gyro bias is learned (a first-order average with bias_tau_s). Bias is learned ONLY while
//     still, so on a bike whose engine vibration never lets the detector fire the bias stays at its last value (zero at
//     boot); the thresholds are PLACEHOLDERS to tune on the bike.
// LONGITUDINAL g. Specific force f = a + g*up, so the acceleration is a = f - up (in g). Its forward component is the
// forward acceleration with the pitch's share of gravity removed. Lean is read from `up`: atan2(up.y, up.z), right positive.
// (Pitch is not an output: nothing draws it, and asinf is kept out of the image.)
// The two outputs the face uses are then low-passed (tau_out_s) so engine vibration does not draw or set peaks.
#include "mfd/radar_axes.hpp"

namespace mfd::radar {

struct FusionConfig {
    // PLACEHOLDERS (no bike data yet): tuned against synthetic streams only.
    float tau_move_s = 20.0f;      // accelerometer pull while riding, at full weight
    float tau_still_s = 0.5f;      // accelerometer pull while still
    float sigma_deg = 3.0f;        // accelerometer direction is trusted within about this angle of `up`
    float sigma_mag_g = 0.03f;     // and within about this of 1 g
    float still_gyro_dps = 2.0f;   // still: every axis within this of the bias
    float still_acc_g = 0.03f;     // still: the accelerometer within this of its slow average, magnitude within 0.04 of 1 g
    float still_s = 0.5f;          // still for this long before the bias is learned and tau switches
    float bias_tau_s = 2.0f;       // bias learning time constant while still
    float tau_out_s = 0.12f;       // output low-pass
    float max_dt_s = 0.2f;         // a longer gap restarts the integration (the sample before it is not trusted)
};

struct FusionOut {
    bool valid = false;
    float lean_deg = 0;   // right positive; the dot's horizontal position
    float long_g = 0;     // forward positive (braking negative); the dot's vertical position
    float lat_g = 0;      // left positive; carried for the record, not drawn
    bool still = false;
};

class Fusion {
public:
    explicit Fusion(const FusionConfig &config = {}) : cfg_(config) {}

    void reset() { *this = Fusion(cfg_); }
    void set_bias(const Vec3 &b) { bias_ = b; }
    const Vec3 &bias() const { return bias_; }
    const Vec3 &up() const { return up_; }

    // One sample: specific force in g and angular rate in dps, both in the housing frame after the tilt calibration, and the
    // time since the previous sample in seconds.
    FusionOut update(const Vec3 &acc, const Vec3 &gyr, float dt) {
        FusionOut out;
        const float m = norm(acc);
        if (!(m > 0.2f)) return out;  // free fall or a dead sensor: nothing to say
        if (!started_) {
            up_ = acc * (1.0f / m);
            f_slow_ = acc;
            started_ = true;
            out_started_ = false;
            dt = 0;
        }
        if (dt > cfg_.max_dt_s) dt = 0;  // after a gap: no integration over it
        if (dt < 0) dt = 0;

        // Propagate with the bias-corrected rate (dps -> rad/s).
        const Vec3 w = (gyr - bias_) * deg_to_rad;
        const float wn = norm(w);
        if (dt > 0 && wn > 1e-6f) {
            // Rotate by -omega*dt about the rate axis (Rodrigues), in steps of at most 0.25 rad, each with the cosine and sine as
            // series (error below 1e-6): no sinf or cosf in the image. A step is 0.9 degrees at 100 dps, so one pass is the usual case.
            const Vec3 k = w * (1.0f / wn);
            const float total = wn * dt;
            const unsigned steps = static_cast<unsigned>(total / 0.25f) + 1;
            const float a = -total / static_cast<float>(steps), a2 = a * a;
            const float c = 1.0f - a2 * (0.5f - a2 * (1.0f / 24.0f - a2 / 720.0f));
            const float s = a * (1.0f - a2 * (1.0f / 6.0f - a2 * (1.0f / 120.0f - a2 / 5040.0f)));
            for (unsigned i = 0; i < steps; ++i) up_ = up_ * c + cross(k, up_) * s + k * (dot(k, up_) * (1.0f - c));
        }
        normalise();

        // Stillness: rate within the bias, accelerometer quiet and about 1 g.
        const Vec3 dw = gyr - bias_;
        const float rate_dev = std::fmax(std::fabs(dw.x), std::fmax(std::fabs(dw.y), std::fabs(dw.z)));
        const Vec3 df = acc - f_slow_;
        const float acc_dev = std::fmax(std::fabs(df.x), std::fmax(std::fabs(df.y), std::fabs(df.z)));
        if (dt > 0) f_slow_ = f_slow_ + (acc - f_slow_) * std::fmin(1.0f, dt / 0.3f);
        const bool quiet = rate_dev < cfg_.still_gyro_dps && acc_dev < cfg_.still_acc_g && std::fabs(m - 1.0f) < 0.04f;
        quiet_s_ = quiet ? quiet_s_ + dt : 0;
        const bool still = quiet_s_ >= cfg_.still_s;

        // Accelerometer correction, weighted.
        const Vec3 meas = acc * (1.0f / m);
        const float cosang = std::fmax(-1.0f, std::fmin(1.0f, dot(meas, up_)));
        // angle^2 from the cosine (2*(1-cos) is angle^2 in radians for small angles, and the weight is zero by the time it is not):
        // no acosf in the image.
        const float ang2_deg = 2.0f * (1.0f - cosang) * rad_to_deg * rad_to_deg;
        const float dm = m - 1.0f;
        float weight = std::exp(-ang2_deg / (cfg_.sigma_deg * cfg_.sigma_deg) -
                                (dm * dm) / (cfg_.sigma_mag_g * cfg_.sigma_mag_g));
        float k = dt / (still ? cfg_.tau_still_s : cfg_.tau_move_s);
        if (still) weight = 1.0f;  // a still bike's accelerometer IS gravity, whatever the angle (it was just picked up, say)
        up_ = up_ + (meas - up_) * std::fmin(1.0f, k * weight);
        normalise();
        if (still && dt > 0) bias_ = bias_ + (gyr - bias_) * std::fmin(1.0f, dt / cfg_.bias_tau_s);

        // Outputs.
        const Vec3 a = acc - up_;
        const float lean = std::atan2(up_.y, up_.z) * rad_to_deg;
        if (!out_started_) {
            lean_f_ = lean;
            long_f_ = a.x;
            lat_f_ = a.y;
            out_started_ = true;
        } else if (dt > 0) {
            const float lp = std::fmin(1.0f, dt / cfg_.tau_out_s);
            lean_f_ += (lean - lean_f_) * lp;
            long_f_ += (a.x - long_f_) * lp;
            lat_f_ += (a.y - lat_f_) * lp;
        }
        out.valid = true;
        out.lean_deg = lean_f_;
        out.long_g = long_f_;
        out.lat_g = lat_f_;
        out.still = still;
        return out;
    }

private:
    void normalise() {
        const float n = norm(up_);
        up_ = n > 1e-6f ? up_ * (1.0f / n) : Vec3{0, 0, 1};
    }

    FusionConfig cfg_;
    Vec3 up_{0, 0, 1};
    Vec3 bias_{};
    Vec3 f_slow_{};
    bool started_ = false, out_started_ = false;
    float quiet_s_ = 0;
    float lean_f_ = 0, long_f_ = 0, lat_f_ = 0;
};

}  // namespace mfd::radar
