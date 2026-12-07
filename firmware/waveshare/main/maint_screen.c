// Maintenance mode status screen (issue #116): one centred label, refreshed once a second. No dashboard objects and no
// large draw buffer (panel.c gives LVGL a 16-row buffer in this boot). Called with the LVGL lock held.
#include "lvgl.h"
#include "maint_boot.h"

static void refresh(lv_timer_t *timer) {
    char text[256];
    maint_status_text(text, sizeof(text));
    lv_label_set_text((lv_obj_t *)timer->user_data, text);
}

void maint_screen_create(void) {
    lv_obj_t *screen = lv_scr_act();
    // A full amber ground with black text: nothing else in this firmware looks like it, so the mode is unmistakable.
    lv_obj_set_style_bg_color(screen, lv_color_hex(0xff9500), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *label = lv_label_create(screen);
    lv_obj_set_width(label, 330);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_22, 0);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);
    char text[256];
    maint_status_text(text, sizeof(text));
    lv_label_set_text(label, text);
    lv_timer_create(refresh, 1000, label);
}
