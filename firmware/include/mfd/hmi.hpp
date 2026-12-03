#pragma once
// Gen2 display: derived display state computed from an ApplicationSnapshot (docs/research/mfd-hmi-gen2.md, owner
// decisions of 2026-12-02). Portable, allocation-free apart from the rider clock's small strings, and free of
// rendering: it returns enums and flags, never label text, because the owner will redo all label wording.
//
// Nothing here is measured. The battery limits are the owner's, for true battery voltage. The oil edges are
// PROVISIONAL placeholders, not validated limits (record "Value colour"); they must not be presented as limits.
#include "mfd/application.hpp"
#include "mfd/clock.hpp"
#include "mfd/display_format.hpp"
#include "mfd/hmi_navigator.hpp"
#include <cmath>
#include <cstdint>

namespace mfd::hmi {

// ---- Battery colour class ----------------------------------------------------------------------------------
// Owner-given limits for TRUE battery voltage, in volts, inclusive at both ends. They are applied to the
// displayed Voltage reading, which for the adapter is ATRV + 1.0 V with Source::AdapterCorrected (ADR-016),
// never to raw ATRV. ATRV resolves 0.1 V, so a reading exactly on a limit is a real case: 12.5 V and 15.0 V are
// in range, 12.4 V and 15.1 V are not. No accuracy mark (no tilde) is drawn for the correction.
inline constexpr double battery_in_range_min_v = 12.5;
inline constexpr double battery_in_range_max_v = 15.0;

enum class BatteryClass : std::uint8_t {
    Unavailable,  // no displayable reading: the face shows a dash
    Neutral,      // engine stopped or engine state unknown: primary colour, never an alarm
    InRange,      // engine running, 12.5 V <= value <= 15.0 V
    Alert         // engine running, outside that range (low and high share one colour)
};

inline BatteryClass battery_class(const Reading &voltage, EngineState engine) {
    if (!displayable(voltage)) return BatteryClass::Unavailable;
    if (engine != EngineState::Running) return BatteryClass::Neutral;
    const double v = *voltage.value;
    return v >= battery_in_range_min_v && v <= battery_in_range_max_v ? BatteryClass::InRange : BatteryClass::Alert;
}

// ---- Oil colour class --------------------------------------------------------------------------------------
// PROVISIONAL edges in degrees Celsius. 60 and 120 are the values the design drawings used so the colours could
// be judged. No validated oil-temperature limit is on record; they need a reference-instrument comparison (#6)
// before they are limits. They are configurable through HmiConfig.
inline constexpr double provisional_oil_cold_edge_c = 60.0;
inline constexpr double provisional_oil_hot_edge_c = 120.0;

struct OilEdges {
    double cold_c = provisional_oil_cold_edge_c;
    double hot_c = provisional_oil_hot_edge_c;
    // Edges must be ordered; NaN fails this too. Invalid edges classify every reading as Unavailable.
    constexpr bool valid() const { return cold_c < hot_c; }
};

enum class OilClass : std::uint8_t {
    Unavailable,  // no displayable reading, or invalid edges
    Cold,         // value < cold edge (exclusive)
    InRange,      // cold edge <= value <= hot edge (both edges inclusive)
    Hot           // value > hot edge (exclusive)
};

// `oil` is the displayed Oil reading in degrees Celsius. The classes do not depend on the Fahrenheit display
// preference.
inline OilClass oil_class(const Reading &oil, const OilEdges &edges = {}) {
    if (!displayable(oil) || !edges.valid()) return OilClass::Unavailable;
    const double v = *oil.value;
    return v < edges.cold_c ? OilClass::Cold : v > edges.hot_c ? OilClass::Hot : OilClass::InRange;
}

// ---- Theme schedule ----------------------------------------------------------------------------------------
enum class Theme : std::uint8_t { Night, Day };

// Day runs from day_start (inclusive) to night_start (exclusive); the rest of the 24 hours is night. Both are
// local minutes after midnight (0..1439). The schedule may wrap midnight. Equal or out-of-range values are not a
// schedule and fall back to the defaults, 07:00 and 17:00.
struct ThemeSchedule {
    unsigned day_start_minute = 7 * 60;
    unsigned night_start_minute = 17 * 60;
    constexpr bool valid() const {
        return day_start_minute < 24 * 60 && night_start_minute < 24 * 60 && day_start_minute != night_start_minute;
    }
};

// The theme for the rider's local time. The schedule uses only time that the clock presentation would show
// (ADR-014): unknown, unverified or unzoned time displays `--:--`, and then the theme is Night. There is no
// manual override. Seconds do not matter: 16:59:59 is day and 17:00:00 is night.
// The theme for a rider-local minute of the day (0-1439). Used directly when the shown time is local only,
// such as the Royal Enfield app's time in the pod image (ADR-018); a minute outside the day gives Night.
inline Theme theme_for_minute(unsigned minute, ThemeSchedule schedule = {}) {
    if (minute >= 24 * 60) return Theme::Night;
    if (!schedule.valid()) schedule = {};
    const unsigned start = schedule.day_start_minute, end = schedule.night_start_minute;
    const bool day = start < end ? minute >= start && minute < end : minute >= start || minute < end;
    return day ? Theme::Day : Theme::Night;
}

inline Theme theme_for(const Timestamp &time, const ClockSettings &settings, ThemeSchedule schedule = {}) {
    const auto display = display_clock(time, settings);
    if (display.availability != ClockAvailability::Shown || !display.local) return Theme::Night;
    return theme_for_minute(display.local->hour * 60u + display.local->minute, schedule);
}

// ---- Configuration and derived state -----------------------------------------------------------------------
struct HmiConfig {
    OilEdges oil{};
    ThemeSchedule schedule{};
};

// Exception slot content, in precedence order (first that applies wins). One state per screen at a time.
//   NoAdapter    the adapter link is not up (ApplicationSnapshot::ecu_connected is false; the application opens
//                its "ECU link" when the adapter link comes up).
//   EcuStale     the link is up, but the ECU is no longer answering (ecu_stale below).
//   EngineOff    a fresh valid RPM of 0 (EngineState::Stopped).
//   Unsupported  a metric drawn on this screen has quality Unsupported (see exception_state()).
//   OilHotChip   oil is above the hot edge and this screen does not draw oil (shows_oil()). On screens that do
//                draw oil, hot oil is shown by the oil colour instead.
enum class ExceptionState : std::uint8_t { None, NoAdapter, EcuStale, EngineOff, Unsupported, OilHotChip };

struct Derived {
    bool adapter_linked = false;
    // "ECU stale", defined from the telemetry qualities: the adapter link is up, the ECU has answered on this
    // link (ApplicationSnapshot::ecu_answered), and NONE of oil, intake and RPM is displayable (a fresh Valid or
    // Simulated number) while at least one of them is Stale, Missing or Error. Unsupported does not count as
    // silence: an ECU that answers but supports none of the three is not stale. Error counts, because a failing
    // poll refreshes an Error reading each cycle and so never ages it to Stale. One fresh reading among the three
    // means the ECU is still answering, so the others are shown as dashes by themselves, not as ECU stale.
    bool ecu_stale = false;
    EngineState engine = EngineState::Unknown;
    BatteryClass battery = BatteryClass::Unavailable;
    OilClass oil = OilClass::Unavailable;
    // Codes summary status from the stores alone (obd_view.hpp), and whether it can be trusted for display:
    // codes_known is false while the adapter is down, the ECU is stale or the status is Unknown.
    CodesStatus codes_status = CodesStatus::Unknown;
    bool codes_known = false;
    Theme theme = Theme::Night;
};

inline bool ecu_is_stale(const ApplicationSnapshot &s) {
    if (!s.ecu_connected || !s.ecu_answered) return false;
    bool silent = false;
    for (const auto metric : {Metric::Oil, Metric::Intake, Metric::Rpm}) {
        const auto &r = s.telemetry[static_cast<unsigned>(metric)];
        if (displayable(r)) return false;
        silent = silent || r.quality == Quality::Stale || r.quality == Quality::Missing ||
                 r.quality == Quality::Error;
    }
    return silent;
}

inline Derived derive(const ApplicationSnapshot &s, const HmiConfig &config = {}) {
    Derived d;
    d.adapter_linked = s.ecu_connected;
    d.ecu_stale = ecu_is_stale(s);
    d.engine = s.engine;
    d.battery = battery_class(s.telemetry[static_cast<unsigned>(Metric::Voltage)], s.engine);
    d.oil = oil_class(s.telemetry[static_cast<unsigned>(Metric::Oil)], config.oil);
    d.codes_status = s.obd.codes.status;
    d.codes_known = d.adapter_linked && !d.ecu_stale && d.codes_status != CodesStatus::Unknown;
    d.theme = theme_for(s.timestamp, s.clock, config.schedule);
    return d;
}

// The inputs the Navigator needs from the derived state.
inline Conditions navigator_conditions(const Derived &d) {
    Conditions c;
    c.oil_hot = d.oil == OilClass::Hot;
    c.no_adapter = !d.adapter_linked;
    c.ecu_stale = d.ecu_stale;
    c.codes_present = d.codes_status == CodesStatus::Present;
    return c;
}

namespace detail {
inline bool unsupported(const Reading &r) { return r.quality == Quality::Unsupported; }
inline bool unsupported(const ParamView &p) { return p.quality == Quality::Unsupported; }
} // namespace detail

// The exception-slot state for `screen`. "Unsupported" is judged from the metrics each screen draws:
//   Oil: oil, intake, battery voltage.   Hybrid: oil, battery voltage.
//   Engine: load, throttle, manifold pressure.   FuelIgnition: ignition advance, short- and long-term trim.
//   Navigation and Codes draw no telemetry metric, so they are never Unsupported.
// OilHotChip applies on Engine, FuelIgnition and Navigation, the screens the design record names. Codes shows
// no chip: it lists codes only.
inline ExceptionState exception_state(const ApplicationSnapshot &s, const Derived &d, Screen screen) {
    if (!d.adapter_linked) return ExceptionState::NoAdapter;
    if (d.ecu_stale) return ExceptionState::EcuStale;
    if (d.engine == EngineState::Stopped) return ExceptionState::EngineOff;
    const auto &t = s.telemetry;
    const auto &oil = t[static_cast<unsigned>(Metric::Oil)];
    const auto &intake = t[static_cast<unsigned>(Metric::Intake)];
    const auto &volts = t[static_cast<unsigned>(Metric::Voltage)];
    bool unsupported = false;
    switch (screen) {
    case Screen::Oil:
        unsupported = detail::unsupported(oil) || detail::unsupported(intake) || detail::unsupported(volts);
        break;
    case Screen::Hybrid:
        unsupported = detail::unsupported(oil) || detail::unsupported(volts);
        break;
    case Screen::Engine:
        unsupported = detail::unsupported(s.obd.at(ParamSlotId::EngineLoad)) ||
                      detail::unsupported(s.obd.at(ParamSlotId::ThrottlePosition)) ||
                      detail::unsupported(s.obd.at(ParamSlotId::ManifoldPressure));
        break;
    case Screen::FuelIgnition:
        unsupported = detail::unsupported(s.obd.at(ParamSlotId::IgnitionAdvance)) ||
                      detail::unsupported(s.obd.at(ParamSlotId::ShortTermFuelTrim)) ||
                      detail::unsupported(s.obd.at(ParamSlotId::LongTermFuelTrim));
        break;
    case Screen::Navigation:
    case Screen::Codes:
        break;
    }
    if (unsupported) return ExceptionState::Unsupported;
    if (d.oil == OilClass::Hot && !shows_oil(screen) && screen != Screen::Codes) return ExceptionState::OilHotChip;
    return ExceptionState::None;
}

// What the Codes screen and the count pill may show.
//   codes_known   the codes can be trusted: the screen may list them, or say that there are none.
//   show_dash     the Codes screen shows a dash. Never "none", because an unknown count is not zero.
//   pill_visible  the count pill appears in the footer of the OTHER screens: codes present AND known AND the
//                 current mode is not Codes (the pill is hidden on the Codes screen itself).
//   count         the total to show in the pill; zero when it is not known.
struct CodesDisplay {
    bool codes_known = false;
    bool show_dash = true;
    bool pill_visible = false;
    unsigned count = 0;
};

inline CodesDisplay codes_display(const ApplicationSnapshot &s, const Derived &d, Mode mode) {
    CodesDisplay c;
    c.codes_known = d.codes_known;
    c.show_dash = !d.codes_known;
    const bool present = d.codes_known && d.codes_status == CodesStatus::Present;
    c.pill_visible = present && mode != Mode::Codes;
    c.count = present ? s.obd.codes.total : 0;
    return c;
}
} // namespace mfd::hmi
