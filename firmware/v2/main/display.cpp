#include "display.hpp"
#include "../../waveshare/main/startup_animation.h"
#include "sdkconfig.h"
#include "video.hpp"

#include <atomic>
#include <cmath>
#include <initializer_list>
#include <cassert>
#include <cstdio>
#include <cstring>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_sh8601.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"

extern "C" {
#include "read_lcd_id_bsp.h"
#include "touch_bsp.h"
#include "driver/i2c.h"
#include "../../waveshare/main/i2c_bus.h"
void maint_screen_create(void);        // maint_screen_v2.c
void v2_maint_request_restart(void);  // maint_v2.c
}

static const char *TAG = "v2disp";

// v1's gen3 telemetry assets (firmware/waveshare/main): Liberation Sans Bold fonts and the 40 px alpha icons.
LV_FONT_DECLARE(gen3_l23);
LV_FONT_DECLARE(gen3_l56);
extern "C" {
extern const lv_img_dsc_t gen3_icon_oil, gen3_icon_air, gen3_icon_battery, gen3_icon_clock, gen3_icon_ecu;
}

namespace {
constexpr int h_res = 466;
constexpr int v_res = 466;
constexpr int draw_rows = 58;  // v1's live image uses 466/8 rows too (about 54 KB per buffer): fewer, larger draw passes for the animation
constexpr int maint_draw_rows = 16;  // the maintenance screen needs no large draw buffer
constexpr uint8_t sh8601_id = 0x86;
constexpr int tick_ms = 2;

uint8_t lcd_id = 0;
SemaphoreHandle_t lvgl_mux = nullptr;

// Initialisation sequences as v1 sends them (firmware/waveshare/main/panel.c). C++ has no compound literals, so the
// parameter bytes are named arrays.
uint8_t p00[] = {0x00}, p01d1[] = {0x01, 0xD1}, p20[] = {0x20}, pff[] = {0xFF}, p80[] = {0x80};
const sh8601_lcd_init_cmd_t sh8601_init[] = {
    {0x11, p00, 0, 120}, {0x44, p01d1, 2, 0}, {0x35, p00, 1, 0}, {0x53, p20, 1, 10},
    {0x51, p00, 1, 10},  {0x29, p00, 0, 10},  {0x51, pff, 1, 0},
};
const sh8601_lcd_init_cmd_t co5300_init[] = {
    {0x11, p00, 0, 80}, {0xC4, p80, 1, 0}, {0x53, p20, 1, 1}, {0x63, pff, 1, 1},
    {0x51, p00, 1, 1},  {0x29, p00, 0, 10}, {0x51, pff, 1, 0},
};

// While a flush is sent in several pieces (flush_cb below), the completion of every piece but the last only wakes flush_cb.
volatile bool flush_in_pieces = false;
SemaphoreHandle_t flush_piece_done = nullptr;

bool flush_ready(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *ctx) {
    if (flush_in_pieces) {
        BaseType_t woken = pdFALSE;
        xSemaphoreGiveFromISR(flush_piece_done, &woken);
        return woken == pdTRUE;
    }
    lv_disp_flush_ready(static_cast<lv_disp_drv_t *>(ctx));
    return false;
}

// With 90/270-degree software rotation LVGL flushes chunks of its rotation buffer (CONFIG_LV_DISP_ROT_MAX_BUF bytes) or a
// square of draw_rows x draw_rows pixels, which need not be DMA-capable. The SPI driver would then allocate a private
// internal DMA buffer on every flush, and that allocation fails once the radios have taken the internal RAM (seen
// with Bluetooth and Wi-Fi together). One internal DMA buffer is reserved at start-up instead, as v1 does.
constexpr std::size_t bounce_bytes = CONFIG_LV_DISP_ROT_MAX_BUF > static_cast<std::size_t>(draw_rows) * draw_rows * 2
                                         ? CONFIG_LV_DISP_ROT_MAX_BUF
                                         : static_cast<std::size_t>(draw_rows) * draw_rows * 2;
std::uint8_t *bounce = nullptr;
unsigned flush_failures = 0;

void flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *map) {
    auto panel = static_cast<esp_lcd_panel_handle_t>(drv->user_data);
    const int dx = lcd_id == sh8601_id ? 0 : 0x06;  // the CO5300 panel has a 6-pixel column offset
    const std::size_t bytes = static_cast<std::size_t>(area->x2 - area->x1 + 1) * (area->y2 - area->y1 + 1) * 2;
    const void *tx = map;
    int y_first = area->y1;  // the rows left to send start here; an area larger than the bounce buffer goes in pieces
    esp_err_t flush_rc = ESP_OK;
    if (bounce && !esp_ptr_dma_capable(map)) {
        if (bytes <= bounce_bytes) {
            std::memcpy(bounce, map, bytes);
            tx = bounce;
        } else {
            // Larger than the bounce buffer: the SPI driver would allocate its own internal DMA buffer of this size and fails with
            // ESP_ERR_NO_MEM when the radios hold the internal RAM (seen on the map screen). Send it in even-numbered bands instead.
            const std::size_t row_bytes = static_cast<std::size_t>(area->x2 - area->x1 + 1) * 2;
            const int band = static_cast<int>(bounce_bytes / row_bytes) & ~1;
            if (band >= 2) {
                const auto *src = reinterpret_cast<const std::uint8_t *>(map);
                while (area->y2 + 1 - y_first > band && flush_rc == ESP_OK) {
                    std::memcpy(bounce, src + static_cast<std::size_t>(y_first - area->y1) * row_bytes, static_cast<std::size_t>(band) * row_bytes);
                    flush_in_pieces = true;
                    flush_rc = esp_lcd_panel_draw_bitmap(panel, area->x1 + dx, y_first, area->x2 + dx + 1, y_first + band, bounce);
                    if (flush_rc == ESP_OK && xSemaphoreTake(flush_piece_done, pdMS_TO_TICKS(200)) != pdTRUE) flush_rc = ESP_ERR_TIMEOUT;
                    flush_in_pieces = false;
                    y_first += band;
                }
                if (flush_rc == ESP_OK) {
                    const std::size_t rest = static_cast<std::size_t>(area->y2 + 1 - y_first) * row_bytes;
                    std::memcpy(bounce, src + static_cast<std::size_t>(y_first - area->y1) * row_bytes, rest);
                    tx = bounce;
                }
            }
        }
    }
    if (flush_rc == ESP_OK)
        flush_rc = esp_lcd_panel_draw_bitmap(panel, area->x1 + dx, y_first, area->x2 + dx + 1, area->y2 + 1, tx);
    if (flush_rc != ESP_OK) {
        // The completion callback will not run; release LVGL ourselves and drop this piece rather than reboot.
        if (++flush_failures <= 3 || flush_failures % 100 == 0)
            ESP_LOGW(TAG, "panel flush failed (%u so far): %s area=%d,%d..%d,%d bytes=%u bounced=%d dma_free=%u dma_largest=%u", flush_failures,
                     esp_err_to_name(flush_rc), static_cast<int>(area->x1), static_cast<int>(area->y1), static_cast<int>(area->x2),
                     static_cast<int>(area->y2), static_cast<unsigned>(bytes), tx == bounce ? 1 : 0,
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)));
        lv_disp_flush_ready(drv);
    }
}

