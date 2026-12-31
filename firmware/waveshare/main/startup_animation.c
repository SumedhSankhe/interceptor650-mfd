// Startup animation (#75): the owner-approved version C reveal, 150 frames at a nominal 60 fps on the
// 466 x 466 panel. Method and measurements: docs/verification/display/startup-animation.md.
//
// The asset is firmware/virtual/startup75/approved.bin repacked at build time by pack.py (--xor), which
// checks every frame's canvas CRC. Per frame: a 16-byte header {compressed, raw, areas, crc}, `areas`
// dirty rectangles of four uint16 (x1, y1, x2, y2), then a zlib stream of spans. A span is a uint32 token,
// (first pixel index << 9) | pixel count, followed by that many RGB565 pixels in panel byte order, XORed
// against the previous canvas.
//
// A decoder task inflates frames into PSRAM two ahead of the display loop. The board's refresh cannot hold
// 60 fps for the larger frames, so a late frame moves the rest of the schedule back instead of being caught
// up, and the last frame is held before the dashboard is revealed. Any failure (allocation, task creation,
// a malformed asset, a decode error) ends playback early and the dashboard appears as it would without it.
#include "startup_animation.h"
#ifdef MFD_DISPLAY_ROTATION
#include "display_rotation_flush.h"
#endif
#ifdef MFD_STARTUP_TURNED
// The asset is turn.py's: the same frames as the round panel shows them with the housing rotation. They go straight to the panel, 32 x 12
// tiles at a time, without LVGL or a rotation. The dashboard is drawn unseen while the last frame is held, and the ribbon slides over a
// turned copy of it (startup_turned.cpp).
#include "startup_turned.h"
#endif

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "miniz.h"
#if defined(MFD_RIBBON_TRANSITION) || defined(MFD_FRAME_DUMP)
#include <stdio.h>
#endif

extern const uint8_t asset_begin[] asm("_binary_startup_animation_bin_start");
extern const uint8_t asset_end_linked[] asm("_binary_startup_animation_bin_end");

#ifdef MFD_STARTUP_FAULT_FLASH
// Test builds only (docs/verification/radio/parallel-links.md): a fault code is read from a raw flash word at 0x700000, outside
// every partition, so the fallbacks can be exercised without a rebuild. 0 or no magic: no fault.
//   1 asset truncated mid-frame      2 asset empty (missing)          3 frame 40's zlib data corrupted in RAM
//   4 canvas allocation fails        5 strip allocation probe fails    6 frame 40's zlib data truncated
#include "esp_flash.h"
enum { FAULT_FLASH_ADDR = 0x700000, FAULT_MAGIC = 0x464c5400 };
static unsigned fault_code;
#define FAULT(n) (fault_code == (n))
#else
#define FAULT(n) 0
#endif
static const uint8_t *asset_end = asset_end_linked;

enum {
    SIDE = 466,
    PIXELS = SIDE * SIDE,
    PERIOD_US = 1000000 / 60,
    MAX_FRAMES = 240,
    MAX_FRAME_BYTES = PIXELS * 6, // sanity bound: every pixel in a span of its own
    QUEUE_DEPTH = 2,      // frames decoded ahead; the measured configuration
    DECODER_CORE = 1,     // core 0 was slower in the emulator and on the board
#ifdef MFD_DISPLAY_ROTATION
    SLIP_CAP_US = 1000000, // the old image slipped 0.82 s in total; the cap is 1.0 s
    LATE_SKIP_US = 4000,   // a frame that starts this late, once the cap is reached, is not drawn
#endif
    HOLD_EXTRA_US = 350000, // with the sequence's own still frames the final image stays about 0.5 s
};

static const char *TAG = "startup";

typedef struct {
    uint32_t compressed, raw, areas, crc;
} Header;
typedef struct {
    Header h;
    const uint8_t *bounds, *input;
} Frame;
typedef struct {
    unsigned index;
    uint8_t *bytes; // NULL for a frame without changes
    bool ok;
} Packet;

