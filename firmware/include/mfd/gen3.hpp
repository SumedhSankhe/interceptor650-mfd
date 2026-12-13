#pragma once
// Gen3 display: derived state for the face (docs/research/mfd-hmi-gen3.md, owner decisions of 2026-12-03).
// Portable and free of rendering. The value classes (battery and oil colours), the ECU-stale rule and the theme
// schedule are shared with gen2 (mfd/hmi.hpp); this header adds what gen3 changes or introduces:
//   * one rider-facing "no engine data" state in place of NO ADAPTER and ECU STALE;
//   * ride time;
//   * the Speed and RPM mode's RPM arc and its charge needle, driven by averaged battery voltage.
// Values marked PLACEHOLDER are the record's placeholders, kept as configuration so they can be changed in one place.
#include "mfd/application.hpp"
#include "mfd/display_format.hpp"
#include "mfd/gen2_format.hpp"
#include "mfd/gen3_navigator.hpp"
#include "mfd/hmi.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace mfd::gen3 {

// ---- No engine data ---------------------------------------------------------------------------------------------
// One state for the rider whether the adapter link is down or the ECU has gone quiet. Tiles of ECU readings show a
// dash either way; the battery tile keeps its value whenever the adapter still reports it (the face draws the
// reading as it is, so nothing extra is needed for that). The serial log keeps the distinction.
inline bool engine_data_lost(const hmi::Derived &d) { return !d.adapter_linked || d.ecu_stale; }

inline Conditions mode_conditions(const hmi::Derived &d) {
    Conditions c;
    c.codes_present = d.codes_known && d.codes_status == CodesStatus::Present;
    return c;
}

// ---- Tile values -------------------------------------------------------------------------------------------------
// A gen3 tile carries its unit in the header, so the value is the number alone, or the dash when unavailable.
// Temperatures and the battery follow gen2's rounding (display_value); parameters keep the gen2 precision
// except load, throttle and speed, which drop the decimal on the tile (31, not 31.0).
// Negative numbers use the minus sign U+2212, as the trims do: the tile font carries it and not the ASCII hyphen.
// A value that rounds to zero is shown without a sign ("-0" becomes "0").
inline std::string tile_signed(std::string t) {
    if (t.empty() || t[0] != '-') return t;
    t.erase(0, 1);
    if (t.find_first_not_of("0.") == std::string::npos) return t;
    return "−" + t;
}

inline std::string temperature_value(const Reading &r, TemperatureUnit unit) { return tile_signed(display_value(r, false, unit)); }
inline std::string battery_value(const Reading &r) { return display_value(r, true, TemperatureUnit::Celsius); }

// RPM as a whole number. Speed in km/h or, with miles selected, mph (1 mile = 1.609344 km), as a whole number.
inline std::string rpm_value(const Reading &rpm) {
    if (!displayable(rpm) || !std::isfinite(*rpm.value) || *rpm.value < 0) return gen2::dash;
    char text[16];
    std::snprintf(text, sizeof(text), "%.0f", *rpm.value);
    return text;
}

inline bool param_available(const ParamView &v) {
    return v.value && v.quality == Quality::Valid && std::isfinite(*v.value);
}

inline std::string speed_value(const ParamView &speed_kmh, DistanceUnit unit) {
    if (!param_available(speed_kmh) || *speed_kmh.value < 0) return gen2::dash;
    const double v = unit == DistanceUnit::Imperial ? *speed_kmh.value / 1.609344 : *speed_kmh.value;
    char text[16];
    std::snprintf(text, sizeof(text), "%.0f", v);
    return text;
}

inline std::string param_value(const ParamView &view, ParamSlotId slot) {
    if (!param_available(view)) return gen2::dash;
    const double v = *view.value;
    char text[24];
    switch (slot) {
    case ParamSlotId::EngineLoad:
    case ParamSlotId::ThrottlePosition:
    case ParamSlotId::ManifoldPressure:
    case ParamSlotId::VehicleSpeed:
        std::snprintf(text, sizeof(text), "%.0f", v);
        return text;
    case ParamSlotId::IgnitionAdvance:  // negative when retarded: OBD 0E spans -64 to +63.5
        std::snprintf(text, sizeof(text), "%.1f", v);
        return tile_signed(text);
    case ParamSlotId::ShortTermFuelTrim:
    case ParamSlotId::LongTermFuelTrim:
    case ParamSlotId::ShortTermFuelTrim2: {
        auto t = gen2::signed_percent_text(v);
        return t.substr(0, t.size() - 1);  // drop the "%": the header carries it
    }
    }
    return gen2::dash;
}

