#pragma once
// Text digest of the raw IMU sidecar (ADR-019, option d1). Portable: no ESP-IDF, no I/O, no allocation.
//
// Every digest_interval_ms the IMU writer prints one line through the normal console, so it lands in the SD text log
// next to the health line and shows that the sidecar exists, was healthy and how long it ran. The raw LOGnnnnn.IMU
// stays the data. One physical line, fields in this order (the log text after the logger's "+SSSSS.mmm " stamp and the
// ESP-IDF "I (ms) imu_log: " prefix):
//
//   imu_digest file=<LOGnnnnn.IMU> blocks=<first>-<last> samples=<n> lost=<n> missed=<n> repeated=<n>
//              sets_per_s=<x.xx> a_min_g=<x.xxx> a_max_g=<x.xxx> gyro_max_dps=<x.x> temp_c=<x.x> boot_id=<8 hex>
//
// A value that cannot be computed (no block written, fewer than two samples, no boot id) is printed as "-", never 0.
//   blocks        sequence numbers of the first and last block written in the interval (the u16 `seq` of the file)
//   samples       sample sets written into blocks in the interval
//   lost          sets the sampler dropped because the writer fell behind (the same number the next block's `lost` carries)
//   missed        sets the sensor timestamp skipped between consecutive samples (the sensor produced them, nothing read them);
//                 computed ASSUMING the timestamp advances by exactly 1 per sample set, which the bench logs show
//                 (docs/verification/rides/soak-2026-12-07.md) but the vendor files do not state
//   repeated      consecutive samples with the same sensor timestamp (one set read twice)
//   sets_per_s    timestamp counts covered per second of board time between the first and last sample of the span since
//                 the previous digest (so with the 1-per-set assumption, the sensor's measured output rate, missed sets included)
//   a_min_g/max   smallest and largest |a| = sqrt(ax^2+ay^2+az^2) in g over the samples of the interval, from the raw counts
//   gyro_max_dps  largest absolute single-axis gyro reading in the interval
//   temp_c        temperature of the newest sample (sensor die, not ambient)
// Units are explicit; the raw axes are the sensor's, not the motorcycle's. No threshold is applied to any value.
#include "mfd/health_log.hpp"
#include "mfd/imu_log.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace mfd::imu {

// Same cadence as the health line (#151). Not derived from a measurement.
inline constexpr std::uint32_t digest_interval_ms = 10000;
// Longest line the formatter can produce, terminator excluded. Pinned by a test (the widest line is far shorter).
inline constexpr std::size_t digest_max_line = 320;

// What one interval produced. All integers; the formatter prints fixed point from them.
struct Digest {
    bool has_blocks = false;
    std::uint16_t first_block = 0, last_block = 0;
    std::uint32_t samples = 0, lost = 0, missed = 0, repeated = 0;
    std::optional<std::int64_t> sets_per_s_centi; // 1/100 set per second
    std::optional<std::int64_t> a_min_mg, a_max_mg; // 1/1000 g
    std::optional<std::int64_t> gyro_max_ddps;      // 1/10 dps
    std::optional<std::int64_t> temp_decic;         // 1/10 degC
};

// Folds the samples the writer pops into one Digest per interval. add() once per sample, note_block() once per block
// written, note_lost() with the sampler's dropped count; take() ends the interval and starts the next. Counts that
// accumulate across intervals (the timestamp and board-time reference) carry over, so no sample is skipped at a seam.
class DigestAccumulator {
public:
    // acc_lsb_per_g, gyr_lsb_per_dps and temperature_lsb_per_c are the file header's scales (a pure function of the
    // sensor configuration), so the digest and the decoder convert counts the same way.
    DigestAccumulator(unsigned acc_lsb_per_g, unsigned gyr_lsb_per_dps, unsigned temperature_lsb_per_c)
        : acc_(acc_lsb_per_g), gyr_(gyr_lsb_per_dps), temp_(temperature_lsb_per_c) {}

    void add(const LogSample &s) {
        const std::int64_t ax = s.raw.acc[0], ay = s.raw.acc[1], az = s.raw.acc[2];
        const std::int64_t a2 = ax * ax + ay * ay + az * az;
        if (!any_ || a2 < a2_min_) a2_min_ = a2;
        if (!any_ || a2 > a2_max_) a2_max_ = a2;
        for (int i = 0; i < 3; ++i) {
            const std::int64_t g = s.raw.gyr[i];
            const std::int64_t m = g < 0 ? -g : g;
            if (!any_ && i == 0) gyr_max_ = m;
            if (m > gyr_max_) gyr_max_ = m;
        }
        temperature_ = s.raw.temperature;
        if (have_ref_) {
            const std::uint32_t delta = (s.raw.sensor_ts - ref_ts_) & 0xFFFFFFu;
            if (delta >= 0x800000u) {
                ++backwards_; // counter went back (sensor restarted?): no interval is invented from it
            } else {
                covered_ += delta;
                if (delta == 0) ++repeated_;
                else missed_ += delta - 1;
                span_ms_ += static_cast<std::uint32_t>(s.host_ms - ref_host_ms_);
            }
        }
        ref_ts_ = s.raw.sensor_ts;
        ref_host_ms_ = s.host_ms;
        have_ref_ = true;
        ++samples_;
        any_ = true;
    }
    void note_block(std::uint16_t seq) {
        if (!blocks_) first_block_ = seq;
        last_block_ = seq;
        ++blocks_;
    }
    void note_lost(std::uint32_t n) { lost_ += n; }
    // Sensor-timestamp steps backwards since boot of the writer (not in the line; for tests and diagnostics).
    std::uint32_t backwards() const { return backwards_; }