static Frame frames[MAX_FRAMES];
static unsigned frame_count;
static QueueHandle_t ready;
static SemaphoreHandle_t credit, finished;
static volatile bool stop;

static void finish_refresh(void)
{
    lv_refr_now(NULL);
    while (lv_disp_get_default()->driver->draw_buf->flushing) {
        taskYIELD();
    }
}

#ifdef MFD_STARTUP_HANDOFF_LOG
// Measurement lines for the hand-off from the last animation frame to the dashboard
// (docs/verification/display/ribbon-transition.md).
static void log_heap(const char *tag)
{
    ESP_LOGI(TAG, "handoff mem=%s us=%lld int_free=%u int_min=%u ps_free=%u ps_min=%u", tag,
             (long long)esp_timer_get_time(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
}
#else
#define log_heap(tag) ((void)0)
#endif

#ifdef MFD_FRAME_DUMP
// Emulator capture (virtual panel only): every flushed area while the hand-off runs goes to the console as
// "FDA x1 y1 x2 y2", base64 data lines "FDD ..." and "FDF <n>" at the end of each refresh; tools/ribbon_frames.py
// rebuilds the frames. Timing in a capture run is not meaningful (the console is the slow part).
static volatile bool dump_on;
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
void startup_frame_dump(int x1, int y1, int x2, int y2, const void *data)
{
    if (!dump_on) {
        return;
    }
    const uint8_t *p = data;
    const size_t bytes = (size_t)(x2 - x1 + 1) * (y2 - y1 + 1) * 2;
    printf("FDA %d %d %d %d\n", x1, y1, x2, y2);
    char line[4 * 48 + 1];
    for (size_t at = 0; at < bytes;) {
        const size_t n = bytes - at > 144 ? 144 : bytes - at;
        size_t o = 0;
        for (size_t i = 0; i < n; i += 3) {
            const uint32_t v = (uint32_t)p[at + i] << 16 | (i + 1 < n ? (uint32_t)p[at + i + 1] << 8 : 0) |
                               (i + 2 < n ? p[at + i + 2] : 0);
            line[o++] = B64[v >> 18 & 63];
            line[o++] = B64[v >> 12 & 63];
            line[o++] = i + 1 < n ? B64[v >> 6 & 63] : '=';
            line[o++] = i + 2 < n ? B64[v & 63] : '=';
        }
        line[o] = 0;
        printf("FDD %s\n", line);
        at += n;
    }
}
#endif

// Sleeps while the deadline is far, then polls in short delays so the frame starts on time.
static void wait_until(int64_t release)
{
    int64_t left;
    while ((left = release - esp_timer_get_time()) > 0) {
        if (left > 12000) {
            vTaskDelay(1);
        } else {
            esp_rom_delay_us(left > 500 ? 500 : left);
        }
    }
}

// Walks the asset once. Returns false if a header points outside the asset or a size is implausible.
static bool index_frames(void)
{
    const uint8_t *cursor = asset_begin;
    frame_count = 0;
    while (cursor < asset_end) {
        if (frame_count == MAX_FRAMES || (size_t)(asset_end - cursor) < sizeof(Header)) {
            return false;
        }
        Frame *f = &frames[frame_count];
        memcpy(&f->h, cursor, sizeof(Header));
        cursor += sizeof(Header);
        if (f->h.raw > MAX_FRAME_BYTES || f->h.areas > 64 || (size_t)(asset_end - cursor) < f->h.areas * 8u ||
            (size_t)(asset_end - cursor) - f->h.areas * 8u < f->h.compressed) {
            return false;
        }
        f->bounds = cursor;
        f->input = cursor + f->h.areas * 8u;
        cursor = f->input + f->h.compressed;
        frame_count++;
    }
    return frame_count > 0;
}

static void decoder_task(void *unused)
{
    tinfl_decompressor *decoder = malloc(sizeof(*decoder));
    for (unsigned i = 0; i < frame_count && !stop; i++) {
        while (!stop && xSemaphoreTake(credit, pdMS_TO_TICKS(20)) != pdTRUE) {
        }
        if (stop) {
            break;
        }
        const Frame *f = &frames[i];
        Packet packet = {.index = i, .bytes = NULL, .ok = decoder != NULL};
        if (packet.ok && f->h.raw) {
            packet.bytes = heap_caps_malloc(f->h.raw, MALLOC_CAP_SPIRAM);
            size_t in = f->h.compressed, out = f->h.raw;
            const uint8_t *input = f->input;
#ifdef MFD_STARTUP_FAULT_FLASH
            uint8_t *damaged = NULL;
            if (i == 40 && (FAULT(3) || FAULT(6))) {
                if (FAULT(6)) {
                    in /= 2;
                } else if ((damaged = malloc(in)) != NULL) {
                    memcpy(damaged, f->input, in);
                    for (size_t k = in / 2; k < in / 2 + 16 && k < in; k++) {
                        damaged[k] ^= 0xa5;
                    }
                    input = damaged;
                }
            }
#endif
            if (packet.bytes) {
                tinfl_init(decoder);
                const tinfl_status status =
                    tinfl_decompress(decoder, input, &in, packet.bytes, packet.bytes, &out,
                                     TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
                packet.ok = status == TINFL_STATUS_DONE && out == f->h.raw;
            } else {
                packet.ok = false;
            }
#ifdef MFD_STARTUP_FAULT_FLASH
            free(damaged);
#endif
        }
        // A credit was taken, so the queue has room.
        xQueueSend(ready, &packet, portMAX_DELAY);
        if (!packet.ok) {
            break;
        }
    }
    free(decoder);
    xSemaphoreGive(finished);
    vTaskSuspend(NULL);
}

#ifdef MFD_STARTUP_TURNED
static uint16_t changed_tiles[MFD_ROT_TILE_ROWS]; // since the last frame shown

static void mark_tiles(size_t first, size_t count)
{
    const size_t y = first / SIDE, x = first % SIDE; // turn.py never lets a span cross a row
    if (count && x + count <= SIDE) {
        changed_tiles[y / 12] |= (uint16_t)((2u << ((x + count - 1) / 32)) - (1u << (x / 32)));
    }
}

static void copy_canvas(void *canvas, int x1, int y1, int x2, int y2, uint16_t *out)
{
    const size_t w = (size_t)(x2 - x1 + 1);
    for (int y = y1; y <= y2; y++, out += w) {
        memcpy(out, (const uint16_t *)canvas + (size_t)y * SIDE + x1, w * 2);
    }
}
#endif

// Applies one frame's spans to the canvas. Returns false on a span that leaves the frame data or the canvas.
static bool apply_spans(const Frame *f, const uint8_t *data, uint8_t *canvas)
{
    size_t used = 0;
    while (used < f->h.raw) {
        if (f->h.raw - used < 4) {
            return false;
        }
        uint32_t token;
        memcpy(&token, data + used, 4);
        const size_t first = token >> 9, bytes = (size_t)(token & 511) * 2;
        used += 4;
        if (f->h.raw - used < bytes || first + (token & 511) > PIXELS) {
            return false;
        }
#ifdef MFD_STARTUP_TURNED
        mark_tiles(first, token & 511);
#endif
        uint8_t *dst = canvas + first * 2;
        const uint8_t *src = data + used;
        for (size_t j = 0; j < bytes; j++) {
            dst[j] ^= src[j];
        }
        used += bytes;
    }
    return true;
}

#if defined(MFD_RIBBON_TRANSITION) && !defined(MFD_STARTUP_TURNED)
// Ribbon away (docs/verification/display/ribbon-transition.md): the last frame is cut into STRIPS horizontal strips, each an
// image object whose data points into the one canvas buffer (no copies). The strips slide off sideways, alternating
// right and left, centre strips first, with a cubic ease-in, and reveal the dashboard underneath. Time-based: each
// refresh places the strips for the time that has passed, so a slow refresh drops frames instead of slowing the
// motion. Slide only: no blur, no fade.
enum {
    STRIPS = 10,
    RIBBON_US = 900000,
    STAGGER_PCT = 45, // the last strip starts this share of RIBBON_US late
};

typedef struct {
    lv_obj_t *obj;
    lv_img_dsc_t dsc;
    int y, h, dir, x;
    int64_t delay_us;
    bool gone;
} Strip;

static bool ribbon_away(lv_obj_t *cover, uint8_t *canvas)
{
    static Strip strips[STRIPS];
    // The strip objects come from LVGL's allocator, and LVGL halts (LV_ASSERT_MALLOC) when it fails. Probe it first and cut
    // to the dashboard instead if there is no room. 8 KB is about seven times what ten strips take.
    void *probe = FAULT(5) ? NULL : lv_mem_alloc(8192);
    if (!probe) {
        ESP_LOGE(TAG, "no memory for the ribbon strips; cutting to the dashboard");
        return false; // the caller removes the image as it does without the ribbon
    }
    lv_mem_free(probe);
    const int64_t span_us = RIBBON_US * (100 - STAGGER_PCT) / 100;
    const int64_t max_delay_us = RIBBON_US - span_us;
    for (int i = 0; i < STRIPS; i++) {
        Strip *s = &strips[i];
        s->y = i * SIDE / STRIPS;
        s->h = (i + 1) * SIDE / STRIPS - s->y;
        s->dir = i % 2 == 0 ? 1 : -1;
        s->x = 0;
        s->gone = false;
        const int rank = abs(2 * i - (STRIPS - 1)); // 1 for the two middle strips, STRIPS-1 for the outer ones
        s->delay_us = (int64_t)(rank - 1) * max_delay_us / (STRIPS - 2);
        s->dsc = (lv_img_dsc_t){.header = {.cf = LV_IMG_CF_TRUE_COLOR, .w = SIDE, .h = s->h},
                                .data = canvas + (size_t)s->y * SIDE * 2,
                                .data_size = (uint32_t)s->h * SIDE * 2};
        s->obj = lv_img_create(lv_scr_act());
        lv_img_set_src(s->obj, &s->dsc);
        lv_obj_set_pos(s->obj, 0, s->y);
    }
    lv_obj_del(cover); // the strips already cover it; nothing changes on screen
    log_heap("strips_ready");
#ifdef MFD_FRAME_DUMP
    lv_obj_invalidate(lv_scr_act());
    dump_on = true;
    finish_refresh();
    printf("FDF 0\n");
#endif
    unsigned frames = 0;
    bool mid_logged = false;
    uint64_t inv_total = 0, refresh_total = 0;
    int64_t refresh_max = 0;
    const int64_t start = esp_timer_get_time();
    for (;;) {
#ifdef MFD_RIBBON_STEP_US
        // Capture runs only: the clock is virtual (a fixed step per refresh), so a slow console does not drop frames.
        const int64_t t = (int64_t)frames * MFD_RIBBON_STEP_US;
#else
        const int64_t t = esp_timer_get_time() - start;
#endif
        for (int i = 0; i < STRIPS; i++) {
            Strip *s = &strips[i];
            if (s->gone) {
                continue;
            }
            float p = (float)(t - s->delay_us) / (float)span_us;
            p = p < 0 ? 0 : p > 1 ? 1 : p;
            const int x = s->dir * (int)(p * p * p * SIDE + 0.5f);
            if (x != s->x) {
                s->x = x;
                lv_obj_set_x(s->obj, x);
            }
            if (p >= 1) {
                s->gone = true;
                lv_obj_add_flag(s->obj, LV_OBJ_FLAG_HIDDEN);
            }
        }
        // Area queued for this refresh. LVGL joins overlapping rectangles, so this bounds what is drawn.
        uint32_t inv = 0;
        const lv_disp_t *d = lv_disp_get_default();
        for (int i = 0; i < d->inv_p; i++) {
            if (!d->inv_area_joined[i]) {
                inv += lv_area_get_size(&d->inv_areas[i]);
            }
        }
        const int64_t r0 = esp_timer_get_time();
        finish_refresh();
        const int64_t r = esp_timer_get_time() - r0;
        frames++;
        inv_total += inv;
        refresh_total += r;
        if (r > refresh_max) {
            refresh_max = r;
        }
#ifdef MFD_STARTUP_HANDOFF_LOG
        ESP_LOGI(TAG, "ribbon frame=%u t_us=%lld inv_px=%u refresh_us=%lld", frames, (long long)t, (unsigned)inv,
                 (long long)r);
        if (!mid_logged && t >= RIBBON_US / 2) {
            mid_logged = true;
            log_heap("ribbon_mid");
        }
#endif
#ifdef MFD_FRAME_DUMP
        printf("FDF %u\n", frames);
#endif
        if (t >= RIBBON_US) {
            break;
        }
    }
    (void)mid_logged;
#ifdef MFD_FRAME_DUMP
    dump_on = false;
#endif
    for (int i = 0; i < STRIPS; i++) {
        lv_obj_del(strips[i].obj);
        lv_img_cache_invalidate_src(&strips[i].dsc);
    }
    ESP_LOGI(TAG,
             "ribbon: strips=%d frames=%u duration_us=%lld inv_px_total=%llu refresh_us_total=%llu refresh_us_max=%lld",
             STRIPS, frames, (long long)(esp_timer_get_time() - start), (unsigned long long)inv_total,
             (unsigned long long)refresh_total, (long long)refresh_max);
    return true;
}
#endif

void startup_animation_play(void)
{
#ifdef MFD_STARTUP_TURNED
    uint16_t *dashboard = NULL;
    int64_t show_total = 0, show_max = 0, gap_max = 0, last_shown = 0;
    unsigned drawn = 0;
    memset(changed_tiles, 0, sizeof(changed_tiles));
#else
    static lv_img_dsc_t image_data;
#endif
    const int64_t entry = esp_timer_get_time();
    uint8_t *canvas = NULL;
#ifndef MFD_STARTUP_TURNED
    lv_obj_t *image = NULL;
#endif
    TaskHandle_t worker = NULL;
    unsigned shown = 0, late = 0, dropped = 0;
    int64_t slip = 0;
    bool complete = false;
    Packet packet;

#if defined(MFD_DISPLAY_ROTATION) && defined(MFD_DISPLAY_ROTATION_FAST_ANIMATION)
    mfd_rot_set_fast(true); // the rotation's cheaper filter while the animation and the ribbon move (display_rotation_flush.h)
#endif
    stop = false;
    ready = NULL;
    credit = finished = NULL;
#ifdef MFD_STARTUP_FAULT_FLASH
    {
        uint32_t word = 0;
        fault_code = esp_flash_read(NULL, &word, FAULT_FLASH_ADDR, 4) == ESP_OK && (word & ~0xffu) == FAULT_MAGIC
                         ? (word & 0xffu)
                         : 0;
        asset_end = asset_end_linked;
        if (FAULT(1)) {
            asset_end = asset_begin + (asset_end_linked - asset_begin) / 2 + 7; // ends inside a frame
        } else if (FAULT(2)) {
            asset_end = asset_begin;
        }
        ESP_LOGW(TAG, "fault injection: code=%u", fault_code);
    }
#endif
    if (!index_frames()) {
        ESP_LOGE(TAG, "asset rejected; skipping");
        return;
    }
    canvas = FAULT(4) ? NULL : heap_caps_calloc(PIXELS, 2, MALLOC_CAP_SPIRAM);
    ready = xQueueCreate(QUEUE_DEPTH, sizeof(Packet));
    credit = xSemaphoreCreateCounting(QUEUE_DEPTH, QUEUE_DEPTH);
    finished = xSemaphoreCreateBinary();
    if (!canvas || !ready || !credit || !finished) {
        ESP_LOGE(TAG, "no memory; skipping");
        goto cleanup;
    }
#ifndef MFD_STARTUP_TURNED
    image_data = (lv_img_dsc_t){.header = {.cf = LV_IMG_CF_TRUE_COLOR, .w = SIDE, .h = SIDE},
                                .data = canvas,
                                .data_size = PIXELS * 2};
    // Created last, so it covers the face; the canvas starts black.
    image = lv_img_create(lv_scr_act());
    lv_img_set_src(image, &image_data);
    lv_obj_set_pos(image, 0, 0);
    finish_refresh();
#endif
    if (xTaskCreatePinnedToCore(decoder_task, "startup", 4096, NULL, 2, &worker, DECODER_CORE) != pdPASS) {
        worker = NULL;
        ESP_LOGE(TAG, "decoder task not created; skipping");
        goto cleanup;
    }

    // Start the clock once the first frame is decoded.
    if (xQueuePeek(ready, &packet, pdMS_TO_TICKS(500)) != pdTRUE) {
        ESP_LOGE(TAG, "decoder did not start; skipping");
        goto cleanup;
    }
    const int64_t epoch = esp_timer_get_time();
    for (unsigned i = 0; i < frame_count; i++) {
        const int64_t release = epoch + slip + (int64_t)i * PERIOD_US;
        wait_until(release);
        if (xQueueReceive(ready, &packet, pdMS_TO_TICKS(500)) != pdTRUE) {
            ESP_LOGE(TAG, "frame %u not supplied; stopping", i);
            break;
        }
        const Frame *f = &frames[i];
        const bool usable = packet.ok && packet.index == i && (!f->h.raw || apply_spans(f, packet.bytes, canvas));
        free(packet.bytes);
        xSemaphoreGive(credit);
        if (!usable) {
            ESP_LOGE(TAG, "frame %u rejected; stopping", i);
            break;
        }
#ifndef MFD_STARTUP_TURNED
        for (unsigned j = 0; j < f->h.areas; j++) {
            uint16_t b[4];
            memcpy(b, f->bounds + j * 8, 8);
            if (b[0] <= b[2] && b[1] <= b[3] && b[2] < SIDE && b[3] < SIDE) {
                const lv_area_t area = {b[0], b[1], b[2], b[3]};
                lv_obj_invalidate_area(image, &area);
            }
        }
#endif
#ifdef MFD_DISPLAY_ROTATION
        // With the rotation a frame costs more than its 16.7 ms slot, and the slip would stretch the whole animation. Once the
        // schedule has slipped by SLIP_CAP_US (what the old image slipped in total), the schedule is held and a frame that starts late
        // is applied to the canvas without being drawn: the canvas is cumulative and the skipped frame's areas stay invalid, so the
        // next drawn frame shows everything. The animation then follows the wall clock, at a lower frame rate.
        if (slip >= SLIP_CAP_US && i + 1 < frame_count && esp_timer_get_time() - release > LATE_SKIP_US) {
            dropped++;
            shown++;
            continue;
        }
#endif
#ifdef MFD_STARTUP_TURNED
        if (f->h.raw) {
            const int64_t t0 = esp_timer_get_time();
            mfd_rot_show_tiles(changed_tiles, copy_canvas, canvas);
            const int64_t t1 = esp_timer_get_time();
            memset(changed_tiles, 0, sizeof(changed_tiles));
            drawn++;
            show_total += t1 - t0;
            if (t1 - t0 > show_max) show_max = t1 - t0;
            if (last_shown && t1 - last_shown > gap_max) gap_max = t1 - last_shown;
            last_shown = t1;
        } else {
            last_shown = 0; // nothing to draw: not a gap
        }
#else
        finish_refresh();
#endif
        shown++;
        const int64_t over = esp_timer_get_time() - (release + PERIOD_US);
        if (over > 0) {
#ifdef MFD_DISPLAY_ROTATION
            if (slip + over > SLIP_CAP_US) {
                slip = SLIP_CAP_US;
            } else
#endif
            slip += over;
            late++;
        }
    }
    complete = shown == frame_count;
#if defined(MFD_STARTUP_TURNED) && defined(MFD_RIBBON_TRANSITION)
    if (complete && (dashboard = heap_caps_malloc(PIXELS * 2, MALLOC_CAP_SPIRAM)) != NULL) {
        const int64_t t0 = esp_timer_get_time();
        mfd_rot_hold(true);
        lv_obj_invalidate(lv_scr_act());
        finish_refresh();
        mfd_rot_hold(false);
        mfd_rot_picture(mfd_rot_frame(), (uint16_t *)dashboard);
        ESP_LOGI(TAG, "turned: dashboard_prepare_us=%lld", (long long)(esp_timer_get_time() - t0));
    }
#endif
    if (complete) {
        wait_until(epoch + slip + (int64_t)frame_count * PERIOD_US + HOLD_EXTRA_US);
    }
    const int64_t hold_end = esp_timer_get_time();
    (void)hold_end;
    if (complete) {
        log_heap("hold_end");
    }

cleanup:
    stop = true;
    if (worker) {
        // Free whatever the decoder still hands over until it reports that it has finished.
        while (xSemaphoreTake(finished, 0) != pdTRUE) {
            if (xQueueReceive(ready, &packet, pdMS_TO_TICKS(10)) == pdTRUE) {
                free(packet.bytes);
            }
        }
        while (xQueueReceive(ready, &packet, 0) == pdTRUE) {
            free(packet.bytes);
        }
        vTaskDelete(worker);
    }
#ifdef MFD_STARTUP_TURNED
    // The panel shows the dashboard after the ribbon, exactly as LVGL drew it. Otherwise LVGL draws it now, over whatever is there.
    if (!dashboard || !startup_turned_ribbon((const uint16_t *)canvas, dashboard)) {
        lv_obj_invalidate(lv_scr_act());
    }
    free(dashboard);
    ESP_LOGI(TAG, "turned: drawn=%u show_avg_us=%lld show_max_us=%lld gap_max_us=%lld", drawn, (long long)(show_total / (drawn ? drawn : 1)),
             (long long)show_max, (long long)gap_max);
#else
#ifdef MFD_RIBBON_TRANSITION
    if (complete && image && canvas) {
        if (ribbon_away(image, canvas)) {
            image = NULL;
        }
    }
#endif
    if (image) {
        lv_obj_del(image);
        lv_img_cache_invalidate_src(&image_data);
    }
#endif
#if defined(MFD_DISPLAY_ROTATION) && defined(MFD_DISPLAY_ROTATION_FAST_ANIMATION)
    mfd_rot_set_fast(false);
    lv_obj_invalidate(lv_scr_act()); // one full redraw with the normal (bilinear) filter once everything has stopped moving
#endif
#ifdef MFD_STARTUP_HANDOFF_LOG
    if (complete) {
        // The dashboard with nothing over it: the first full dashboard frame. Without the ribbon this refresh is
        // otherwise left to the LVGL task after the lock is released; here it is done in place so it can be timed.
        lv_obj_invalidate(lv_scr_act());
        const int64_t r0 = esp_timer_get_time();
        finish_refresh();
        const int64_t now = esp_timer_get_time();
        ESP_LOGI(TAG, "handoff: hold_end_to_dashboard_us=%lld final_full_refresh_us=%lld", (long long)(now - hold_end),
                 (long long)(now - r0));
        log_heap("after");
    }
#endif
    if (finished) {
        vSemaphoreDelete(finished);
    }
    if (credit) {
        vSemaphoreDelete(credit);
    }
    if (ready) {
        vQueueDelete(ready);
    }
    free(canvas);
    ESP_LOGI(TAG, "startup animation: complete=%d frames=%u/%u late=%u dropped=%u slip_us=%lld total_us=%lld", complete ? 1 : 0,
             shown, frame_count, late, dropped, (long long)slip, (long long)(esp_timer_get_time() - entry));
}
