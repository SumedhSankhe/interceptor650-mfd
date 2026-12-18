#pragma once
// V1 thermal brightness derate (owner decisions 2026-12-16, docs/verification/board/thermal-derate.md). Portable: no ESP-IDF, no
// I/O, no allocation. Build option MFD_THERMAL_DERATE (default OFF, on in `live` only).
//
// Input is the ESP32-S3 die temperature in tenths of a degree Celsius (the value board_health.cpp already reads),
// averaged over kWindowSamples one-second samples. The output is a brightness level in percent, never below kMinPercent
// (the panel is never blanked) and never above 100.
//
// Rules:
//   * start at 100 %; the first averaged reading at or above kTripDecic trips at once;
//   * at or above kTripDecic the level is kMinPercent, in one step;
//   * below kTripDecic the level only rises: it becomes the level the average earns on the recovery table (kRecovery,
//     kFullBelowDecic) if that is higher than the current level, and is otherwise held. A temperature that rises again
//     partway through recovery therefore holds the level; only reaching kTripDecic lowers it again;
//   * no usable temperature: keep the level.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>

namespace mfd::thermal {

constexpr int kMinPercent = 25;
constexpr int kMaxPercent = 100;
constexpr int kTripDecic = 600;        // 60.0 C: trip to kMinPercent
constexpr int kFullBelowDecic = 350;   // below 35.0 C: kMaxPercent

// Recovery table, ascending: the level earned while the (falling) average is at or below at_or_below_decic and above
// the previous row (or above kFullBelowDecic for the first row). Above the last row (57.5 C) the earned level is
// kMinPercent. Owner-tunable: change only this table and the two limits above.
struct Row {
    int at_or_below_decic;
    int percent;
};
constexpr std::array<Row, 7> kRecovery = {{
    {425, 80}, // 42.5 C, held down to 35.0 C
    {450, 72},
    {475, 64},
    {500, 56},
    {525, 49},
    {550, 41},
    {575, 33},
}};

constexpr int kSamplePeriodMs = 1000;
constexpr int kAverageWindowS = 5;     // averaging window
constexpr std::size_t kWindowSamples = kAverageWindowS * 1000 / kSamplePeriodMs;

constexpr int kFadeMs = 1500;          // recovery steps fade over this long
constexpr int kFadeStepMs = 50;
constexpr int kFadeSteps = kFadeMs / kFadeStepMs;

// A complete table as data: the production one below, and a compressed one for the stage 2 bench image.
struct Table {
    int trip_decic;
    int full_below_decic;
    std::array<Row, 7> rows;
};
constexpr Table kProduction = {kTripDecic, kFullBelowDecic, kRecovery};
// Stage 2 bench test only (MFD_THERMAL_TEST_STAGE2, docs/verification/board/thermal-derate.md): trip at 48.0 C, steps every
// 1.0 C, hold 80 % to 38.0 C, 100 % below. Never used by `live`.
constexpr Table kStage2 = {480, 380, {{{410, 80}, {420, 72}, {430, 64}, {440, 56}, {450, 49}, {460, 41}, {470, 33}}}};

// The level a falling path earns at this averaged temperature (no memory of the current level).
constexpr int earned_percent(int avg_decic, const Table &t = kProduction) {
    if (avg_decic >= t.trip_decic)
        return kMinPercent;
    if (avg_decic < t.full_below_decic)
        return kMaxPercent;
    for (const Row &r : t.rows)
        if (avg_decic <= r.at_or_below_decic)
            return r.percent;
    return kMinPercent;
}

// 0x51 write-display-brightness value for a percent, linear: 25 % -> 0x40, 100 % -> 0xFF. Perceived brightness is not
// linear in the register.
constexpr std::uint8_t register_for_percent(int percent) {
    if (percent < kMinPercent)
        percent = kMinPercent;
    if (percent > kMaxPercent)
        percent = kMaxPercent;
    return static_cast<std::uint8_t>((percent * 255 + 50) / 100);
}

// Rolling average of the last kWindowSamples samples. A missing sample empties the window, so a temperature from before
// a sensor failure never drives the level. The average is of the samples held so far (fewer than a full window at start).
class Averager {
public:
    void push(std::optional<int> decic) {
        if (!decic) {
            count_ = 0;
            next_ = 0;
            return;
        }
        buf_[next_] = *decic;
        next_ = (next_ + 1) % kWindowSamples;
        if (count_ < kWindowSamples)
            ++count_;
    }
    std::optional<int> average() const {
        if (count_ == 0)
            return std::nullopt;
        long sum = 0;
        for (std::size_t i = 0; i < count_; ++i)
            sum += buf_[i];
        const long n = static_cast<long>(count_);
        return static_cast<int>(sum >= 0 ? (sum + n / 2) / n : (sum - n / 2) / n);
    }

private:
    std::array<int, kWindowSamples> buf_{};
    std::size_t count_ = 0;
    std::size_t next_ = 0;
};

enum class Reason { None, Boot, Trip, Recover, SensorLost };

struct Change {
    Reason reason = Reason::None;
    int percent = kMaxPercent; // the level after the change
    std::optional<int> avg_decic;
};

class Derate {
public:
    explicit Derate(const Table &table = kProduction) : table_(&table) {}
    int percent() const { return percent_; }