// ---- Ride time --------------------------------------------------------------------------------------------------
// Counts on the board's monotonic clock from the first moment the engine is seen running since boot. It keeps
// counting while engine data is lost and while the engine is stopped (drawn, not discussed in the record); a reboot
// starts it again. Before the engine has run, there is no ride time (the face shows a dash).
class RideTimer {
public:
    void update(EngineState engine, std::uint64_t now_ms) {
        if (now_ms > now_) now_ = now_ms;  // an earlier time counts as the latest seen, as in Navigator
        if (!start_ && engine == EngineState::Running) start_ = now_;
    }
    std::optional<std::uint64_t> elapsed_ms() const {
        if (!start_) return std::nullopt;
        return now_ > *start_ ? now_ - *start_ : 0;
    }

private:
    std::optional<std::uint64_t> start_;
    std::uint64_t now_ = 0;
};

// Under an hour "m:ss" (34:12 is 34 minutes 12 seconds). From an hour, "1h04" (hours and minutes), because "1:04"
// would read as minutes and seconds. No time is a dash. The format is a proposal, not an owner decision.
inline std::string ride_time_text(const std::optional<std::uint64_t> &elapsed_ms) {
    if (!elapsed_ms) return gen2::dash;
    const auto s = *elapsed_ms / 1000;
    char text[16];
    if (s < 3600)
        std::snprintf(text, sizeof(text), "%u:%02u", unsigned(s / 60), unsigned(s % 60));
    else
        std::snprintf(text, sizeof(text), "%uh%02u", unsigned(s / 3600), unsigned((s / 60) % 60));
    return text;
}

// ---- RPM arc (Speed and RPM mode) --------------------------------------------------------------------------------
struct RpmArcConfig {
    unsigned segments = 30;
    double max_rpm = 9000.0;          // the stock tachometer's scale, as the owner reported it
    double zone_start_rpm = 7000.0;   // PLACEHOLDER: the manual states no rev limit
    constexpr bool valid() const { return segments > 0 && max_rpm > 0 && zone_start_rpm >= 0; }
};

struct RpmArc {
    unsigned lit = 0;         // segments lit from the start of the arc; 0 when RPM is unavailable
    unsigned zone_first = 0;  // index of the first segment drawn in the zone colour
    bool available = false;
};

// A segment is lit when its centre is at or below the RPM; a segment is in the zone when its centre is above the
// zone start. Readings above the scale light every segment.
inline RpmArc rpm_arc(const Reading &rpm, const RpmArcConfig &cfg = {}) {
    RpmArc arc;
    if (!cfg.valid()) return arc;
    const double width = cfg.max_rpm / cfg.segments;
    arc.zone_first = cfg.segments;
    for (unsigned i = 0; i < cfg.segments; ++i)
        if ((i + 0.5) * width > cfg.zone_start_rpm) { arc.zone_first = i; break; }
    if (!displayable(rpm) || !(*rpm.value >= 0)) return arc;
    arc.available = true;
    const double v = *rpm.value;
    for (unsigned i = 0; i < cfg.segments; ++i)
        if ((i + 0.5) * width <= v) arc.lit = i + 1;
    return arc;
}

// ---- Charge needle (Speed and RPM mode) --------------------------------------------------------------------------
// Owner decision: the needle follows a moving average of the displayed (corrected, ADR-016) battery voltage, not
// instantaneous readings. Only displayable readings enter the average; each acquisition counts once. The window
// length is a PLACEHOLDER.
class VoltageAverage {
public:
    static constexpr std::uint64_t default_window_ms = 10000;  // PLACEHOLDER
    static constexpr unsigned capacity = 64;

