#include "gen3_face.hpp"
#include "mfd/gen2_format.hpp"
#include "mfd/gen3.hpp"
#include "mfd/gen3_text.hpp"
#include "mfd/hmi.hpp"
#include "lvgl.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

LV_FONT_DECLARE(gen3_l19);
LV_FONT_DECLARE(gen3_l23);
LV_FONT_DECLARE(gen3_l30);
LV_FONT_DECLARE(gen3_l56);
LV_FONT_DECLARE(gen3_o23);
LV_FONT_DECLARE(gen3_o40);
LV_FONT_DECLARE(gen3_o121);
LV_FONT_DECLARE(gen2_14);
extern "C" {
extern const lv_img_dsc_t gen3_icon_oil, gen3_icon_air, gen3_icon_battery, gen3_icon_clock, gen3_icon_ecu;
}

namespace {
using namespace mfd;
namespace g3 = mfd::gen3;

// ---- Palettes: the gen3 record keeps the gen2 tokens, plus the unlit arc and ring tones of the canvas ---------------
struct Palette {
    unsigned ground, primary, secondary, accent, in_range, alert, cold, off, zone;
};
constexpr Palette night{0x000000, 0xEFD2AA, 0xC09C77, 0xE49C62, 0x9CCB7A, 0xFF7A4D, 0x7FB8E6, 0x2A2520, 0x5A2E20};
constexpr Palette day{0xF2E8D5, 0x17140F, 0x54483A, 0x8F4308, 0x2F6B1F, 0xB3261E, 0x1F5C99, 0xDDD2BD, 0xE3B9A8};

// ---- Layout (panel pixels, from the gen3 canvas artboards; centre 233) --------------------------------------------
constexpr int centre = 233;
constexpr int clock_top = 40, clock_lh = 36;
constexpr int tile_col[2] = {149, 317};       // tile centres: grid x 71..395, two columns, 12 px gap
constexpr int tile_row[2] = {165, 306};       // grid y 100..372, two rows, 10 px gap
constexpr int tile_header_dy = -52, tile_header_h = 40, tile_value_dy = -4, tile_value_lh = 60, tile_gap = 8;
constexpr int ecu_icon_top = 368;
constexpr int footer_top = 426, footer_lh = 18;  // below the ECU chip (368-420)
// Speed and RPM mode
constexpr int speed_top = 96, speed_lh = 124, speed_label_top = 222, speed_label_lh = 22;
constexpr int rpm_top = 254, rpm_lh = 44;
constexpr int arc_r_outer = 221, arc_width = 22, arc_segments = 30;
constexpr int meter_pivot_y = 525, meter_r = 149, meter_width = 7;
constexpr double meter_start = 240, meter_end = 300;  // degrees, 0 = 3 o'clock, clockwise (LVGL and SVG agree)
constexpr int volts_top = 322, volts_lh = 24;

// ---- State of the face -------------------------------------------------------------------------------------------
std::optional<g3::Navigator> navigator;
g3::RideTimer ride_timer;
g3::VoltageAverage voltage_average;
std::vector<lv_obj_t *> texts;               // labels of the latest gen3 render, for the layout check
std::array<std::array<lv_point_t, 2>, 16> line_points;  // lv_line keeps a pointer to its points
unsigned lines_used = 0;

g3::Navigator &nav_at(std::uint64_t now_ms) {
    if (!navigator) navigator.emplace(now_ms);
    return *navigator;
}

// One line of text centred on `x`, its line box starting at `top`.
lv_obj_t *text(const std::string &s, const lv_font_t *font, int x, int top, int lh, unsigned color) {
    auto *obj = lv_label_create(lv_scr_act());
    lv_label_set_text(obj, s.c_str());
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x - centre, top + (lh - font->line_height) / 2);
    texts.push_back(obj);
    return obj;
}

