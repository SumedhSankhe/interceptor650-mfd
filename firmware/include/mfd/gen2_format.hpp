#pragma once
// Gen2 face: pure text formatting and layout arithmetic (docs/research/mfd-hmi-gen2.md). No LVGL, no I/O.
//
// Every value is formatted from a reading or parameter that the application already classified. An unavailable
// value is always the dash (U+2014), never zero and never the last value. Units ride with the value, in the
// order the record draws them: "24°C", "13.2V", "58 kPa". The battery carries no tilde (ADR-016, amended).
#include "mfd/display_format.hpp"
#include "mfd/gen2_text.hpp"
#include "mfd/obd_view.hpp"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace mfd::gen2 {

inline constexpr const char *dash = "—";

// "°C" or "°F".
inline const char *temperature_unit(TemperatureUnit unit) { return unit == TemperatureUnit::Fahrenheit ? "°F" : "°C"; }

// Oil hero numeral: the number alone (the label carries the unit), or the dash.
inline std::string oil_value_text(const Reading &oil, TemperatureUnit unit) {
    return display_value(oil, false, unit);
}

// Intake, and the oil value of the Hybrid screen: the number with its unit, or the dash alone.
inline std::string temperature_text(const Reading &reading, TemperatureUnit unit) {
    if (!displayable(reading)) return dash;
    return display_value(reading, false, unit) + temperature_unit(unit);
}

// Battery voltage: the corrected value with one decimal and "V", or the dash.
inline std::string battery_text(const Reading &voltage) {
    if (!displayable(voltage)) return dash;
    return display_value(voltage, true, TemperatureUnit::Celsius) + "V";
}

// A signed trim: U+2212 for negative, "+" for positive, nothing for a value that rounds to zero.
inline std::string signed_percent_text(double value) {
    char digits[32];
    std::snprintf(digits, sizeof(digits), "%.1f", std::fabs(value));
    const std::string number = digits;
    const bool zero = number == "0.0";
    return std::string(zero ? "" : value < 0 ? "−" : "+") + number + "%";
}

// One OBD parameter slot of the list screens: 31.0%, 58 kPa, 28.0°, −1.6%. The dash when it has no value.
inline std::string param_text(const ParamView &view, ParamSlotId slot) {
    if (!view.value || view.quality != Quality::Valid || !std::isfinite(*view.value)) return dash;
    const double value = *view.value;
    char text[48];
    switch (slot) {
    case ParamSlotId::EngineLoad:
    case ParamSlotId::ThrottlePosition:
        std::snprintf(text, sizeof(text), "%.1f%%", value);
        return text;
    case ParamSlotId::ManifoldPressure:
        std::snprintf(text, sizeof(text), "%.0f kPa", value);
        return text;
    case ParamSlotId::IgnitionAdvance:
        std::snprintf(text, sizeof(text), "%.1f°", value);
        return text;
    case ParamSlotId::ShortTermFuelTrim:
    case ParamSlotId::LongTermFuelTrim:
    case ParamSlotId::ShortTermFuelTrim2:
        return signed_percent_text(value);
    case ParamSlotId::VehicleSpeed:
        std::snprintf(text, sizeof(text), "%.0f km/h", value);
        return text;
    }
    return dash;
}

// "OIL HOT 128°C": the filled chip on the screens that do not draw oil.
inline std::string oil_hot_chip_text(const Reading &oil, TemperatureUnit unit) {
    return std::string(text::chip_oil_hot) + ' ' + display_value(oil, false, unit) + temperature_unit(unit);
}

// The count pill: "2 CODES", "1 CODE".
inline std::string codes_pill_text(unsigned count) {
    return std::to_string(count) + ' ' + (count == 1 ? text::pill_one : text::pill_many);
}

// "AND 3 MORE".
inline std::string codes_more_text(unsigned remaining) {
    return std::string(text::codes_more_before) + ' ' + std::to_string(remaining) + ' ' + text::codes_more_after;
}

// How many code rows the Codes screen lists, and how many it counts instead. Three rows fit. With more codes
// than that, two are listed and the rest are counted in a third row. `shown` is the summary's listed entries.
struct CodeRows {
    unsigned listed = 0;     // entries drawn as rows
    unsigned remaining = 0;  // codes counted in "AND N MORE", 0 when no such row is drawn
};
inline CodeRows code_rows(unsigned total, unsigned shown) {
    constexpr unsigned rows = 3;
    CodeRows result;
    if (total <= rows) {
        result.listed = shown < total ? shown : total;
    } else {
        result.listed = rows - 1 < shown ? rows - 1 : shown;
        result.remaining = total - result.listed;
    }
    return result;
}

// "Turn right", or "Roundabout, exit 2".
inline std::string caption_text(Maneuver maneuver, const std::optional<std::uint8_t> &exit_number) {
    std::string caption = maneuver_caption(maneuver);
    if (exit_number) caption += std::string(", ") + text::exit_word + ' ' + std::to_string(*exit_number);
    return caption;
}

// ---- Layout arithmetic -------------------------------------------------------------------------------------
// The record gives the top of a CSS line box and its height, and the drawings place text with Arial-metric
// Liberation Sans: ascent 1854 and descent 434 in 2048 units per em, a content area of 1.117 em centred in the
// line box. css_baseline() is the baseline row that placement produces.
//
// lv_font_conv sizes a font's line box to the ink of the glyphs it carries (line_height rows, of which base_line
// lie below the baseline), not to the font's ascent and descent. LVGL puts the baseline at
// `label y + line_height - base_line`, so label_top() solves that for the y that puts it on the drawing's
// baseline. Both round to the nearest pixel (halves up).
inline constexpr int font_units_per_em = 2048;
inline constexpr int font_ascent_units = 1854;
inline constexpr int font_descent_units = 434;

constexpr int css_baseline(int css_top, int css_line_height, int size_px) {
    // css_top + (line_height - content) / 2 + ascent, in units of 1/4096 px, rounded to a pixel
    const long twice_units = static_cast<long>(css_line_height) * font_units_per_em -
                             static_cast<long>(font_ascent_units + font_descent_units) * size_px +
                             2L * font_ascent_units * size_px;
    const long denominator = 2L * font_units_per_em;
    return css_top + static_cast<int>((twice_units + denominator / 2) / denominator);
}

constexpr int label_top(int css_top, int css_line_height, int size_px, int font_line_height, int font_base_line) {
    return css_baseline(css_top, css_line_height, size_px) - (font_line_height - font_base_line);
}

// The panel is round: meaningful content stays inside this radius of the centre (record, "Layout").
inline constexpr double panel_center = 233.0;
inline constexpr double content_radius = 226.0;

struct Box {
    int x1, y1, x2, y2;  // inclusive pixel corners
};
inline bool inside_content_circle(const Box &box) {
    const int xs[] = {box.x1, box.x2}, ys[] = {box.y1, box.y2};
    for (const int x : xs)
        for (const int y : ys)
            if (std::hypot(x - panel_center, y - panel_center) > content_radius) return false;
    return true;
}
inline bool overlap(const Box &a, const Box &b) {
    return a.x1 <= b.x2 && b.x1 <= a.x2 && a.y1 <= b.y2 && b.y1 <= a.y2;
}
} // namespace mfd::gen2