    explicit VoltageAverage(std::uint64_t window_ms = default_window_ms)
        : window_(window_ms ? window_ms : default_window_ms) {}

    // Feed the current displayed voltage reading. A reading already seen (same acquisition time) is ignored.
    void update(const Reading &voltage, std::uint64_t now_ms) {
        if (now_ms > now_) now_ = now_ms;
        if (displayable(voltage) && std::isfinite(*voltage.value) && (!count_ || voltage.acquired_ms != last_acquired_)) {
            if (count_ == capacity) drop_oldest();
            samples_[(head_ + count_) % capacity] = {voltage.acquired_ms, *voltage.value};
            ++count_;
            last_acquired_ = voltage.acquired_ms;
        }
        while (count_ && samples_[head_].at_ms + window_ < now_) drop_oldest();
    }

    // The mean of the readings acquired within the window ending now; nothing when there are none.
    std::optional<double> value() const {
        if (!count_) return std::nullopt;
        double sum = 0;
        for (unsigned i = 0; i < count_; ++i) sum += samples_[(head_ + i) % capacity].volts;
        return sum / count_;
    }

private:
    struct Sample {
        std::uint64_t at_ms;
        double volts;
    };
    void drop_oldest() {
        head_ = (head_ + 1) % capacity;
        --count_;
    }
    Sample samples_[capacity]{};
    unsigned head_ = 0, count_ = 0;
    std::uint64_t last_acquired_ = 0, now_ = 0, window_;
};

struct ChargeScale {
    double discharge_end_v = 12.0;  // PLACEHOLDER: full D
    double neutral_v = 12.5;        // owner decision 2026-12-03
    double charge_end_v = 14.6;     // PLACEHOLDER: full C
    constexpr bool valid() const { return discharge_end_v < neutral_v && neutral_v < charge_end_v; }
};

// Needle position in [-1, 1]: -1 full discharge, 0 neutral, +1 full charge, linear on each side of neutral and
// clamped at the ends. Nothing when there is no averaged voltage or the scale is invalid (the face hides the needle).
inline std::optional<double> charge_needle(const std::optional<double> &volts, const ChargeScale &scale = {}) {
    if (!volts || !std::isfinite(*volts) || !scale.valid()) return std::nullopt;
    const double v = *volts;
    if (v <= scale.neutral_v)
        return std::max(-1.0, (v - scale.neutral_v) / (scale.neutral_v - scale.discharge_end_v));
    return std::min(1.0, (v - scale.neutral_v) / (scale.charge_end_v - scale.neutral_v));
}
// ---- Navigation hold (Navigation and Hybrid) ----------------------------------------------------------------------
// Owner decision: on a short phone dropout the last instruction stays on screen, greyed, with "Reconnecting", for a
// grace period; then the screen shows phone offline. A stale instruction is never shown beyond the grace. The grace
// covers the app going silent while still connected (Stale) as well as a lost link (Disconnected).
// The grace length is a PLACEHOLDER (20 s, from the 2026-12-03 ride's short drops of 5 to 18 s).
enum class GuidanceView : std::uint8_t {
    Live,          // active guidance from the app: draw it
    Reconnecting,  // within the grace after active guidance was lost: draw the last instruction greyed
    Offline,       // the phone link is gone beyond the grace (or there was no guidance to hold): phone offline
    Status         // any other app state (idle, rerouting, arrived, unavailable), and a silent but still connected
                   // app with no guidance to hold (Stale): draw its headline ("No guidance", "Guidance expired")
};

class GuidanceHold {
public:
    static constexpr std::uint64_t default_grace_ms = 20000;  // PLACEHOLDER

    explicit GuidanceHold(std::uint64_t grace_ms = default_grace_ms) : grace_(grace_ms) {}

    GuidanceView update(const NavigationSnapshot &nav, std::uint64_t now_ms) {
        if (now_ms > now_) now_ = now_ms;
        if (nav.state == NavState::Active) {
            last_ = nav;
            lost_at_.reset();
            return GuidanceView::Live;
        }
        const bool lost = nav.state == NavState::Disconnected || nav.state == NavState::Stale;
        if (!lost) {
            last_.reset();
            lost_at_.reset();
            return GuidanceView::Status;
        }
        // Only a lost link is "phone offline"; a silent app on a live link keeps its own headline.
        const auto gone = nav.state == NavState::Disconnected ? GuidanceView::Offline : GuidanceView::Status;
        if (!last_) return gone;
        if (!lost_at_) lost_at_ = now_;
        if (now_ - *lost_at_ < grace_) return GuidanceView::Reconnecting;
        last_.reset();
        lost_at_.reset();
        return gone;
    }