    // One decision per averaged reading (nullopt: no usable temperature). Returns the change to log and apply, if any.
    Change update(std::optional<int> avg_decic) {
        Change c;
        c.avg_decic = avg_decic;
        if (!avg_decic) {
            if (!sensor_lost_) {
                sensor_lost_ = true;
                c.reason = Reason::SensorLost;
                c.percent = percent_;
            }
            return c;
        }
        sensor_lost_ = false;
        const int t = *avg_decic;
        if (!booted_) {
            booted_ = true;
            percent_ = t >= table_->trip_decic ? kMinPercent : kMaxPercent;
            c.reason = Reason::Boot;
            c.percent = percent_;
            return c;
        }
        int next = percent_;
        Reason why = Reason::None;
        if (t >= table_->trip_decic) {
            if (percent_ != kMinPercent) {
                next = kMinPercent;
                why = Reason::Trip;
            }
        } else {
            const int earned = earned_percent(t, *table_);
            if (earned > percent_) {
                next = earned;
                why = Reason::Recover;
            }
        }
        percent_ = next;
        c.reason = why;
        c.percent = next;
        return c;
    }

private:
    const Table *table_;
    int percent_ = kMaxPercent;
    bool booted_ = false;
    bool sensor_lost_ = false;
};

// Register value i steps into a fade of n steps (i = n gives the target).
constexpr int fade_value(int start, int target, int i, int n) { return start + (target - start) * i / n; }

inline const char *reason_name(Reason r) {
    switch (r) {
    case Reason::Boot: return "boot";
    case Reason::Trip: return "trip";
    case Reason::Recover: return "recover";
    case Reason::SensorLost: return "sensor_lost";
    default: return "none";
    }
}

// "THERMAL level=<pct> temp_c=<C.t|-> reason=<trip|recover|boot|sensor_lost>"
inline std::size_t format_line(char *out, std::size_t size, const Change &c) {
    char temp[16] = "-";
    if (c.avg_decic) {
        const int v = *c.avg_decic;
        const int a = v < 0 ? -v : v;
        std::snprintf(temp, sizeof(temp), "%s%d.%d", v < 0 ? "-" : "", a / 10, a % 10);
    }
    const int n = std::snprintf(out, size, "THERMAL level=%d temp_c=%s reason=%s", c.percent, temp, reason_name(c.reason));
    return n < 0 ? 0 : static_cast<std::size_t>(n);
}

// Bench hook (MFD_THERMAL_TEST, docs/verification/board/thermal-derate.md): parse "<C>" or "<C>.<d>" for `thermal sim`. Accepts 0 to
// 120 with at most one decimal digit; returns tenths of a degree. Anything else (sign, exponent, two decimals, empty) is
// refused.
constexpr int kSimMinDecic = 0;
constexpr int kSimMaxDecic = 1200;
constexpr int kSimExpiryS = 600; // a simulated temperature expires back to the sensor after 10 minutes
inline std::optional<int> parse_sim_temp(const char *text) {
    if (!text || !*text)
        return std::nullopt;
    int whole = 0, digits = 0;
    const char *p = text;
    for (; *p >= '0' && *p <= '9'; ++p, ++digits) {
        whole = whole * 10 + (*p - '0');
        if (digits >= 4)
            return std::nullopt;
    }
    if (digits == 0)
        return std::nullopt;
    int tenth = 0;
    if (*p == '.') {
        ++p;
        if (*p < '0' || *p > '9')
            return std::nullopt;
        tenth = *p++ - '0';
    }
    if (*p != '\0')
        return std::nullopt;
    const int decic = whole * 10 + tenth;
    if (decic < kSimMinDecic || decic > kSimMaxDecic)
        return std::nullopt;
    return decic;
}

} // namespace mfd::thermal
