#include "gen2_face.hpp"
#ifdef MFD_POD_LISTEN
#include "pod_listen.h"
#endif
#include "mfd/gen2_format.hpp"
#include "mfd/hmi.hpp"
#include "lvgl.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <string>
LV_FONT_DECLARE(gen2_14);
LV_FONT_DECLARE(gen2_16);
LV_FONT_DECLARE(gen2_17);
LV_FONT_DECLARE(gen2_19);
LV_FONT_DECLARE(gen2_21);
LV_FONT_DECLARE(gen2_22);
LV_FONT_DECLARE(gen2_23);
LV_FONT_DECLARE(gen2_24);
LV_FONT_DECLARE(gen2_30);
LV_FONT_DECLARE(gen2_38);
LV_FONT_DECLARE(gen2_42);
LV_FONT_DECLARE(gen2_44);
LV_FONT_DECLARE(gen2_62);
LV_FONT_DECLARE(gen2_76);
LV_FONT_DECLARE(gen2_132);

namespace {
using namespace mfd;
using namespace mfd::gen2;
#include "maneuvers.inc"
static_assert(sizeof(glyphs) / sizeof(glyphs[0]) == unsigned(last_maneuver) + 1,
              "maneuvers.inc needs one glyph per Maneuver value (navigation.hpp)");

// ---- Palettes: the record's Palettes table, Night (reference) and Day on paper ground -------------------------
struct Palette {
    unsigned ground, primary, secondary, accent, in_range, alert, cold, chip_fill, chip_text;
};
constexpr Palette night{0x000000, 0xEFD2AA, 0xC09C77, 0xE49C62, 0x9CCB7A, 0xFF7A4D, 0x7FB8E6, 0xE49C62, 0x000000};
constexpr Palette day{0xF2E8D5, 0x17140F, 0x54483A, 0x8F4308, 0x2F6B1F, 0xB3261E, 0x1F5C99, 0x17140F, 0xF2E8D5};

// ---- Fonts: one embedded font per pixel size --------------------------------------------------------------------
struct Face {
    const lv_font_t *font;
    int size;
};
const Face f14{&gen2_14, 14}, f16{&gen2_16, 16}, f17{&gen2_17, 17}, f19{&gen2_19, 19}, f21{&gen2_21, 21},
    f22{&gen2_22, 22}, f23{&gen2_23, 23}, f24{&gen2_24, 24}, f30{&gen2_30, 30}, f38{&gen2_38, 38},
    f42{&gen2_42, 42}, f44{&gen2_44, 44}, f62{&gen2_62, 62}, f76{&gen2_76, 76}, f132{&gen2_132, 132};

// ---- Layout: the record's Layout table (CSS pixels from the top left; `top` is the top of the line box) ------------
// Line-box heights (`lh`) and the letter spacing come from the reference drawing code (gallery.html).
constexpr int centre = 233;
constexpr int clock_top = 42, clock_lh = 36, clock_spacing = 1;
constexpr int label_top_y = 90, label_lh = 26, label_spacing = 3;
constexpr int hero_top = 112, hero_lh = 144;
constexpr int slot_top = 258, slot_lh = 30, slot_spacing = 2;
constexpr int pair_label_top = 306, pair_label_lh = 22, pair_label_spacing = 2;
constexpr int pair_value_top = 328, pair_value_lh = 48;
constexpr int pair_note_top = 378, pair_note_lh = 20, pair_note_spacing = 1;
constexpr int pair_left_centre = 147, pair_right_centre = 319;  // columns x = 61..233 and 233..405
constexpr int list_row_top = 124, list_row_step = 62, list_label_x = 76, list_value_right = 390;
constexpr int list_label_spacing = 1;
constexpr int list_slot_top = 322, list_chip_top = 320;
constexpr int nav_arrow_top = 84, nav_arrow_size = 130;
constexpr int nav_distance_top = 220, nav_distance_lh = 84, nav_caption_top = 308, nav_caption_lh = 30;
constexpr int nav_slot_top = 354, nav_chip_top = 352;
constexpr int hybrid_arrow_top = 82, hybrid_arrow_size = 92;
constexpr int hybrid_distance_top = 174, hybrid_distance_lh = 70, hybrid_caption_top = 246, hybrid_caption_lh = 26;
constexpr int nav_none_headline_top = 166, nav_none_headline_lh = 50, nav_none_reason_top = 226, nav_none_reason_lh = 30;
constexpr int hybrid_none_headline_top = 136, hybrid_none_headline_lh = 46, hybrid_none_reason_top = 190,
              hybrid_none_reason_lh = 28;
constexpr int chip_height = 34, chip_pad = 18, chip_radius = 8, chip_spacing = 1, chip_text_lh = 32;
constexpr int pill_top = 402, pill_pad = 12, pill_border = 2, pill_radius = 12, pill_lh = 22, pill_spacing = 2;
constexpr int footer_top = 416, footer_top_with_pill = 432, footer_lh = 18, footer_spacing = 2;

// ---- State of the face -------------------------------------------------------------------------------------------
hmi::HmiConfig config;  // oil edges and theme schedule: the step-1 defaults, never restated here
std::optional<hmi::Navigator> navigator;
lv_obj_t *checked[4];     // Clock, footer label and the pill (rectangle and text) of the latest render.
lv_area_t maneuver_ink;   // Set pixels of the latest maneuver mask, in screen coordinates.

hmi::Navigator &nav_at(std::uint64_t now_ms) {
    if (!navigator) navigator.emplace(now_ms);
    return *navigator;
}

unsigned colour_of_oil(hmi::OilClass cls, const Palette &p) {
    switch (cls) {
    case hmi::OilClass::Cold: return p.cold;
    case hmi::OilClass::InRange: return p.in_range;
    case hmi::OilClass::Hot: return p.alert;
    case hmi::OilClass::Unavailable: break;
    }
    return p.primary;
}

unsigned colour_of_battery(hmi::BatteryClass cls, const Palette &p) {
    switch (cls) {
    case hmi::BatteryClass::InRange: return p.in_range;
    case hmi::BatteryClass::Alert: return p.alert;
    case hmi::BatteryClass::Neutral:
    case hmi::BatteryClass::Unavailable: break;
    }
    return p.primary;
}

enum class Anchor { Centre, Left, Right };

// One line of text. `x` is the centre, the left edge or the right edge by `anchor`; `top` and `lh` are the record's
// line box, which label_top() turns into the label position using this font's metrics.
lv_obj_t *draw(const char *s, const Face &face, Anchor anchor, int x, int top, int lh, int spacing, unsigned color) {
    auto *obj = lv_label_create(lv_scr_act());
    lv_label_set_text(obj, s);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(obj, face.font, 0);
    if (spacing) lv_obj_set_style_text_letter_space(obj, spacing, 0);
    const int y = label_top(top, lh, face.size, face.font->line_height, face.font->base_line);
    switch (anchor) {
    case Anchor::Centre: lv_obj_align(obj, LV_ALIGN_TOP_MID, x - centre, y); break;
    case Anchor::Left: lv_obj_set_pos(obj, x, y); break;
    case Anchor::Right: lv_obj_align(obj, LV_ALIGN_TOP_RIGHT, x - 2 * centre, y); break;
    }
    return obj;
}

int text_width(const char *s, const Face &face, int spacing) {
    lv_point_t size;
    lv_txt_get_size(&size, s, face.font, spacing, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

// A rectangle behind or around text: created before the text so that it is drawn first.
lv_obj_t *rect(int x, int y, int w, int h, int radius, bool filled, unsigned fill, int border, unsigned border_color) {
    auto *obj = lv_obj_create(lv_scr_act());
    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_radius(obj, radius, 0);
    if (filled) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(fill), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    }
    if (border) {
        lv_obj_set_style_border_width(obj, border, 0);
        lv_obj_set_style_border_color(obj, lv_color_hex(border_color), 0);
        lv_obj_set_style_border_opa(obj, LV_OPA_COVER, 0);
    }
    return obj;
}

// The filled warning chip of the exception slot, centred.
void chip(const char *s, int top, const Palette &p) {
    const int w = text_width(s, f24, chip_spacing) + 2 * chip_pad;
    rect(centre - w / 2, top, w, chip_height, chip_radius, true, p.chip_fill, 0, 0);
    draw(s, f24, Anchor::Centre, centre, top + 1, chip_text_lh, chip_spacing, p.chip_text);
}

// LVGL 8 decodes a packed alpha mask one row at a time. Supply the final resolution so the software renderer never
// applies a transform to single rows. The glyph assets are the maneuver masks the earlier faces use (120 px source).
void maneuver_icon(Maneuver maneuver, int top, unsigned size, unsigned color) {
    constexpr unsigned source_size = 120;
    constexpr unsigned max_size = 136;
    static uint8_t mask[max_size * ((max_size + 7) / 8)];
    static lv_img_dsc_t icon{};
    lv_img_cache_invalidate_src(&icon);
    const unsigned stride = (size + 7) / 8;
    std::fill_n(mask, size * stride, 0);
    const auto &source = glyphs[unsigned(maneuver)];
    const int left = centre - int(size / 2);
    maneuver_ink = {lv_coord_t(left + size), lv_coord_t(top + size), lv_coord_t(left), lv_coord_t(top)};
    for (unsigned y = 0; y < size; ++y) {
        const auto row = (y * source_size / size) * (source_size / 8);
        for (unsigned x = 0; x < size; ++x) {
            const unsigned sx = x * source_size / size;
            if (source[row + sx / 8] & (0x80 >> (sx % 8))) {
                mask[y * stride + x / 8] |= 0x80 >> (x % 8);
                maneuver_ink.x1 = std::min<lv_coord_t>(maneuver_ink.x1, left + x);
                maneuver_ink.x2 = std::max<lv_coord_t>(maneuver_ink.x2, left + x);
                maneuver_ink.y1 = std::min<lv_coord_t>(maneuver_ink.y1, top + y);
                maneuver_ink.y2 = std::max<lv_coord_t>(maneuver_ink.y2, top + y);
            }
        }
    }
    icon.header.cf = LV_IMG_CF_ALPHA_1BIT;
    icon.header.w = icon.header.h = size;
    icon.data_size = size * stride;
    icon.data = mask;
    auto *image = lv_img_create(lv_scr_act());
    lv_img_set_src(image, &icon);
    lv_obj_set_style_img_recolor(image, lv_color_hex(color), 0);
    lv_obj_set_style_img_recolor_opa(image, LV_OPA_COVER, 0);
    lv_obj_set_pos(image, left, top);
}

// ---- One frame ---------------------------------------------------------------------------------------------------
struct Frame {
    const ApplicationSnapshot &s;
    hmi::Derived d;
    const Palette &p;
    hmi::Screen screen;
    hmi::ExceptionState exception;
    TemperatureUnit unit;
    const Gen2FaceOptions &options;
};

lv_obj_t *label_slot(const Frame &f, const char *s) {  // the name of the hero or the list title
    return draw(s, f22, Anchor::Centre, centre, label_top_y, label_lh, label_spacing, f.p.secondary);
}

// The exception slot, or the filled chip that replaces it for hot oil.
void exception_slot(const Frame &f, int slot_y, int chip_y) {
    if (f.exception == hmi::ExceptionState::OilHotChip) {
        const auto text = oil_hot_chip_text(f.s.telemetry[unsigned(Metric::Oil)], f.unit);
        chip(text.c_str(), chip_y, f.p);
    } else if (f.exception != hmi::ExceptionState::None) {
        draw(status_text(f.exception), f23, Anchor::Centre, centre, slot_y, slot_lh, slot_spacing, f.p.secondary);
    }
}

// One column of the lower pair: label, value (units ride with it) and, when a reading is degraded, a note.
void pair_column(const Frame &f, int x, const char *label, const std::string &value, unsigned color, const char *note) {
    draw(label, f19, Anchor::Centre, x, pair_label_top, pair_label_lh, pair_label_spacing, f.p.secondary);
    draw(value.c_str(), f44, Anchor::Centre, x, pair_value_top, pair_value_lh, 0, color);
    if (note && *note) draw(note, f17, Anchor::Centre, x, pair_note_top, pair_note_lh, pair_note_spacing, f.p.secondary);
}

const Reading &reading(const Frame &f, Metric metric) { return f.s.telemetry[unsigned(metric)]; }

void battery_column(const Frame &f) {
    pair_column(f, pair_right_centre, text::col_battery, battery_text(reading(f, Metric::Voltage)),
                colour_of_battery(f.d.battery, f.p), f.d.adapter_linked ? "" : text::note_no_link);
}

void draw_oil(const Frame &f) {
    label_slot(f, f.unit == TemperatureUnit::Fahrenheit ? text::oil_label_f : text::oil_label_c);
    const auto oil = oil_value_text(reading(f, Metric::Oil), f.unit);
    draw(oil.c_str(), f132, Anchor::Centre, centre, hero_top, hero_lh, 0, colour_of_oil(f.d.oil, f.p));
    if (f.exception != hmi::ExceptionState::None)
        draw(status_text(f.exception), f23, Anchor::Centre, centre, slot_top, slot_lh, slot_spacing, f.p.secondary);
    const char *intake_note = !f.d.adapter_linked ? text::note_no_link : f.d.ecu_stale ? text::note_stale : "";
    pair_column(f, pair_left_centre, text::col_intake, temperature_text(reading(f, Metric::Intake), f.unit),
                f.p.primary, intake_note);
    battery_column(f);
}

// A list screen: a title and three rows, a name on the left and the value on the right.
void list_row(const Frame &f, unsigned index, const char *name, const std::string &value) {
    const int top = list_row_top + int(index) * list_row_step;
    draw(name, f21, Anchor::Left, list_label_x, top, list_row_step, list_label_spacing, f.p.secondary);
    draw(value.c_str(), f44, Anchor::Right, list_value_right, top, list_row_step, 0, f.p.primary);
}

void list_footer(const Frame &f) { exception_slot(f, list_slot_top, list_chip_top); }

void draw_engine(const Frame &f) {
    label_slot(f, text::title_engine);
    const auto &o = f.s.obd;
    list_row(f, 0, text::row_load, param_text(o.at(ParamSlotId::EngineLoad), ParamSlotId::EngineLoad));
    list_row(f, 1, text::row_throttle, param_text(o.at(ParamSlotId::ThrottlePosition), ParamSlotId::ThrottlePosition));
    list_row(f, 2, text::row_map, param_text(o.at(ParamSlotId::ManifoldPressure), ParamSlotId::ManifoldPressure));
    list_footer(f);
}

void draw_fuel(const Frame &f) {
    label_slot(f, text::title_fuel);
    const auto &o = f.s.obd;
    list_row(f, 0, text::row_ign_adv, param_text(o.at(ParamSlotId::IgnitionAdvance), ParamSlotId::IgnitionAdvance));
    list_row(f, 1, text::row_trim_short, param_text(o.at(ParamSlotId::ShortTermFuelTrim), ParamSlotId::ShortTermFuelTrim));
    list_row(f, 2, text::row_trim_long, param_text(o.at(ParamSlotId::LongTermFuelTrim), ParamSlotId::LongTermFuelTrim));
    list_footer(f);
}

void draw_codes(const Frame &f) {
    label_slot(f, text::title_codes);
    const auto &codes = f.s.obd.codes;
    const auto display = hmi::codes_display(f.s, f.d, hmi::Mode::Codes);
    if (display.show_dash || codes.status != CodesStatus::Present) {
        // Unknown is a dash, never "none".
        list_row(f, 0, text::code_stored, dash);
    } else {
        const auto rows = code_rows(codes.total, codes.shown);
        for (unsigned i = 0; i < rows.listed; ++i)
            list_row(f, i, code_mode_text(codes.entries[i].mode), codes.entries[i].text.data());
        if (rows.remaining) {
            const auto more = codes_more_text(rows.remaining);
            draw(more.c_str(), f21, Anchor::Left, list_label_x, list_row_top + int(rows.listed) * list_row_step,
                 list_row_step, list_label_spacing, f.p.secondary);
        }
    }
    list_footer(f);
}

// The guidance block of Hybrid and Navigation: an arrow, a distance and a caption, or a headline and a reason.
void draw_guidance(const Frame &f, bool hybrid) {
    const auto &nav = f.s.navigation;
    if (nav.state == NavState::Active) {
        const int arrow_top = hybrid ? hybrid_arrow_top : nav_arrow_top;
        maneuver_icon(nav.maneuver, arrow_top, hybrid ? hybrid_arrow_size : nav_arrow_size, f.p.accent);
        const std::string distance = nav.distance_m ? display_distance(*nav.distance_m, f.s.preferences.distance) : dash;
        draw(distance.c_str(), hybrid ? f62 : f76, Anchor::Centre, centre, hybrid ? hybrid_distance_top : nav_distance_top,
             hybrid ? hybrid_distance_lh : nav_distance_lh, 0, f.p.primary);
        const auto caption = caption_text(nav.maneuver, nav.exit_number);
        draw(caption.c_str(), hybrid ? f21 : f24, Anchor::Centre, centre, hybrid ? hybrid_caption_top : nav_caption_top,
             hybrid ? hybrid_caption_lh : nav_caption_lh, 0, f.p.secondary);
    } else {
        draw(nav_headline(nav.state), hybrid ? f38 : f42, Anchor::Centre, centre,
             hybrid ? hybrid_none_headline_top : nav_none_headline_top,
             hybrid ? hybrid_none_headline_lh : nav_none_headline_lh, 0, f.p.primary);
        draw(nav_reason(nav.state), hybrid ? f21 : f23, Anchor::Centre, centre,
             hybrid ? hybrid_none_reason_top : nav_none_reason_top,
             hybrid ? hybrid_none_reason_lh : nav_none_reason_lh, 0, f.p.secondary);
    }
}

void draw_hybrid(const Frame &f) {
    draw_guidance(f, true);
    // The oil note names the exception (no slot on this screen); the battery note names a lost adapter.
    pair_column(f, pair_left_centre, text::col_oil, temperature_text(reading(f, Metric::Oil), f.unit),
                colour_of_oil(f.d.oil, f.p), status_text(f.exception));
    battery_column(f);
}

void draw_navigation(const Frame &f) {
    draw_guidance(f, false);
    exception_slot(f, nav_slot_top, nav_chip_top);
}

// The footer: a bench label on every screen of a live bench image, or the mock-navigation label while fixture
// guidance is shown. Clears below the count pill.
void draw_footer(const Frame &f, bool pill) {
    const char *label = f.options.bench_label;
    if (!label && f.options.mock_navigation &&
        (f.screen == hmi::Screen::Hybrid || f.screen == hmi::Screen::Navigation) &&
        f.s.navigation.state == NavState::Active)
        label = text::mock_nav;
    if (label)
        checked[1] = draw(label, f14, Anchor::Centre, centre, pill ? footer_top_with_pill : footer_top, footer_lh,
                          footer_spacing, f.p.secondary);
}

void draw_pill(const Frame &f, unsigned count) {
    const auto text = codes_pill_text(count);
    const int w = text_width(text.c_str(), f16, pill_spacing) + 2 * pill_pad + 2 * pill_border;
    checked[2] = rect(centre - w / 2, pill_top, w, pill_lh + 2 * pill_border, pill_radius, false, 0, pill_border,
                      f.p.secondary);
    checked[3] = draw(text.c_str(), f16, Anchor::Centre, centre, pill_top + pill_border, pill_lh, pill_spacing,
                      f.p.secondary);
}
} // namespace

namespace {
hmi::Derived derive_with_app_time(const ApplicationSnapshot &s) {
    auto d = hmi::derive(s, config);
#ifdef MFD_POD_LISTEN
    // Without trusted time the clock shows the Royal Enfield app's local time (below), and the day/night theme
    // follows that same time, so the 07:00/17:00 switch keeps working in `live` (ADR-018).
    unsigned app_hour, app_minute;
    if (display_clock(s.timestamp, s.clock).availability != ClockAvailability::Shown &&
        pod_local_time(&app_hour, &app_minute))
        d.theme = hmi::theme_for_minute(app_hour * 60u + app_minute, config.schedule);
#endif
    return d;
}

std::string shown_clock_text(const ApplicationSnapshot &s) {
    // Hours and minutes; unknown, unverified or unzoned time is the placeholder `--:--` (ADR-014).
    auto clock = display_clock(s.timestamp, s.clock);
#ifdef MFD_POD_LISTEN
    // Pod stand-in: without trusted time, show the RE app's local time (owner, 2026-12-02; see pod_listen.c).
    unsigned pod_hour, pod_minute;
    if (clock.availability != ClockAvailability::Shown && pod_local_time(&pod_hour, &pod_minute)) {
        char text[24];
        if (s.clock.format == HourFormat::H24) {
            std::snprintf(text, sizeof(text), "%02u:%02u", pod_hour, pod_minute);
            clock.suffix.clear();
        } else {
            std::snprintf(text, sizeof(text), "%u:%02u", pod_hour % 12 == 0 ? 12 : pod_hour % 12, pod_minute);
            clock.suffix = pod_hour < 12 ? "AM" : "PM";
        }
        clock.text = text;
    }
#endif
    return clock_text(clock);
}

void draw_screen(const ApplicationSnapshot &s, const hmi::Derived &d, hmi::Screen screen, hmi::Mode mode,
                 const Gen2FaceOptions &options) {
    const Frame f{s, d, d.theme == hmi::Theme::Day ? day : night, screen, hmi::exception_state(s, d, screen),
                  s.preferences.temperature, options};

    auto *scr = lv_scr_act();
    lv_obj_clean(scr);
    std::fill(std::begin(checked), std::end(checked), nullptr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(f.p.ground), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    checked[0] = draw(shown_clock_text(s).c_str(), f30, Anchor::Centre, centre, clock_top, clock_lh, clock_spacing,
                      f.p.primary);

    switch (screen) {
    case hmi::Screen::Oil: draw_oil(f); break;
    case hmi::Screen::Engine: draw_engine(f); break;
    case hmi::Screen::FuelIgnition: draw_fuel(f); break;
    case hmi::Screen::Hybrid: draw_hybrid(f); break;
    case hmi::Screen::Navigation: draw_navigation(f); break;
    case hmi::Screen::Codes: draw_codes(f); break;
    }

    const auto codes = hmi::codes_display(s, d, mode);
    if (codes.pill_visible) draw_pill(f, codes.count);
    draw_footer(f, codes.pill_visible);
}
} // namespace

void gen2_face_render(const ApplicationSnapshot &s, std::uint64_t now_ms, const Gen2FaceOptions &options) {
    const auto d = derive_with_app_time(s);
    auto &nav = nav_at(now_ms);
    nav.set_conditions(hmi::navigator_conditions(d), now_ms);
    draw_screen(s, d, nav.screen(), nav.mode(), options);
}

std::string gen2_face_clock_text(const ApplicationSnapshot &s) { return shown_clock_text(s); }

bool gen2_face_is_day(const ApplicationSnapshot &s) { return derive_with_app_time(s).theme == hmi::Theme::Day; }

void gen2_face_render_screen(const ApplicationSnapshot &s, hmi::Screen screen, hmi::Mode mode,
                             const Gen2FaceOptions &options) {
    draw_screen(s, derive_with_app_time(s), screen, mode, options);
}

bool gen2_face_swipe(hmi::SwipeDirection direction, std::uint64_t now_ms) {
    return nav_at(now_ms).swipe(direction, now_ms);
}

hmi::Mode gen2_face_mode() { return navigator ? navigator->mode() : hmi::Mode::Telemetry; }

// Counts overlaps between the clock, footer label and pill and everything else, plus any corner of them outside a
// 226 px circular inset. Uses laid-out LVGL boxes (the font's line box, not glyph ink) and mask pixels for the
// maneuver image.
unsigned gen2_face_layout_conflicts() {
    auto *screen = lv_scr_act();
    lv_obj_update_layout(screen);
    auto bounds = [](lv_obj_t *obj) {
        if (lv_obj_check_type(obj, &lv_img_class)) return maneuver_ink;
        lv_area_t area;
        lv_obj_get_coords(obj, &area);
        return area;
    };
    unsigned conflicts = 0;
    for (auto *subject : checked) {
        if (!subject) continue;
        const auto box = bounds(subject);
        if (!inside_content_circle({box.x1, box.y1, box.x2, box.y2})) ++conflicts;
        for (uint32_t i = 0; i < lv_obj_get_child_cnt(screen); ++i) {
            auto *other = lv_obj_get_child(screen, i);
            if (std::find(std::begin(checked), std::end(checked), other) != std::end(checked)) continue;
            const auto area = bounds(other);
            conflicts += overlap({box.x1, box.y1, box.x2, box.y2}, {area.x1, area.y1, area.x2, area.y2});
        }
    }
    return conflicts;
}
