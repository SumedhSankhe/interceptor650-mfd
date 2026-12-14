#pragma once
// IMU "radar", part 3: ride peaks, the trail, the envelope, the view the face draws and the class that ties the chain
// together (radar_axes.hpp, radar_fusion.hpp). Portable: no RTOS, no LVGL; time is an argument.
//
// RIDES. A ride ends once the engine has been off for engine_off_hold_ms (45 s, the constant link speed uses for its Slowest
// hold: mfd/link_speed.hpp). The next moment the engine runs starts a new ride and clears the peaks. Until the engine has
// run once since boot the peaks are collected from boot, so a board with no RPM at all (no adapter) resets per boot; the
// first engine-running moment after boot also clears them (a push out of the garage is not part of the ride). Between a
// ride's end and the next start the peaks stay on the face and are NOT updated (a bike pushed about while parked adds
// nothing).
//
// PEAKS (owner decision 2026-12-13): four numbers, the furthest the filtered dot has been in each direction in this ride:
// most acceleration (g), most braking (g, as a positive number), most lean to the left and to the right (degrees, positive).
//
// TRAIL. The last trail_ms of dot positions, one per trail_interval_ms, oldest dropped. ENVELOPE: for each of
// envelope_bins directions around the dot's origin, the furthest normalised radius reached (0 = none).
#include "mfd/display_rotation.hpp"
#include "mfd/imu.hpp"
#include "mfd/link_speed.hpp"
#include "mfd/radar_axes.hpp"
#include "mfd/radar_calibration.hpp"
#include "mfd/radar_fusion.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace mfd::radar {

// PLACEHOLDERS: every range, threshold and time below is the owner's rough choice or mine, to be set on the bike.
struct Config {
    float lean_full_deg = 45.0f;       // the outer ring on the lean axis (rings at 1/3, 2/3 and all of it: 15, 30, 45)
    float accel_full_g = 0.75f;        // the outer ring on the acceleration axis (0.25, 0.5, 0.75)
    unsigned ring_count = 3;
    float alert_fraction = 0.8f;       // the dot and a peak turn the alert colour at this share of the outer radius (red zone)
    std::uint32_t trail_ms = 2500;     // how much history the trail keeps
    std::uint32_t trail_interval_ms = 100;
    std::uint32_t publish_ms = 50;     // how often the sampler task publishes a view
    std::uint64_t ride_end_ms = link::engine_off_hold_ms;
    std::uint32_t stale_ms = 500;      // a view older than this reads Stale on the face
    FusionConfig fusion{};
};

constexpr unsigned trail_capacity = 25;  // = trail_ms / trail_interval_ms of Config (checked below)
constexpr unsigned envelope_bins = 36;   // one per 10 degrees around the circle

struct Peaks {
    float accel_g = 0;
    float brake_g = 0;
    float lean_left_deg = 0;
    float lean_right_deg = 0;
    bool operator==(const Peaks &o) const {
        return accel_g == o.accel_g && brake_g == o.brake_g && lean_left_deg == o.lean_left_deg && lean_right_deg == o.lean_right_deg;
    }
};

// A dot position on the friction circle, in hundredths of a degree and milli-g (lean right and acceleration positive).
struct Point {
    std::int16_t lean_cdeg = 0;
    std::int16_t long_mg = 0;
};

static_assert(Config{}.trail_ms / Config{}.trail_interval_ms <= trail_capacity, "trail_capacity holds the trail");

// ---- Rides ----
class RideTracker {
public:
    explicit RideTracker(std::uint64_t end_ms = link::engine_off_hold_ms) : end_ms_(end_ms) {}

    enum class Phase : std::uint8_t { Boot, Riding, Ended };