void rounder_cb(lv_disp_drv_t *, lv_area_t *area) {
    area->x1 = (area->x1 >> 1) << 1;
    area->y1 = (area->y1 >> 1) << 1;
    area->x2 = ((area->x2 >> 1) << 1) + 1;
    area->y2 = ((area->y2 >> 1) << 1) + 1;
}

void tick_cb(void *) { lv_tick_inc(tick_ms); }

void lvgl_task(void *) {
    uint32_t delay = 500;
    for (;;) {
        if (xSemaphoreTake(lvgl_mux, portMAX_DELAY) == pdTRUE) {
            delay = lv_timer_handler();
            xSemaphoreGive(lvgl_mux);
        }
        if (delay > 500) delay = 500;
        if (delay < 1) delay = 1;
        vTaskDelay(pdMS_TO_TICKS(delay));
    }
}

lv_obj_t *status_label, *turn_label, *dist_label, *eta_label, *left_label, *total_label;
char shown[6][40];
lv_obj_t *build_parent = nullptr;  // the screen whose labels are being created

lv_obj_t *make_label(const lv_font_t *font, lv_color_t color, int y) {
    lv_obj_t *l = lv_label_create(build_parent);
    lv_obj_add_flag(l, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, 330);  // the round screen: keep text inside the circle
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    lv_label_set_text(l, "");
    return l;
}

void set_text(int slot, lv_obj_t *label, const char *text) {
    if (std::strncmp(shown[slot], text, sizeof shown[slot]) == 0) return;  // redraw only on a change
    std::snprintf(shown[slot], sizeof shown[slot], "%s", text);
    lv_label_set_text(label, text);
}

// Short names for the dash glyph codes, from the Tripper Dash glyph catalog (0x00..0x59 render; 0x5A.. hide).
void maneuver_name(uint8_t c, char *out, size_t n) {
    const char *s = nullptr;
    int exit_no = -1;
    if (c >= 0x5A) s = "";
    else if (c == 0x00) s = "ARRIVE";
    else if (c == 0x01) s = "ARRIVE LEFT";
    else if (c == 0x02) s = "ARRIVE RIGHT";
    else if (c == 0x03 || c == 0x21) s = "MERGE LEFT";
    else if (c == 0x04 || c == 0x22) s = "MERGE RIGHT";
    else if (c == 0x05) s = "FORK RIGHT";
    else if (c == 0x06) s = "FORK LEFT";
    else if (c == 0x07) s = "BRANCH RIGHT";
    else if (c == 0x08) s = "BRANCH LEFT";
    else if (c == 0x09 || c == 0x3B) s = "STRAIGHT";
    else if (c >= 0x0A && c <= 0x13) exit_no = c - 0x0A;
    else if (c == 0x14) s = "LEFT";
    else if (c == 0x15) s = "RIGHT";
    else if (c == 0x16) s = "SHARP LEFT";
    else if (c == 0x17) s = "SHARP RIGHT";
    else if (c == 0x18) s = "SLIGHT LEFT";
    else if (c == 0x19) s = "SLIGHT RIGHT";
    else if (c == 0x1A) s = "U-TURN RIGHT";
    else if (c == 0x3D) s = "U-TURN LEFT";
    else if (c == 0x1B || (c >= 0x1D && c <= 0x20)) s = "KEEP STRAIGHT";
    else if (c == 0x1C) s = "RECALCULATING";
    else if (c == 0x23 || c == 0x25) s = "JOIN LEFT";
    else if (c == 0x24 || c == 0x26) s = "JOIN RIGHT";
    else if (c == 0x27 || c == 0x2D || c == 0x2F) s = "EXIT RIGHT";
    else if (c == 0x28 || c == 0x2E || c == 0x30) s = "EXIT LEFT";
    else if (c == 0x29) s = "TURN OFF RIGHT";
    else if (c == 0x2A) s = "TURN OFF LEFT";
    else if (c >= 0x31 && c <= 0x3A) exit_no = c - 0x31;
    else if (c == 0x3C) s = "ARRIVED";
    else if (c == 0x3E) s = "FERRY";
    else if (c == 0x3F) s = "RAIL CROSSING";
    else if (c == 0x40) s = "NEAR ARRIVAL";
    else if (c == 0x42) s = "NO SIGNAL";
    else if (c >= 0x46 && c <= 0x4F) exit_no = c - 0x46 + 10;
    else if (c >= 0x50 && c <= 0x59) exit_no = c - 0x50 + 10;
    else s = "?";
    if (exit_no >= 0) std::snprintf(out, n, "ROUNDABOUT EXIT %d", exit_no);
    else std::snprintf(out, n, "%s", s);
}

void format_distance(std::optional<std::uint16_t> value, std::optional<std::uint8_t> unit, char *out, size_t n) {
    if (!value || !unit) {
        std::snprintf(out, n, "--");
        return;
    }
    const unsigned v = *value;
    switch (*unit) {
    case mfd::k1g::unit_metres: std::snprintf(out, n, "%u m", v); break;
    case mfd::k1g::unit_feet: std::snprintf(out, n, "%u ft", v); break;
    case mfd::k1g::unit_km_tenths: std::snprintf(out, n, "%u.%u km", v / 10, v % 10); break;
    case mfd::k1g::unit_mi_tenths: std::snprintf(out, n, "%u.%u mi", v / 10, v % 10); break;
    default: std::snprintf(out, n, "%u ?", v); break;  // an unit byte not in the table is never guessed
    }
}

// ---- video layer -------------------------------------------------------------------------------------------------
lv_obj_t *canvas = nullptr;
std::uint16_t *vbuf[2] = {nullptr, nullptr};
int vw = 0, vh = 0, vfront = -1;
int64_t last_video_us = 0;
bool video_layout = false;

void apply_arrow();

