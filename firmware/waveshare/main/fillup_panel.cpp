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
constexpr int whole_x = 172, point_x = 250, tenths_x = 306;  // column centres
constexpr int row_y = 224, row_pitch = 72;                   // the selected value and its neighbours
constexpr int column_top = 120, column_height = 210;
constexpr unsigned grey = 0x8a8a8a, orange = 0xff9500;

FillupPanelHooks hooks;
Hold hold;
Picker picker;
lv_obj_t *panel = nullptr, *board_label = nullptr, *digits[2][3] = {}, *hint = nullptr;
lv_timer_t *idle_timer = nullptr, *hint_timer = nullptr;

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

// The two columns: the selected value and one step either side of it; nothing is drawn past an end.
void draw_wheel() {
    const int value = picker.tenths();
    for (int row = 0; row < 3; ++row) {
        const int whole = value / 10 + row - 1;
        char text[8] = "";
        if (whole >= 0 && whole <= max_tenths / 10) std::snprintf(text, sizeof(text), "%d", whole);
        set_text(digits[0][row], text, whole_x, row_y + (row - 1) * row_pitch);
        const int neighbour = value + row - 1;
        text[0] = '\0';
        if (neighbour >= 0 && neighbour <= max_tenths) std::snprintf(text, sizeof(text), "%d", neighbour % 10);
        set_text(digits[1][row], text, tenths_x, row_y + (row - 1) * row_pitch);
    }
}

void close_panel() {
    if (panel) lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
    if (idle_timer) { lv_timer_del(idle_timer); idle_timer = nullptr; }
    gen3_face_freeze(false, hooks.now_ms());
}

void column_event(lv_event_t *event) {
    const auto column = static_cast<Column>(reinterpret_cast<std::uintptr_t>(lv_event_get_user_data(event)));
    const auto code = lv_event_get_code(event);
    lv_point_t point{};
    lv_indev_get_point(lv_indev_get_act(), &point);
    const auto now = hooks.now_ms();
    if (code == LV_EVENT_PRESSED) picker.press(column, point.y, now);
    else if (code == LV_EVENT_PRESSING) picker.drag(point.y, now);
    else if (code == LV_EVENT_RELEASED) picker.release(point.y < row_y, now);
    else if (code == LV_EVENT_PRESS_LOST) picker.lost();
    draw_wheel();
}

bool released_on(lv_obj_t *obj) {
    lv_point_t point{};
    lv_indev_get_point(lv_indev_get_act(), &point);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    return point.x >= a.x1 && point.x <= a.x2 && point.y >= a.y1 && point.y <= a.y2;
}

void button_event(lv_event_t *event) {
    if (!picker.is_open()) return;
    const auto now = hooks.now_ms();
    picker.touch(now);
    // Only a press that ends on the button counts.
    if (lv_event_get_code(event) != LV_EVENT_RELEASED || !released_on(lv_event_get_target(event))) return;
    if (!lv_event_get_user_data(event)) {
        picker.cancel();
        close_panel();
        std::printf("FILL entry=cancelled\n");
        return;
    }
    const auto result = fillup_confirm(picker.confirm(), hooks.clock(), now);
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

void make_button(const char *text, int x, unsigned background, bool save) {
    auto *box = make_box(panel, x, 352, 110, 60);
    lv_obj_set_style_radius(box, 30, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(background), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    auto *label = make_label(box, &gen3_l22, save ? 0x000000 : 0xffffff);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    for (const auto code : {LV_EVENT_PRESSED, LV_EVENT_RELEASED})
        lv_obj_add_event_cb(box, button_event, code, save ? panel : nullptr);
}

void build_panel() {
    panel = make_box(lv_layer_top(), 0, 0, 466, 466);  // takes every touch while it is open
    lv_obj_set_style_radius(panel, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(panel, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    char title[24];
    std::snprintf(title, sizeof(title), "Trip meter, %s", unit_text);
    set_text(make_label(panel, &gen3_l32, 0xffffff), title, centre, 62);
    board_label = make_label(panel, &gen3_l22, grey);
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 2; ++column)
            digits[column][row] = make_label(panel, row == 1 ? &gen3_l64 : &gen3_l32, row == 1 ? 0xffffff : grey);
    set_text(make_label(panel, &gen3_l64, 0xffffff), ".", point_x, row_y);
    for (const auto column : {Column::Whole, Column::Tenths}) {
        const int x = column == Column::Whole ? 90 : point_x + 12;
        auto *area = make_box(panel, x, column_top, column == Column::Whole ? point_x - 12 - 90 : 376 - (point_x + 12),
                              column_height);
        for (const auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
            lv_obj_add_event_cb(area, column_event, code, reinterpret_cast<void *>(static_cast<std::uintptr_t>(column)));
    }
    make_button("Cancel", 117, 0x333333, false);
    make_button("Save", 239, orange, true);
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
        if (!picker.is_open() && hold.press(now, eligible())) gen3_face_freeze(true, now);  // no page change under the finger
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

void fillup_panel_open(std::uint16_t tenths) {
    const auto now = hooks.now_ms();
    gen3_face_freeze(true, now);
    if (!panel) build_panel();
    picker.open(tenths, now);
    char text[32];
    std::snprintf(text, sizeof(text), "Board %s", tenths_text(picker.tenths()).c_str());
    set_text(board_label, text, centre, 104);
    draw_wheel();
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_HIDDEN);
    if (!idle_timer) idle_timer = lv_timer_create([](lv_timer_t *) {
        if (!picker.tick(hooks.now_ms())) return;
        close_panel();
        std::printf("FILL entry=timeout\n");
        hint_show("Fill-up cancelled", true);
    }, 250, nullptr);
    std::printf("FILL entry=open tenths=%u\n", unsigned(picker.tenths()));
}