    // Feed the engine state at `now_ms` (monotonic). Returns true when the peaks must be cleared: the first engine-running
    // moment since boot, and the first one after a ride ended.
    bool update(std::uint64_t now_ms, bool engine_running) {
        bool clear = false;
        if (engine_running) {
            if (phase_ != Phase::Riding) clear = true;
            phase_ = Phase::Riding;
            seen_ms_ = now_ms;
            ever_ = true;
        } else if (phase_ == Phase::Riding && now_ms >= seen_ms_ && now_ms - seen_ms_ >= end_ms_) {
            phase_ = Phase::Ended;
        }
        return clear;
    }
    Phase phase() const { return phase_; }
    // Peaks are collected from boot until the first ride, and during a ride; not after one has ended.
    bool collecting() const { return phase_ != Phase::Ended; }
    bool ride_active() const { return phase_ == Phase::Riding; }
    bool ever_ran() const { return ever_; }

private:
    std::uint64_t end_ms_;
    std::uint64_t seen_ms_ = 0;
    Phase phase_ = Phase::Boot;
    bool ever_ = false;
};

// ---- The view the face draws: plain data, copied out of the sampler task ----
enum class ViewState : std::uint8_t { Missing, Ok, Stale };

struct RadarView {
    ViewState state = ViewState::Missing;
    bool calibrated = false;       // the tilt calibration is in use
    bool ride_active = false;
    bool dot_valid = false;
    float lean_deg = 0;            // the dot
    float long_g = 0;
    Peaks peaks{};
    std::uint32_t trail_interval_ms = 100;
    std::uint8_t trail_count = 0;  // oldest first; the newest is one trail_interval_ms before the dot
    std::array<Point, trail_capacity> trail{};
    std::array<std::uint8_t, envelope_bins> envelope{};  // furthest normalised radius per direction, 0..255 = 0..1.0 of the outer ring
    std::uint64_t acquired_ms = 0;  // time of the newest sample (monotonic ms)
    std::uint32_t sequence = 0;
};

// Single writer, any number of readers, no blocking either way (a seqlock). The reader retries while the writer is mid-copy.
// T must be trivially copyable.
template <class T>
class SeqLock {
public:
    void write(const T &v) {
        const auto s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        std::memcpy(static_cast<void *>(&value_), &v, sizeof(T));
        std::atomic_thread_fence(std::memory_order_release);
        seq_.store(s + 2, std::memory_order_release);
    }
    bool read(T &out) const {
        for (int tries = 0; tries < 8; ++tries) {
            const auto s0 = seq_.load(std::memory_order_acquire);
            if (s0 & 1) continue;
            if (s0 == 0) return false;  // never written
            std::memcpy(static_cast<void *>(&out), &value_, sizeof(T));
            std::atomic_thread_fence(std::memory_order_acquire);
            if (seq_.load(std::memory_order_relaxed) == s0) return true;
        }
        return false;
    }

private:
    std::atomic<std::uint32_t> seq_{0};
    T value_{};
};

// ---- The chain ----
class Radar {
public:
    explicit Radar(const Config &config = {}, int rotation_deg = display_rotation::rotation_deg)
        : cfg_(config), mount_(rotation_deg), mount_deg_(rotation_deg), fusion_(config.fusion), ride_(config.ride_end_ms) {}

    void set_tilt(const Tilt &t) {
        tilt_ = t;
        fusion_.reset();  // the frame the filter works in changed
        have_dot_ = false;
    }
    const Tilt &tilt() const { return tilt_; }
    const Config &config() const { return cfg_; }
    const RideTracker &ride() const { return ride_; }

    // The engine is running now (OBD RPM above 0 and fresh), with the same monotonic ms as the samples. Call it from the
    // thread that calls on_sample, often enough for the 45 s rule to be read to a second or so (every sample is fine). If it
    // is never called (no adapter) the ride stays in Boot and the peaks reset per boot.
    void set_engine(bool running, std::uint64_t now_ms) {
        if (ride_.update(now_ms, running)) clear_peaks();
    }

