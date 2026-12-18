#pragma once
// IMU "radar" (friction circle), part 1: the axis chain from the sensor to the motorcycle and the tilt calibration.
// Portable: no RTOS, no LVGL, no allocation. Record: docs/research/mfd-hmi-gen3.md "IMU radar", docs/adr ADR-023.
//
// THE CHAIN, sensor to bike. Each step says whether it was MEASURED, INFERRED or CHOSEN.
//
//   1. Sensor axes (QMI8658, mfd/imu.hpp). MEASURED (docs/verification/board/imu.md, six-position run 2026-12): with the screen up
//      the board reads az = -1.02 g, so +Z points out of the BACK of the board. The accelerometer reads +1 g along an axis
//      that points up (specific force), which is the convention used here.
//   2. Where +X and +Y point on the round board. INFERRED, not measured: the six-position log carries no marks. From the
//      order the owner used (12, 3, 6, 9 o'clock at the top gave the stretches X-, Y-, X+, Y+), in the bench frame (screen
//      upright, USB port at 6 o'clock) +X points to the port (6 o'clock, screen-down) and +Y to 9 o'clock (screen-left).
//      That is right-handed with +Z out of the back (X x Y = Z). A wrong guess here swaps lean and braking: the first
//      on-bike check is a lean to one side and a brake.
//   3. The housing turns the board so the port is at about 4 o'clock (ADR-021, owner 2026-12-11), 60 degrees anticlockwise
//      as the rider sees it. The display undoes it by turning the picture MFD_DISPLAY_ROTATION_DEG clockwise; the same
//      constant turns the sensor vectors, so one number serves both (mfd/display_rotation.hpp). DERIVED here, tested in
//      firmware/test/radar_test.cpp (a vector along the port stays along the port at any angle).
//   4. Housing frame: ISO 8855 style, right-handed. x forward, y left, z up. With the screen facing the rider and standing
//      upright, "up on the screen" is z, "right on the screen" is -y and "toward the rider" is -x (so the sensor +Z, out of
//      the back, points forward). CHOSEN.
//   5. Tilt calibration: the housing is not exactly upright (the dash leans back, the bike stands on a side stand). One
//      stationary gravity reading gives two small rotations (pitch about y, then roll about x) that put gravity on +z.
//      Until it is calibrated the rotation is zero and the face says so. Yaw about the vertical is not observable from
//      gravity and is left as the mounting rotation of step 3.
//
// Lean is positive to the RIGHT, acceleration positive FORWARD (so braking is negative longitudinal acceleration).
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace mfd::radar {

constexpr float pi = 3.14159265358979323846f;
constexpr float deg_to_rad = pi / 180.0f;
constexpr float rad_to_deg = 180.0f / pi;

// A vector in the housing frame: x forward, y left, z up. Used for specific force (g) and for angular rate (any unit).
struct Vec3 {
    float x = 0, y = 0, z = 0;
};

constexpr Vec3 operator+(const Vec3 &a, const Vec3 &b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
constexpr Vec3 operator-(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
constexpr Vec3 operator*(const Vec3 &a, float k) { return {a.x * k, a.y * k, a.z * k}; }
constexpr float dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
constexpr Vec3 cross(const Vec3 &a, const Vec3 &b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float norm(const Vec3 &a) { return std::sqrt(dot(a, a)); }

// Sensor axes (x, y, z as the QMI8658 reports them, in g or dps) to the housing frame, before the tilt calibration.
// `rotation_deg` is MFD_DISPLAY_ROTATION_DEG: the clockwise turn of the picture, equal to the anticlockwise turn of the
// board away from the bench pose (port at 6 o'clock). At 0 degrees (bench pose, screen upright):
//   forward = sensor z, left = sensor y, up = -sensor x.
// Derivation: in the bench pose +X points down the screen and +Y to the screen's left, +Z away from the rider. Turning the
// board by `rotation_deg` anticlockwise (rider's view) moves +X to the direction 180 - rotation_deg clockwise from up
// and +Y to 270 - rotation_deg, which gives the two lines below. The map is a proper rotation (determinant +1), so it
// applies to angular rate as well as to acceleration.
// The sine and cosine of the mounting angle, worked out once (in double, off the per-sample path) so that no single-precision sine
// or cosine is linked into the image.
struct Mount {
    float s = 0, c = 1;
    explicit Mount(int rotation_deg = 0) {
        const double t = static_cast<double>(rotation_deg) * 3.14159265358979323846 / 180.0;
        s = static_cast<float>(std::sin(t));
        c = static_cast<float>(std::cos(t));
    }
};
inline Vec3 sensor_to_housing(float sx, float sy, float sz, const Mount &m) { return {sz, -sx * m.s + sy * m.c, -sx * m.c - sy * m.s}; }
inline Vec3 sensor_to_housing(float sx, float sy, float sz, int rotation_deg) { return sensor_to_housing(sx, sy, sz, Mount(rotation_deg)); }

// ---- Tilt calibration ----

struct Tilt {
    bool valid = false;
    float pitch_rad = 0;  // rotation about y that removes the forward component of gravity
    float roll_rad = 0;   // then about x, removing the lateral component
    float cp = 1, sp = 0, cr = 1, sr = 0;  // cos and sin of the two angles, set by make_tilt (kept so apply_tilt does no trigonometry)
};

// A valid Tilt from the two angles (radians).
inline Tilt make_tilt(float pitch_rad, float roll_rad) {
    Tilt t;
    t.valid = true;
    t.pitch_rad = pitch_rad;
    t.roll_rad = roll_rad;
    t.cp = static_cast<float>(std::cos(static_cast<double>(pitch_rad)));
    t.sp = static_cast<float>(std::sin(static_cast<double>(pitch_rad)));
    t.cr = static_cast<float>(std::cos(static_cast<double>(roll_rad)));
    t.sr = static_cast<float>(std::sin(static_cast<double>(roll_rad)));
    return t;
}

// Rotates `v` by the calibration; the identity while it is not valid.
inline Vec3 apply_tilt(const Tilt &t, const Vec3 &v) {
    if (!t.valid) return v;
    const float x1 = v.x * t.cp - v.z * t.sp, z1 = v.x * t.sp + v.z * t.cp;
    return {x1, v.y * t.cr - z1 * t.sr, v.y * t.sr + z1 * t.cr};
}

// The calibration from one stationary reading of gravity in the housing frame (g). Refused (invalid result) when the
// reading is not close to 1 g or points more than max_tilt_deg away from up, so a bike lying down or a reading taken
// while moving does not become the reference.
inline Tilt tilt_from_gravity(const Vec3 &g, float max_tilt_deg = 30.0f) {
    const float m = norm(g);
    if (m < 0.85f || m > 1.15f) return {};
    const float pitch = std::atan2(g.x, g.z);
    const Tilt p = make_tilt(pitch, 0);
    const float z1 = g.x * p.sp + g.z * p.cp;
    const float roll = std::atan2(g.y, z1);
    if (std::fabs(pitch) > max_tilt_deg * deg_to_rad || std::fabs(roll) > max_tilt_deg * deg_to_rad) return {};
    return make_tilt(pitch, roll);
}

// Stored form (NVS blob): magic, version, pitch and roll in hundredths of a degree, little endian. A blob that does not
// decode is the uncalibrated state.
constexpr std::size_t tilt_blob_size = 6;
constexpr std::uint8_t tilt_magic = 0xA7;
constexpr std::uint8_t tilt_version = 1;

inline std::array<std::uint8_t, tilt_blob_size> encode_tilt(const Tilt &t) {
    auto q = [](float rad) {
        const long v = std::lround(rad * rad_to_deg * 100.0f);
        return static_cast<std::int16_t>(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    };
    const auto p = static_cast<std::uint16_t>(q(t.pitch_rad)), r = static_cast<std::uint16_t>(q(t.roll_rad));
    return {tilt_magic, tilt_version, static_cast<std::uint8_t>(p & 0xFF), static_cast<std::uint8_t>(p >> 8),
            static_cast<std::uint8_t>(r & 0xFF), static_cast<std::uint8_t>(r >> 8)};
}

inline Tilt decode_tilt(const std::uint8_t *b, std::size_t n) {
    if (!b || n != tilt_blob_size || b[0] != tilt_magic || b[1] != tilt_version) return {};
    const auto p = static_cast<std::int16_t>(static_cast<std::uint16_t>(b[2] | (b[3] << 8)));
    const auto r = static_cast<std::int16_t>(static_cast<std::uint16_t>(b[4] | (b[5] << 8)));
    if (std::abs(p) > 3000 || std::abs(r) > 3000) return {};  // more than 30 degrees: not a calibration
    return make_tilt(static_cast<float>(p) / 100.0f * deg_to_rad, static_cast<float>(r) / 100.0f * deg_to_rad);
}

// Collects a stationary stretch of housing-frame readings and turns it into a Tilt. The caller feeds every sample (housing frame, before
// the tilt, gravity in g and angular rate in dps) for `needed` samples (8 s at 110.8 sets/s; owner 2026-12-14: 5 to 10 s, to compare
// engine off and engine on). Engine vibration is noise within a second and averages out, so the stretch is judged by its one-second
// block means, not by its raw largest and smallest values: it is rejected when the block means of any accelerometer axis differ by more
// than max_block_spread_g, or of any gyro axis by more than max_block_gyro_dps (the bike moved or was touched). The raw spread and the
// standard deviation are kept for the record. All thresholds are PLACEHOLDERS to set from the calibration log.
class TiltCalibrator {
public:
    static constexpr unsigned block = 111;                 // about 1 s
    static constexpr unsigned blocks = 8;
    static constexpr unsigned needed = block * blocks;     // about 8 s
    static constexpr float max_block_spread_g = 0.02f;
    static constexpr float max_block_gyro_dps = 2.0f;

    void start() { *this = TiltCalibrator{}; active_ = true; }
    bool active() const { return active_; }
    unsigned count() const { return n_; }

    // Returns true when the stretch is complete; read result().
    bool add(const Vec3 &acc, const Vec3 &gyr) {
        if (!active_ || done_) return done_;
        if (n_ == 0) lo_ = hi_ = acc, glo_ = ghi_ = gyr;
        lo_ = {std::fmin(lo_.x, acc.x), std::fmin(lo_.y, acc.y), std::fmin(lo_.z, acc.z)};
        hi_ = {std::fmax(hi_.x, acc.x), std::fmax(hi_.y, acc.y), std::fmax(hi_.z, acc.z)};
        glo_ = {std::fmin(glo_.x, gyr.x), std::fmin(glo_.y, gyr.y), std::fmin(glo_.z, gyr.z)};
        ghi_ = {std::fmax(ghi_.x, gyr.x), std::fmax(ghi_.y, gyr.y), std::fmax(ghi_.z, gyr.z)};
        welford(acc, amean_, am2_);
        welford(gyr, gmean_, gm2_);
        bsum_ = bsum_ + acc;
        gbsum_ = gbsum_ + gyr;
        ++n_;
        ++in_block_;
        if (in_block_ == block) {  // one block done: its means, then the spread of the block means so far
            const Vec3 bm = bsum_ * (1.0f / static_cast<float>(block)), gbm = gbsum_ * (1.0f / static_cast<float>(block));
            if (blocks_done_ == 0) blo_ = bhi_ = bm, gblo_ = gbhi_ = gbm;
            blo_ = {std::fmin(blo_.x, bm.x), std::fmin(blo_.y, bm.y), std::fmin(blo_.z, bm.z)};
            bhi_ = {std::fmax(bhi_.x, bm.x), std::fmax(bhi_.y, bm.y), std::fmax(bhi_.z, bm.z)};
            gblo_ = {std::fmin(gblo_.x, gbm.x), std::fmin(gblo_.y, gbm.y), std::fmin(gblo_.z, gbm.z)};
            gbhi_ = {std::fmax(gbhi_.x, gbm.x), std::fmax(gbhi_.y, gbm.y), std::fmax(gbhi_.z, gbm.z)};
            ++blocks_done_;
            in_block_ = 0;
            bsum_ = gbsum_ = Vec3{};
        }
        if (n_ >= needed) {
            active_ = false;
            done_ = true;
        }
        return done_;
    }

    bool done() const { return done_; }
    // Valid only when the stretch was complete and still (block means within the thresholds) and gravity is within 30 degrees of up.
    Tilt result() const {
        if (!done_) return {};
        if (block_spread_acc().x > max_block_spread_g || block_spread_acc().y > max_block_spread_g || block_spread_acc().z > max_block_spread_g) return {};
        // The mean rate itself is the sensor's bias (about 1 dps measured, so it is not judged); only how it moved between blocks counts.
        if (block_spread_gyro().x > max_block_gyro_dps || block_spread_gyro().y > max_block_gyro_dps || block_spread_gyro().z > max_block_gyro_dps) return {};
        return tilt_from_gravity(acc_mean());
    }
    // What the stretch looked like, for the calibration record (mfd/radar_calibration.hpp). Zero until done.
    Vec3 acc_mean() const { return done_ ? amean_ : Vec3{}; }
    Vec3 acc_spread() const { return done_ ? hi_ - lo_ : Vec3{}; }          // raw largest minus smallest
    Vec3 gyro_spread() const { return done_ ? ghi_ - glo_ : Vec3{}; }
    Vec3 acc_std() const { return done_ ? stddev(am2_) : Vec3{}; }
    Vec3 gyro_std() const { return done_ ? stddev(gm2_) : Vec3{}; }
    Vec3 block_spread_acc() const { return done_ ? bhi_ - blo_ : Vec3{}; }   // largest minus smallest one-second mean
    Vec3 block_spread_gyro() const { return done_ ? gbhi_ - gblo_ : Vec3{}; }
    // The gyro mean of the stretch: the bias, for a caller that wants to seed its filter. Zero until done.
    Vec3 gyro_mean() const { return done_ ? gmean_ : Vec3{}; }

private:
    // Welford's running mean and sum of squared deviations, per axis (float is enough for 886 samples and does not lose the small
    // variance of a still accelerometer next to a mean of 1 g).
    void welford(const Vec3 &v, Vec3 &mean, Vec3 &m2) const {
        const float k = static_cast<float>(n_ + 1);
        const Vec3 d = v - mean;
        mean = mean + d * (1.0f / k);
        const Vec3 d2 = v - mean;
        m2 = {m2.x + d.x * d2.x, m2.y + d.y * d2.y, m2.z + d.z * d2.z};
    }
    Vec3 stddev(const Vec3 &m2) const {
        const float inv = n_ > 1 ? 1.0f / static_cast<float>(n_ - 1) : 0.0f;
        return {std::sqrt(m2.x * inv), std::sqrt(m2.y * inv), std::sqrt(m2.z * inv)};
    }

    bool active_ = false, done_ = false;
    unsigned n_ = 0, in_block_ = 0, blocks_done_ = 0;
    Vec3 lo_{}, hi_{}, glo_{}, ghi_{}, amean_{}, am2_{}, gmean_{}, gm2_{}, bsum_{}, gbsum_{}, blo_{}, bhi_{}, gblo_{}, gbhi_{};
};

}  // namespace mfd::radar
