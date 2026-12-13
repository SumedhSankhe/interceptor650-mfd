// Maintenance mode status screen (issue #116): v1's amber ground and wording, plus a QR code that joins the Wi-Fi network in one
// tap, so the random password does not have to be typed off the screen. The code is the standard
// "WIFI:T:WPA;S:<ssid>;P:<password>;;" text (mfd_wifi_qr_payload, host-tested). No dashboard objects and no large draw buffer
// (panel.c gives LVGL a 16-row buffer in this boot). Called with the LVGL lock held.
#include <stdio.h>
#include <string.h>
#include "lvgl.h"
#include "maint_boot.h"
#include "mfd/maintenance.h"

LV_FONT_DECLARE(gen3_l16);
LV_FONT_DECLARE(gen3_l22);

static lv_obj_t *info, *qr_box, *qr;
static char shown_pass[64];

// Pulls one field out of the server's status text (its format is fixed in maint_server.c, maint_status_text).
static bool field(const char *text, const char *key, char *out, size_t size) {
    const char *p = strstr(text, key);
    if (!p) return false;
    p += strlen(key);
    size_t n = 0;
    while (p[n] && p[n] != '\n' && n + 1 < size) {
        out[n] = p[n];
        ++n;
    }
    out[n] = 0;
    return n > 0;
}

static void refresh(lv_timer_t *timer) {
    (void)timer;
    char text[256], ssid[40] = "", pass[64] = "";
    maint_status_text(text, sizeof(text));
    const bool have_ssid = field(text, "Wi-Fi  ", ssid, sizeof ssid);
    const bool have_pass = field(text, "Password  ", pass, sizeof pass);
    // The code is made once the server has its password, and again only if the password changes.
    if (have_ssid && have_pass && strcmp(pass, shown_pass) != 0) {
        char payload[160];
        const size_t n = mfd_wifi_qr_payload(ssid, pass, payload, sizeof payload);
        if (n) {
            lv_qrcode_update(qr, payload, (uint32_t)n);
            lv_obj_clear_flag(qr_box, LV_OBJ_FLAG_HIDDEN);
            snprintf(shown_pass, sizeof shown_pass, "%s", pass);
        }
    }
    // The text moves below the code, without its first two lines (the title is drawn separately above).
    const char *rest = strchr(text, '\n');
    lv_label_set_text(info, rest ? rest + 1 : text);
}

void maint_screen_create(void) {
    lv_obj_t *screen = lv_scr_act();
    // A full amber ground with black text: nothing else in this firmware looks like it, so the mode is unmistakable.
    lv_obj_set_style_bg_color(screen, lv_color_hex(0xff9500), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(screen);
    lv_obj_set_style_text_color(title, lv_color_black(), 0);
    lv_obj_set_style_text_font(title, &gen3_l22, 0);
    lv_label_set_text(title, "MAINTENANCE MODE");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 34);

    // A white square with a quiet border around the code, so cameras read it on the amber ground.
    qr_box = lv_obj_create(screen);
    lv_obj_set_size(qr_box, 200, 200);
    lv_obj_set_style_bg_color(qr_box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(qr_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(qr_box, 0, 0);
    lv_obj_set_style_radius(qr_box, 0, 0);
    lv_obj_set_style_pad_all(qr_box, 0, 0);
    lv_obj_clear_flag(qr_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(qr_box, LV_ALIGN_TOP_MID, 0, 70);
    lv_obj_add_flag(qr_box, LV_OBJ_FLAG_HIDDEN); // until the server has made its password
    qr = lv_qrcode_create(qr_box, 176, lv_color_black(), lv_color_white());
    lv_obj_center(qr);

    info = lv_label_create(screen);
    lv_obj_set_width(info, 300);
    lv_label_set_long_mode(info, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(info, lv_color_black(), 0);
    lv_obj_set_style_text_font(info, &gen3_l16, 0);
    lv_label_set_text(info, "starting...");
    lv_obj_align(info, LV_ALIGN_TOP_MID, 0, 278);

    lv_timer_create(refresh, 1000, NULL);
    refresh(NULL);
}
