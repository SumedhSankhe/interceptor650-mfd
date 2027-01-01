#pragma once
// Distance from the ECU's vehicle speed (PID 010D, km/h), integrated over the real acquisition times of the samples.
// Portable and deterministic: no I/O, no clock of its own. Used by the fill-up trip counter (mfd/trip_counter.hpp).
//
// Integration. Two consecutive samples at most `max_interval_ms` apart add the mean of the two speeds times the time
// between them (trapezoidal). max_interval_ms is 9 s: the staleness limit of the default 3 s medium poll tier that 010D
// is in. `live` polls it about every second (fast profile; longest gap in the 2026-12-08 ride 3.6 s), so a short
// hiccup of the link does not lose distance there either.
//
// Gaps. A longer interval adds NO distance (none is invented) and is counted as gap time instead, so it can be
// reported. The time from the start (power-on, or the last reset) to the first sample is gap time too when there is no
// earlier sample, and tick() counts the time since the last sample once it is longer than max_interval_ms, so a ride
// that ends without a speed reading still shows the gap. Time with the board unpowered is not known and not counted.
//
// Exactness. Distance is held as the integer sum of (v0 + v1) km/h x dt ms; 7200 of those units are one metre, so
// nothing is lost to rounding however many samples there are. 010D is a whole number of km/h.
#include <cmath>
#include <cstdint>
#include <optional>

namespace mfd::fillup {

class TripDistance {
public:
    static constexpr std::uint32_t max_interval_ms = 9000;
    static constexpr std::uint64_t units_per_m = 7200;

    // Start (or restart) from stored totals at monotonic time `now_ms`. Forgets the previous sample.
    void restore(std::uint32_t distance_m, std::uint32_t gap_s, std::uint64_t now_ms) {
        units_ = std::uint64_t(distance_m) * units_per_m;
        gap_ms_ = std::uint64_t(gap_s) * 1000;
        accounted_ms_ = now_ms;
        start_ms_ = now_ms;
        last_.reset();
    }

    // One valid speed reading acquired at `acquired_ms`. Negative, non-finite, above 255 km/h (more than 010D can
    // carry) and readings not newer than the previous one are ignored.
    void speed(std::uint64_t acquired_ms, double speed_kmh) {
        if (!std::isfinite(speed_kmh) || speed_kmh < 0 || speed_kmh > 255) return;
        if (last_ && acquired_ms <= last_->at_ms) return;
        const auto kmh = static_cast<std::uint32_t>(std::lround(speed_kmh));
        if (last_ && acquired_ms - last_->at_ms <= max_interval_ms)
            units_ += std::uint64_t(last_->kmh + kmh) * (acquired_ms - last_->at_ms);
        else if (acquired_ms > accounted_ms_)
            gap_ms_ += acquired_ms - accounted_ms_;
        if (acquired_ms > accounted_ms_) accounted_ms_ = acquired_ms;
        last_ = Sample{acquired_ms, kmh};
    }

    // Count a gap that is still open at `now_ms`.
    void tick(std::uint64_t now_ms) {
        const auto since = last_ ? last_->at_ms : start_ms_;
        if (now_ms <= accounted_ms_ || now_ms - since <= max_interval_ms) return;
        gap_ms_ += now_ms - accounted_ms_;
        accounted_ms_ = now_ms;
    }

    // A fill-up: zero both totals. The last sample is kept, so integration continues without a hole.
    void zero(std::uint64_t now_ms) {
        units_ = 0;
        gap_ms_ = 0;
        if (now_ms > accounted_ms_) accounted_ms_ = now_ms;
    }

    std::uint32_t distance_m() const { return saturate(units_ / units_per_m); }
    std::uint32_t gap_s() const { return saturate(gap_ms_ / 1000); }

private:
    struct Sample {
        std::uint64_t at_ms;
        std::uint32_t kmh;
    };
    static std::uint32_t saturate(std::uint64_t v) { return v > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(v); }

    std::uint64_t units_ = 0, gap_ms_ = 0, accounted_ms_ = 0, start_ms_ = 0;
    std::optional<Sample> last_;
};

} // namespace mfd::fillup