void place(lv_obj_t *l, const lv_font_t *font, int y) {
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
}

// With a picture the map fills the middle band of the round screen and the text moves to the bands above and below.
void set_video_layout(bool on) {
    if (on == video_layout) return;
    video_layout = on;
    if (on) {
        lv_obj_add_flag(status_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(total_label, LV_OBJ_FLAG_HIDDEN);
        place(turn_label, &lv_font_montserrat_22, -208);
        place(dist_label, &lv_font_montserrat_32, -172);
        place(eta_label, &lv_font_montserrat_22, 172);
        place(left_label, &lv_font_montserrat_16, 202);
    } else {
        if (canvas) lv_obj_add_flag(canvas, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(status_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(total_label, LV_OBJ_FLAG_HIDDEN);
        place(turn_label, &lv_font_montserrat_32, -100);
        place(dist_label, &lv_font_montserrat_48, -25);
        place(eta_label, &lv_font_montserrat_32, 60);
        place(left_label, &lv_font_montserrat_22, 110);
    }
    apply_arrow();
}

// v1's gen3 night palette
constexpr unsigned c_primary = 0xEFD2AA, c_secondary = 0xC09C77, c_in_range = 0x9CCB7A, c_alert = 0xFF7A4D, c_cold = 0x7FB8E6;

// ---- turn arrows ---------------------------------------------------------------------------------------------------
// The dash glyph codes (catalog in the TripperDash++ docs, field-verified on a Guerrilla 450) drawn as line art in a 100 x
// 100 box. These are our own simplified shapes, not the dash's bitmaps. A code with no drawable shape (ferry, rail crossing,
// no signal, recalculating, hidden) has none, and the turn name is shown as text instead.
struct ArrowLine {
    int n = 0;
    lv_point_t pt[14];
    bool dim = false;
};
struct Arrow {
    ArrowLine line[8];
    int count = 0;
    int exit_no = -1;  // a roundabout: the exit number to print inside the ring
    bool drawable = false;
};

struct Pt {
    int x, y;
};

Arrow *build_target = nullptr;

ArrowLine &add_line(bool dim) {
    ArrowLine &l = build_target->line[build_target->count++];
    l.n = 0;
    l.dim = dim;
    return l;
}
void add_point(ArrowLine &l, int x, int y) {
    if (l.n < 14) l.pt[l.n++] = lv_point_t{static_cast<lv_coord_t>(x), static_cast<lv_coord_t>(y)};
}

// A polyline, optionally with an arrowhead at its last point (two short strokes laid back along the last segment).
void poly(std::initializer_list<Pt> pts, bool head, bool dim = false, bool mirror = false) {
    if (build_target->count >= 6) return;
    ArrowLine &l = add_line(dim);
    Pt last{0, 0}, prev{0, 0};
    for (const Pt &p : pts) {
        prev = last;
        last = Pt{mirror ? 100 - p.x : p.x, p.y};
        add_point(l, last.x, last.y);
    }
    if (!head || l.n < 2) return;
    prev = Pt{l.pt[l.n - 2].x, l.pt[l.n - 2].y};
    const float dx = static_cast<float>(last.x - prev.x), dy = static_cast<float>(last.y - prev.y);
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1) return;
    const float ux = dx / len, uy = dy / len, c = 0.8660254f, s = 0.5f, size = 24;  // two strokes at +-30 degrees
    for (int side = -1; side <= 1; side += 2) {
        ArrowLine &h = add_line(dim);
        const float rx = -(ux * c - side * uy * s), ry = -(uy * c + side * ux * s);
        add_point(h, last.x, last.y);
        add_point(h, static_cast<int>(last.x + rx * size), static_cast<int>(last.y + ry * size));
    }
}

void ring(int cx, int cy, int r, bool dim) {
    ArrowLine &l = add_line(dim);
    for (int i = 0; i <= 12; ++i) {
        const float a = static_cast<float>(i) * 6.2831853f / 12.0f;
        add_point(l, cx + static_cast<int>(std::lround(r * std::cos(a))), cy + static_cast<int>(std::lround(r * std::sin(a))));
    }
}

void diamond(int cx, int cy, int w, int h) {  // an arrival pin
    ArrowLine &l = add_line(false);
    add_point(l, cx, cy - h);
    add_point(l, cx + w, cy - h / 3);
    add_point(l, cx, cy + h);
    add_point(l, cx - w, cy - h / 3);
    add_point(l, cx, cy - h);
}

// Fills `a` for a dash glyph code; a.drawable is false when there is no shape.
void make_arrow(std::uint8_t c, Arrow &a) {
    a = Arrow{};
    build_target = &a;
    const bool right = (c == 0x15 || c == 0x17 || c == 0x19 || c == 0x1A || c == 0x02 || c == 0x04 || c == 0x22 || c == 0x24 || c == 0x26 ||
                        c == 0x05 || c == 0x07 || c == 0x27 || c == 0x29 || c == 0x2D || c == 0x2F);
    const bool m = !right;  // mirror the right-hand drawing for the left-hand codes
    a.drawable = true;
    auto straight = [&](bool dim) { poly({{50, 96}, {50, 14}}, true, dim); };
    if (c == 0x09 || c == 0x3B) {
        straight(false);
    } else if (c == 0x14 || c == 0x15) {  // turn 90 degrees
        poly({{30, 96}, {30, 52}, {80, 52}}, true, false, m);
    } else if (c == 0x16 || c == 0x17) {  // sharp: more than 90 degrees
        poly({{32, 96}, {32, 36}, {72, 76}}, true, false, m);
    } else if (c == 0x18 || c == 0x19) {  // slight
        poly({{38, 96}, {38, 66}, {66, 24}}, true, false, m);
    } else if (c == 0x1A || c == 0x3D) {  // U-turn
        poly({{30, 96}, {30, 40}, {40, 22}, {60, 22}, {70, 40}, {70, 80}}, true, false, m);
    } else if (c == 0x05 || c == 0x06) {  // fork: stay on one leg
        poly({{50, 96}, {50, 62}, {26, 20}}, false, true, !m);
        poly({{50, 96}, {50, 62}, {76, 20}}, true, false, m);
    } else if (c == 0x1B || (c >= 0x1D && c <= 0x20)) {  // fork: continue straight
        poly({{50, 62}, {26, 24}}, false, true);
        poly({{50, 62}, {76, 24}}, false, true);
        poly({{50, 96}, {50, 14}}, true, false);
    } else if (c == 0x03 || c == 0x04 || c == 0x21 || c == 0x22 || (c >= 0x23 && c <= 0x26)) {  // merge or side road joining
        poly({{50, 96}, {50, 14}}, true, false);
        poly({{16, 96}, {50, 56}}, false, true, !m);
    } else if (c == 0x07 || c == 0x08) {  // a parallel road branches off
        straight(false);
        poly({{50, 62}, {84, 34}}, false, true, m);
    } else if (c == 0x27 || c == 0x28 || c == 0x2D || c == 0x2E || c == 0x2F || c == 0x30) {  // exit off the main road
        poly({{40, 96}, {40, 14}}, false, true);
        poly({{40, 96}, {40, 68}, {74, 26}}, true, false, m);
    } else if (c == 0x29 || c == 0x2A) {  // a sharper turn-off
        poly({{40, 96}, {40, 14}}, false, true);
        poly({{40, 96}, {40, 62}, {82, 50}}, true, false, m);
    } else if ((c >= 0x0A && c <= 0x13) || (c >= 0x31 && c <= 0x3A) || (c >= 0x46 && c <= 0x59)) {  // roundabout
        ring(50, 46, 26, false);
        poly({{50, 100}, {50, 74}}, false, false);
        a.exit_no = (c >= 0x0A && c <= 0x13) ? c - 0x0A : (c >= 0x31 && c <= 0x3A) ? c - 0x31 : (c >= 0x46 && c <= 0x4F) ? c - 0x46 + 10 : c - 0x50 + 10;
    } else if (c == 0x00 || c == 0x01 || c == 0x02) {  // arrival
        diamond(c == 0x01 ? 38 : (c == 0x02 ? 62 : 50), 26, 14, 20);
        poly({{50, 96}, {50, 62}}, false, true);
    } else if (c == 0x3C || c == 0x40) {
        diamond(50, 44, 22, 32);
    } else {
        a.drawable = false;
    }
    build_target = nullptr;
}

lv_obj_t *arrow_obj[8];
lv_obj_t *arrow_num = nullptr;
lv_point_t arrow_pts[8][14];  // lv_line keeps a pointer to its points
Arrow arrow;
int arrow_code = -1;  // the code drawn, or -1 for none
bool arrow_active = false;

// The box the arrow is drawn in: large when there is no map, a compact one in the top band beside the distance when the
// map is up.
void arrow_box(int &x, int &y, int &size) {
    if (video_layout) {
        size = 70;
        x = 128;
        y = 14;
    } else {
        size = 130;
        x = 168;
        y = 28;
    }
}

void apply_arrow() {
    int bx, by, size;
    arrow_box(bx, by, size);
    // The labels around the arrow: the turn name (and, without the map, the status line) give way to it; with the map up the
    // distance moves right to sit beside it.
    if (turn_label) {
        if (arrow_active) lv_obj_add_flag(turn_label, LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(turn_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (status_label && !video_layout) {
        if (arrow_active) lv_obj_add_flag(status_label, LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(status_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (dist_label) lv_obj_align(dist_label, LV_ALIGN_CENTER, video_layout && arrow_active ? 55 : 0, video_layout ? -172 : -25);
    const float k = static_cast<float>(size) / 100.0f;
    for (int i = 0; i < 8; ++i) {
        if (!arrow_active || i >= arrow.count) {
            lv_obj_add_flag(arrow_obj[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const ArrowLine &l = arrow.line[i];
        for (int p = 0; p < l.n; ++p) {
            arrow_pts[i][p].x = static_cast<lv_coord_t>(std::lround(l.pt[p].x * k));
            arrow_pts[i][p].y = static_cast<lv_coord_t>(std::lround(l.pt[p].y * k));
        }
        lv_line_set_points(arrow_obj[i], arrow_pts[i], static_cast<uint16_t>(l.n));
        lv_obj_set_style_line_width(arrow_obj[i], size >= 100 ? 9 : 6, 0);
        lv_obj_set_style_line_color(arrow_obj[i], lv_color_hex(l.dim ? 0x5A5045 : c_primary), 0);
        lv_obj_set_pos(arrow_obj[i], bx, by);
        lv_obj_clear_flag(arrow_obj[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (arrow_active && arrow.exit_no >= 0) {
        char num[16];
        std::snprintf(num, sizeof num, "%d", arrow.exit_no);
        lv_label_set_text(arrow_num, num);
        lv_obj_set_style_text_font(arrow_num, size >= 100 ? &lv_font_montserrat_32 : &lv_font_montserrat_22, 0);
        lv_obj_align(arrow_num, LV_ALIGN_TOP_LEFT, bx + static_cast<int>(50 * k) - 8, by + static_cast<int>(46 * k) - 14);
        lv_obj_clear_flag(arrow_num, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(arrow_num, LV_OBJ_FLAG_HIDDEN);
    }
}

// Sets the glyph code to draw (-1: none) and redraws only when it changed. The turn name text is kept for codes without a
// shape, and in the text-only layout beside a small arrow; with the map up and an arrow drawn, the name is hidden.
void set_arrow(int code) {
    if (code == arrow_code) return;
    arrow_code = code;
    arrow_active = false;
    if (code >= 0) {
        make_arrow(static_cast<std::uint8_t>(code), arrow);
        arrow_active = arrow.drawable;
    }
    apply_arrow();
}

// ---- screens: each is built when it is shown and deleted when it is left ---------------------------------------------
enum class Screen { nav, obd };
Screen current = Screen::nav;
std::atomic<bool> nav_visible{true};
lv_obj_t *nav_scr = nullptr, *obd_scr = nullptr;

// ---- telemetry face (v1 gen3 geometry and night palette; panel pixels, centre 233) ------------------------------------
constexpr int face_centre = 233;
constexpr int tile_col[2] = {149, 317}, tile_row[2] = {165, 306};
constexpr int tile_header_dy = -52, tile_header_h = 40, tile_value_dy = -4, tile_value_lh = 60, tile_gap = 8;
constexpr int ecu_icon_top = 368;
constexpr const char *dash = "\xE2\x80\x94";   // U+2014
constexpr const char *minus = "\xE2\x88\x92";  // U+2212, as v1's trims use

enum class Page { health, riding, tuning };
Page page = Page::health;
lv_obj_t *t_icon[4], *t_hdr[4], *t_val[4], *ecu_icon;
char shown_hdr[4][24], shown_val[4][24];
unsigned shown_color[4];
Page drawn_page = Page::tuning;  // forces the first layout
ObdView latest;
int64_t last_rotate_us = 0, last_manual_us = -100000000;

struct Tile {
    const lv_img_dsc_t *icon;
    const char *header;
    char value[24];
    unsigned color;
};

inline lv_obj_t *obj_parent() { return build_parent; }

lv_obj_t *new_screen() {
    lv_obj_t *scr = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    return scr;
}

void switch_to(Screen s);
void refresh_tiles();
void page_step(int by) { page = static_cast<Page>((static_cast<int>(page) + by) % 3); }

void gesture_cb(lv_event_t *) {
    const lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_get_act());  // as v1: an upward swipe goes to the next mode
    if (dir == LV_DIR_TOP && current == Screen::nav) switch_to(Screen::obd);
    else if (dir == LV_DIR_BOTTOM && current == Screen::obd) switch_to(Screen::nav);
    else if (current == Screen::obd && (dir == LV_DIR_LEFT || dir == LV_DIR_RIGHT)) {
        page_step(dir == LV_DIR_LEFT ? 1 : 2);  // v1: left to the next page, right to the previous, wrapping
        last_manual_us = esp_timer_get_time();
        last_rotate_us = last_manual_us;
        refresh_tiles();
    }
}

void build_nav_screen() {
    nav_scr = new_screen();
    lv_obj_add_event_cb(nav_scr, gesture_cb, LV_EVENT_GESTURE, nullptr);
    build_parent = nav_scr;
    status_label = make_label(&lv_font_montserrat_16, lv_color_make(0x80, 0x80, 0x80), -175);
    turn_label = make_label(&lv_font_montserrat_32, lv_color_white(), -100);
    dist_label = make_label(&lv_font_montserrat_48, lv_color_make(0xFF, 0xB0, 0x00), -25);
    eta_label = make_label(&lv_font_montserrat_32, lv_color_white(), 60);
    left_label = make_label(&lv_font_montserrat_22, lv_color_white(), 110);
    total_label = make_label(&lv_font_montserrat_22, lv_color_make(0x80, 0x80, 0x80), 145);
    lv_label_set_text(status_label, "v2 nav: waiting for phone");
    for (int i = 0; i < 8; ++i) {
        arrow_obj[i] = lv_line_create(nav_scr);
        lv_obj_add_flag(arrow_obj[i], LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_line_rounded(arrow_obj[i], true, 0);
        lv_obj_add_flag(arrow_obj[i], LV_OBJ_FLAG_HIDDEN);
    }
    arrow_num = lv_label_create(nav_scr);
    lv_obj_add_flag(arrow_num, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_text_color(arrow_num, lv_color_hex(c_primary), 0);
    arrow_code = -1;
    arrow_active = false;
    std::memset(shown, 0, sizeof shown);
    canvas = nullptr;  // created again when the first picture arrives
    video_layout = false;
}

void place_text(lv_obj_t *obj, const lv_font_t *font, int x, int top, int lh) {
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x - face_centre, top + (lh - font->line_height) / 2);
}

lv_obj_t *face_label(const lv_font_t *font) {
    lv_obj_t *l = lv_label_create(obj_parent());
    lv_obj_add_flag(l, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_text_font(l, font, 0);
    lv_label_set_text(l, "");
    return l;
}

lv_obj_t *face_icon() {
    lv_obj_t *img = lv_img_create(obj_parent());
    lv_obj_add_flag(img, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    return img;
}

void fmt0(char *out, size_t n, std::optional<float> v) {
    if (v) std::snprintf(out, n, "%.0f", static_cast<double>(*v)); else std::snprintf(out, n, "%s", dash);
}

// A signed number with one decimal: U+2212 for negative, "+" for positive (the trims), nothing for zero.
void fmt_signed1(char *out, size_t n, std::optional<float> v, bool plus) {
    if (!v) {
        std::snprintf(out, n, "%s", dash);
        return;
    }
    char digits[16];
    std::snprintf(digits, sizeof digits, "%.1f", static_cast<double>(*v < 0 ? -*v : *v));
    const bool zero = std::strcmp(digits, "0.0") == 0;
    std::snprintf(out, n, "%s%s", zero ? "" : (*v < 0 ? minus : (plus ? "+" : "")), digits);
}

void ride_text(char *out, size_t n, std::optional<std::uint64_t> ms) {
    if (!ms) {
        std::snprintf(out, n, "%s", dash);
        return;
    }
    const unsigned long long s = *ms / 1000;
    if (s < 3600) std::snprintf(out, n, "%u:%02u", static_cast<unsigned>(s / 60), static_cast<unsigned>(s % 60));
    else std::snprintf(out, n, "%uh%02u", static_cast<unsigned>(s / 3600), static_cast<unsigned>((s / 60) % 60));
}

void make_tiles(Tile *t) {
    const ObdView &v = latest;
    const bool running = v.rpm && *v.rpm > 0;
    char buf[24];
    for (int i = 0; i < 4; ++i) t[i] = Tile{nullptr, "", "", c_primary};
    switch (page) {
    case Page::health: {
        unsigned oil_c = c_primary;
        if (v.oil_c) oil_c = *v.oil_c < 60 ? c_cold : (*v.oil_c > 120 ? c_alert : c_in_range);  // v1's provisional edges
        t[0] = Tile{&gen3_icon_oil, "\xC2\xB0" "C", "", oil_c};
        fmt0(t[0].value, sizeof t[0].value, v.oil_c);
        t[1] = Tile{&gen3_icon_air, "\xC2\xB0" "C", "", c_primary};
        fmt0(t[1].value, sizeof t[1].value, v.intake_c);
        unsigned bat = c_primary;
        if (v.volts && running) bat = (*v.volts >= 12.5f && *v.volts <= 15.0f) ? c_in_range : c_alert;  // v1: judged only with the engine running
        t[2] = Tile{&gen3_icon_battery, "V", "", bat};
        if (v.volts) std::snprintf(t[2].value, sizeof t[2].value, "%.1f", static_cast<double>(*v.volts)); else std::snprintf(t[2].value, sizeof t[2].value, "%s", dash);
        t[3] = Tile{&gen3_icon_clock, "", "", c_primary};
        ride_text(t[3].value, sizeof t[3].value, v.ride_ms);
        break;
    }
    case Page::riding:
        t[0] = Tile{nullptr, "rpm", "", c_primary};
        fmt0(t[0].value, sizeof t[0].value, v.rpm);
        t[1] = Tile{nullptr, "km/h", "", c_primary};
        fmt0(t[1].value, sizeof t[1].value, v.speed_kmh);
        t[2] = Tile{nullptr, "LOAD %", "", c_primary};
        fmt0(t[2].value, sizeof t[2].value, v.load_pct);
        t[3] = Tile{nullptr, "TPS %", "", c_primary};
        fmt0(t[3].value, sizeof t[3].value, v.throttle_pct);
        break;
    case Page::tuning:
        t[0] = Tile{nullptr, "MAP kPa", "", c_primary};
        fmt0(t[0].value, sizeof t[0].value, v.map_kpa);
        t[1] = Tile{nullptr, "ADV \xC2\xB0", "", c_primary};
        fmt_signed1(t[1].value, sizeof t[1].value, v.advance_deg, false);
        t[2] = Tile{nullptr, "STFT 1 %", "", c_primary};
        fmt_signed1(t[2].value, sizeof t[2].value, v.stft1_pct, true);
        t[3] = Tile{nullptr, "STFT 2 %", "", c_primary};
        fmt_signed1(t[3].value, sizeof t[3].value, v.stft2_pct, true);
        break;
    }
    (void)buf;
}

int text_width(const char *s, const lv_font_t *font) {
    lv_point_t size;
    lv_txt_get_size(&size, s, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

// Draws the current page into the tile objects. The layout is recomputed when the page changes; otherwise only text and
// colour that changed are touched.
void refresh_tiles() {
    Tile t[4];
    make_tiles(t);
    const bool relayout = drawn_page != page;
    drawn_page = page;
    for (int i = 0; i < 4; ++i) {
        const int cx = tile_col[i % 2], cy = tile_row[i / 2];
        const int header_top = cy + tile_header_dy;
        if (relayout || std::strcmp(shown_hdr[i], t[i].header) != 0) {
            std::snprintf(shown_hdr[i], sizeof shown_hdr[i], "%s", t[i].header);
            const int w_text = t[i].header[0] ? text_width(t[i].header, &gen3_l23) : 0;
            const int w_icon = t[i].icon ? static_cast<int>(t[i].icon->header.w) : 0;
            const int w = w_icon + (w_icon && w_text ? tile_gap : 0) + w_text;
            const int left = cx - w / 2;
            if (t[i].icon) {
                lv_img_set_src(t_icon[i], t[i].icon);
                lv_obj_set_style_img_recolor(t_icon[i], lv_color_hex(c_secondary), 0);
                lv_obj_set_pos(t_icon[i], left, header_top);
                lv_obj_clear_flag(t_icon[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(t_icon[i], LV_OBJ_FLAG_HIDDEN);
            }
            lv_label_set_text(t_hdr[i], t[i].header);
            lv_obj_set_style_text_color(t_hdr[i], lv_color_hex(c_secondary), 0);
            if (w_text) place_text(t_hdr[i], &gen3_l23, left + w - w_text / 2, header_top, tile_header_h);
            place_text(t_val[i], &gen3_l56, cx, cy + tile_value_dy, tile_value_lh);
            shown_val[i][0] = 0;
        }
        const unsigned colour = std::strcmp(t[i].value, dash) == 0 ? c_secondary : t[i].color;  // v1: a dash is drawn secondary
        if (std::strcmp(shown_val[i], t[i].value) != 0) {
            std::snprintf(shown_val[i], sizeof shown_val[i], "%s", t[i].value);
            lv_label_set_text(t_val[i], t[i].value);
            place_text(t_val[i], &gen3_l56, cx, cy + tile_value_dy, tile_value_lh);  // the width changed: centre again
        }
        if (shown_color[i] != colour || relayout) {
            shown_color[i] = colour;
            lv_obj_set_style_text_color(t_val[i], lv_color_hex(colour), 0);
        }
    }
    if (latest.data_lost) lv_obj_clear_flag(ecu_icon, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(ecu_icon, LV_OBJ_FLAG_HIDDEN);
}


// ---- maintenance entry: a long press on the telemetry screen ----------------------------------------------------------------
// As v1's gated long press: held about 4 s without moving, and not with the engine running (an RPM reading above zero).
// A swipe moves the finger and never counts. The restart sets a one-shot flag and boots into maintenance (maint_v2.c).
int64_t press_start_us = 0;
lv_point_t press_start_pt{};

void press_cb(lv_event_t *e) {
    const lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (code == LV_EVENT_PRESSED) {
        press_start_us = esp_timer_get_time();
        lv_indev_get_point(indev, &press_start_pt);
        ESP_LOGI(TAG, "press at %d,%d", static_cast<int>(press_start_pt.x), static_cast<int>(press_start_pt.y));
    } else if (code == LV_EVENT_PRESSING && press_start_us) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        const int dx = p.x - press_start_pt.x, dy = p.y - press_start_pt.y;
        if (dx * dx + dy * dy > 30 * 30) {  // the finger moved: a swipe, not a hold
            ESP_LOGI(TAG, "press cancelled: moved to %d,%d", static_cast<int>(p.x), static_cast<int>(p.y));
            press_start_us = 0;
            return;
        }
        if (esp_timer_get_time() - press_start_us >= 4000000) {
            press_start_us = 0;
            const bool engine_running = latest.rpm && *latest.rpm > 0;
            ESP_LOGI(TAG, "press held 4 s: engine_running=%d", engine_running ? 1 : 0);
            if (!engine_running) v2_maint_request_restart();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (press_start_us) ESP_LOGI(TAG, "press ended after %d ms (code %d)", static_cast<int>((esp_timer_get_time() - press_start_us) / 1000), static_cast<int>(code));
        press_start_us = 0;
    }
}

void build_obd_screen() {
    obd_scr = new_screen();
    lv_obj_add_event_cb(obd_scr, gesture_cb, LV_EVENT_GESTURE, nullptr);
    lv_obj_add_event_cb(obd_scr, press_cb, LV_EVENT_ALL, nullptr);
    build_parent = obd_scr;
    for (int i = 0; i < 4; ++i) {
        t_icon[i] = face_icon();
        t_hdr[i] = face_label(&gen3_l23);
        t_val[i] = face_label(&gen3_l56);
        shown_hdr[i][0] = shown_val[i][0] = 0;
        shown_color[i] = 0;
    }
    ecu_icon = face_icon();
    lv_img_set_src(ecu_icon, &gen3_icon_ecu);
    lv_obj_set_style_img_recolor(ecu_icon, lv_color_hex(c_alert), 0);
    lv_obj_set_pos(ecu_icon, face_centre - static_cast<int>(gen3_icon_ecu.header.w) / 2, ecu_icon_top);
    page = Page::health;
    drawn_page = Page::tuning;
    last_rotate_us = esp_timer_get_time();
    last_manual_us = -100000000;
    refresh_tiles();
}

// Runs in the LVGL task (a gesture event), which holds the LVGL lock. The screen left is deleted after the event returns.
void switch_to(Screen s) {
    if (s == current) return;
    lv_obj_t *old = current == Screen::nav ? nav_scr : obd_scr;
    current = s;
    if (s == Screen::obd) {
        nav_visible = false;
        video_set_active(false);  // no decoding or drawing of the map while it is not on screen
        build_obd_screen();
        lv_scr_load(obd_scr);
        nav_scr = nullptr;
        canvas = nullptr;
        video_layout = false;
    } else {
        build_nav_screen();
        lv_scr_load(nav_scr);
        obd_scr = nullptr;
        nav_visible = true;
        video_set_active(true);  // the decoder resumes at the next keyframe
    }
    lv_obj_invalidate(lv_scr_act());  // a full redraw, so nothing of the old screen is left behind
    lv_obj_del_async(old);
    ESP_LOGI(TAG, "screen: %s", s == Screen::obd ? "obd" : "navigation");
}

void touch_read_cb(lv_indev_drv_t *, lv_indev_data_t *data) {
    std::uint16_t x = 0, y = 0;
    bool touched = false;
    if (mfd_i2c_lock(20)) {  // the bus is shared with the IMU sampler (i2c_bus.h); on a timeout this poll reports "released"
        touched = getTouch(&x, &y);
        mfd_i2c_unlock();
    }
    if (touched) {  // raw panel coordinates, as v1 passes them
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}
}  // namespace

void display_play_startup() {
    xSemaphoreTake(lvgl_mux, portMAX_DELAY);
    startup_animation_play();
    xSemaphoreGive(lvgl_mux);
}

void display_init(bool maintenance) {
    lcd_id = read_lcd_id();
    ESP_LOGI(TAG, "panel selector=0x%02x", lcd_id);

    static lv_disp_draw_buf_t draw_buf;
    static lv_disp_drv_t drv;
    // The vendor macros use designated initializers in an order C++ rejects; these are the same values.
    spi_bus_config_t bus{};
    bus.sclk_io_num = GPIO_NUM_10;
    bus.data0_io_num = GPIO_NUM_11;
    bus.data1_io_num = GPIO_NUM_12;
    bus.data2_io_num = GPIO_NUM_13;
    bus.data3_io_num = GPIO_NUM_14;
    bus.max_transfer_sz = h_res * v_res * 16 / 8;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_handle_t io = nullptr;
    esp_lcd_panel_io_spi_config_t io_cfg{};
    io_cfg.cs_gpio_num = GPIO_NUM_9;
    io_cfg.dc_gpio_num = -1;
    io_cfg.spi_mode = 0;
    io_cfg.pclk_hz = 40 * 1000 * 1000;
    io_cfg.trans_queue_depth = 10;
    io_cfg.on_color_trans_done = flush_ready;
    io_cfg.user_ctx = &drv;
    io_cfg.lcd_cmd_bits = 32;
    io_cfg.lcd_param_bits = 8;
    io_cfg.flags.quad_mode = true;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(static_cast<esp_lcd_spi_bus_handle_t>(SPI2_HOST), &io_cfg, &io));
    sh8601_vendor_config_t vendor{};
    vendor.flags.use_qspi_interface = 1;
    vendor.init_cmds = lcd_id == sh8601_id ? sh8601_init : co5300_init;
    vendor.init_cmds_size = lcd_id == sh8601_id ? sizeof sh8601_init / sizeof sh8601_init[0]
                                                : sizeof co5300_init / sizeof co5300_init[0];
    esp_lcd_panel_dev_config_t panel_cfg{};
    panel_cfg.reset_gpio_num = GPIO_NUM_21;
    panel_cfg.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    panel_cfg.bits_per_pixel = 16;
    panel_cfg.vendor_config = &vendor;
    esp_lcd_panel_handle_t panel = nullptr;
    ESP_ERROR_CHECK(esp_lcd_new_panel_sh8601(io, &panel_cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, false));

    flush_piece_done = xSemaphoreCreateBinary();
    bounce = static_cast<std::uint8_t *>(heap_caps_malloc(bounce_bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "flush bounce buffer %u bytes %s", static_cast<unsigned>(bounce_bytes), bounce ? "reserved" : "NOT allocated");
    lv_init();
    // The draw buffers are in PSRAM (aligned to the 64-byte cache line, whole lines): internal RAM cannot spare 2 x 54 KB. Every flush goes
    // through the internal bounce buffer already, because LVGL's software rotation hands over its own (non-DMA) buffer.
    const size_t rows = maintenance ? maint_draw_rows : draw_rows;
    const size_t pixels = static_cast<size_t>(h_res) * rows;
    const size_t draw_bytes = (pixels * sizeof(lv_color_t) + 63) & ~static_cast<size_t>(63);
    auto *b1 = static_cast<lv_color_t *>(heap_caps_aligned_alloc(64, draw_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    auto *b2 = static_cast<lv_color_t *>(heap_caps_aligned_alloc(64, draw_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    assert(b1 && b2);
    lv_disp_draw_buf_init(&draw_buf, b1, b2, pixels);
    lv_disp_drv_init(&drv);
    drv.hor_res = h_res;
    drv.ver_res = v_res;
    drv.flush_cb = flush_cb;
    drv.rounder_cb = rounder_cb;
    drv.draw_buf = &draw_buf;
    drv.user_data = panel;
    drv.sw_rotate = 1;  // as v1: the panel is mounted rotated
    drv.rotated = LV_DISP_ROT_270;
    lv_disp_drv_register(&drv);

    const esp_timer_create_args_t tick_args = {.callback = tick_cb, .name = "lvgl_tick"};
    esp_timer_handle_t tick = nullptr;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick, tick_ms * 1000));

    lvgl_mux = xSemaphoreCreateMutex();
    assert(lvgl_mux);
    mfd_i2c_bus_init();
    Touch_Init();
    // The vendor touch helper sets 600 kHz on the shared bus; lower it to 400 kHz as v1 does (the IMU was characterised there).
    i2c_config_t shared_i2c{};
    shared_i2c.mode = I2C_MODE_MASTER;
    shared_i2c.sda_io_num = GPIO_NUM_47;
    shared_i2c.scl_io_num = GPIO_NUM_48;
    shared_i2c.sda_pullup_en = GPIO_PULLUP_ENABLE;
    shared_i2c.scl_pullup_en = GPIO_PULLUP_ENABLE;
    shared_i2c.master.clk_speed = 400 * 1000;
    i2c_param_config(I2C_NUM_0, &shared_i2c);
    static lv_indev_drv_t indev;
    lv_indev_drv_init(&indev);
    indev.type = LV_INDEV_TYPE_POINTER;
    indev.read_cb = touch_read_cb;
    lv_indev_drv_register(&indev);
    if (maintenance) {
        maint_screen_create();  // v2's maintenance screen, with the Wi-Fi QR code
    } else {
        build_nav_screen();
        lv_scr_load(nav_scr);
    }
    xTaskCreate(lvgl_task, "lvgl", 12 * 1024, nullptr, 2, nullptr);

    xSemaphoreTake(lvgl_mux, portMAX_DELAY);
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(nullptr);
    xSemaphoreGive(lvgl_mux);
    vTaskDelay(pdMS_TO_TICKS(100));  // let the first frame reach the panel before it lights
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
    ESP_LOGI(TAG, "display up");
}

// Bench aid: step through the arrow shapes on the board every 2.5 s, whatever the phone sends. Off in normal use.
constexpr bool arrow_gallery = false;
constexpr std::uint8_t gallery_codes[] = {0x09, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x3D, 0x05, 0x06, 0x1B, 0x03, 0x04,
                                          0x07, 0x08, 0x27, 0x28, 0x29, 0x2A, 0x0B, 0x0C, 0x32, 0x00, 0x01, 0x02, 0x3C};

void display_show(const mfd::k1g::ActiveNav &nav_in, bool link, bool fresh_in) {
    mfd::k1g::ActiveNav gallery_nav = nav_in;
    bool fresh = fresh_in;
    const mfd::k1g::ActiveNav *np = &nav_in;
    if (arrow_gallery) {
        gallery_nav.primary_maneuver = gallery_codes[(esp_timer_get_time() / 2500000) % sizeof gallery_codes];
        gallery_nav.primary_distance = 150;
        gallery_nav.primary_unit = mfd::k1g::unit_feet;
        fresh = true;
        np = &gallery_nav;
    }
    const mfd::k1g::ActiveNav &nav = *np;
    if (!lvgl_mux || !nav_visible) return;
    char turn[32] = "", dist[24] = "", eta[16] = "", left[24] = "", total[40] = "";
    const char *status = !link ? "v2 nav: waiting for phone" : (fresh ? "navigating" : "phone linked, no route");
    if (fresh) {
        if (nav.primary_maneuver) maneuver_name(*nav.primary_maneuver, turn, sizeof turn);
        format_distance(nav.primary_distance, nav.primary_unit, dist, sizeof dist);
        if (nav.eta) std::snprintf(eta, sizeof eta, "ETA %c%c:%c%c", (*nav.eta)[0], (*nav.eta)[1], (*nav.eta)[2], (*nav.eta)[3]);
        if (nav.remaining) {
            const auto &r = *nav.remaining;  // DDHHMM digits
            const int days = (r[0] - '0') * 10 + (r[1] - '0'), hours = (r[2] - '0') * 10 + (r[3] - '0'),
                      mins = (r[4] - '0') * 10 + (r[5] - '0');
            if (days > 0) std::snprintf(left, sizeof left, "%dd %dh left", days, hours);
            else if (hours > 0) std::snprintf(left, sizeof left, "%dh %02dm left", hours, mins);
            else std::snprintf(left, sizeof left, "%d min left", mins);
        }
        char t[24];
        format_distance(nav.total_distance, nav.total_unit, t, sizeof t);
        if (nav.total_distance) std::snprintf(total, sizeof total, "%s to go", t);
    }
    if (xSemaphoreTake(lvgl_mux, pdMS_TO_TICKS(200)) != pdTRUE) return;
    if (current != Screen::nav) {
        xSemaphoreGive(lvgl_mux);
        return;
    }
    if (video_layout && esp_timer_get_time() - last_video_us > 3000000) set_video_layout(false);
    set_arrow(fresh && nav.primary_maneuver ? static_cast<int>(*nav.primary_maneuver) : -1);
    set_text(0, status_label, status);
    set_text(1, turn_label, turn);
    set_text(2, dist_label, dist);
    set_text(3, eta_label, eta);
    set_text(4, left_label, left);
    set_text(5, total_label, total);
    xSemaphoreGive(lvgl_mux);
}

std::uint16_t *display_video_back_buffer(int width, int height) {
    if (!lvgl_mux) return nullptr;
    if (!vbuf[0]) {  // sized once, for the first picture; a different size later is ignored
        vw = width;
        vh = height;
        for (auto &b : vbuf) b = static_cast<std::uint16_t *>(heap_caps_malloc(static_cast<size_t>(vw) * vh * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!vbuf[0] || !vbuf[1]) {
            ESP_LOGE(TAG, "video buffers not allocated (%dx%d)", width, height);
            return nullptr;
        }
        ESP_LOGI(TAG, "video picture %dx%d", width, height);
    }
    if (width != vw || height != vh) return nullptr;
    return vbuf[vfront == 0 ? 1 : 0];
}

void display_video_commit() {
    if (!lvgl_mux || !vbuf[0] || !nav_visible) return;
    const int back = vfront == 0 ? 1 : 0;
    if (xSemaphoreTake(lvgl_mux, pdMS_TO_TICKS(200)) != pdTRUE) return;
    if (current != Screen::nav) {
        xSemaphoreGive(lvgl_mux);
        return;
    }
    if (!canvas) {
        canvas = lv_canvas_create(nav_scr);
        lv_obj_add_flag(canvas, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_clear_flag(canvas, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_background(canvas);  // the text stays in front of the map
    }
    lv_canvas_set_buffer(canvas, vbuf[back], vw, vh, LV_IMG_CF_TRUE_COLOR);
    lv_obj_align(canvas, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(canvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(canvas);
    vfront = back;
    last_video_us = esp_timer_get_time();
    set_video_layout(true);
    xSemaphoreGive(lvgl_mux);
}

void display_show_obd(const ObdView &v) {
    if (!lvgl_mux || nav_visible) return;
    if (xSemaphoreTake(lvgl_mux, pdMS_TO_TICKS(200)) != pdTRUE) return;
    if (current == Screen::obd) {
        latest = v;
        const int64_t now = esp_timer_get_time();
        if (now - last_manual_us > 30000000 && now - last_rotate_us >= 5000000) {  // v1: every 5 s, paused 30 s by a swipe
            page_step(1);
            last_rotate_us = now;
        }
        refresh_tiles();
    }
    xSemaphoreGive(lvgl_mux);
}
