#include "gen3_face.hpp"
#ifdef MFD_POD_LISTEN
#include "pod_nav.hpp"
#endif
#include "gen3_clock.hpp"
#include "mfd/bike_status.hpp"
#include "mfd/gen2_format.hpp"
#include "mfd/gen3.hpp"
#include "mfd/gen3_retained.hpp"
#include "mfd/gen3_route.hpp"
#include "mfd/gen3_speed_update.hpp"
#include "mfd/gen3_text.hpp"
#include "mfd/phone_alert.hpp"  // header only: the AlertView type is in the signatures below even when alerts are off
#include "mfd/pod_navigation.hpp"
#include "mfd/radar_state.hpp"
#include "mfd/hmi.hpp"
#include "lvgl.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

LV_FONT_DECLARE(gen3_l14);
LV_FONT_DECLARE(gen3_l16);  // the missed-call badge count (digits and "+")
LV_FONT_DECLARE(gen3_l19);
LV_FONT_DECLARE(gen3_l22);  // the radar's status line: printable ASCII (the maintenance screen's size)
LV_FONT_DECLARE(gen3_l23);
LV_FONT_DECLARE(gen3_l28);  // phone alert sender names: printable ASCII, no custom glyph set needed
LV_FONT_DECLARE(gen3_l30);
LV_FONT_DECLARE(gen3_l32);
LV_FONT_DECLARE(gen3_l42);
LV_FONT_DECLARE(gen3_l44);
LV_FONT_DECLARE(gen3_l56);
LV_FONT_DECLARE(gen3_l64);
LV_FONT_DECLARE(gen3_l76);
LV_FONT_DECLARE(gen3_o23);
LV_FONT_DECLARE(gen3_o40);
LV_FONT_DECLARE(gen3_o121);
extern "C" {
extern const lv_img_dsc_t gen3_icon_oil, gen3_icon_air, gen3_icon_battery, gen3_icon_clock, gen3_icon_ecu, gen3_icon_flag,
    gen3_icon_call, gen3_icon_lowbat, gen3_icon_nodata, gen3_icon_phoneoff, gen3_icon_phoneoff_big, gen3_icon_oil_small,
    gen3_icon_battery_small, gen3_icon_engine, gen3_icon_engine_small;
#ifdef MFD_PHONE_ALERTS
extern const lv_img_dsc_t gen3_icon_call_handset_l, gen3_icon_call_handset_s, gen3_icon_call_handset_nav,
    gen3_icon_call_handset_hyb;
// Official WhatsApp logo (Stage 4; see NOTICE): alpha masks drawn in the logo's own colour, not the palette's.
extern const lv_img_dsc_t gen3_icon_logo_whatsapp_s, gen3_icon_logo_whatsapp_m, gen3_icon_logo_whatsapp_l;
extern const uint32_t gen3_icon_logo_whatsapp_rgb;
// iMessage and Teams icons (Flaticon, see NOTICE): several colours, so 8-bit indexed images drawn as they are.
extern const lv_img_dsc_t gen3_icon_logo_imessage_s, gen3_icon_logo_imessage_m, gen3_icon_logo_imessage_l,
    gen3_icon_logo_teams_s, gen3_icon_logo_teams_m, gen3_icon_logo_teams_l;
#endif
}

namespace {
using namespace mfd;
namespace g3 = mfd::gen3;
#include "maneuvers.inc"
static_assert(sizeof(glyphs) / sizeof(glyphs[0]) == unsigned(last_maneuver) + 1,
              "maneuvers.inc needs one glyph per Maneuver value (navigation.hpp)");
#include "cruise_glyph.inc"

// ---- Palettes: the gen3 record keeps the gen2 tokens, plus the unlit arc and ring tones of the canvas ---------------
struct Palette {
    unsigned ground, primary, secondary, accent, in_range, alert, cold, off, zone, dim;
};
constexpr Palette night{0x000000, 0xEFD2AA, 0xC09C77, 0xE49C62, 0x9CCB7A, 0xFF7A4D, 0x7FB8E6, 0x2A2520, 0x5A2E20, 0x5A5045};
constexpr Palette day{0xF2E8D5, 0x17140F, 0x54483A, 0x8F4308, 0x2F6B1F, 0xB3261E, 0x1F5C99, 0xDDD2BD, 0xE3B9A8, 0xA89C86};

// ---- Layout (panel pixels, from the gen3 canvas artboards; centre 233) --------------------------------------------
constexpr int centre = 233;
constexpr int clock_top = 40, clock_lh = 36;
constexpr int tile_col[2] = {149, 317};       // tile centres: grid x 71..395, two columns, 12 px gap
constexpr int tile_row[2] = {168, 313};       // two rows of 64 px values (owner 2026-12-13)
constexpr int tile_header_dy = -56, tile_header_h = 40, tile_value_dy = -4, tile_value_lh = 68, tile_gap = 8;
constexpr int footer_top = 426, footer_lh = 18;  // below the ECU chip (368-420)
// Speed and RPM mode
constexpr int speed_top = 96, speed_lh = 124, speed_label_top = 222, speed_label_lh = 22;
constexpr int rpm_top = 254, rpm_lh = 44;
constexpr int arc_r_outer = 221, arc_width = 22, arc_segments = 30;
constexpr int meter_pivot_y = 525, meter_r = 149, meter_width = 7;
constexpr double meter_start = 240, meter_end = 300;  // degrees, 0 = 3 o'clock, clockwise (LVGL and SVG agree)
constexpr int volts_top = 322, volts_lh = 24;
// Hybrid (owner, 2026-12-05): the turn row grows into the lower band; the rule, oil and battery and the bottom line
// sit 23 px lower than on the 2026-12-03 canvas (rule 259, headers 276, values 306, bottom line 380).
constexpr int hybrid_turn_mid = 172, hybrid_glyph_max = 170, hybrid_rule_y = 282;
// Bike status (mfd/bike_status.hpp), PROPOSED placement. The warning lamp sits in free space each mode already has,
// so it never covers speed, RPM, the turn, the distance or a tile value:
//   Telemetry   the status row under the tiles, centred (the ECU chip's slot; the chip keeps it while engine data is
//               lost, because it already says the lamp cannot be known). The Tuning page adds the fuel system loop.
//   Speed       left of the averaged voltage, right-aligned to x 192, clear of the meter's scale and its D letter.
//   Navigation  under the bottom line, centred, in the ring's open bottom.
//   Hybrid      on the thin rule above oil and battery, centred, icon only; the rule parts around it.
// The Codes page (a fourth Telemetry page while codes are present) lists up to three codes.
constexpr int status_row_top = 390, status_row_lh = 36, status_stack_dy = 26;
constexpr int ecu_icon_top = status_row_top - 8;
// Page timer (Telemetry, every page): the time left on the page as an arc on the upper half of the rim.
constexpr int rim_r_outer = 229, rim_width = 5, rim_from = 180, rim_to = 360;
constexpr int speed_lamp_right = 192, speed_lamp_top = 320, speed_lamp_lh = 28;
constexpr int nav_lamp_top = 416, nav_lamp_lh = 28;
constexpr int hybrid_lamp_top = hybrid_rule_y - 14, hybrid_lamp_gap = 10;
constexpr int codes_top = 96, codes_pitch = 84, codes_lh = 60, codes_service_dy = 58, codes_service_lh = 22;
constexpr int codes_more_top = 346, codes_more_lh = 26;
constexpr int status_gap = 6;

// ---- State of the face -------------------------------------------------------------------------------------------
std::optional<g3::Navigator> navigator;
g3::RideTimer ride_timer;
g3::VoltageAverage voltage_average;
g3::GuidanceHold guidance_hold;
g3::CruiseGate cruise_gate;                  // road-ahead view while the next turn is far away (gen3.hpp)
g3::RouteSwitch route_switch;                // jump to Navigation on a route start, pull back at each turn (gen3_route.hpp)
bool cruise_held = false;                    // the last live decision, kept for the greyed reconnect screen
std::vector<lv_obj_t *> texts;               // labels of the latest gen3 render, for the layout check
std::array<std::array<lv_point_t, 2>, 48> line_points;  // lv_line keeps a pointer to its points
unsigned lines_used = 0;
#ifdef MFD_PHONE_ALERTS
alerts::AlertModel phone_alert;              // the phone alert on show (mfd/phone_alert.hpp); fed from the LVGL task
unsigned missed_calls = 0;                   // the missed-call count of the ANCS client, set before each render
#endif

#ifdef MFD_GEN3_RETAINED_SCENES
// Retained primitives for Telemetry, Navigation and Hybrid (default-off option MFD_GEN3_RETAINED_SCENES). The faces
// draw the same sequence of primitives each render; gen3_retained.hpp decides per primitive whether the object from
// the last render stays, changes in place or is rebuilt with everything after it. Nothing is invalidated for a
// primitive that did not change. Only a change of mode, Telemetry page or palette cleans the screen.
struct PrimKey {
    enum Kind : std::uint8_t { Text, Icon, Arc, Line, Maneuver } kind = Text;
    std::string s;
    const void *src = nullptr;  // the font or the image
    int v[6] = {0, 0, 0, 0, 0, 0};
    unsigned color = 0;
    bool flag = false;
    bool operator==(const PrimKey &o) const {
        return kind == o.kind && s == o.s && src == o.src && std::equal(v, v + 6, o.v) && color == o.color && flag == o.flag;
    }
    bool updatable(const PrimKey &w) const {
        if (kind != w.kind) return false;
        if (kind == Text) return true;  // text, font, colour and position all change in place
        // An arc keeps its centre, radius, width and start angle; its colour and end angle change in place.
        if (kind == Arc) return src == w.src && std::equal(v, v + 5, w.v) && flag == w.flag;
        return false;
    }
};
g3::RetainedList<PrimKey, lv_obj_t *> scenes;
bool retain_active = false;                  // true while a retained face is being drawn
bool scenes_valid = false;                   // the screen holds exactly the objects in `scenes`
struct SceneId {
    g3::Mode mode = g3::Mode::Telemetry;
    g3::Page page = g3::Page::Health;
    const void *palette = nullptr;
    bool operator==(const SceneId &o) const { return mode == o.mode && page == o.page && palette == o.palette; }
} scene_id;

void drop(const std::vector<lv_obj_t *> &objects) {
    for (auto *o : objects) lv_obj_del(o);
}
#endif

g3::Navigator &nav_at(std::uint64_t now_ms) {
    if (!navigator) navigator.emplace(now_ms);
    return *navigator;
}

// One line of text centred on `x`, its line box starting at `top`.
void place(lv_obj_t *obj, const lv_font_t *font, int x, int top, int lh) {
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x - centre, top + (lh - font->line_height) / 2);
}

lv_obj_t *create_text(const std::string &s, const lv_font_t *font, int x, int top, int lh, unsigned color) {
    auto *obj = lv_label_create(lv_scr_act());
    lv_label_set_text(obj, s.c_str());
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(obj, font, 0);
    place(obj, font, x, top, lh);
    return obj;
}

lv_obj_t *text(const std::string &s, const lv_font_t *font, int x, int top, int lh, unsigned color) {
#ifdef MFD_GEN3_RETAINED_SCENES
    if (retain_active) {
        PrimKey k;
        k.kind = PrimKey::Text, k.s = s, k.src = font, k.v[0] = x, k.v[1] = top, k.v[2] = lh, k.color = color;
        const auto d = scenes.next(k);
        auto *obj = d.handle;
        if (d.step == g3::RetainedStep::Rebuild) {
            drop(d.dropped);
            obj = create_text(s, font, x, top, lh, color);
            scenes.attach(obj);
        } else if (d.step == g3::RetainedStep::Update) {
            const auto &o = d.previous;
            if (o.s != s) lv_label_set_text(obj, s.c_str());
            if (o.src != font) lv_obj_set_style_text_font(obj, font, 0);
            if (o.color != color) lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
            if (o.src != font || o.v[0] != x || o.v[1] != top || o.v[2] != lh) place(obj, font, x, top, lh);
        }
        texts.push_back(obj);
        return obj;
    }
#endif
    auto *obj = create_text(s, font, x, top, lh, color);
    texts.push_back(obj);
    return obj;
}