int text_width(const std::string &s, const lv_font_t *font) {
    lv_point_t size;
    lv_txt_get_size(&size, s.c_str(), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

lv_obj_t *icon(const lv_img_dsc_t *src, int left, int top, unsigned color) {
    auto *img = lv_img_create(lv_scr_act());
    lv_img_set_src(img, src);
    lv_obj_set_style_img_recolor(img, lv_color_hex(color), 0);
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_pos(img, left, top);
    return img;
}

// An arc band centred on (cx, cy) between two angles. Only the main part is drawn.
void arc(int cx, int cy, int r_outer, int width, double from, double to, unsigned color) {
    auto *a = lv_arc_create(lv_scr_act());
    lv_obj_remove_style_all(a);
    lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(a, 2 * r_outer, 2 * r_outer);
    lv_obj_set_pos(a, cx - r_outer, cy - r_outer);
    lv_arc_set_bg_angles(a, std::lround(from) % 360, std::lround(to) % 360);
    lv_obj_set_style_arc_width(a, width, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
}

void line(double x1, double y1, double x2, double y2, int width, unsigned color, bool rounded) {
    if (lines_used == line_points.size()) return;
    auto &pts = line_points[lines_used++];
    pts = {lv_point_t{lv_coord_t(std::lround(x1)), lv_coord_t(std::lround(y1))},
           lv_point_t{lv_coord_t(std::lround(x2)), lv_coord_t(std::lround(y2))}};
    auto *l = lv_line_create(lv_scr_act());
    lv_line_set_points(l, pts.data(), 2);
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(l, rounded, 0);
}

double rad(double deg) { return deg * 3.14159265358979323846 / 180.0; }

// ---- Telemetry tiles ----------------------------------------------------------------------------------------------
struct Tile {
    const lv_img_dsc_t *icon = nullptr;  // nullptr: header is text only
    const char *header = "";             // unit or abbreviation; may be empty
    std::string value;
    unsigned color;                      // value colour
};

void draw_tile(const Tile &t, int col, int row, const Palette &p) {
    const int cx = tile_col[col], cy = tile_row[row];
    const int header_top = cy + tile_header_dy;
    const std::string header = t.header;
    const int w_text = header.empty() ? 0 : text_width(header, &gen3_l23);
    const int w_icon = t.icon ? int(t.icon->header.w) : 0;
    const int w = w_icon + (w_icon && w_text ? tile_gap : 0) + w_text;
    const int left = cx - w / 2;
    if (t.icon) icon(t.icon, left, header_top, p.secondary);
    if (w_text) text(header, &gen3_l23, left + w - w_text / 2, header_top, tile_header_h, p.secondary);
    const bool dash = t.value == gen2::dash;
    text(t.value, &gen3_l56, cx, cy + tile_value_dy, tile_value_lh, dash ? p.secondary : t.color);
}

unsigned oil_colour(hmi::OilClass c, const Palette &p) {
    switch (c) {
    case hmi::OilClass::Cold: return p.cold;
    case hmi::OilClass::InRange: return p.in_range;
    case hmi::OilClass::Hot: return p.alert;
    case hmi::OilClass::Unavailable: break;
    }
    return p.primary;
}

unsigned battery_colour(hmi::BatteryClass c, const Palette &p) {
    switch (c) {
    case hmi::BatteryClass::InRange: return p.in_range;
    case hmi::BatteryClass::Alert: return p.alert;
    case hmi::BatteryClass::Neutral:
    case hmi::BatteryClass::Unavailable: break;
    }
    return p.primary;
}

const char *temperature_header(TemperatureUnit unit) {
    return unit == TemperatureUnit::Fahrenheit ? g3::text::unit_f : g3::text::unit_c;
}

void draw_telemetry(const ApplicationSnapshot &s, const hmi::Derived &d, g3::Page page, const Palette &p) {
    const auto &t = s.telemetry;
    const auto unit = s.preferences.temperature;
    const auto &o = s.obd;
    std::array<Tile, 4> tiles;
    switch (page) {
    case g3::Page::Health:
        tiles = {Tile{&gen3_icon_oil, temperature_header(unit), g3::temperature_value(t[unsigned(Metric::Oil)], unit), oil_colour(d.oil, p)},
                 Tile{&gen3_icon_air, temperature_header(unit), g3::temperature_value(t[unsigned(Metric::Intake)], unit), p.primary},
                 Tile{&gen3_icon_battery, g3::text::unit_v, g3::battery_value(t[unsigned(Metric::Voltage)]), battery_colour(d.battery, p)},
                 Tile{&gen3_icon_clock, "", g3::ride_time_text(ride_timer.elapsed_ms()), p.primary}};
        break;
    case g3::Page::Riding:
        tiles = {Tile{nullptr, g3::text::head_rpm, g3::rpm_value(t[unsigned(Metric::Rpm)]), p.primary},
                 Tile{nullptr, s.preferences.distance == DistanceUnit::Imperial ? g3::text::head_mph : g3::text::head_kmh,
                      g3::speed_value(o.at(ParamSlotId::VehicleSpeed), s.preferences.distance), p.primary},
                 Tile{nullptr, g3::text::head_load, g3::param_value(o.at(ParamSlotId::EngineLoad), ParamSlotId::EngineLoad), p.primary},
                 Tile{nullptr, g3::text::head_tps, g3::param_value(o.at(ParamSlotId::ThrottlePosition), ParamSlotId::ThrottlePosition), p.primary}};
        break;
    case g3::Page::Tuning:
        tiles = {Tile{nullptr, g3::text::head_map, g3::param_value(o.at(ParamSlotId::ManifoldPressure), ParamSlotId::ManifoldPressure), p.primary},
                 Tile{nullptr, g3::text::head_adv, g3::param_value(o.at(ParamSlotId::IgnitionAdvance), ParamSlotId::IgnitionAdvance), p.primary},
                 Tile{nullptr, g3::text::head_stft1, g3::param_value(o.at(ParamSlotId::ShortTermFuelTrim), ParamSlotId::ShortTermFuelTrim), p.primary},
                 Tile{nullptr, g3::text::head_stft2, g3::param_value(o.at(ParamSlotId::ShortTermFuelTrim2), ParamSlotId::ShortTermFuelTrim2), p.primary}};
        break;
    }
    for (unsigned i = 0; i < tiles.size(); ++i) draw_tile(tiles[i], int(i % 2), int(i / 2), p);
    // One rider-facing state for a lost adapter or a silent ECU: the ECU chip in the alert colour.
    if (g3::engine_data_lost(d))
        icon(&gen3_icon_ecu, centre - int(gen3_icon_ecu.header.w) / 2, ecu_icon_top, p.alert);
}

// ---- Speed and RPM mode ------------------------------------------------------------------------------------------
void draw_speed(const ApplicationSnapshot &s, const Palette &p) {
    const auto &rpm = s.telemetry[unsigned(Metric::Rpm)];
    const auto arc_state = g3::rpm_arc(rpm);
    const double step = 270.0 / arc_segments;
    for (int i = 0; i < arc_segments; ++i) {
        const bool lit = unsigned(i) < arc_state.lit, zone = unsigned(i) >= arc_state.zone_first;
        const unsigned color = lit ? (zone ? p.alert : p.primary) : (zone ? p.zone : p.off);
        arc(centre, centre, arc_r_outer, arc_width, 135 + i * step + 1.2, 135 + (i + 1) * step - 1.2, color);
    }

    // The charge meter: its pivot below the panel edge, so only the scale and the top of the needle show.
    arc(centre, meter_pivot_y, meter_r, meter_width, meter_start, 268.5, p.alert);
    arc(centre, meter_pivot_y, meter_r, meter_width, 271.5, meter_end, p.in_range);
    for (int k = 0; k <= 8; ++k) {
        const double a = rad(meter_start + k * (meter_end - meter_start) / 8);
        const int r2 = meter_r + (k == 4 ? 25 : 19);
        line(centre + (meter_r + 8) * std::cos(a), meter_pivot_y + (meter_r + 8) * std::sin(a), centre + r2 * std::cos(a),
             meter_pivot_y + r2 * std::sin(a), k == 4 ? 4 : 2, k == 4 ? p.primary : p.secondary, false);
    }
    const double d_a = rad(meter_start - 7), c_a = rad(meter_end + 7);
    text(g3::text::meter_d, &gen3_o23, int(std::lround(centre + (meter_r + 16) * std::cos(d_a))),
         int(std::lround(meter_pivot_y + (meter_r + 16) * std::sin(d_a))) - 12, 26, p.alert);
    text(g3::text::meter_c, &gen3_o23, int(std::lround(centre + (meter_r + 16) * std::cos(c_a))),
         int(std::lround(meter_pivot_y + (meter_r + 16) * std::sin(c_a))) - 12, 26, p.in_range);
    const auto averaged = voltage_average.value();
    if (const auto needle = g3::charge_needle(averaged)) {
        const double a = rad(270 + *needle * 30);
        line(centre, meter_pivot_y, centre + (meter_r + 12) * std::cos(a), meter_pivot_y + (meter_r + 12) * std::sin(a), 6,
             p.primary, true);
    }
    char volts[16];
    if (averaged) std::snprintf(volts, sizeof(volts), "%.1f V", *averaged);
    text(averaged ? volts : gen2::dash, &gen3_l19, centre, volts_top, volts_lh, p.secondary);

    // Speed and RPM digits (Orbitron Black, owner 2026-12-03).
    const bool miles = s.preferences.distance == DistanceUnit::Imperial;
    text(g3::speed_value(s.obd.at(ParamSlotId::VehicleSpeed), s.preferences.distance), &gen3_o121, centre, speed_top,
         speed_lh, p.primary);
    text(miles ? g3::text::speed_mph : g3::text::speed_kmh, &gen3_l19, centre, speed_label_top, speed_label_lh, p.secondary);
    const auto rpm_text = g3::rpm_value(rpm);
    const int w_rpm = text_width(rpm_text, &gen3_o40), w_label = text_width(g3::text::speed_rpm, &gen3_l19);
    const int left = centre - (w_rpm + 8 + w_label) / 2;
    text(rpm_text, &gen3_o40, left + w_rpm / 2, rpm_top, rpm_lh, p.primary);
    text(g3::text::speed_rpm, &gen3_l19, left + w_rpm + 8 + w_label / 2, rpm_top + 14, rpm_lh - 14, p.secondary);
}

void draw_footer(const Gen2FaceOptions &options, const Palette &p) {
    if (options.bench_label) text(options.bench_label, &gen2_14, centre, footer_top, footer_lh, p.secondary);
}

hmi::Screen gen2_screen(g3::Mode mode) {
    switch (mode) {
    case g3::Mode::Hybrid: return hmi::Screen::Hybrid;
    case g3::Mode::Navigation: return hmi::Screen::Navigation;
    default: return hmi::Screen::Codes;
    }
}
} // namespace

void gen3_face_render(const ApplicationSnapshot &s, std::uint64_t now_ms, const Gen2FaceOptions &options) {
    const auto d = hmi::derive(s);
    ride_timer.update(s.engine, now_ms);
    voltage_average.update(s.telemetry[unsigned(Metric::Voltage)], now_ms);
    auto &nav = nav_at(now_ms);
    nav.set_conditions(g3::mode_conditions(d), now_ms);
    texts.clear();
    lines_used = 0;

    if (nav.mode() == g3::Mode::Hybrid || nav.mode() == g3::Mode::Navigation || nav.mode() == g3::Mode::Codes) {
        gen2_face_render_screen(s, gen2_screen(nav.mode()),
                                nav.mode() == g3::Mode::Codes ? hmi::Mode::Codes : hmi::Mode::Navigation, options);
        return;
    }

    const Palette &p = gen2_face_is_day(s) ? day : night;
    auto *scr = lv_scr_act();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(p.ground), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    if (nav.mode() == g3::Mode::SpeedRpm) draw_speed(s, p);
    else draw_telemetry(s, d, nav.page(), p);
    text(gen2_face_clock_text(s), &gen3_l30, centre, clock_top, clock_lh, p.primary);
    draw_footer(options, p);
}

bool gen3_face_swipe(g3::SwipeDirection direction, std::uint64_t now_ms) {
    return nav_at(now_ms).swipe(direction, now_ms);
}

g3::Mode gen3_face_mode() { return navigator ? navigator->mode() : g3::Mode::Telemetry; }

unsigned gen3_face_layout_conflicts() {
    if (gen3_face_mode() == g3::Mode::Hybrid || gen3_face_mode() == g3::Mode::Navigation ||
        gen3_face_mode() == g3::Mode::Codes)
        return gen2_face_layout_conflicts();
    lv_obj_update_layout(lv_scr_act());
    unsigned conflicts = 0;
    for (std::size_t i = 0; i < texts.size(); ++i) {
        lv_area_t a;
        lv_obj_get_coords(texts[i], &a);
        if (!gen2::inside_content_circle({a.x1, a.y1, a.x2, a.y2})) ++conflicts;
        for (std::size_t j = i + 1; j < texts.size(); ++j) {
            lv_area_t b;
            lv_obj_get_coords(texts[j], &b);
            conflicts += gen2::overlap({a.x1, a.y1, a.x2, a.y2}, {b.x1, b.y1, b.x2, b.y2});
        }
    }
    return conflicts;
}
