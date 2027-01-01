#include "fillup_panel.hpp"
#include "fillup_board.hpp"
#include "gen3_face.hpp"
#include "mfd/fillup_entry.hpp"
#include "mfd/maintenance.h"  // the centre of the panel, as for the other holds
#include <cstdio>

LV_FONT_DECLARE(gen3_l22);
LV_FONT_DECLARE(gen3_l32);
LV_FONT_DECLARE(gen3_l64);

// Labels are placeholders (the owner will redo all labels). Drawn white on black whatever the face's day or night.
namespace {
using namespace mfd::fillup;

constexpr int centre = 233;
constexpr int row_y = 224, row_pitch = 72;  // the selected value and its neighbours
constexpr int column_top = 120, column_height = 210;
constexpr unsigned grey = 0x8a8a8a, orange = 0xff9500;

// The wheel's columns at each step: centre, touch area and what one step of it is worth.
struct ColumnDef {
    int x, left, width;
    std::uint16_t step;
};
constexpr ColumnDef distance_columns[] = {{172, 90, 148, 10}, {306, 262, 114, 1}};              // tenths of entry_unit
constexpr ColumnDef fuel_columns[] = {{158, 112, 84, 100}, {250, 220, 60, 10}, {310, 280, 74, 1}};  // hundredths of a gallon
constexpr int distance_point_x = 250, fuel_point_x = 204, max_columns = 3;

FillupPanelHooks hooks;
Hold hold;
Entry entry;
lv_obj_t *panel = nullptr, *title = nullptr, *note = nullptr, *point = nullptr, *digits[max_columns][3] = {},
         *areas[max_columns] = {}, *hint = nullptr, *skip_button = nullptr, *cancel_button = nullptr, *ok_button = nullptr,
         *ok_label = nullptr;
lv_timer_t *idle_timer = nullptr, *hint_timer = nullptr;

const ColumnDef *columns(int &count) {
    if (entry.step() == Step::Fuel) {
        count = 3;
        return fuel_columns;
    }
    count = 2;
    return distance_columns;
}

void hint_hide() {
    if (hint) lv_obj_add_flag(hint, LV_OBJ_FLAG_HIDDEN);
    if (hint_timer) { lv_timer_del(hint_timer); hint_timer = nullptr; }
}

void hint_show(const char *text, bool for_a_while) {
    if (!hint) {
        hint = lv_label_create(lv_layer_top());
        lv_obj_set_style_text_font(hint, &gen3_l22, 0);
        lv_obj_set_style_text_color(hint, lv_color_black(), 0);
        lv_obj_set_style_bg_color(hint, lv_color_hex(orange), 0);
        lv_obj_set_style_bg_opa(hint, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(hint, 8, 0);
        lv_obj_set_style_radius(hint, 8, 0);
    }
    lv_label_set_text(hint, text);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -70);
    lv_obj_clear_flag(hint, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(hint);
    if (hint_timer) { lv_timer_del(hint_timer); hint_timer = nullptr; }
    if (for_a_while) {
        hint_timer = lv_timer_create([](lv_timer_t *) { hint_timer = nullptr; hint_hide(); }, 3000, nullptr);
        lv_timer_set_repeat_count(hint_timer, 1);
    }
}

// Text centred on a panel point.
void set_text(lv_obj_t *label, const char *text, int x, int y) {
    lv_label_set_text(label, text);
    lv_obj_align(label, LV_ALIGN_CENTER, x - centre, y - centre);
}

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, unsigned color) {
    auto *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

// Each column: the selected digit and one step either side of it; nothing is drawn past an end. The first column shows
// everything above its step (the whole miles or gallons), the others one digit.
void draw_wheel() {
    int count = 0;
    const ColumnDef *defs = columns(count);
    const int value = entry.wheel().value(), max = entry.wheel().max();
    for (int c = 0; c < max_columns; ++c)
        for (int row = 0; row < 3; ++row) {
            char text[8] = "";
            if (c < count) {
                const int v = value + (row - 1) * defs[c].step;
                if (v >= 0 && v <= max) std::snprintf(text, sizeof(text), "%d", c ? v / defs[c].step % 10 : v / defs[c].step);
            }
            set_text(digits[c][row], text, c < count ? defs[c].x : centre, row_y + (row - 1) * row_pitch);
        }
}

// Lay the panel out for the step the entry is on.
void show_step() {
    const bool fuel = entry.step() == Step::Fuel;
    char text[32];
    if (fuel) std::snprintf(text, sizeof(text), "Fuel, US gal");
    else std::snprintf(text, sizeof(text), "Trip meter, %s", unit_text);
    set_text(title, text, centre, 62);
    if (fuel) std::snprintf(text, sizeof(text), "Not a full fill: Skip");
    else std::snprintf(text, sizeof(text), "Board %s", tenths_text(entry.wheel().value()).c_str());
    set_text(note, text, centre, 104);
    set_text(point, ".", fuel ? fuel_point_x : distance_point_x, row_y);
    int count = 0;
    const ColumnDef *defs = columns(count);
    for (int c = 0; c < max_columns; ++c) {
        if (c >= count) {
            lv_obj_add_flag(areas[c], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(areas[c], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(areas[c], defs[c].left, column_top);
        lv_obj_set_width(areas[c], defs[c].width);
    }
    // Distance: Cancel, Next. Fuel: Cancel, Skip, Save.
    lv_obj_set_pos(cancel_button, fuel ? 86 : 117, 352);
    lv_obj_set_pos(ok_button, fuel ? 290 : 239, 352);
    lv_obj_set_width(cancel_button, fuel ? 90 : 110);
    lv_obj_set_width(ok_button, fuel ? 90 : 110);
    lv_label_set_text(ok_label, fuel ? "Save" : "Next");
    lv_obj_center(ok_label);
    lv_obj_center(lv_obj_get_child(cancel_button, 0));
    if (fuel) lv_obj_clear_flag(skip_button, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(skip_button, LV_OBJ_FLAG_HIDDEN);
    draw_wheel();
}

void close_panel() {
    if (panel) lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
    if (idle_timer) { lv_timer_del(idle_timer); idle_timer = nullptr; }
    gen3_face_freeze(false, hooks.now_ms());
}

void column_event(lv_event_t *event) {
    const auto index = reinterpret_cast<std::uintptr_t>(lv_event_get_user_data(event));
    const auto code = lv_event_get_code(event);
    lv_point_t at{};
    lv_indev_get_point(lv_indev_get_act(), &at);
    const auto now = hooks.now_ms();
    int count = 0;
    const ColumnDef *defs = columns(count);
    if (int(index) >= count) return;
    auto &wheel = entry.wheel();
    if (code == LV_EVENT_PRESSED) wheel.press(defs[index].step, at.y, now);
    else if (code == LV_EVENT_PRESSING) wheel.drag(at.y, now);
    else if (code == LV_EVENT_RELEASED) wheel.release(at.y < row_y, now);
    else if (code == LV_EVENT_PRESS_LOST) wheel.lost();
    draw_wheel();
}

bool released_on(lv_obj_t *obj) {
    lv_point_t point{};
    lv_indev_get_point(lv_indev_get_act(), &point);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    return point.x >= a.x1 && point.x <= a.x2 && point.y >= a.y1 && point.y <= a.y2;
}

enum class Button : std::uintptr_t { Cancel, Skip, Ok };

void button_event(lv_event_t *event) {
    if (!entry.is_open()) return;
    const auto now = hooks.now_ms();
    entry.wheel().touch(now);
    // Only a press that starts and ends on the button counts.
    if (lv_event_get_code(event) != LV_EVENT_RELEASED || !released_on(lv_event_get_target(event))) return;
    const auto button = static_cast<Button>(reinterpret_cast<std::uintptr_t>(lv_event_get_user_data(event)));
    if (button == Button::Cancel) {
        entry.cancel();
        close_panel();
        std::printf("FILL entry=cancelled\n");
        return;
    }
    if (button == Button::Ok && entry.step() == Step::Distance) {
        fillup_panel_next();
        return;
    }
    const auto entered = button == Button::Skip ? entry.skip() : entry.save();
    if (!entered) return;
    const auto result = fillup_confirm(*entered, hooks.clock(), now);
    close_panel();
    hooks.redraw();
    hint_show(result == Confirm::Saved ? "Fill-up saved" : "Fill-up not saved", true);
}

// A plain clickable box: the image carries no button widget.
lv_obj_t *make_box(lv_obj_t *parent, int x, int y, int width, int height) {
    auto *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, width, height);
    lv_obj_set_pos(box, x, y);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    return box;
}

lv_obj_t *make_button(const char *text, int x, int width, unsigned background, unsigned color, Button button) {
    auto *box = make_box(panel, x, 352, width, 60);
    lv_obj_set_style_radius(box, 30, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(background), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    auto *label = make_label(box, &gen3_l22, color);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    for (const auto code : {LV_EVENT_PRESSED, LV_EVENT_RELEASED})
        lv_obj_add_event_cb(box, button_event, code, reinterpret_cast<void *>(static_cast<std::uintptr_t>(button)));
    return box;
}

void build_panel() {
    panel = make_box(lv_layer_top(), 0, 0, 466, 466);  // takes every touch while it is open
    lv_obj_set_style_radius(panel, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    title = make_label(panel, &gen3_l32, 0xffffff);
    note = make_label(panel, &gen3_l22, grey);
    point = make_label(panel, &gen3_l64, 0xffffff);
    for (int c = 0; c < max_columns; ++c) {
        for (int row = 0; row < 3; ++row)
            digits[c][row] = make_label(panel, row == 1 ? &gen3_l64 : &gen3_l32, row == 1 ? 0xffffff : grey);
        areas[c] = make_box(panel, 0, column_top, 10, column_height);
        for (const auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
            lv_obj_add_event_cb(areas[c], column_event, code, reinterpret_cast<void *>(static_cast<std::uintptr_t>(c)));
    }
    cancel_button = make_button("Cancel", 117, 110, 0x333333, 0xffffff, Button::Cancel);
    skip_button = make_button("Skip", 188, 90, 0x333333, 0xffffff, Button::Skip);
    ok_button = make_button("Next", 239, 110, orange, 0x000000, Button::Ok);
    ok_label = lv_obj_get_child(ok_button, 0);
}

// The hold counts only on the Telemetry fuel-trim page, in the centre, once the counter has been read.
bool eligible() {
    lv_point_t point{};
    lv_indev_get_point(lv_indev_get_act(), &point);
    return gen3_face_mode() == mfd::gen3::Mode::Telemetry && gen3_face_page() == mfd::gen3::Page::Tuning &&
           mfd_maint_in_centre(point.x, point.y, 466, 466, MFD_MAINT_CENTRE_RADIUS_PX) && fillup_distance_m().has_value();
}

void screen_event(lv_event_t *event) {
    const auto code = lv_event_get_code(event);
    const auto now = hooks.now_ms();
    Hold::Event what = Hold::Event::None;
    if (code == LV_EVENT_PRESSED) {
        if (!entry.is_open() && hold.press(now, eligible())) gen3_face_freeze(true, now);  // no page change under the finger
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        if (!hold.active()) return;
        what = hold.pressing(now, eligible());
    } else {
        what = hold.release(now);
    }
    if (what == Hold::Event::Progress) {
        char text[40];
        std::snprintf(text, sizeof(text), "Fill-up: hold %.1f of %.0f s", hold.held_ms(now) / 1000.0, hold_ms / 1000.0);
        hint_show(text, false);
    } else if (what == Hold::Event::Abandoned) {
        gen3_face_freeze(false, now);
        hint_show("Hold longer", true);
    } else if (what == Hold::Event::Dropped) {
        gen3_face_freeze(false, now);
    } else if (what == Hold::Event::Done) {
        if (lv_indev_get_act()) lv_indev_wait_release(lv_indev_get_act());  // this finger presses nothing on the panel
        hint_hide();
        const auto metres = fillup_distance_m();
        if (metres) fillup_panel_open(tenths_of(*metres));
        else gen3_face_freeze(false, now);
    }
}
} // namespace

void fillup_panel_attach(lv_obj_t *screen, const FillupPanelHooks &h) {
    hooks = h;
    for (const auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(screen, screen_event, code, nullptr);
}

void fillup_panel_next() {
    if (entry.step() != Step::Distance) return;
    entry.next(hooks.now_ms());
    show_step();
}

void fillup_panel_open(std::uint16_t tenths) {
    const auto now = hooks.now_ms();
    gen3_face_freeze(true, now);
    if (!panel) build_panel();
    entry.open(tenths, fillup_fuel_start(), now);
    show_step();
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
    if (!idle_timer) idle_timer = lv_timer_create([](lv_timer_t *) {
        if (!entry.tick(hooks.now_ms())) return;
        close_panel();
        std::printf("FILL entry=timeout\n");
        hint_show("Fill-up cancelled", true);
    }, 250, nullptr);
    std::printf("FILL entry=open tenths=%u\n", unsigned(entry.wheel().value()));
}