int text_width(const std::string &s, const lv_font_t *font) {
    lv_point_t size;
    lv_txt_get_size(&size, s.c_str(), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

lv_obj_t *create_icon(const lv_img_dsc_t *src, int left, int top, unsigned color) {
    auto *img = lv_img_create(lv_scr_act());
    lv_img_set_src(img, src);
    // Alpha masks are drawn in the palette colour; a colour image (indexed) is drawn as it is.
    const bool mask = src->header.cf == LV_IMG_CF_ALPHA_4BIT || src->header.cf == LV_IMG_CF_ALPHA_8BIT;
    lv_obj_set_style_img_recolor(img, lv_color_hex(color), 0);
    lv_obj_set_style_img_recolor_opa(img, mask ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_pos(img, left, top);
    return img;
}

lv_obj_t *icon(const lv_img_dsc_t *src, int left, int top, unsigned color) {
#ifdef MFD_GEN3_RETAINED_SCENES
    if (retain_active) {
        PrimKey k;
        k.kind = PrimKey::Icon, k.src = src, k.v[0] = left, k.v[1] = top, k.color = color;
        const auto d = scenes.next(k);
        auto *obj = d.handle;
        if (d.step == g3::RetainedStep::Rebuild) {
            drop(d.dropped);
            obj = create_icon(src, left, top, color);
            scenes.attach(obj);
        }
        return obj;
    }
#endif
    return create_icon(src, left, top, color);
}

// An arc band centred on (cx, cy) between two angles. Only the main part is drawn.
lv_obj_t *create_arc(int cx, int cy, int r_outer, int width, double from, double to, unsigned color) {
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
    return a;
}

void arc(int cx, int cy, int r_outer, int width, double from, double to, unsigned color) {
#ifdef MFD_GEN3_RETAINED_SCENES
    if (retain_active) {
        PrimKey k;
        k.kind = PrimKey::Arc, k.v[0] = cx, k.v[1] = cy, k.v[2] = r_outer, k.v[3] = width, k.v[4] = int(std::lround(from) % 360),
        k.v[5] = int(std::lround(to) % 360), k.color = color;
        const auto d = scenes.next(k);
        if (d.step == g3::RetainedStep::Rebuild) {
            drop(d.dropped);
            scenes.attach(create_arc(cx, cy, r_outer, width, from, to, color));
        } else if (d.step == g3::RetainedStep::Update) {
            if (d.previous.color != color) lv_obj_set_style_arc_color(d.handle, lv_color_hex(color), LV_PART_MAIN);
            if (d.previous.v[5] != k.v[5]) lv_arc_set_bg_angles(d.handle, k.v[4], k.v[5]);
        }
        return;
    }
#endif
    create_arc(cx, cy, r_outer, width, from, to, color);
}

void line(double x1, double y1, double x2, double y2, int width, unsigned color, bool rounded) {
    if (lines_used == line_points.size()) return;
    auto &pts = line_points[lines_used++];
    pts = {lv_point_t{lv_coord_t(std::lround(x1)), lv_coord_t(std::lround(y1))},
           lv_point_t{lv_coord_t(std::lround(x2)), lv_coord_t(std::lround(y2))}};
#ifdef MFD_GEN3_RETAINED_SCENES
    if (retain_active) {
        PrimKey k;
        k.kind = PrimKey::Line, k.v[0] = pts[0].x, k.v[1] = pts[0].y, k.v[2] = pts[1].x, k.v[3] = pts[1].y, k.v[4] = width,
        k.color = color, k.flag = rounded;
        const auto d = scenes.next(k);
        if (d.step == g3::RetainedStep::Rebuild) {
            drop(d.dropped);
            auto *made = lv_line_create(lv_scr_act());
            lv_line_set_points(made, pts.data(), 2);
            lv_obj_set_style_line_width(made, width, 0);
            lv_obj_set_style_line_color(made, lv_color_hex(color), 0);
            lv_obj_set_style_line_rounded(made, rounded, 0);
            scenes.attach(made);
        }
        return;
    }
#endif
    auto *l = lv_line_create(lv_scr_act());
    lv_line_set_points(l, pts.data(), 2);
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(l, rounded, 0);
}

double rad(double deg) { return deg * 3.14159265358979323846 / 180.0; }

// Roundabout icon (owner decision 2026-12-12, "option B, short exit arrows"), drawn from arcs and rounded lines so it is
// sharp at any size (the 120 px masks scaled up to 170 px were jagged). A dim ring with dim stubs at the three compass
// exits, a lit entry stem from the bottom, a lit arc round the ring to the exit, and a SHORT lit arrow leaving at the
// exit's direction. The direction is a guess from the exit number, "until we have proper exit numbering" (owner):
//   counter-clockwise (right-hand traffic, icons 0x31-0x3A): exit 1 right, exit 2 straight up, exit 3 left;
//   clockwise (left-hand traffic, 0x0A-0x13): the mirror image.
// Exit 4 and up, and an exit the app does not number (0), have no guessed direction: the arrow leaves up and away from the
// entry side (up-left, up-right when clockwise), with the arc lit most of the way round. The box is `size` square: the
// arrow tip touches its top edge for exit 2 and its sides for exits 1 and 3; the stem ends on the bottom edge.
struct RoundaboutGeometry {
    double cx, cy, r, tip, angle;  // centre, ring radius, arrow tip radius, exit direction (degrees, 0 = right, 90 = down)
    int width;
};
RoundaboutGeometry roundabout_geometry(Maneuver m, unsigned exit_number, int left, int top, int size) {
    RoundaboutGeometry g;
    g.cx = left + 0.5 * size, g.cy = top + 0.42 * size, g.r = 0.20 * size, g.tip = 0.42 * size;
    g.width = std::max(3, int(std::lround(size * 0.085)));
    double angle;
    switch (exit_number) {
    case 1: angle = 0; break;      // right
    case 2: angle = 270; break;    // straight on
    case 3: angle = 180; break;    // left
    default: angle = 225; break;   // not numbered, or 4 and up: up-left
    }
    if (m == Maneuver::RoundaboutClockwise) angle = std::fmod(540.0 - angle, 360.0);  // mirror about the vertical
    g.angle = angle;
    return g;
}

void roundabout_icon(Maneuver m, unsigned exit_number, int left, int top, int size, unsigned lit, unsigned dim) {
    const auto g = roundabout_geometry(m, exit_number, left, top, size);
    const int w = g.width, wd = std::max(2, int(std::lround(w * 0.6)));
    const bool cw = m == Maneuver::RoundaboutClockwise;
    const int cx = int(std::lround(g.cx)), cy = int(std::lround(g.cy));
    // The unlit ring and the stubs at 3, 12 and 9 o'clock except the exit's.
    arc(cx, cy, int(std::lround(g.r + wd / 2.0)), wd, 0, 180, dim);
    arc(cx, cy, int(std::lround(g.r + wd / 2.0)), wd, 180, 360, dim);
    for (const double a : {0.0, 270.0, 180.0}) {
        if (std::fabs(a - g.angle) < 1) continue;
        const double c = std::cos(rad(a)), sn = std::sin(rad(a));
        line(g.cx + c * (g.r + wd / 2.0), g.cy + sn * (g.r + wd / 2.0), g.cx + c * (g.r + 0.12 * size), g.cy + sn * (g.r + 0.12 * size),
             wd, dim, true);
    }
    // The lit way round: from the entry at the bottom (90 degrees) to the exit, the way the traffic goes.
    if (cw) arc(cx, cy, int(std::lround(g.r + w / 2.0)), w, 90, g.angle, lit);
    else arc(cx, cy, int(std::lround(g.r + w / 2.0)), w, g.angle, 90, lit);
    // The entry stem: 80 % of the length it had (owner, 2026-12-12: it looked too long); the ring, the arrows and the box are unchanged.
    const double stem_top = g.cy + g.r, stem_end = stem_top + 0.8 * (top + size - stem_top);
    line(g.cx, stem_end - w / 2.0, g.cx, stem_top, w, lit, true);  // the entry stem
    // The short exit arrow: shaft from the ring and an open head, like the other glyphs.
    const double c = std::cos(rad(g.angle)), sn = std::sin(rad(g.angle)), reach = g.tip - w / 2.0;
    const double tx = g.cx + c * reach, ty = g.cy + sn * reach, head = 0.15 * size;
    line(g.cx + c * g.r, g.cy + sn * g.r, tx, ty, w, lit, true);
    for (const double turn : {rad(g.angle + 180 - 42), rad(g.angle + 180 + 42)})
        line(tx, ty, tx + std::cos(turn) * head, ty + std::sin(turn) * head, w, lit, true);
}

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
    text(t.value, &gen3_l64, cx, cy + tile_value_dy, tile_value_lh, dash ? p.secondary : t.color);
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

// ---- Bike status ----------------------------------------------------------------------------------------------------
unsigned lamp_colour(const status::LampView &v, const Palette &p) { return v.lamp == status::Lamp::On ? p.alert : p.secondary; }

// The lamp (icon, then the count or a dash) as one group; nothing while the lamp is off. Returns the group's width.
int lamp_width(const status::LampView &v, const lv_img_dsc_t *ic, const lv_font_t *font, bool with_text) {
    if (v.lamp == status::Lamp::Off) return 0;
    const auto t = with_text ? status::lamp_text(v) : std::string();
    return int(ic->header.w) + (t.empty() ? 0 : status_gap + text_width(t, font));
}
void draw_lamp(const status::LampView &v, const lv_img_dsc_t *ic, const lv_font_t *font, bool with_text, int left, int top,
               int lh, const Palette &p) {
    if (v.lamp == status::Lamp::Off) return;
    const unsigned color = lamp_colour(v, p);
    icon(ic, left, top + (lh - int(ic->header.h)) / 2, color);
    const auto t = with_text ? status::lamp_text(v) : std::string();
    if (t.empty()) return;
    const int w = text_width(t, font);
    text(t, font, left + int(ic->header.w) + status_gap + w / 2, top, lh, color);
}

// Telemetry: the row under the tiles. Engine data lost: the ECU chip alone. Otherwise the lamp, and on the Tuning page
// the fuel system loop beside it, centred as one group.
void draw_status_row(const ApplicationSnapshot &s, const hmi::Derived &d, g3::Page page, const Palette &p) {
    if (g3::engine_data_lost(d)) {
        icon(&gen3_icon_ecu, centre - int(gen3_icon_ecu.header.w) / 2, ecu_icon_top, p.alert);
        return;
    }
    const auto link = status::link_of(d);
    const auto lamp = status::lamp_view(s.obd.monitor, link);
    const int wl = lamp_width(lamp, &gen3_icon_engine, &gen3_l23, true);
    std::string loop;
    unsigned loop_color = p.secondary;
    if (page == g3::Page::Tuning) {
        const auto v = status::loop_view(s.obd.fuel, link);
        loop = status::loop_text(v);
        if (status::loop_fault(v.loop)) loop_color = p.alert;
    }
    const int wt = loop.empty() ? 0 : text_width(loop, &gen3_l19);
    if (wl && wt) {  // lamp and loop text together (Tuning): the text on the status row, the lamp and count centred under it
        text(loop, &gen3_l19, centre, status_row_top, status_row_lh, loop_color);
        draw_lamp(lamp, &gen3_icon_engine, &gen3_l23, true, centre - wl / 2, status_row_top + status_stack_dy, status_row_lh, p);
        return;
    }
    const int w = wl + wt;
    const int left = centre - w / 2;
    draw_lamp(lamp, &gen3_icon_engine, &gen3_l23, true, left, status_row_top, status_row_lh, p);
    if (wt) text(loop, &gen3_l19, left + w - wt / 2, status_row_top, status_row_lh, loop_color);
}

void draw_codes_page(const ApplicationSnapshot &s, const hmi::Derived &d, const Palette &p) {
    const auto page = status::codes_page(s.obd.codes, d.codes_known);
    for (unsigned i = 0; i < page.rows; ++i) {
        const int top = codes_top + int(i) * codes_pitch;
        text(page.code[i], &gen3_l56, centre, top, codes_lh, p.primary);
        text(page.service[i], &gen3_l19, centre, top + codes_service_dy, codes_service_lh, p.secondary);
    }
    if (page.more) text(status::more_text(page.more), &gen3_l23, centre, codes_more_top, codes_more_lh, p.secondary);
}

// The page timer: a track on the upper half of the rim and, on it, the part of the page time still left. `left` is
// 0..1; a negative value (rotation paused by manual paging) draws the track alone. The fill is always drawn, in the
// track colour when there is none, so the face's primitive list keeps its length and only the end angle changes.
void draw_rim_timer(double left, const Palette &p) {
    arc(centre, centre, rim_r_outer, rim_width, rim_from, rim_to, p.off);
    const bool show = left > 0;
    const double sweep = show ? (rim_to - rim_from) * (left > 1 ? 1 : left) : 1;
    arc(centre, centre, rim_r_outer, rim_width, rim_from, rim_from + sweep, show ? p.secondary : p.off);
}

void draw_telemetry(const ApplicationSnapshot &s, const hmi::Derived &d, g3::Page page, double rim_left, const Palette &p) {
    draw_rim_timer(rim_left, p);
    if (page == g3::Page::Codes) {
        draw_codes_page(s, d, p);
        draw_status_row(s, d, page, p);
        return;
    }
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
    case g3::Page::Codes:
        break;  // drawn above
    }
    for (unsigned i = 0; i < tiles.size(); ++i) draw_tile(tiles[i], int(i % 2), int(i / 2), p);
    // One rider-facing state for a lost adapter or a silent ECU (the ECU chip in the alert colour), else the bike status.
    draw_status_row(s, d, page, p);
}

// Speed and RPM, Navigation, Hybrid: the lamp alone in the mode's slot.
void draw_speed_lamp(const status::LampView &v, const Palette &p) {
    const int w = lamp_width(v, &gen3_icon_engine_small, &gen3_l19, true);
    draw_lamp(v, &gen3_icon_engine_small, &gen3_l19, true, speed_lamp_right - w, speed_lamp_top, speed_lamp_lh, p);
}
void draw_nav_lamp(const status::LampView &v, const Palette &p) {
    const int w = lamp_width(v, &gen3_icon_engine_small, &gen3_l23, true);
    draw_lamp(v, &gen3_icon_engine_small, &gen3_l23, true, centre - w / 2, nav_lamp_top, nav_lamp_lh, p);
}
void draw_hybrid_lamp(const status::LampView &v, const Palette &p) {
    const int w = lamp_width(v, &gen3_icon_engine_small, &gen3_l23, false);
    draw_lamp(v, &gen3_icon_engine_small, &gen3_l23, false, centre - w / 2, hybrid_lamp_top, int(gen3_icon_engine_small.header.h), p);
}
status::LampView lamp_of(const ApplicationSnapshot &s, const hmi::Derived &d) {
    return status::lamp_view(s.obd.monitor, status::link_of(d));
}

#ifdef MFD_PHONE_ALERTS
// ---- Phone alerts (docs/research/phone-alerts.md) ----------------------------------------------------------------------
// A message alert shows the app as an icon (STAND-IN drawings until the official logos, Stage 4) and the sender, never the
// text. The sender is printable ASCII (the ANCS client cleans it) in a stock Montserrat, because the gen3 fonts carry only
// the glyphs the face's fixed texts use. It is cut with "..." to the width the circle allows at its height: the label
// box's corners stay inside the radius `r` it is fitted to. "+N MORE" counts earlier messages of the run.
//   Telemetry (and Codes)  full-screen takeover: clock, icon 96, sender 32, "+N MORE".
//   Speed and RPM          the interior inside the RPM ring: icon 96, sender 32, "+N MORE"; the ring, the charge meter, its
//                          needle, the voltage and the warning lamp stay as they are (live).
//   Hybrid                 the lower half under the turn row (rule, lamp, oil and battery tiles and bottom line removed):
//                          icon 64, sender 28, "+N MORE".
//   Navigation             the bottom line only: icon 40 and the sender in one row, "+N MORE" under it; the turn arrow and
//                          the distance stay (a roundabout's "then" hint gives way).
constexpr int alert_margin = 8;  // text stays this far inside the circle it is fitted to
constexpr int alert_telemetry_icon_top = 124, alert_telemetry_sender_top = 244, alert_telemetry_more_top = 296;
constexpr int alert_speed_icon_top = 100, alert_speed_sender_top = 208, alert_speed_more_top = 258;
constexpr int alert_speed_radius = arc_r_outer - arc_width - 6;  // inside the RPM ring
// The warning lamp keeps its place on the rule's row (y 268 to 296), so the stack starts below it.
constexpr int alert_hybrid_icon_top = 302, alert_hybrid_sender_top = 368, alert_hybrid_more_top = 410;
constexpr int alert_nav_row_top = 367, alert_nav_row_top_more = 346, alert_nav_more_top = 388, alert_nav_gap = 10;
constexpr int alert_sender_lh = 40, alert_more_lh = 28;

// The icon of a call in the banner (during a route): the app's own logo or stand-in, or the handset for the phone app and any
// app without an icon of its own. 40 px slot (Navigation) or 64 px slot (Hybrid).
const lv_img_dsc_t *call_banner_icon(alerts::App app, unsigned size) {
    switch (app) {
    case alerts::App::WhatsApp: return size <= 40 ? &gen3_icon_logo_whatsapp_s : &gen3_icon_logo_whatsapp_m;
    case alerts::App::Teams: return size <= 40 ? &gen3_icon_logo_teams_s : &gen3_icon_logo_teams_m;
    default: return size <= 40 ? &gen3_icon_call_handset_nav : &gen3_icon_call_handset_hyb;
    }
}

const lv_img_dsc_t *alert_icon(alerts::App app, unsigned size) {
    const lv_img_dsc_t *const set[3][3] = {
        {&gen3_icon_logo_whatsapp_s, &gen3_icon_logo_whatsapp_m, &gen3_icon_logo_whatsapp_l},
        {&gen3_icon_logo_imessage_s, &gen3_icon_logo_imessage_m, &gen3_icon_logo_imessage_l},
        {&gen3_icon_logo_teams_s, &gen3_icon_logo_teams_m, &gen3_icon_logo_teams_l}};
    const unsigned row = app == alerts::App::WhatsApp ? 0 : app == alerts::App::IMessage ? 1 : 2;
    return set[row][size <= 40 ? 0 : size <= 64 ? 1 : 2];
}

// The WhatsApp logo is a one-colour mask drawn in its own colour; the other icons are colour images, so the colour is unused.
unsigned alert_icon_colour(alerts::App app, const Palette &p) {
    return app == alerts::App::WhatsApp ? unsigned(gen3_icon_logo_whatsapp_rgb) : unsigned(p.accent);
}

std::string alert_sender_text(const alerts::AlertView &a) {
    if (a.kind == alerts::Kind::Call) return std::string(a.sender);  // a call with no name shows the icon alone
    return a.sender.empty() ? std::string("New message") : std::string(a.sender);  // a name that cleaned to nothing
}

// The widest centred text, at most `cap`, whose label box (height of `font`, in a line box starting at `top`) keeps its
// corners inside the circle of radius `r`, less the margin.
int alert_fit_width(const lv_font_t *font, int top, int lh, int r, int cap) {
    const int y0 = top + (lh - int(font->line_height)) / 2, y1 = y0 + int(font->line_height) - 1;
    const int dy = std::max(std::abs(y0 - centre), std::abs(y1 - centre));
    const int room = r * r - dy * dy;
    if (room <= 0) return 0;
    return std::min(cap, 2 * int(std::sqrt(double(room))) - 2 * alert_margin);
}

// `s` cut with "..." until it is at most `max_w` wide; empty when not even "..." fits.
std::string alert_fit_text(const std::string &s, const lv_font_t *font, int max_w) {
    if (text_width(s, font) <= max_w) return s;
    std::string t = s;
    while (!t.empty()) {
        t.pop_back();
        while (!t.empty() && t.back() == ' ') t.pop_back();
        if (text_width(t + "...", font) <= max_w) return t + "...";
    }
    return text_width("...", font) <= max_w ? std::string("...") : std::string();
}

void alert_more(const alerts::AlertView &a, int top, int lh, const Palette &p) {
    if (a.more) text(status::more_text(a.more), &gen3_l23, centre, top, lh, p.secondary);
}

// Icon, sender and count stacked and centred, for the three layouts that have room.
void draw_alert_stack(const alerts::AlertView &a, unsigned icon_size, int icon_top, const lv_font_t *font, int sender_top,
                      int more_top, int radius, int cap, const Palette &p) {
    const lv_img_dsc_t *ic = a.kind == alerts::Kind::Call ? call_banner_icon(a.app, icon_size) : alert_icon(a.app, icon_size);  // a logo may be smaller than its slot: centred in it
    icon(ic, centre - int(ic->header.w) / 2, icon_top + (int(icon_size) - int(ic->header.h)) / 2, alert_icon_colour(a.app, p));
    const auto line = alert_fit_text(alert_sender_text(a), font, alert_fit_width(font, sender_top, alert_sender_lh, radius, cap));
    if (!line.empty()) text(line, font, centre, sender_top, alert_sender_lh, p.primary);
    alert_more(a, more_top, alert_more_lh, p);
}

void draw_alert_takeover(const alerts::AlertView &a, const Palette &p) {
    draw_alert_stack(a, 96, alert_telemetry_icon_top, &gen3_l32, alert_telemetry_sender_top,
                     alert_telemetry_more_top, int(gen2::content_radius), 380, p);
}

void draw_alert_speed(const alerts::AlertView &a, const Palette &p) {
    draw_alert_stack(a, 96, alert_speed_icon_top, &gen3_l32, alert_speed_sender_top, alert_speed_more_top,
                     alert_speed_radius, 360, p);
}

void draw_alert_hybrid(const alerts::AlertView &a, const Palette &p) {
    draw_alert_stack(a, 64, alert_hybrid_icon_top, &gen3_l28, alert_hybrid_sender_top, alert_hybrid_more_top,
                     int(gen2::content_radius), 340, p);
}

// Navigation: icon and sender in the bottom line's place; the count under them.
void draw_alert_nav(const alerts::AlertView &a, const Palette &p) {
    const lv_font_t *font = &gen3_l28;
    const int top = a.more ? alert_nav_row_top_more : alert_nav_row_top;
    const lv_img_dsc_t *ic = a.kind == alerts::Kind::Call ? call_banner_icon(a.app, 40) : alert_icon(a.app, 40);  // a 32 px logo in the 40 px slot
    const int icon_w = int(ic->header.w);
    const auto line = alert_fit_text(alert_sender_text(a), font,
                                     alert_fit_width(font, top, alert_sender_lh, int(gen2::content_radius), 300) - icon_w - alert_nav_gap);
    const int wt = line.empty() ? 0 : text_width(line, font);
    const int w = icon_w + (wt ? alert_nav_gap + wt : 0), left = centre - w / 2;
    icon(ic, left, top + (alert_sender_lh - int(ic->header.h)) / 2, alert_icon_colour(a.app, p));
    if (wt) text(line, font, left + icon_w + alert_nav_gap + wt / 2, top, alert_sender_lh, p.primary);
    alert_more(a, alert_nav_more_top, 26, p);
}


// ---- Incoming call (Stage 2): full screen in every mode ---------------------------------------------------------------
// The icon of the app (the plain handset for the phone app and any app without an icon of its own)
// over the caller's name in Montserrat 32, centred, with the clock and footer as on the takeover. The status row stays
// under it: the warning lamp, or the ECU chip when engine data is lost (extends the owner's lamp decision to calls).
// A name that does not fit one line goes on a second (cut with "..."); no name draws the icon alone.
constexpr int call_icon_top_one = 124, call_name_top_one = 244;    // one line
constexpr int call_icon_top_two = 106, call_name_top_two = 222;    // two lines: the second one 40 px below
constexpr int call_icon_top_none = centre - 48;                    // icon alone
constexpr int call_name_cap = 380;

// The call icon centred in its 96 px slot (a logo may be smaller than the slot).
void call_icon_at(alerts::App app, int slot_top, const Palette &p);
const lv_img_dsc_t *call_icon(alerts::App app) {
    switch (app) {
    case alerts::App::WhatsApp: return &gen3_icon_logo_whatsapp_l;
    case alerts::App::Teams: return &gen3_icon_logo_teams_l;
    default: return &gen3_icon_call_handset_l;
    }
}

// The caller, in at most two lines. The first takes as many words as fit at its height; the rest is cut to the second.
void call_lines(const std::string &name, const lv_font_t *font, int top_one, int top_two, std::string &one, std::string &two) {
    const int radius = int(gen2::content_radius);
    const int w1 = alert_fit_width(font, top_one, alert_sender_lh, radius, call_name_cap);
    one = name;
    two.clear();
    if (text_width(name, font) <= w1) return;
    std::size_t cut = std::string::npos;
    for (std::size_t i = 0; i < name.size(); ++i)
        if (name[i] == ' ' && text_width(name.substr(0, i), font) <= w1) cut = i;
    if (cut == std::string::npos) {  // one word too long for a line: the line is cut, nothing goes below
        one = alert_fit_text(name, font, w1);
        return;
    }
    one = name.substr(0, cut);
    two = alert_fit_text(name.substr(cut + 1), font, alert_fit_width(font, top_two, alert_sender_lh, radius, call_name_cap));
}

void call_icon_at(alerts::App app, int slot_top, const Palette &p) {
    const lv_img_dsc_t *ic = call_icon(app);
    icon(ic, centre - int(ic->header.w) / 2, slot_top + (96 - int(ic->header.h)) / 2, alert_icon_colour(app, p));
}

void draw_alert_call(const alerts::AlertView &a, const Palette &p) {
    const lv_font_t *font = &gen3_l32;
    const std::string name(a.sender);
    if (name.empty()) {
        call_icon_at(a.app, call_icon_top_none, p);
        return;
    }
    std::string one, two;
    call_lines(name, font, call_name_top_one, call_name_top_two, one, two);
    if (two.empty()) {  // one line fits (or the single long word was cut)
        call_icon_at(a.app, call_icon_top_one, p);
        if (!one.empty()) text(one, font, centre, call_name_top_one, alert_sender_lh, p.primary);
        return;
    }
    // Two lines: the first was fitted at the one-line height; redo it at the two-line height.
    call_lines(name, font, call_name_top_two, call_name_top_two + alert_sender_lh, one, two);
    call_icon_at(a.app, call_icon_top_two, p);
    if (!one.empty()) text(one, font, centre, call_name_top_two, alert_sender_lh, p.primary);
    if (!two.empty()) text(two, font, centre, call_name_top_two + alert_sender_lh, alert_sender_lh, p.primary);
}

#endif  // MFD_PHONE_ALERTS

// ---- Speed and RPM mode ------------------------------------------------------------------------------------------
#ifdef MFD_PHONE_ALERTS
// ---- Missed-call badge (docs/research/phone-alerts.md, Stage 3) --------------------------------------------------------
// A small handset and the count, in the accent colour (not the alert red), beside the clock on every screen, in every mode,
// also during a message or call takeover. The place is fixed: just right of the clock, whose width does not change with the
// time (the digits are tabular: 78 px for every HH:MM, measured with the gen3 font), so it does not move with the time or
// the mode. It sits on the clock's baseline and inside the RPM ring (inner radius 199 px), clear of the warning lamp
// (status row, below) and every live value; "9+" is the widest case. No count, no badge. It is not an alert: no timer, and
// the layout of no mode changes for it. The 12-hour clock suffix would not leave room (the product never selects it).
constexpr int badge_clock_w = 78;  // the clock's width, 24-hour HH:MM in gen3_l30
constexpr int badge_icon_size = 18, badge_gap = 2, badge_top = 50, badge_lh = 18;
constexpr int badge_icon_left = centre + badge_clock_w / 2 + 10;

void draw_missed_badge(const Palette &p) {
    const auto badge = alerts::missed_badge(missed_calls);
    if (!badge.shown) return;
    icon(&gen3_icon_call_handset_s, badge_icon_left, badge_top, p.accent);
    const auto font = &gen3_l16;
    const auto count = badge.text();
    const int w = text_width(count, font);
    text(count, font, badge_icon_left + badge_icon_size + badge_gap + w / 2, badge_top, badge_lh, p.accent);
}
#endif  // MFD_PHONE_ALERTS

// The rim ring, the charge meter with its needle and the voltage: live data, drawn with or without an alert on top.
void draw_speed_dials(const ApplicationSnapshot &s, const Palette &p) {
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
}

void draw_speed(const ApplicationSnapshot &s, const Palette &p) {
    draw_speed_dials(s, p);
    const auto &rpm = s.telemetry[unsigned(Metric::Rpm)];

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

#ifdef MFD_GEN3_RETAINED_SPEED
// ---- Speed and RPM mode, retained objects (default-off option MFD_GEN3_RETAINED_SPEED) ---------------------------
// The default path above deletes and recreates every object on each render, which invalidates the whole panel.
// This path builds the scene once and then changes only what differs: label text, the RPM ring segments whose tone
// changed and the charge needle. The ring and the needle are drawn by one transparent panel-sized object each, in
// the same z-order and with the same LVGL arc and line calls the arc and line widgets use, so each change can
// invalidate just its own box (an lv_arc widget would invalidate its whole 442 x 442 square on any colour change).
struct SpeedScene {
    bool built = false;
    const Palette *palette = nullptr;
    bool miles = false;
    uint32_t child_count = 0;
    lv_obj_t *ring = nullptr, *needle = nullptr, *volts = nullptr, *speed = nullptr, *rpm = nullptr, *rpm_unit = nullptr,
             *clock = nullptr, *footer = nullptr, *lamp_label = nullptr;
    int w_rpm_label = 0;
    g3::RpmArc arc;
    bool has_needle = false;
    std::array<lv_point_t, 2> needle_points{};
    std::string volts_text, speed_text, rpm_text, clock_text;
    std::string lamp_key;  // the warning lamp as drawn (state and text); a change rebuilds the scene
    unsigned missed = 0;   // the missed-call count as drawn (live-alerts); a change rebuilds the scene
    lv_obj_t *badge_label = nullptr;
};
SpeedScene scene;

void segment_angles(int i, int &from, int &to) {
    constexpr double step = 270.0 / arc_segments;
    from = int(std::lround(135 + i * step + 1.2)) % 360;
    to = int(std::lround(135 + (i + 1) * step - 1.2)) % 360;
}

lv_area_t to_area(const g3::PixelBox &b) { return lv_area_t{lv_coord_t(b.x1), lv_coord_t(b.y1), lv_coord_t(b.x2), lv_coord_t(b.y2)}; }

void ring_draw(lv_event_t *e) {
    auto *obj = lv_event_get_target(e);
    auto *ctx = lv_event_get_draw_ctx(e);
    lv_draw_arc_dsc_t dsc;
    lv_draw_arc_dsc_init(&dsc);
    lv_obj_init_draw_arc_dsc(obj, LV_PART_MAIN, &dsc);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    const lv_point_t middle{lv_coord_t(coords.x1 + centre), lv_coord_t(coords.y1 + centre)};
    const Palette &p = *scene.palette;
    for (int i = 0; i < arc_segments; ++i) {
        int from, to;
        segment_angles(i, from, to);
        const auto box = g3::sector_box(coords.x1 + centre, coords.y1 + centre, arc_r_outer, arc_width, from, to);
        const lv_area_t area = to_area(box);
        if (!_lv_area_is_on(&area, ctx->clip_area)) continue;  // another part of the ring is being redrawn
        switch (g3::segment_tone(unsigned(i), scene.arc)) {
        case g3::SegmentTone::Lit: dsc.color = lv_color_hex(p.primary); break;
        case g3::SegmentTone::LitZone: dsc.color = lv_color_hex(p.alert); break;
        case g3::SegmentTone::Unlit: dsc.color = lv_color_hex(p.off); break;
        case g3::SegmentTone::UnlitZone: dsc.color = lv_color_hex(p.zone); break;
        }
        lv_draw_arc(ctx, &dsc, &middle, arc_r_outer, uint16_t(from), uint16_t(to));
    }
}

void needle_draw(lv_event_t *e) {
    if (!scene.has_needle) return;
    auto *obj = lv_event_get_target(e);
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    lv_obj_init_draw_line_dsc(obj, LV_PART_MAIN, &dsc);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    const lv_point_t a{lv_coord_t(coords.x1 + scene.needle_points[0].x), lv_coord_t(coords.y1 + scene.needle_points[0].y)};
    const lv_point_t b{lv_coord_t(coords.x1 + scene.needle_points[1].x), lv_coord_t(coords.y1 + scene.needle_points[1].y)};
    lv_draw_line(lv_event_get_draw_ctx(e), &dsc, &a, &b);
}

lv_obj_t *overlay(lv_event_cb_t draw) {
    auto *o = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_size(o, 466, 466);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, nullptr);
    return o;
}

// The needle's tip and pivot in panel pixels for an averaged voltage; false when there is no voltage.
bool needle_points_for(const std::optional<double> &averaged, std::array<lv_point_t, 2> &out) {
    const auto needle = g3::charge_needle(averaged);
    if (!needle) return false;
    const double a = rad(270 + *needle * 30);
    out = {lv_point_t{lv_coord_t(centre), lv_coord_t(meter_pivot_y)},
           lv_point_t{lv_coord_t(std::lround(centre + (meter_r + 12) * std::cos(a))),
                      lv_coord_t(std::lround(meter_pivot_y + (meter_r + 12) * std::sin(a)))}};
    return true;
}

g3::PixelBox needle_box(const std::array<lv_point_t, 2> &pts) {
    constexpr int pad = 6 / 2 + 3;  // half the width, the rounded caps and anti-aliasing
    return {std::min(pts[0].x, pts[1].x) - pad, std::min(pts[0].y, pts[1].y) - pad, std::max(pts[0].x, pts[1].x) + pad,
            std::max(pts[0].y, pts[1].y) + pad};
}

std::string volts_string(const std::optional<double> &averaged) {
    if (!averaged) return gen2::dash;
    char volts[16];
    std::snprintf(volts, sizeof(volts), "%.1f V", *averaged);
    return volts;
}

// Both RPM labels are centred as a pair, so the number's width moves them.
void place_rpm(int w_rpm) {
    const int left = centre - (w_rpm + 8 + scene.w_rpm_label) / 2;
    place(scene.rpm, &gen3_o40, left + w_rpm / 2, rpm_top, rpm_lh);
    place(scene.rpm_unit, &gen3_l19, left + w_rpm + 8 + scene.w_rpm_label / 2, rpm_top + 14, rpm_lh - 14);
}

void collect_texts() {
    texts = {scene.volts, scene.speed, scene.rpm, scene.rpm_unit, scene.clock};
    if (scene.footer) texts.push_back(scene.footer);
    if (scene.lamp_label) texts.push_back(scene.lamp_label);
    if (scene.badge_label) texts.push_back(scene.badge_label);
}

// Build the scene on a cleaned screen, in the z-order of draw_speed().
std::string lamp_key(const status::LampView &v) { return std::string(status::name(v.lamp)) + "|" + status::lamp_text(v); }

void build_speed_scene(const ApplicationSnapshot &s, const status::LampView &lamp, const Palette &p,
                       const Gen3FaceOptions &options) {
    scene = SpeedScene{};
    scene.palette = &p;
    scene.miles = s.preferences.distance == DistanceUnit::Imperial;
    scene.arc = g3::rpm_arc(s.telemetry[unsigned(Metric::Rpm)]);
    scene.ring = overlay(ring_draw);
    lv_obj_set_style_arc_width(scene.ring, arc_width, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(scene.ring, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(scene.ring, false, LV_PART_MAIN);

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
    scene.needle = overlay(needle_draw);
    lv_obj_set_style_line_width(scene.needle, 6, LV_PART_MAIN);
    lv_obj_set_style_line_color(scene.needle, lv_color_hex(p.primary), LV_PART_MAIN);
    lv_obj_set_style_line_rounded(scene.needle, true, LV_PART_MAIN);
    scene.has_needle = needle_points_for(averaged, scene.needle_points);
    scene.volts_text = volts_string(averaged);
    scene.volts = text(scene.volts_text, &gen3_l19, centre, volts_top, volts_lh, p.secondary);

    scene.speed_text = g3::speed_value(s.obd.at(ParamSlotId::VehicleSpeed), s.preferences.distance);
    scene.speed = text(scene.speed_text, &gen3_o121, centre, speed_top, speed_lh, p.primary);
    text(scene.miles ? g3::text::speed_mph : g3::text::speed_kmh, &gen3_l19, centre, speed_label_top, speed_label_lh, p.secondary);
    scene.rpm_text = g3::rpm_value(s.telemetry[unsigned(Metric::Rpm)]);
    scene.w_rpm_label = text_width(g3::text::speed_rpm, &gen3_l19);
    scene.rpm = text(scene.rpm_text, &gen3_o40, centre, rpm_top, rpm_lh, p.primary);
    scene.rpm_unit = text(g3::text::speed_rpm, &gen3_l19, centre, rpm_top + 14, rpm_lh - 14, p.secondary);
    place_rpm(text_width(scene.rpm_text, &gen3_o40));
    scene.clock_text = gen3_clock_text(s);
    scene.clock = text(scene.clock_text, &gen3_l30, centre, clock_top, clock_lh, p.primary);
#ifdef MFD_PHONE_ALERTS
    scene.missed = missed_calls;
    const auto before_badge = texts.size();
    draw_missed_badge(p);
    if (texts.size() > before_badge) scene.badge_label = texts.back();
#endif
    if (options.bench_label) scene.footer = text(options.bench_label, &gen3_l14, centre, footer_top, footer_lh, p.secondary);
    const auto before = texts.size();
    draw_speed_lamp(lamp, p);
    if (texts.size() > before) scene.lamp_label = texts.back();
    scene.lamp_key = lamp_key(lamp);
    scene.child_count = lv_obj_get_child_cnt(lv_scr_act());
    scene.built = true;
    collect_texts();
}

void set_if_changed(lv_obj_t *label, std::string &held, const std::string &next) {
    if (held == next) return;
    held = next;
    lv_label_set_text(label, held.c_str());
}

// Change only what differs from the built scene. False when the scene cannot be reused (not built, other palette or
// units, or the screen's children are not the ones it built): the caller rebuilds.
bool update_speed_scene(const ApplicationSnapshot &s, const status::LampView &lamp, const Palette &p) {
    auto *scr = lv_scr_act();
    if (!scene.built || scene.palette != &p || scene.miles != (s.preferences.distance == DistanceUnit::Imperial) ||
        scene.lamp_key != lamp_key(lamp) ||
#ifdef MFD_PHONE_ALERTS
        scene.missed != missed_calls ||
#endif
        lv_obj_get_child_cnt(scr) != scene.child_count || lv_obj_get_child(scr, 0) != scene.ring)
        return false;
    const auto next = g3::rpm_arc(s.telemetry[unsigned(Metric::Rpm)]);
    for (unsigned i : g3::changed_segments(scene.arc, next, arc_segments)) {
        int from, to;
        segment_angles(int(i), from, to);
        const auto area = to_area(g3::sector_box(centre, centre, arc_r_outer, arc_width, from, to));
        lv_obj_invalidate_area(scene.ring, &area);
    }
    scene.arc = next;

    const auto averaged = voltage_average.value();
    std::array<lv_point_t, 2> pts{};
    const bool has = needle_points_for(averaged, pts);
    const bool moved = has != scene.has_needle || (has && (pts[1].x != scene.needle_points[1].x || pts[1].y != scene.needle_points[1].y));
    if (moved) {
        if (scene.has_needle) {
            const auto old_area = to_area(needle_box(scene.needle_points));
            lv_obj_invalidate_area(scene.needle, &old_area);
        }
        if (has) {
            const auto new_area = to_area(needle_box(pts));
            lv_obj_invalidate_area(scene.needle, &new_area);
        }
        scene.has_needle = has;
        scene.needle_points = pts;
    }
    set_if_changed(scene.volts, scene.volts_text, volts_string(averaged));
    set_if_changed(scene.speed, scene.speed_text, g3::speed_value(s.obd.at(ParamSlotId::VehicleSpeed), s.preferences.distance));
    const auto rpm_text = g3::rpm_value(s.telemetry[unsigned(Metric::Rpm)]);
    if (rpm_text != scene.rpm_text) {
        set_if_changed(scene.rpm, scene.rpm_text, rpm_text);
        place_rpm(text_width(scene.rpm_text, &gen3_o40));
    }
    set_if_changed(scene.clock, scene.clock_text, gen3_clock_text(s));
    collect_texts();
    return true;
}
#endif


// ---- IMU radar (friction circle) ---------------------------------------------------------------------------------
// Mode Radar (owner decision 2026-12-13; mfd/radar_state.hpp has the data, docs/research/mfd-hmi-gen3.md the design). Lean is the
// horizontal axis, acceleration (up) and braking (down) the vertical. The rings are static objects; the envelope and the live
// dot with its trail are two overlay objects drawn by callbacks, so a change redraws only the area it touches. The view comes from
// gen3_face_set_radar() and is applied by gen3_face_radar_tick() as often as the caller likes (the board: every 100 ms while this
// mode shows) and by every render. Ranges, rings and the red threshold are PLACEHOLDERS (mfd::radar::Config). Texts are
// placeholders too (the owner will rework all labels).
// The radar has no clock and uses the edges (owner, 2026-12-14): the rings are centred on the panel with 170 of its 233 px radius; the
// top and bottom numbers sit just outside them and the left and right numbers are turned a quarter turn (reading up on the left, down
// on the right) in a column at the edge, so the rings are limited only by the room the top and bottom numbers need.
constexpr int radar_cx = centre, radar_cy = centre, radar_r = 170;
constexpr int radar_num_lh = 30, radar_num_dy = 5;  // the peak numbers' line height, and the gap from the outer ring (the dot stops at the ring)
constexpr int radar_top_top = radar_cy - radar_r - radar_num_dy - radar_num_lh;  // above the top of the rings
constexpr int radar_bottom_top = radar_cy + radar_r + radar_num_dy;
constexpr int radar_side_dx = radar_r + 30;       // the side numbers' centre, from the middle (their column is 27 px wide, ring edge 63)
constexpr int radar_status_top = radar_cy + 50, radar_status_lh = 22;  // inside the rings, under the middle; drawn under the dot and trail
constexpr int radar_dot_r = 10, radar_trail_w = 6, radar_env_w = 2;

mfd::radar::RadarView radar_view;  // the latest view given by gen3_face_set_radar()
const mfd::radar::Config radar_cfg{};

struct RadarScene {
    bool built = false;
    const Palette *palette = nullptr;
    unsigned missed = 0;
    uint32_t child_count = 0;
    lv_obj_t *first = nullptr, *envelope = nullptr, *live = nullptr, *top = nullptr, *bottom = nullptr, *left = nullptr, *right = nullptr,
             *status = nullptr, *footer = nullptr, *badge_label = nullptr;
    mfd::radar::RadarView drawn;  // what the overlays last drew
    std::string top_text, bottom_text, left_text, right_text, status_text;
    unsigned top_color = 0, bottom_color = 0, left_color = 0, right_color = 0;
    unsigned draws = 0;           // callbacks run (host render counts)
};
RadarScene radar_scene;

struct Px {
    int x, y;
};

// Panel pixel of a position on the friction circle, kept within the outer ring (a dot past the range sits on it, clear of the numbers).
Px radar_px(float lean_deg, float long_g) {
    float x = lean_deg / radar_cfg.lean_full_deg, y = long_g / radar_cfg.accel_full_g;
    const float r = std::sqrt(x * x + y * y);
    if (r > 1.0f) {
        x /= r;
        y /= r;
    }
    return {int(std::lround(radar_cx + x * radar_r)), int(std::lround(radar_cy - y * radar_r))};
}

float radar_fraction(float lean_deg, float long_g) {
    const float x = lean_deg / radar_cfg.lean_full_deg, y = long_g / radar_cfg.accel_full_g;
    return std::sqrt(x * x + y * y);
}

// The envelope's point for a bin: its direction (the bin's middle, clockwise from straight up) and the stored radius. The 36 bins
// are 10 degrees wide, so the sine and cosine of a bin's middle (5, 15 ... 355 degrees) come from nine values (5 to 85 degrees,
// thousandths) by symmetry: no trigonometry in the draw, and no sine or cosine function in the image for it.
Px radar_env_px(unsigned bin, unsigned q) {
    static constexpr int16_t sin5[9] = {87, 259, 423, 574, 707, 819, 906, 966, 996};  // sin(5 + 10 j degrees) * 1000
    static_assert(mfd::radar::envelope_bins == 36, "the sine table is for 10 degree bins");
    const unsigned quadrant = bin / 9, j = bin % 9;
    const int lo = sin5[j], hi = sin5[8 - j];  // sine and cosine of the angle inside its quadrant
    int sine, cosine;                          // thousandths, for the angle measured clockwise from straight up
    switch (quadrant) {
    case 0: sine = lo, cosine = hi; break;
    case 1: sine = hi, cosine = -lo; break;
    case 2: sine = -lo, cosine = -hi; break;
    default: sine = -hi, cosine = lo; break;
    }
    const int r = std::min<int>(q, 255) * radar_r / 255;
    return {radar_cx + (r * sine + (sine < 0 ? -500 : 500)) / 1000, radar_cy - (r * cosine + (cosine < 0 ? -500 : 500)) / 1000};
}

lv_area_t radar_live_box(const mfd::radar::RadarView &v) {
    if (v.state != mfd::radar::ViewState::Ok || !v.dot_valid) return lv_area_t{1, 1, 0, 0};  // empty
    Px d = radar_px(v.lean_deg, v.long_g);
    int x1 = d.x, y1 = d.y, x2 = d.x, y2 = d.y;
    for (unsigned i = 0; i < v.trail_count; ++i) {
        const Px t = radar_px(v.trail[i].lean_cdeg / 100.0f, v.trail[i].long_mg / 1000.0f);
        x1 = std::min(x1, t.x), x2 = std::max(x2, t.x), y1 = std::min(y1, t.y), y2 = std::max(y2, t.y);
    }
    const int pad = radar_dot_r + 3;
    return lv_area_t{lv_coord_t(x1 - pad), lv_coord_t(y1 - pad), lv_coord_t(x2 + pad), lv_coord_t(y2 + pad)};
}

bool radar_box_empty(const lv_area_t &a) { return a.x1 > a.x2 || a.y1 > a.y2; }

void radar_unite(lv_area_t &into, const lv_area_t &a) {
    if (radar_box_empty(a)) return;
    if (radar_box_empty(into)) { into = a; return; }
    into.x1 = std::min(into.x1, a.x1), into.y1 = std::min(into.y1, a.y1), into.x2 = std::max(into.x2, a.x2), into.y2 = std::max(into.y2, a.y2);
}

void radar_env_draw(lv_event_t *e) {
    auto *ctx = lv_event_get_draw_ctx(e);
    ++radar_scene.draws;
    const Palette &p = *radar_scene.palette;
    const auto &env = radar_scene.drawn.envelope;
    lv_draw_line_dsc_t line_dsc;
    lv_draw_line_dsc_init(&line_dsc);
    line_dsc.color = lv_color_hex(p.secondary);
    line_dsc.width = radar_env_w;
    line_dsc.round_start = line_dsc.round_end = 1;
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.bg_color = lv_color_hex(p.secondary);
    dot.radius = LV_RADIUS_CIRCLE;
    for (unsigned b = 0; b < mfd::radar::envelope_bins; ++b) {
        if (!env[b]) continue;
        const Px a = radar_env_px(b, env[b]);
        const unsigned nb = (b + 1) % mfd::radar::envelope_bins;
        if (env[nb]) {
            const Px c = radar_env_px(nb, env[nb]);
            const lv_point_t pa{lv_coord_t(a.x), lv_coord_t(a.y)}, pc{lv_coord_t(c.x), lv_coord_t(c.y)};
            lv_draw_line(ctx, &line_dsc, &pa, &pc);
        }
        const lv_area_t da{lv_coord_t(a.x - 2), lv_coord_t(a.y - 2), lv_coord_t(a.x + 2), lv_coord_t(a.y + 2)};
        lv_draw_rect(ctx, &dot, &da);
    }
}

unsigned radar_dot_color(const mfd::radar::RadarView &v, const Palette &p) {
    return radar_fraction(v.lean_deg, v.long_g) >= radar_cfg.alert_fraction ? p.alert : p.accent;
}

void radar_live_draw(lv_event_t *e) {
    auto *ctx = lv_event_get_draw_ctx(e);
    ++radar_scene.draws;
    const auto &v = radar_scene.drawn;
    if (v.state != mfd::radar::ViewState::Ok || !v.dot_valid) return;
    const Palette &p = *radar_scene.palette;
    lv_draw_line_dsc_t line_dsc;
    lv_draw_line_dsc_init(&line_dsc);
    line_dsc.width = radar_trail_w;
    line_dsc.round_start = line_dsc.round_end = 1;
    // The trail fades from nearly the ground colour to the dot's: each segment's opacity grows with the position in the list.
    Px prev{0, 0};
    for (unsigned i = 0; i <= v.trail_count; ++i) {
        const Px cur = i < v.trail_count ? radar_px(v.trail[i].lean_cdeg / 100.0f, v.trail[i].long_mg / 1000.0f) : radar_px(v.lean_deg, v.long_g);
        if (i) {
            const float age = float(i) / float(v.trail_count + 1);  // 0 oldest .. 1 newest
            line_dsc.opa = lv_opa_t(24 + 200 * age * age);
            line_dsc.color = lv_color_hex(p.accent);
            const lv_point_t a{lv_coord_t(prev.x), lv_coord_t(prev.y)}, b{lv_coord_t(cur.x), lv_coord_t(cur.y)};
            const lv_area_t box{lv_coord_t(std::min(a.x, b.x) - radar_trail_w), lv_coord_t(std::min(a.y, b.y) - radar_trail_w),
                                lv_coord_t(std::max(a.x, b.x) + radar_trail_w), lv_coord_t(std::max(a.y, b.y) + radar_trail_w)};
            if (_lv_area_is_on(&box, ctx->clip_area)) lv_draw_line(ctx, &line_dsc, &a, &b);
        }
        prev = cur;
    }
    const Px d = radar_px(v.lean_deg, v.long_g);
    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.bg_color = lv_color_hex(radar_dot_color(v, p));
    dot.radius = LV_RADIUS_CIRCLE;
    dot.border_color = lv_color_hex(p.ground);
    dot.border_width = 2;
    const lv_area_t da{lv_coord_t(d.x - radar_dot_r), lv_coord_t(d.y - radar_dot_r), lv_coord_t(d.x + radar_dot_r), lv_coord_t(d.y + radar_dot_r)};
    lv_draw_rect(ctx, &dot, &da);
}

std::string radar_g_text(bool have, float g) {
    if (!have) return "--";
    char b[16];
    std::snprintf(b, sizeof b, "%.2fg", double(g));
    return b;
}
std::string radar_deg_text(bool have, float deg) {
    if (!have) return "--";
    char b[16];
    std::snprintf(b, sizeof b, "%.0f\xC2\xB0", double(deg));
    return b;
}
const char *radar_status_for(const mfd::radar::RadarView &v) {
    using mfd::radar::ViewState;
    if (v.state == ViewState::Missing) return "NO IMU";
    if (v.state == ViewState::Stale) return "NO DATA";
    // Uncalibrated says nothing: it is the normal state until `tilt cal` has run (owner, 2026-12-14: it must not take screen space).
    return "";
}

lv_obj_t *radar_overlay(lv_event_cb_t draw) {  // a full-screen object with a draw callback and nothing else
    auto *o = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_size(o, 466, 466);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, nullptr);
    return o;
}

void radar_set_text(lv_obj_t *label, std::string &held, const std::string &next) {
    if (held == next) return;
    held = next;
    lv_label_set_text(label, held.c_str());
}

// A peak number turned a quarter turn, for the side columns. LVGL's own object transform would do it but did not draw text in the
// host renders (a plain object turned fine), so the text is drawn into a small canvas and the canvas pixels are turned into a second
// one, which is the object on the screen. Redone only when the text or its colour changes. Buffers are allocated once, from the LVGL
// heap (PSRAM in the image), and kept: three of 4.9 KB.
constexpr int radar_turn_w = 60, radar_turn_h = 27;  // the text box before the turn; the object on the screen is h wide and w tall
struct TurnBuffers {
    lv_color_t *src = nullptr, *left = nullptr, *right = nullptr;
};
TurnBuffers turn_buffers;

lv_color_t *radar_turn_buffer(lv_color_t *&slot, int w, int h) {
    if (!slot) slot = static_cast<lv_color_t *>(lv_mem_alloc(LV_CANVAS_BUF_SIZE_TRUE_COLOR_ALPHA(w, h)));
    return slot;
}

// Draw `text` turned into `dst` (a canvas of radar_turn_h by radar_turn_w). `clockwise`: reads top to bottom, else bottom to top.
void radar_turn_text(lv_obj_t *dst, const std::string &text, unsigned color, bool clockwise) {
    auto *src_buf = radar_turn_buffer(turn_buffers.src, radar_turn_w, radar_turn_h);
    if (!src_buf) return;
    auto *tmp = lv_canvas_create(lv_scr_act());
    lv_canvas_set_buffer(tmp, src_buf, radar_turn_w, radar_turn_h, LV_IMG_CF_TRUE_COLOR_ALPHA);
    lv_canvas_fill_bg(tmp, lv_color_black(), LV_OPA_TRANSP);
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = &gen3_l28;
    dsc.color = lv_color_hex(color);
    dsc.align = LV_TEXT_ALIGN_CENTER;
    lv_canvas_draw_text(tmp, 0, (radar_turn_h - gen3_l28.line_height) / 2, radar_turn_w, &dsc, text.c_str());
    lv_canvas_fill_bg(dst, lv_color_black(), LV_OPA_TRANSP);
    // The pivot is the middle of the text box; the offsets put the turned image at the top left of the canvas.
    lv_canvas_transform(dst, lv_canvas_get_img(tmp), clockwise ? 900 : 2700, LV_IMG_ZOOM_NONE, clockwise ? -16 : -17, 17,
                        radar_turn_w / 2, radar_turn_h / 2, false);
    lv_obj_del(tmp);
    lv_obj_invalidate(dst);
}

lv_obj_t *radar_side_label(const std::string &s, int middle_x, unsigned color, bool clockwise) {
    auto *buf = radar_turn_buffer(clockwise ? turn_buffers.right : turn_buffers.left, radar_turn_h, radar_turn_w);
    auto *o = lv_canvas_create(lv_scr_act());
    if (buf) lv_canvas_set_buffer(o, buf, radar_turn_h, radar_turn_w, LV_IMG_CF_TRUE_COLOR_ALPHA);
    lv_obj_set_pos(o, middle_x - radar_turn_h / 2, radar_cy - radar_turn_w / 2);
    if (buf) radar_turn_text(o, s, color, clockwise);
    return o;
}

lv_obj_t *radar_ring(int r, int width, unsigned color) {
    auto *o = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_set_size(o, 2 * r, 2 * r);
    lv_obj_set_pos(o, radar_cx - r, radar_cy - r);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(o, width, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    return o;
}

// The four peak numbers, their colours and the status line from a view: the text a view shows, kept apart so the build and the
// update agree.
struct RadarTexts {
    std::string top, bottom, left, right, status;
    unsigned top_color, bottom_color, left_color, right_color;
};
RadarTexts radar_texts(const mfd::radar::RadarView &v, const Palette &p) {
    const bool have = v.state != mfd::radar::ViewState::Missing;
    const auto &k = v.peaks;
    const auto hot = [&](float value, float full) { return value / full >= radar_cfg.alert_fraction ? p.alert : p.primary; };
    return {radar_g_text(have, k.accel_g), radar_g_text(have, k.brake_g), radar_deg_text(have, k.lean_left_deg),
            radar_deg_text(have, k.lean_right_deg), radar_status_for(v),
            hot(k.accel_g, radar_cfg.accel_full_g), hot(k.brake_g, radar_cfg.accel_full_g), hot(k.lean_left_deg, radar_cfg.lean_full_deg),
            hot(k.lean_right_deg, radar_cfg.lean_full_deg)};
}

void radar_collect_texts() {
    texts = {radar_scene.top, radar_scene.bottom, radar_scene.left, radar_scene.right};
    if (radar_scene.status) texts.push_back(radar_scene.status);
    if (radar_scene.footer) texts.push_back(radar_scene.footer);
    if (radar_scene.badge_label) texts.push_back(radar_scene.badge_label);
}

void build_radar_scene(const ApplicationSnapshot &s, const Palette &p, const Gen3FaceOptions &options) {
    radar_scene = RadarScene{};
    radar_scene.palette = &p;
    radar_scene.drawn = radar_view;
    // Static: the rings (outer to inner so the inner ones sit on top), the threshold ring, the two axes.
    radar_scene.first = radar_ring(radar_r, 2, p.dim);
    for (unsigned k = radar_cfg.ring_count - 1; k >= 1; --k) radar_ring(radar_r * int(k) / int(radar_cfg.ring_count), 2, p.off);
    radar_ring(int(std::lround(radar_r * radar_cfg.alert_fraction)), 2, p.zone);
    line(radar_cx - radar_r, radar_cy, radar_cx + radar_r, radar_cy, 2, p.off, false);
    line(radar_cx, radar_cy - radar_r, radar_cx, radar_cy + radar_r, 2, p.off, false);
    const auto t = radar_texts(radar_view, p);
    radar_scene.status_text = t.status;  // the status line goes under the overlays, so the dot and trail draw over it
    radar_scene.status = text(t.status, &gen3_l22, radar_cx, radar_status_top, radar_status_lh, p.dim);
    radar_scene.envelope = radar_overlay(radar_env_draw);
    radar_scene.live = radar_overlay(radar_live_draw);

    radar_scene.top_text = t.top, radar_scene.bottom_text = t.bottom, radar_scene.left_text = t.left, radar_scene.right_text = t.right;
    radar_scene.top_color = t.top_color, radar_scene.bottom_color = t.bottom_color, radar_scene.left_color = t.left_color,
    radar_scene.right_color = t.right_color;
    radar_scene.top = text(t.top, &gen3_l28, radar_cx, radar_top_top, radar_num_lh, t.top_color);
    radar_scene.bottom = text(t.bottom, &gen3_l28, radar_cx, radar_bottom_top, radar_num_lh, t.bottom_color);
    radar_scene.left = radar_side_label(t.left, radar_cx - radar_side_dx, t.left_color, false);
    radar_scene.right = radar_side_label(t.right, radar_cx + radar_side_dx, t.right_color, true);
#ifdef MFD_PHONE_ALERTS
    radar_scene.missed = missed_calls;
    const auto before_badge = texts.size();
    draw_missed_badge(p);
    if (texts.size() > before_badge) radar_scene.badge_label = texts.back();
#endif
    if (options.bench_label) radar_scene.footer = text(options.bench_label, &gen3_l14, centre, footer_top, footer_lh, p.secondary);
    radar_scene.child_count = lv_obj_get_child_cnt(lv_scr_act());
    radar_scene.built = true;
    radar_collect_texts();
}

// Bring the overlays and the numbers up to `radar_view`, invalidating only what changed. False when the scene cannot be reused.
bool radar_apply(const Palette &p) {
    auto *scr = lv_scr_act();
    if (!radar_scene.built || radar_scene.palette != &p || lv_obj_get_child_cnt(scr) != radar_scene.child_count ||
        lv_obj_get_child(scr, 0) != radar_scene.first)
        return false;
    const auto &next = radar_view;
    auto &was = radar_scene.drawn;
    // Live layer: the dot and trail, old and new boxes together.
    const bool live_changed = was.state != next.state || was.dot_valid != next.dot_valid || was.lean_deg != next.lean_deg ||
                              was.long_g != next.long_g || was.trail_count != next.trail_count ||
                              std::memcmp(was.trail.data(), next.trail.data(), sizeof(mfd::radar::Point) * next.trail_count) != 0;
    lv_area_t live_area{1, 1, 0, 0};
    if (live_changed) {
        radar_unite(live_area, radar_live_box(was));
        radar_unite(live_area, radar_live_box(next));
    }
    // Envelope layer: the changed bins with their neighbours.
    lv_area_t env_area{1, 1, 0, 0};
    for (unsigned b = 0; b < mfd::radar::envelope_bins; ++b) {
        if (was.envelope[b] == next.envelope[b]) continue;
        for (int d = -1; d <= 1; ++d) {
            const unsigned k = (b + mfd::radar::envelope_bins + unsigned(d + int(mfd::radar::envelope_bins))) % mfd::radar::envelope_bins;
            const std::uint8_t *const arrays[2] = {was.envelope.data(), next.envelope.data()};
            for (const std::uint8_t *arr : arrays) {
                const Px q = radar_env_px(k, arr[k]);
                radar_unite(env_area, lv_area_t{lv_coord_t(q.x - 4), lv_coord_t(q.y - 4), lv_coord_t(q.x + 4), lv_coord_t(q.y + 4)});
            }
        }
    }
    was = next;
    if (!radar_box_empty(env_area)) lv_obj_invalidate_area(radar_scene.envelope, &env_area);
    if (!radar_box_empty(live_area)) lv_obj_invalidate_area(radar_scene.live, &live_area);
    const auto t = radar_texts(next, p);
    const auto put = [](lv_obj_t *label, std::string &held, const std::string &text_next, unsigned &held_color, unsigned color) {
        if (held != text_next) { held = text_next; lv_label_set_text(label, held.c_str()); }
        if (held_color != color) { held_color = color; lv_obj_set_style_text_color(label, lv_color_hex(color), 0); }
    };
    put(radar_scene.top, radar_scene.top_text, t.top, radar_scene.top_color, t.top_color);
    put(radar_scene.bottom, radar_scene.bottom_text, t.bottom, radar_scene.bottom_color, t.bottom_color);
    if (radar_scene.left_text != t.left || radar_scene.left_color != t.left_color) {  // the turned numbers are canvases: redrawn, not relabelled
        radar_scene.left_text = t.left, radar_scene.left_color = t.left_color;
        radar_turn_text(radar_scene.left, t.left, t.left_color, false);
    }
    if (radar_scene.right_text != t.right || radar_scene.right_color != t.right_color) {
        radar_scene.right_text = t.right, radar_scene.right_color = t.right_color;
        radar_turn_text(radar_scene.right, t.right, t.right_color, true);
    }
    radar_set_text(radar_scene.status, radar_scene.status_text, t.status);
    radar_collect_texts();
    return true;
}

// ---- Navigation and Hybrid ---------------------------------------------------------------------------------------
constexpr std::uint64_t extras_fresh_ms = 5000;     // extras older than this are not used (the app resends ~1.3 s)
constexpr std::uint64_t warning_show_ms = 5000;     // PLACEHOLDER: how long a phone warning takes the bottom line

struct NavExtras {
    bool fresh = false;
    pod::Extras e;
    pod::PhoneWarning warning = pod::PhoneWarning::None;
    bool cruise = false;  // draw the road-ahead glyph, with the turn in the corner slot (g3::CruiseGate)
};

// The extras of the last live guidance frame, kept for the greyed reconnect screen: its "no distance" and units
// must hold for the whole grace (found by the independent check).
std::optional<pod::Extras> held_extras;

#ifdef MFD_MAPNAV
// The K1G source's extras, set by the board's feed before each render (gen3_face_set_k1g). Held as the face's own pod::Extras so the
// layouts below read one type.
[[maybe_unused]] mfd::nav::FaceExtras k1g_extras;

[[maybe_unused]] pod::AppUnit pod_unit(mfd::nav::AppUnit u) {
    switch (u) {
    case mfd::nav::AppUnit::Metres: return pod::AppUnit::Metres;
    case mfd::nav::AppUnit::KmTenths: return pod::AppUnit::KmTenths;
    case mfd::nav::AppUnit::MilesTenths: return pod::AppUnit::MilesTenths;
    case mfd::nav::AppUnit::Feet: return pod::AppUnit::Feet;
    case mfd::nav::AppUnit::Unknown: break;
    }
    return pod::AppUnit::Unknown;
}

[[maybe_unused]] pod::Extras from_k1g(const mfd::nav::FaceExtras &k) {
    pod::Extras e;
    e.then = k.then;
    e.then_exit = k.then_exit;
    e.proximity = k.proximity;
    e.remaining_m = k.remaining_m;
    e.distance_missing = k.distance_missing;
    e.imperial = k.imperial;
    e.distance = pod::AppDistance{k.distance.count, pod_unit(k.distance.unit)};
    e.remaining = pod::AppDistance{k.remaining.count, pod_unit(k.remaining.unit)};
    return e;
}
#endif

NavExtras nav_extras(std::uint64_t now_ms) {
    NavExtras out;
#if defined(MFD_POD_LISTEN)
    // The Royal Enfield app's extras (MFD_POD_LISTEN). The off-board render defines both options and keeps drawing from these.
    const auto x = pod_nav_extras();
    out.fresh = x.valid && now_ms >= x.received_ms && now_ms - x.received_ms < extras_fresh_ms;
    if (out.fresh) out.e = x.extras;
    if (x.warning != pod::PhoneWarning::None && now_ms >= x.warning_ms && now_ms - x.warning_ms < warning_show_ms)
        out.warning = x.warning;
#elif defined(MFD_MAPNAV)
    // The K1G source recomputes its state at every render, so its extras need no age check of their own: they are "fresh" exactly
    // while the source says a step is on show. K1G has no phone-warning records.
    (void)now_ms;
    out.fresh = k1g_extras.fresh;
    if (out.fresh) out.e = from_k1g(k1g_extras);
#else
    (void)now_ms;
#endif
    return out;
}

// The maneuver masks of the earlier faces (120 px, 1 bit), scaled to `size` into one of two buffers per frame.
// `key` identifies the glyph to the retained scene: a Maneuver value, or road_key for the cruise glyph.
constexpr int road_key = 100;
void glyph_icon(int key, const uint8_t *source, int left, int top, unsigned size, unsigned color, unsigned slot) {
    constexpr unsigned source_size = 120, max_size = 172;
    static uint8_t masks[2][max_size * ((max_size + 7) / 8)];
    static lv_img_dsc_t icons[2]{};
    if (size > max_size || slot > 1) return;
#ifdef MFD_GEN3_RETAINED_SCENES
    if (retain_active) {
        PrimKey k;
        k.kind = PrimKey::Maneuver, k.v[0] = key, k.v[1] = left, k.v[2] = top, k.v[3] = int(size), k.v[4] = int(slot),
        k.color = color;
        const auto d = scenes.next(k);
        if (d.step != g3::RetainedStep::Rebuild) return;  // the mask and the image already show this
        drop(d.dropped);
    }
#endif
    auto *mask = masks[slot];
    auto &dsc = icons[slot];
    lv_img_cache_invalidate_src(&dsc);
    const unsigned stride = (size + 7) / 8;
    std::fill_n(mask, size * stride, 0);
    for (unsigned y = 0; y < size; ++y) {
        const auto row = (y * source_size / size) * (source_size / 8);
        for (unsigned x = 0; x < size; ++x) {
            const unsigned sx = x * source_size / size;
            if (source[row + sx / 8] & (0x80 >> (sx % 8))) mask[y * stride + x / 8] |= 0x80 >> (x % 8);
        }
    }
    dsc.header.cf = LV_IMG_CF_ALPHA_1BIT;
    dsc.header.w = dsc.header.h = size;
    dsc.data_size = size * stride;
    dsc.data = mask;
    auto *image = lv_img_create(lv_scr_act());
    lv_img_set_src(image, &dsc);
    lv_obj_set_style_img_recolor(image, lv_color_hex(color), 0);
    lv_obj_set_style_img_recolor_opa(image, LV_OPA_COVER, 0);
    lv_obj_set_pos(image, left, top);
#ifdef MFD_GEN3_RETAINED_SCENES
    if (retain_active) scenes.attach(image);
#endif
}

// A maneuver glyph. A roundabout is drawn by roundabout_icon (arcs and lines, with the exit direction guessed from its
// number; `dim` is its unlit ring); every other maneuver is the 1-bit mask of the earlier faces.
void maneuver_icon(Maneuver maneuver, unsigned exit_number, int left, int top, unsigned size, unsigned color, unsigned dim,
                   unsigned slot) {
    if (is_roundabout(maneuver)) roundabout_icon(maneuver, exit_number, left, top, int(size), color, dim);
    else glyph_icon(int(maneuver), glyphs[unsigned(maneuver)], left, top, size, color, slot);
}

// The cruise glyph (road ahead) always takes the main slot.
void road_icon(int left, int top, unsigned size, unsigned color) { glyph_icon(road_key, road_glyph, left, top, size, color, 0); }

// "400 m" -> {"400", "m"}; the dash stays whole.
std::pair<std::string, std::string> split_distance(const std::string &d) {
    const auto at = d.rfind(' ');
    if (at == std::string::npos) return {d, ""};
    return {d.substr(0, at), d.substr(at + 1)};
}

// Units follow the app when its extras are fresh (owner: the RE app is set to imperial), else the board setting.
DistanceUnit nav_unit(const ApplicationSnapshot &s, const NavExtras &x) {
    return x.fresh ? (x.e.imperial ? DistanceUnit::Imperial : DistanceUnit::Metric) : s.preferences.distance;
}

void ring(unsigned lit, unsigned lit_color, const Palette &p) {
    for (unsigned i = 0; i < 5; ++i)
        arc(centre, centre, arc_r_outer, arc_width, 135 + i * 54 + 2, 135 + (i + 1) * 54 - 2, i < lit ? lit_color : p.off);
}

std::pair<std::string, std::string> nav_distance(const ApplicationSnapshot &s, const NavigationSnapshot &nav, const NavExtras &x) {
    const bool none = (x.fresh && x.e.distance_missing) || !nav.distance_m;
    if (none) return {std::string(gen2::dash), std::string()};
    // Owner decision 2026-12-12: show the unit the app sent (0.4 mi as "0.4 mi", feet as feet), not the board's own
    // conversion of metres. Stale extras keep the board's formatting.
    if (x.fresh) {
        const auto t = pod::app_distance_text(x.e.distance);
        if (!t.empty()) return split_distance(t);
    }
    return split_distance(display_distance(*nav.distance_m, nav_unit(s, x)));
}

std::string exit_text(const NavigationSnapshot &nav) {
    return nav.exit_number ? std::to_string(*nav.exit_number) : std::string(gen2::dash);
}

// The bottom line (owner, 2026-12-06): the route distance remaining at 30 px with an icon before it. The icon is the
// destination flag, or a phone state in its place: a recent phone warning (phone battery low, no mobile data, in the
// alert colour) wins in every state, then the reconnect state. Phone states are icons only, no words; with no
// distance to show the icon stands alone. Phone offline draws nothing here: the screen already shows the large
// crossed-out phone. The line box is centred on the old 30 px line at `top`.
void bottom_line(const ApplicationSnapshot &s, const NavExtras &x, g3::GuidanceView view, int top, const Palette &p) {
    const lv_img_dsc_t *ic = nullptr;
    unsigned color = p.secondary;
    if (x.warning == pod::PhoneWarning::PhoneBatteryLow) {
        ic = &gen3_icon_lowbat;
        color = p.alert;
    } else if (x.warning == pod::PhoneWarning::NoMobileData) {
        ic = &gen3_icon_nodata;
        color = p.alert;
    } else if (view == g3::GuidanceView::Reconnecting) {
        ic = &gen3_icon_phoneoff;
    }
    std::string t;
    if (view == g3::GuidanceView::Live && x.fresh && x.e.remaining_m) {
        t = pod::app_distance_text(x.e.remaining);  // the app's own unit (owner 2026-12-12); empty if unknown
        if (t.empty()) t = display_distance(*x.e.remaining_m, nav_unit(s, x));
        if (!ic) ic = &gen3_icon_flag;
    }
    if (!ic) return;
    constexpr int lh = 36, gap = 9;
    const int line_top = top - (lh - 30) / 2;
    const int wi = int(ic->header.w), wt = t.empty() ? 0 : text_width(t, &gen3_l30);
    const int left = centre - (wi + (wt ? gap + wt : 0)) / 2;
    icon(ic, left, line_top + (lh - int(ic->header.h)) / 2, color);
    if (wt) text(t, &gen3_l30, left + wi + gap + wt / 2, line_top, lh, p.secondary);
}

void then_icon(Maneuver m, unsigned exit_number, int left, int top, unsigned size, unsigned color, unsigned dim) {
    maneuver_icon(m, exit_number, left, top, size, color, dim, 1);
}

// The bottom line, or the phone alert in its place.
void nav_bottom(const ApplicationSnapshot &s, const NavExtras &x, g3::GuidanceView view, int top, const Palette &p,
                const alerts::AlertView *alert) {
#ifdef MFD_PHONE_ALERTS
    if (alert) {
        draw_alert_nav(*alert, p);
        return;
    }
#else
    (void)alert;
#endif
    bottom_line(s, x, view, top, p);
}

void draw_navigation(const ApplicationSnapshot &s, g3::GuidanceView view, const NavExtras &x, const Palette &p,
                     const alerts::AlertView *alert = nullptr) {
    if (view == g3::GuidanceView::Status) {
        ring(0, p.accent, p);
        text(gen2::nav_headline(s.navigation.state), &gen3_l42, centre, 166, 50, p.primary);
        text(gen2::nav_reason(s.navigation.state), &gen3_l23, centre, 226, 30, p.secondary);
        nav_bottom(s, x, view, 372, p, alert);
        return;
    }
    if (view == g3::GuidanceView::Offline) {
        ring(0, p.accent, p);
        icon(&gen3_icon_phoneoff_big, centre - 52, 118, p.secondary);
        text(gen2::dash, &gen3_l76, centre, 246, 84, p.secondary);
        nav_bottom(s, x, view, 372, p, alert);
        return;
    }
    const bool grey = view == g3::GuidanceView::Reconnecting;
    const auto &nav = *guidance_hold.last();
    const unsigned arrow = grey ? p.dim : p.accent, num = grey ? p.dim : p.primary, sub = grey ? p.dim : p.secondary;
    ring(x.fresh ? x.e.proximity : 0, grey ? p.dim : p.accent, p);
    const bool rb = is_roundabout(nav.maneuver) && !x.cruise;
    std::optional<Maneuver> then;
    if (x.fresh && !grey && !x.cruise) then = x.e.then;
    if (x.cruise) {
        // Cruise: the road ahead where the arrow goes, and the coming turn in the corner slot, labelled NEXT.
        road_icon(163, 96, 140, sub);
        then_icon(nav.maneuver, nav.exit_number.value_or(0), 316, 128, 52, arrow, p.off);
        text(g3::text::nav_next, &gen3_l19, 342, 184, 22, sub);
    } else if (rb) {
        maneuver_icon(nav.maneuver, nav.exit_number.value_or(0), 112, 93, 143, arrow, grey ? p.off : p.dim, 0);
        text(exit_text(nav), &gen3_l76, 300, 100, 84, num);
        text(g3::text::nav_exit, &gen3_l19, 300, 186, 22, sub);
    } else {
        maneuver_icon(nav.maneuver, 0, 163, 96, 140, arrow, p.off, 0);
        if (then) {
            then_icon(*then, x.e.then_exit, 316, 128, 52, sub, p.off);
            text(g3::text::nav_then, &gen3_l19, 342, 184, 22, sub);
        }
    }
    const auto d = nav_distance(s, nav, x);
    const int wn = text_width(d.first, &gen3_l76), wu = d.second.empty() ? 0 : text_width(d.second, &gen3_l30);
    const int left = centre - (wn + (wu ? 6 + wu : 0)) / 2;
    text(d.first, &gen3_l76, left + wn / 2, 246, 84, num);
    if (wu) text(d.second, &gen3_l30, left + wn + 6 + wu / 2, 286, 36, sub);
    int bottom_top = 372;
    if (rb && then && !alert) {
        const int wt = text_width(g3::text::nav_then, &gen3_l19);
        const int l = centre - (wt + 9 + 40) / 2;
        text(g3::text::nav_then, &gen3_l19, l + wt / 2, 331, 22, sub);
        then_icon(*then, x.e.then_exit, l + wt + 9, 322, 40, sub, p.off);
        bottom_top = 378;
    }
    nav_bottom(s, x, view, bottom_top, p, alert);
}

void draw_hybrid(const ApplicationSnapshot &s, const hmi::Derived &d, g3::GuidanceView view, const NavExtras &x,
                 const status::LampView &lamp, const Palette &p, const alerts::AlertView *alert = nullptr) {
    // Top: the turn, primary. Hybrid shows other app states by their headline only.
    if (view == g3::GuidanceView::Status) {
        ring(0, p.accent, p);
        text(gen2::nav_headline(s.navigation.state), &gen3_l42, centre, 136, 50, p.primary);
    } else if (view == g3::GuidanceView::Offline) {
        ring(0, p.accent, p);
        icon(&gen3_icon_phoneoff_big, centre - 52 - 60, 108, p.secondary);
        text(gen2::dash, &gen3_l76, centre + 60, 118, 84, p.secondary);
    } else {
        const bool grey = view == g3::GuidanceView::Reconnecting;
        const auto &nav = *guidance_hold.last();
        const unsigned arrow = grey ? p.dim : p.accent, num = grey ? p.dim : p.primary, sub = grey ? p.dim : p.secondary;
        ring(x.fresh ? x.e.proximity : 0, grey ? p.dim : p.accent, p);
        const bool rb = is_roundabout(nav.maneuver) && !x.cruise;
        std::optional<Maneuver> then;
        if (x.fresh && !grey && !x.cruise) then = x.e.then;
        const auto dist = nav_distance(s, nav, x);
        const int w_num = text_width(dist.first, &gen3_l76);
        const int w_unit = dist.second.empty() ? 0 : text_width(dist.second, &gen3_l30);
        const int w_dist = w_num + (w_unit ? 6 + w_unit : 0);
        const int gap = 14, row_max = 360;  // the ring's inner edge is about 398 px wide at the row's centre
        const int mid = hybrid_turn_mid;    // vertical centre of the turn row
        if (rb) {
            // Roundabout (owner decision 2026-12-12): the icon fills the left area from under the clock to just above the
            // rule; the distance sits to its right in a fixed place (it never moves with the exit number); the exit number
            // is in the free pocket left of the entry stem, below the ring, with a small EXIT label. A following maneuver
            // goes to the bottom line. The arrow of exit 1 leaves to the right with `rb_gap` clear of the distance.
            constexpr int rb_top = 86, rb_gap = 22, rb_size_max = 176, rb_size_min = 120;
            const int size = std::max(rb_size_min, std::min(rb_size_max, row_max - rb_gap - w_dist));
            const int left = centre - (size + rb_gap + w_dist) / 2;
            maneuver_icon(nav.maneuver, nav.exit_number.value_or(0), left, rb_top, unsigned(size), arrow, grey ? p.off : p.dim, 0);
            const int dist_left = left + size + rb_gap, row_mid = rb_top + int(std::lround(0.42 * size));  // the ring's centre height
            text(dist.first, &gen3_l76, dist_left + w_num / 2, row_mid - 42, 84, num);
            if (w_unit) text(dist.second, &gen3_l30, dist_left + w_num + 6 + w_unit / 2, row_mid - 2, 36, sub);
            // The pocket: between the proximity arc (inner radius 199 from the centre), the stem and the rule.
            const std::string exit = exit_text(nav);
            const int stem_left = left + size / 2 - std::max(3, int(std::lround(size * 0.085))) / 2;
            const int pocket_left = 46, pocket_right = stem_left - 6, pocket_mid = (pocket_left + pocket_right) / 2;
            const int number_top = rb_top + int(std::lround(0.62 * size)) + 4;  // below the ring's bottom
            text(exit, &gen3_l44, pocket_mid, number_top, 50, num);
            text(g3::text::nav_exit, &gen3_l19, pocket_mid, number_top + 50, 22, sub);
        } else {
            // The glyph (turn arrow, or the road ahead in cruise) takes the row's width; the hint (THEN, or the coming
            // turn labelled NEXT in cruise) stacks under the distance so it does not narrow the glyph.
            std::optional<Maneuver> hint = x.cruise ? std::optional<Maneuver>(nav.maneuver) : then;
            const unsigned a = unsigned(std::max(80, std::min(hybrid_glyph_max, row_max - gap - w_dist)));
            int left = centre - (int(a) + gap + w_dist) / 2;
            if (x.cruise) road_icon(left, mid - int(a) / 2, a, sub);
            else maneuver_icon(nav.maneuver, 0, left, mid - int(a) / 2, a, arrow, p.off, 0);
            left += int(a) + gap;
            const int num_top = mid - (hint ? 70 : 42);
            text(dist.first, &gen3_l76, left + w_num / 2, num_top, 84, num);
            if (w_unit) text(dist.second, &gen3_l30, left + w_num + 6 + w_unit / 2, num_top + 40, 36, sub);
            if (hint) {
                const char *label = x.cruise ? g3::text::nav_next : g3::text::nav_then;
                const int wl = text_width(label, &gen3_l19), w_hint = 40 + 8 + wl;
                const int hint_left = left + (w_dist - w_hint) / 2;
                then_icon(*hint, x.cruise ? nav.exit_number.value_or(0) : x.e.then_exit, hint_left, mid + 26, 40, x.cruise ? arrow : sub, p.off);
                text(label, &gen3_l19, hint_left + 48 + wl / 2, mid + 35, 22, sub);
            }
        }
    }
#ifdef MFD_PHONE_ALERTS
    if (alert) {  // a phone alert covers the lower half (rule, oil and battery, bottom line); the warning lamp stays
        draw_hybrid_lamp(lamp, p);
        draw_alert_hybrid(*alert, p);
        return;
    }
#else
    (void)alert;
#endif
    // A thin rule, then oil and battery, secondary; moved down into the lower band (owner, 2026-12-05).
    // The warning lamp sits on the rule, which parts around it (bike status).
    if (lamp.lamp == status::Lamp::Off) {
        line(93, hybrid_rule_y, 373, hybrid_rule_y, 2, p.off, false);
    } else {
        const int half = int(gen3_icon_engine_small.header.w) / 2 + hybrid_lamp_gap;
        line(93, hybrid_rule_y, centre - half, hybrid_rule_y, 2, p.off, false);
        line(centre + half, hybrid_rule_y, 373, hybrid_rule_y, 2, p.off, false);
        draw_hybrid_lamp(lamp, p);
    }
    const auto unit = s.preferences.temperature;
    const auto &t = s.telemetry;
    const std::array<Tile, 2> tiles = {
        Tile{&gen3_icon_oil_small, temperature_header(unit), g3::temperature_value(t[unsigned(Metric::Oil)], unit), oil_colour(d.oil, p)},
        Tile{&gen3_icon_battery_small, g3::text::unit_v, g3::battery_value(t[unsigned(Metric::Voltage)]), battery_colour(d.battery, p)}};
    for (unsigned i = 0; i < 2; ++i) {
        const int cx = 171 + int(i) * 124, header_top = hybrid_rule_y + 17;
        const int w_text = text_width(tiles[i].header, &gen3_l19), w = 28 + 6 + w_text, left = cx - w / 2;
        icon(tiles[i].icon, left, header_top, p.secondary);
        text(tiles[i].header, &gen3_l19, left + 28 + 6 + w_text / 2, header_top, 28, p.secondary);
        const bool dash = tiles[i].value == gen2::dash;
        text(tiles[i].value, &gen3_l44, cx, hybrid_rule_y + 47, 50, dash ? p.secondary : tiles[i].color);
    }
    // Bottom line; at a roundabout with a following maneuver, the "then" hint takes it (owner-reviewed canvas).
    const bool rb_then = view == g3::GuidanceView::Live && guidance_hold.last() && !x.cruise &&
                         is_roundabout(guidance_hold.last()->maneuver) && x.fresh && x.e.then &&
                         x.warning == pod::PhoneWarning::None;
    const int bottom_top = hybrid_rule_y + 121;
    if (rb_then) {
        const int wt = text_width(g3::text::nav_then, &gen3_l19);
        const int left = centre - (wt + 9 + 34) / 2;
        text(g3::text::nav_then, &gen3_l19, left + wt / 2, bottom_top + 6, 22, p.secondary);
        then_icon(*x.e.then, x.e.then_exit, left + wt + 9, bottom_top, 34, p.secondary, p.off);
    } else {
        bottom_line(s, x, view, bottom_top, p);
    }
}

void draw_footer(const Gen3FaceOptions &options, const Palette &p) {
    if (options.bench_label) text(options.bench_label, &gen3_l14, centre, footer_top, footer_lh, p.secondary);
}

// The share of the page time left, in whole seconds so the arc changes once a second (each change repaints the rim
// object's area); negative while manual paging has paused the rotation.
double rim_left(const g3::Navigator &nav) {
    if (nav.paused()) return -1;
    const auto step = std::uint64_t(1000);
    const auto total = (nav.dwell_ms() + step - 1) / step;
    return double((nav.page_left_ms() + step - 1) / step) / double(total);
}

#ifdef MFD_MAPNAV
// ---- Nav++ (MapNav): the phone's map video (mfd/map_view.hpp) ---------------------------------------------------------
// The picture is an LVGL canvas over the PSRAM buffer the video module fills (nav_video.hpp). The 60 degree rotation is applied by the
// flush to the whole frame, so the canvas needs no rotation of its own. A picture state keeps its objects between renders and the
// tick changes only the canvas; every other state is drawn by the plain path and rebuilt on each render (a few labels).
// The canvas buffer is swapped by pointer to the newest picture; the video module writes only the other buffer, so a repaint in
// flight shows at worst the previous picture (one picture is 250 ms at 4 per second).
Gen3MapView map_view;
bool map_enabled = true;  // Nav++ is in the vertical cycle (gen3_face_enable_map: the off-board render turns it off)

struct MapScene {
    bool built = false;
    const Palette *palette = nullptr;
    mapnav::MapState state = mapnav::MapState::NoPhone;
    uint32_t child_count = 0;
    lv_obj_t *first = nullptr, *canvas = nullptr;
    std::uint32_t serial = 0;  // the picture the canvas shows
};
MapScene map_scene;

// Where the picture sits: centred on the panel. With the fill (nav_video.cpp, map_fill_glass) the picture is a panel x panel square
// made from the centre of the phone's 526 x 300 map and the round glass shows all of it but the corners; without it, a band 304 px
// tall and wider than the panel. Nav++ has no clock (owner, 2026-12-14): the map fills the glass, as Radar has none either.
constexpr int map_stale_top = 392, map_stale_lh = 24;

void map_point_canvas(lv_obj_t *canvas) {
    lv_canvas_set_buffer(canvas, const_cast<std::uint16_t *>(map_view.pixels), map_view.width, map_view.height, LV_IMG_CF_TRUE_COLOR);
    lv_obj_align(canvas, LV_ALIGN_CENTER, 0, 0);
}

void build_map_scene(const ApplicationSnapshot &s, g3::GuidanceView view, const NavExtras &x, const Palette &p,
                     const Gen3FaceOptions &options) {
    auto *scr = lv_scr_act();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(p.ground), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    map_scene = MapScene{};
    map_scene.palette = &p;
    map_scene.state = map_view.state;
    const auto st = map_view.state;
    if (mapnav::shows_picture(st) && map_view.pixels && map_view.width > 0) {
        auto *c = lv_canvas_create(scr);
        lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(c, LV_OBJ_FLAG_GESTURE_BUBBLE);  // the swipe that leaves Nav++ is delivered to the screen
        map_point_canvas(c);
        if (st == mapnav::MapState::Stalled) {  // a held picture is dimmed and marked: it is not the current map
            lv_obj_set_style_img_recolor(c, lv_color_black(), 0);
            lv_obj_set_style_img_recolor_opa(c, LV_OPA_60, 0);
        }
        map_scene.canvas = c;
        map_scene.first = c;
        map_scene.serial = map_view.serial;
        if (st == mapnav::MapState::Stalled) text(mapnav::headline(st), &gen3_l22, centre, map_stale_top, map_stale_lh, p.alert);
    } else if (st == mapnav::MapState::TextArrow && view == g3::GuidanceView::Live && guidance_hold.last()) {
        // No usable picture, a step on show: the arrow and the distance of the Navigation layout, marked.
        draw_navigation(s, view, x, p);
        text(mapnav::headline(st), &gen3_l19, centre, 410, 22, p.secondary);
    } else {
        text(mapnav::headline(st), &gen3_l32, centre, 156, 40, p.primary);
        text(mapnav::subline(st), &gen3_l22, centre, 206, 28, p.secondary);
    }
    draw_footer(options, p);
    map_scene.child_count = lv_obj_get_child_cnt(scr);
    if (!map_scene.first && map_scene.child_count) map_scene.first = lv_obj_get_child(scr, 0);
    map_scene.built = true;
}

// Reuse the picture scene: only the canvas changes. False when the scene must be rebuilt.
bool map_apply(const ApplicationSnapshot &, const Palette &p) {
    auto *scr = lv_scr_act();
    if (!map_scene.built || map_scene.palette != &p || map_scene.state != map_view.state || !map_scene.canvas ||
        !mapnav::shows_picture(map_view.state) || lv_obj_get_child_cnt(scr) != map_scene.child_count ||
        lv_obj_get_child(scr, 0) != map_scene.first)
        return false;
    if (map_view.serial != map_scene.serial && map_view.pixels) {
        map_scene.serial = map_view.serial;
        map_point_canvas(map_scene.canvas);
        lv_obj_invalidate(map_scene.canvas);
    }
    return true;
}
#endif

} // namespace

void gen3_face_render(const ApplicationSnapshot &s, std::uint64_t now_ms, const Gen3FaceOptions &options) {
    const auto d = hmi::derive(s);
    const auto lamp = lamp_of(s, d);
    ride_timer.update(s.engine, now_ms);
    voltage_average.update(s.telemetry[unsigned(Metric::Voltage)], now_ms);
    auto &nav = nav_at(now_ms);
    auto conditions = g3::mode_conditions(d);
#ifdef MFD_MAPNAV
    conditions.map_nav = map_enabled;  // the image carries Nav++: it joins the vertical cycle after Navigation
#endif
    nav.set_conditions(conditions, now_ms);
    texts.clear();
    lines_used = 0;

    const auto view = guidance_hold.update(s.navigation, now_ms);
    auto extras = nav_extras(now_ms);
    if (view == g3::GuidanceView::Live && extras.fresh) held_extras = extras.e;
    else if (view != g3::GuidanceView::Reconnecting) held_extras.reset();
    if (view == g3::GuidanceView::Reconnecting && held_extras) {
        extras.fresh = true;
        extras.e = *held_extras;
    }
    // Cruise view: decided on live guidance only; the greyed reconnect screen keeps the last decision.
    if (view == g3::GuidanceView::Live && guidance_hold.last()) {
        const auto speed = s.obd.at(ParamSlotId::VehicleSpeed);
        const std::optional<double> kmh = g3::param_available(speed) ? std::optional<double>(*speed.value) : std::nullopt;
        cruise_held = cruise_gate.update(*guidance_hold.last(), extras.fresh && extras.e.distance_missing, kmh);
    } else if (view != g3::GuidanceView::Reconnecting && !route_switch.holds_route(view, s.navigation.state, now_ms)) {
        cruise_gate.reset();  // a route kept through a short drop or a reroute keeps its step (gen3_route.hpp)
        cruise_held = false;
    }
    extras.cruise = cruise_held;
    // Route start and per-turn pull-back (gen3_route.hpp): decided from the guidance and the cruise gate just updated, and
    // applied before anything is drawn, so the first frame of the new mode is the one the rider sees.
    if (const auto go = route_switch.update(view, s.navigation.state, cruise_gate, nav.mode(), now_ms)) {
        std::printf("ROUTE jump from=%u to=%u step=%u turn_shown=%d t_ms=%llu\n", unsigned(nav.mode()), unsigned(*go),
                    unsigned(cruise_gate.step_serial()), int(cruise_gate.turn_shown()), (unsigned long long)now_ms);
        nav.jump_to(*go, now_ms);
    }
    const Palette &p = gen3_is_day(s) ? day : night;
    if (nav.mode() != g3::Mode::Radar) radar_scene.built = false;  // another mode cleans the screen: the radar's objects are gone
#ifdef MFD_MAPNAV
    if (nav.mode() != g3::Mode::MapNav) map_scene.built = false;  // the same for Nav++'s canvas
#endif

    // A phone alert on show draws the whole screen by the plain path (the retained scenes are dropped and rebuilt when
    // it ends): it changes the layout of every mode, lasts a few seconds and is redrawn once a render.
#ifdef MFD_PHONE_ALERTS
    if (const auto alert = phone_alert.view(now_ms)) {
        const bool call = alert->kind == alerts::Kind::Call;
        radar_scene.built = false;  // the alert is drawn by the plain path on a cleaned screen
#ifdef MFD_MAPNAV
        map_scene.built = false;
#endif
#ifdef MFD_GEN3_RETAINED_SPEED
        scene.built = false;
#endif
#ifdef MFD_GEN3_RETAINED_SCENES
        scenes_valid = false;
#endif
        auto *scr = lv_scr_act();
        lv_obj_clean(scr);
        lv_obj_set_style_bg_color(scr, lv_color_hex(p.ground), 0);
        lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
        // A call during a route is a banner on Navigation and Hybrid once the turn arrow shows (gen3_route.hpp); otherwise it
        // takes the whole screen.
        const bool banner = call && route_switch.call_banner(view, cruise_gate, nav.mode());
        if (call && !banner) {  // a call takes the whole screen in every mode; the status row (lamp or ECU chip) stays under it
            draw_alert_call(*alert, p);
            draw_status_row(s, d, nav.mode() == g3::Mode::Telemetry ? nav.page() : g3::Page::Health, p);
            text(gen3_clock_text(s), &gen3_l30, centre, clock_top, clock_lh, p.primary);
#ifdef MFD_PHONE_ALERTS
            draw_missed_badge(p);
#endif
            draw_footer(options, p);
            return;
        }
        switch (nav.mode()) {
        case g3::Mode::SpeedRpm:
            draw_speed_dials(s, p);
            draw_speed_lamp(lamp, p);
            draw_alert_speed(*alert, p);
            break;
        case g3::Mode::Navigation:
            draw_navigation(s, view, extras, p, &*alert);
            draw_nav_lamp(lamp, p);
            break;
        case g3::Mode::Hybrid: draw_hybrid(s, d, view, extras, lamp, p, &*alert); break;
        case g3::Mode::Telemetry:
        case g3::Mode::Radar:  // the radar has no alert layout of its own: the takeover, as on Telemetry
        case g3::Mode::MapNav:  // so has Nav++: the map is covered for the alert and comes back when it ends
        case g3::Mode::Codes:  // the status row (warning lamp, or the ECU chip) stays under the takeover
            draw_alert_takeover(*alert, p);
            draw_status_row(s, d, nav.mode() == g3::Mode::Telemetry ? nav.page() : g3::Page::Health, p);
            break;
        }
        text(gen3_clock_text(s), &gen3_l30, centre, clock_top, clock_lh, p.primary);
#ifdef MFD_PHONE_ALERTS
        draw_missed_badge(p);
#endif
        draw_footer(options, p);
        return;
    }
#endif

    if (nav.mode() == g3::Mode::Codes) {  // the Codes page of the Telemetry rotation, held as a mode of its own (no page timer)
#ifdef MFD_GEN3_RETAINED_SPEED
        scene.built = false;
#endif
#ifdef MFD_GEN3_RETAINED_SCENES
        scenes_valid = false;
#endif
        auto *scr = lv_scr_act();
        lv_obj_clean(scr);
        lv_obj_set_style_bg_color(scr, lv_color_hex(p.ground), 0);
        lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
        draw_codes_page(s, d, p);
        draw_status_row(s, d, g3::Page::Codes, p);
        text(gen3_clock_text(s), &gen3_l30, centre, clock_top, clock_lh, p.primary);
#ifdef MFD_PHONE_ALERTS
        draw_missed_badge(p);
#endif
        draw_footer(options, p);
        return;
    }

#ifdef MFD_MAPNAV
    if (nav.mode() == g3::Mode::MapNav) {  // Nav++: the canvas is updated in place by gen3_face_map_tick between renders
#ifdef MFD_GEN3_RETAINED_SPEED
        scene.built = false;
#endif
#ifdef MFD_GEN3_RETAINED_SCENES
        scenes_valid = false;
#endif
        if (!map_apply(s, p)) build_map_scene(s, view, extras, p, options);
        return;
    }
#endif

    if (nav.mode() == g3::Mode::Radar) {  // its own scene, updated in place (gen3_face_radar_tick draws between renders)
#ifdef MFD_GEN3_RETAINED_SPEED
        scene.built = false;
#endif
#ifdef MFD_GEN3_RETAINED_SCENES
        scenes_valid = false;
#endif
        if (!radar_apply(p)) {
            auto *scr = lv_scr_act();
            lv_obj_clean(scr);
            lv_obj_set_style_bg_color(scr, lv_color_hex(p.ground), 0);
            lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
            build_radar_scene(s, p, options);
        } else {
#ifdef MFD_PHONE_ALERTS
            if (radar_scene.missed != missed_calls) {  // the badge appears or changes: rebuild
                radar_scene.built = false;
                lv_obj_clean(lv_scr_act());
                lv_obj_set_style_bg_color(lv_scr_act(), lv_color_hex(p.ground), 0);
                lv_obj_set_style_bg_opa(lv_scr_act(), LV_OPA_COVER, 0);
                build_radar_scene(s, p, options);
            }
#endif
        }
        return;
    }

#ifdef MFD_GEN3_RETAINED_SCENES
    if (nav.mode() != g3::Mode::SpeedRpm) {
        auto *screen = lv_scr_act();
        const SceneId id{nav.mode(), nav.mode() == g3::Mode::Telemetry ? nav.page() : g3::Page::Health, &p};
        if (!scenes_valid || !(id == scene_id) || lv_obj_get_child_cnt(screen) != scenes.size() ||
            lv_obj_get_child(screen, 0) != scenes.first()) {
#ifdef MFD_GEN3_RETAINED_SPEED
            scene.built = false;
#endif
            lv_obj_clean(screen);
            lv_obj_set_style_bg_color(screen, lv_color_hex(p.ground), 0);
            lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
            scenes.reset();
            scene_id = id;
            scenes_valid = true;
        }
        retain_active = true;
        scenes.begin();
        if (nav.mode() == g3::Mode::Navigation) { draw_navigation(s, view, extras, p); draw_nav_lamp(lamp, p); }
        else if (nav.mode() == g3::Mode::Hybrid) draw_hybrid(s, d, view, extras, lamp, p);
        else draw_telemetry(s, d, nav.page(), rim_left(nav), p);
        text(gen3_clock_text(s), &gen3_l30, centre, clock_top, clock_lh, p.primary);
#ifdef MFD_PHONE_ALERTS
        draw_missed_badge(p);
#endif
        draw_footer(options, p);
        drop(scenes.finish());
        retain_active = false;
        return;
    }
    scenes_valid = false;
#endif
#ifdef MFD_GEN3_RETAINED_SPEED
    if (nav.mode() == g3::Mode::SpeedRpm && update_speed_scene(s, lamp, p)) return;
    scene.built = false;
#endif
    auto *scr = lv_scr_act();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(p.ground), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    if (nav.mode() == g3::Mode::SpeedRpm) {
#ifdef MFD_GEN3_RETAINED_SPEED
        build_speed_scene(s, lamp, p, options);
        return;  // the scene carries its own clock, footer and lamp
#else
        draw_speed(s, p);
        draw_speed_lamp(lamp, p);
#endif
    } else if (nav.mode() == g3::Mode::Navigation) { draw_navigation(s, view, extras, p); draw_nav_lamp(lamp, p); }
    else if (nav.mode() == g3::Mode::Hybrid) draw_hybrid(s, d, view, extras, lamp, p);
    else draw_telemetry(s, d, nav.page(), rim_left(nav), p);
    text(gen3_clock_text(s), &gen3_l30, centre, clock_top, clock_lh, p.primary);
#ifdef MFD_PHONE_ALERTS
    draw_missed_badge(p);
#endif
    draw_footer(options, p);
}

#ifdef MFD_PHONE_ALERTS
void gen3_face_alert_message(alerts::App app, std::string_view sender, std::uint32_t uid, std::uint64_t now_ms) {
    phone_alert.on_message(app, sender, uid, now_ms);
}

void gen3_face_alert_call(alerts::App app, std::string_view caller, std::uint32_t uid, std::uint64_t now_ms) {
    phone_alert.on_call(app, caller, uid, now_ms);
}

void gen3_face_alert_removed(std::uint32_t uid, std::uint64_t now_ms) { phone_alert.on_removed(uid, now_ms); }

void gen3_face_set_missed(unsigned count) { missed_calls = count; }

void gen3_face_alert_link_lost(std::uint64_t now_ms) { phone_alert.on_link_lost(now_ms); }
#endif

void gen3_face_set_radar(const mfd::radar::RadarView &view) { radar_view = view; }

#ifdef MFD_MAPNAV
void gen3_face_set_k1g(const mfd::nav::FaceExtras &extras) { k1g_extras = extras; }

void gen3_face_set_map(const Gen3MapView &view) { map_view = view; }

void gen3_face_enable_map(bool enabled) { map_enabled = enabled; }

bool gen3_face_alert_on_screen(std::uint64_t now_ms) {
#ifdef MFD_PHONE_ALERTS
    return phone_alert.view(now_ms).has_value();
#else
    (void)now_ms;
    return false;
#endif
}

bool gen3_face_map_tick(std::uint64_t now_ms) {
    (void)now_ms;
    if (!navigator || navigator->mode() != g3::Mode::MapNav) return false;
#ifdef MFD_PHONE_ALERTS
    if (phone_alert.view(now_ms)) return false;  // an alert is on show: the render owns the screen
#endif
    if (!map_scene.built || map_scene.state != map_view.state) return true;  // a new state: a full render redraws it
    if (map_scene.canvas && map_view.pixels && map_view.serial != map_scene.serial) {
        map_scene.serial = map_view.serial;
        map_point_canvas(map_scene.canvas);
        lv_obj_invalidate(map_scene.canvas);
    }
    return false;
}
#endif

bool gen3_face_radar_tick(std::uint64_t now_ms) {
    (void)now_ms;
    if (!navigator || navigator->mode() != g3::Mode::Radar || !radar_scene.built) return false;
#ifdef MFD_PHONE_ALERTS
    if (phone_alert.view(now_ms)) return false;  // an alert is on show: the render owns the screen
#endif
    return radar_apply(*radar_scene.palette);
}

bool gen3_face_swipe(g3::SwipeDirection direction, std::uint64_t now_ms) {
    return nav_at(now_ms).swipe(direction, now_ms);
}

g3::Mode gen3_face_mode() { return navigator ? navigator->mode() : g3::Mode::Telemetry; }

g3::Page gen3_face_page() { return navigator ? navigator->page() : g3::Page::Health; }

#ifdef MFD_HEAP_REFRESH_LOG
// C view for panel.c's refresh log line (MFD_HEAP_REFRESH_LOG, lvgl_psram.c).
extern "C" unsigned mfd_gen3_mode(void) { return static_cast<unsigned>(gen3_face_mode()); }
extern "C" unsigned mfd_gen3_page(void) { return static_cast<unsigned>(gen3_face_page()); }
#endif

unsigned gen3_face_layout_conflicts() {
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