    // One raw sample (mfd/imu.hpp), converted with the range it was taken at.
    void on_sample(const imu::Sample &s, const imu::Config &range = imu::default_config) {
        const std::uint64_t now_ms = static_cast<std::uint64_t>(s.acquired_us / 1000);
        const float ax = static_cast<float>(imu::to_g(s.raw.acc[0], range.acc_range)), ay = static_cast<float>(imu::to_g(s.raw.acc[1], range.acc_range)),
                    az = static_cast<float>(imu::to_g(s.raw.acc[2], range.acc_range));
        const float gx = static_cast<float>(imu::to_dps(s.raw.gyr[0], range.gyr_range)), gy = static_cast<float>(imu::to_dps(s.raw.gyr[1], range.gyr_range)),
                    gz = static_cast<float>(imu::to_dps(s.raw.gyr[2], range.gyr_range));
        Vec3 acc = sensor_to_housing(ax, ay, az, mount_);
        Vec3 gyr = sensor_to_housing(gx, gy, gz, mount_);
        if (calib_.active()) {
            cal_acc_sensor_ = cal_acc_sensor_ + Vec3{ax, ay, az};  // the sensor's own axes, for the calibration record
            cal_gyr_sensor_ = cal_gyr_sensor_ + Vec3{gx, gy, gz};
            calib_.add(acc, gyr);
            if (calib_.done()) finish_calibration();
        }
        acc = apply_tilt(tilt_, acc);
        gyr = apply_tilt(tilt_, gyr);
        float dt = 0;
        if (last_us_ && s.acquired_us > last_us_) dt = static_cast<float>(s.acquired_us - last_us_) * 1e-6f;
        last_us_ = s.acquired_us;
        const FusionOut f = fusion_.update(acc, gyr, dt);
        if (!f.valid) return;
        acquired_ms_ = now_ms;
        lean_ = f.lean_deg;
        long_ = f.long_g;
        have_dot_ = true;
        ++sequence_;
        if (ride_.collecting()) {
            track_peaks(lean_, long_);
            track_envelope(lean_, long_);
        }
        if (now_ms >= next_trail_ms_) {
            push_trail(lean_, long_);
            next_trail_ms_ = now_ms + cfg_.trail_interval_ms;
        }
    }

    // Start the tilt calibration: the next TiltCalibrator::needed samples must be still. Poll calibration_result().
    void start_calibration() {
        calib_.start();
        calib_state_ = CalState::Running;
        cal_acc_sensor_ = cal_gyr_sensor_ = Vec3{};
    }
    enum class CalState : std::uint8_t { Idle, Running, Done, Rejected };
    CalState calibration_state() const { return calib_state_; }
    unsigned calibration_progress() const { return calib_.count(); }
    // What the finished (or rejected) stretch read, for the calibration log; `result` is Ok or Rejected, the caller sets the rest
    // (Timeout, Unavailable, stored). Meaningful once calibration_state() is Done or Rejected.
    CalReport calibration_report() const {
        CalReport r;
        r.result = calib_state_ == CalState::Done ? CalResult::Ok : CalResult::Rejected;
        r.samples = calib_.count();
        r.rotation_deg = mount_deg_;
        const float inv = r.samples ? 1.0f / static_cast<float>(r.samples) : 0.0f;
        r.acc_sensor = cal_acc_sensor_ * inv;
        r.gyr_sensor = cal_gyr_sensor_ * inv;
        r.acc_housing = calib_.acc_mean();
        r.gyr_housing = calib_.gyro_mean();
        r.acc_spread = calib_.acc_spread();
        r.gyr_spread = calib_.gyro_spread();
        r.acc_std = calib_.acc_std();
        r.gyr_std = calib_.gyro_std();
        r.acc_block_spread = calib_.block_spread_acc();
        r.gyr_block_spread = calib_.block_spread_gyro();
        if (calib_state_ == CalState::Done) {
            r.pitch_deg = tilt_.pitch_rad * rad_to_deg;
            r.roll_deg = tilt_.roll_rad * rad_to_deg;
        }
        return r;
    }
    // The bias learned from the same stretch (dps, housing frame): seeds the filter so the first corner starts clean.
    Vec3 calibration_bias() const { return calib_.gyro_mean(); }