    Digest take() {
        Digest d;
        d.has_blocks = blocks_ != 0;
        d.first_block = first_block_;
        d.last_block = last_block_;
        d.samples = samples_;
        d.lost = lost_;
        d.missed = missed_;
        d.repeated = repeated_;
        if (span_ms_ > 0 && covered_ > 0)
            d.sets_per_s_centi = (static_cast<std::int64_t>(covered_) * 100000 + span_ms_ / 2) / span_ms_;
        if (any_) {
            d.a_min_mg = to_milli_g(a2_min_);
            d.a_max_mg = to_milli_g(a2_max_);
            d.gyro_max_ddps = (gyr_max_ * 10 + static_cast<std::int64_t>(gyr_) / 2) / gyr_;
            d.temp_decic = round_div(static_cast<std::int64_t>(temperature_) * 10, temp_);
        }
        blocks_ = 0;
        samples_ = lost_ = missed_ = repeated_ = 0;
        covered_ = 0;
        span_ms_ = 0;
        any_ = false;
        return d;
    }

private:
    static std::int64_t round_div(std::int64_t n, std::int64_t d) { // round half away from zero
        return n >= 0 ? (n + d / 2) / d : -((-n + d / 2) / d);
    }
    std::int64_t to_milli_g(std::int64_t a2) const {
        return static_cast<std::int64_t>(std::sqrt(static_cast<double>(a2)) * 1000.0 / acc_ + 0.5);
    }
    unsigned acc_, gyr_, temp_;
    bool any_ = false, have_ref_ = false;
    std::int64_t a2_min_ = 0, a2_max_ = 0, gyr_max_ = 0;
    std::int16_t temperature_ = 0;
    std::uint32_t ref_ts_ = 0, ref_host_ms_ = 0;
    std::uint32_t samples_ = 0, lost_ = 0, missed_ = 0, repeated_ = 0, backwards_ = 0;
    std::uint64_t covered_ = 0, span_ms_ = 0;
    std::uint32_t blocks_ = 0;
    std::uint16_t first_block_ = 0, last_block_ = 0;
};

namespace detail {
// Fixed point: value / 10^decimals, with a sign, e.g. (-5, 1) -> "-0.5".
inline void fixed(mfd::health::detail::Out &o, std::int64_t value, unsigned decimals) {
    std::uint64_t scale = 1;
    for (unsigned i = 0; i < decimals; ++i) scale *= 10;
    if (value < 0) o.ch('-');
    const std::uint64_t a = value < 0 ? static_cast<std::uint64_t>(-(value + 1)) + 1 : static_cast<std::uint64_t>(value);
    o.u64(a / scale);
    o.ch('.');
    std::uint64_t frac = a % scale;
    for (std::uint64_t digit = scale / 10; digit > 0; digit /= 10) {
        o.ch(static_cast<char>('0' + frac / digit));
        frac %= digit;
    }
}
inline void fixed_or_dash(mfd::health::detail::Out &o, const char *name, const std::optional<std::int64_t> &v,
                          unsigned decimals) {
    o.key(name);
    if (v) fixed(o, *v, decimals);
    else o.dash();
}
} // namespace detail

// Returns the length written (always NUL-terminated when cap > 0). `file` is the sidecar's name, e.g. "LOG00049.IMU".
inline std::size_t format_digest(char *buf, std::size_t cap, const char *file, const Digest &d,
                                 std::optional<std::uint32_t> boot_id) {
    if (cap == 0) return 0;
    mfd::health::detail::Out o{buf, cap};
    o.str("imu_digest");
    o.key("file");
    o.str(file);
    o.key("blocks");
    if (d.has_blocks) {
        o.u64(d.first_block);
        o.ch('-');
        o.u64(d.last_block);
    } else {
        o.dash();
    }
    o.key("samples");
    o.u64(d.samples);
    o.key("lost");
    o.u64(d.lost);
    o.key("missed");
    o.u64(d.missed);
    o.key("repeated");
    o.u64(d.repeated);
    detail::fixed_or_dash(o, "sets_per_s", d.sets_per_s_centi, 2);
    detail::fixed_or_dash(o, "a_min_g", d.a_min_mg, 3);
    detail::fixed_or_dash(o, "a_max_g", d.a_max_mg, 3);
    detail::fixed_or_dash(o, "gyro_max_dps", d.gyro_max_ddps, 1);
    detail::fixed_or_dash(o, "temp_c", d.temp_decic, 1);
    o.key("boot_id");
    if (boot_id) o.hex32(*boot_id);
    else o.dash();
    return o.len;
}

} // namespace mfd::imu
