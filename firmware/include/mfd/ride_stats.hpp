#pragma once
// How a tank was ridden (docs/research/fill-up-counter.md): time-weighted averages of values the firmware already polls,
// plus engine-running time and time at zero speed. Stored per fill-up for a later range estimate. Portable: no I/O, no
// clock of its own.
//
// Accumulation. Two consecutive readings of a signal no further apart than its freshness limit add their mean times the
// time between them. A longer interval adds nothing: a stale value is not data. The limit is what the firmware itself
// calls fresh for that poll tier (obd_parameters.hpp). Values are kept as the raw 010x payload numbers in integer sums,
// so nothing is lost to rounding.
//
// Engine-running time is the RPM intervals with both readings above zero; zero-speed time is the speed intervals with both
// readings zero.
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace mfd::fillup {

enum class Signal : std::uint8_t { Rpm, Load, Throttle, Map, Speed };
inline constexpr std::size_t signal_count = 5;

// A stored average with no data behind it.
inline constexpr std::uint16_t no_average = 0xFFFF;

struct SignalSum {
    std::uint64_t twice_raw_ms = 0;  // sum of (r0 + r1) x dt
    std::uint32_t covered_ms = 0;    // sum of dt
};

struct RideTotals {
    std::array<SignalSum, signal_count> signals{};
    std::uint32_t engine_running_ms = 0;
    std::uint32_t zero_speed_ms = 0;
};

// The averages as stored in a fill-up record.
struct RideAverages {
    std::uint16_t engine_rpm = no_average;
    std::uint16_t load_pct_x10 = no_average;      // calculated engine load, tenths of a percent
    std::uint16_t throttle_pct_x10 = no_average;  // tenths of a percent
    std::uint16_t map_kpa_x10 = no_average;       // manifold absolute pressure, tenths of a kPa
    std::uint16_t speed_kmh_x10 = no_average;     // tenths of a km/h, standing time included
};

// The signal a Mode 01 reading feeds and its raw number; nullopt for other PIDs or a payload of the wrong length.
struct RawReading {
    Signal signal;
    std::uint16_t raw;
};
inline std::optional<RawReading> raw_reading(unsigned pid, const std::uint8_t *data, std::size_t length) {
    if (pid == 0x0C && length == 2) return RawReading{Signal::Rpm, std::uint16_t(data[0] << 8 | data[1])};
    if (length != 1) return std::nullopt;
    switch (pid) {
    case 0x04: return RawReading{Signal::Load, data[0]};
    case 0x11: return RawReading{Signal::Throttle, data[0]};
    case 0x0B: return RawReading{Signal::Map, data[0]};
    case 0x0D: return RawReading{Signal::Speed, data[0]};
    default: return std::nullopt;
    }
}

class RideStats {
public:
    // Freshness limits in ms, by Signal. The defaults are the store's floor of 3 s.
    void set_limits(const std::array<std::uint32_t, signal_count> &max_interval_ms) { limits_ = max_interval_ms; }

    // Start from stored totals. Forgets the previous readings.
    void restore(const RideTotals &totals) {
        totals_ = totals;
        last_ = {};
        ++revision_;
    }

    void sample(Signal signal, std::uint64_t acquired_ms, std::uint16_t raw) {
        const auto i = static_cast<std::size_t>(signal);
        auto &last = last_[i];
        if (last && acquired_ms <= last->at_ms) return;
        if (last && acquired_ms - last->at_ms <= limits_[i]) {
            const auto dt = static_cast<std::uint32_t>(acquired_ms - last->at_ms);
            auto &sum = totals_.signals[i];
            if (sum.covered_ms <= UINT32_MAX - dt) {  // 49 days of one tank: stop counting rather than wrap
                sum.twice_raw_ms += std::uint64_t(std::uint32_t(last->raw) + raw) * dt;
                sum.covered_ms += dt;
                if (signal == Signal::Rpm && last->raw > 0 && raw > 0) totals_.engine_running_ms += dt;
                if (signal == Signal::Speed && last->raw == 0 && raw == 0) totals_.zero_speed_ms += dt;
                ++revision_;
            }
        }
        last = Reading{acquired_ms, raw};
    }

    // A fill-up: zero the totals. The last readings are kept.
    void zero() {
        totals_ = {};
        ++revision_;
    }

    const RideTotals &totals() const { return totals_; }
    // Changes whenever the totals do: what the saver compares.
    std::uint32_t revision() const { return revision_; }

private:
    struct Reading {
        std::uint64_t at_ms;
        std::uint16_t raw;
    };
    std::array<std::uint32_t, signal_count> limits_{3000, 3000, 3000, 3000, 3000};
    std::array<std::optional<Reading>, signal_count> last_{};
    RideTotals totals_{};
    std::uint32_t revision_ = 0;
};

// mean raw x num / den, rounded to the nearest; no_average with nothing covered.
inline std::uint16_t scaled_average(const SignalSum &sum, std::uint32_t num, std::uint32_t den) {
    if (!sum.covered_ms) return no_average;
    const std::uint64_t divisor = std::uint64_t(sum.covered_ms) * 2 * den;
    const std::uint64_t value = (sum.twice_raw_ms * num + divisor / 2) / divisor;
    return value >= no_average ? std::uint16_t(no_average - 1) : std::uint16_t(value);
}

inline RideAverages averages(const RideTotals &t) {
    const auto of = [&t](Signal s) -> const SignalSum & { return t.signals[static_cast<std::size_t>(s)]; };
    RideAverages a;
    a.engine_rpm = scaled_average(of(Signal::Rpm), 1, 4);              // 010C: quarter rpm
    a.load_pct_x10 = scaled_average(of(Signal::Load), 1000, 255);      // 0104: A x 100 / 255 %
    a.throttle_pct_x10 = scaled_average(of(Signal::Throttle), 1000, 255);
    a.map_kpa_x10 = scaled_average(of(Signal::Map), 10, 1);            // 010B: kPa
    a.speed_kmh_x10 = scaled_average(of(Signal::Speed), 10, 1);        // 010D: km/h
    return a;
}

} // namespace mfd::fillup