    // A copy for the face. `now_ms` decides Ok or Stale.
    RadarView view(std::uint64_t now_ms) const {
        RadarView v;
        fill_view(v, now_ms);
        return v;
    }
    // The same into a caller's buffer, so a task with a small stack need not hold a 216-byte view in a local (the board's
    // sampler fills one that lives in PSRAM and publishes it). Every field is written.
    void fill_view(RadarView &v, std::uint64_t now_ms) const {
        v.calibrated = tilt_.valid;
        v.ride_active = ride_.ride_active();
        v.dot_valid = have_dot_;
        v.lean_deg = lean_;
        v.long_g = long_;
        v.peaks = peaks_;
        v.trail_interval_ms = cfg_.trail_interval_ms;
        v.trail_count = static_cast<std::uint8_t>(trail_n_);
        v.envelope = envelope_;
        v.acquired_ms = acquired_ms_;
        v.sequence = sequence_;
        v.state = !have_dot_ ? ViewState::Missing
                  : now_ms > acquired_ms_ + cfg_.stale_ms ? ViewState::Stale
                                                          : ViewState::Ok;
        v.trail.fill(Point{});  // slots past trail_count hold nothing, so a copy is the same every time
        for (unsigned i = 0; i < trail_n_; ++i) v.trail[i] = trail_[(trail_head_ + trail_capacity - trail_n_ + i) % trail_capacity];
    }
    const Peaks &peaks() const { return peaks_; }

private:
    void finish_calibration() {
        const Tilt t = calib_.result();
        if (!t.valid) {
            calib_state_ = CalState::Rejected;
            return;
        }
        calib_state_ = CalState::Done;
        const Vec3 bias = calib_.gyro_mean();
        tilt_ = t;
        fusion_.reset();
        fusion_.set_bias(apply_tilt(t, bias));
        have_dot_ = false;
        last_us_ = 0;
        clear_peaks();
    }
    void clear_peaks() {
        peaks_ = Peaks{};
        envelope_.fill(0);
        trail_n_ = 0;
    }
    void track_peaks(float lean, float lg) {
        if (lean > 0) peaks_.lean_right_deg = std::max(peaks_.lean_right_deg, lean);
        else peaks_.lean_left_deg = std::max(peaks_.lean_left_deg, -lean);
        if (lg > 0) peaks_.accel_g = std::max(peaks_.accel_g, lg);
        else peaks_.brake_g = std::max(peaks_.brake_g, -lg);
    }
    void track_envelope(float lean, float lg) {
        const float x = lean / cfg_.lean_full_deg, y = lg / cfg_.accel_full_g;
        const float r = std::sqrt(x * x + y * y);
        if (r < 0.02f) return;
        float a = std::atan2(x, y) * rad_to_deg;  // 0 = straight up (acceleration), clockwise = lean right
        if (a < 0) a += 360.0f;
        const unsigned bin = static_cast<unsigned>(a / (360.0f / envelope_bins)) % envelope_bins;
        const auto q = static_cast<std::uint8_t>(std::min(255.0f, r * 255.0f));
        envelope_[bin] = std::max(envelope_[bin], q);
    }
    void push_trail(float lean, float lg) {
        auto q = [](float v, float scale) {
            const long n = std::lround(v * scale);
            return static_cast<std::int16_t>(n > 32767 ? 32767 : n < -32768 ? -32768 : n);
        };
        trail_[trail_head_] = Point{q(lean, 100.0f), q(lg, 1000.0f)};
        trail_head_ = (trail_head_ + 1) % trail_capacity;
        const unsigned keep = std::min<unsigned>(trail_capacity, cfg_.trail_ms / cfg_.trail_interval_ms);
        trail_n_ = std::min(trail_n_ + 1, keep);
    }

    Config cfg_;
    Mount mount_;
    int mount_deg_;
    Vec3 cal_acc_sensor_{}, cal_gyr_sensor_{};  // sums over the calibration stretch, in the sensor's axes
    Tilt tilt_{};
    Fusion fusion_;
    RideTracker ride_;
    TiltCalibrator calib_{};
    CalState calib_state_ = CalState::Idle;
    Peaks peaks_{};
    std::array<std::uint8_t, envelope_bins> envelope_{};
    std::array<Point, trail_capacity> trail_{};
    unsigned trail_head_ = 0, trail_n_ = 0;
    std::uint64_t next_trail_ms_ = 0, acquired_ms_ = 0;
    std::int64_t last_us_ = 0;
    float lean_ = 0, long_ = 0;
    bool have_dot_ = false;
    std::uint32_t sequence_ = 0;
};

}  // namespace mfd::radar