    // The instruction to draw for Live and Reconnecting.
    const std::optional<NavigationSnapshot> &last() const { return last_; }

private:
    std::optional<NavigationSnapshot> last_;
    std::optional<std::uint64_t> lost_at_;
    std::uint64_t now_ = 0, grace_;
};

// ---- Cruise view (Navigation and Hybrid) ---------------------------------------------------------------------------
// Owner decision 2026-12-05: the RE app sends the next maneuver as soon as the last one is done, so after a turn the
// face showed "right, 9.6 mi" as a big turn arrow for miles of straight road. While the next turn is far away the
// face draws a road-ahead glyph instead, with the turn in the corner slot; it hands over to the turn arrow at
// whichever comes first: about 60 s to the turn at the current speed, or about 1 mi. Without a usable speed the
// distance alone decides. Once a step has shown its turn arrow it keeps it until the app moves to another step, so a
// change of speed never flips it back. Both thresholds are PLACEHOLDERs pending a ride check.
// Not cruise: a straight instruction (the app's own arrow already says "keep going"), no distance, or an instruction
// whose distance the app marks as missing.
struct CruiseThresholds {
    std::uint32_t turn_distance_m = 1609;  // PLACEHOLDER: 1 mi
    double turn_seconds = 60.0;            // PLACEHOLDER
    double min_speed_kmh = 5.0;            // below this the time rule is not used (stopped or walking pace)
    std::uint32_t new_step_jump_m = 400;   // a distance that grows by more than this is another step (or a reroute)
};

class CruiseGate {
public:
    explicit CruiseGate(CruiseThresholds t = {}) : t_(t) {}

    // True while the face should draw the cruise view for this instruction. `speed_kmh` is the vehicle speed when
    // fresh and valid, otherwise nothing.
    bool update(const NavigationSnapshot &nav, bool distance_missing, std::optional<double> speed_kmh) {
        if (nav.maneuver == Maneuver::Unknown || nav.maneuver == Maneuver::Straight || !nav.distance_m ||
            distance_missing) {
            reset();
            return false;
        }
        const std::uint32_t d = *nav.distance_m;
        const bool new_step = !step_ || step_->maneuver != nav.maneuver || step_->exit != nav.exit_number ||
                              (d > step_->distance_m && d - step_->distance_m > t_.new_step_jump_m);
        if (new_step) {
            step_ = Step{nav.maneuver, nav.exit_number, d, false};
            ++serial_;
        }
        step_->distance_m = d;
        if (!step_->turn_shown) {
            bool near = d <= t_.turn_distance_m;
            if (!near && speed_kmh && std::isfinite(*speed_kmh) && *speed_kmh >= t_.min_speed_kmh)
                near = d / (*speed_kmh / 3.6) <= t_.turn_seconds;
            step_->turn_shown = near;
        }
        return !step_->turn_shown;
    }

    void reset() { step_.reset(); }

    // The step being tracked, for the route switch (mfd/gen3_route.hpp): a number that changes whenever the gate sees
    // another step (a different maneuver or exit, or a distance that grew by more than new_step_jump_m), and 0 while there
    // is no step (a straight, unknown or distance-less instruction, or after reset()). turn_shown() is true once the step
    // has handed over from the cruise view to the turn arrow.
    std::uint32_t step_serial() const { return step_ ? serial_ : 0; }
    bool turn_shown() const { return step_ && step_->turn_shown; }

private:
    struct Step {
        Maneuver maneuver;
        std::optional<std::uint8_t> exit;
        std::uint32_t distance_m;
        bool turn_shown;
    };
    CruiseThresholds t_;
    std::optional<Step> step_;
    std::uint32_t serial_ = 0;
};

} // namespace mfd::gen3
