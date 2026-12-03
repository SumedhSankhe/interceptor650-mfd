// Startup animation (#75): the owner-approved version C reveal, 150 frames at a nominal 60 fps on the
// 466 x 466 panel. Method and measurements: docs/verification-startup-animation.md.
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

extern const uint8_t asset_begin[] asm("_binary_startup_animation_bin_start");
extern const uint8_t asset_end[] asm("_binary_startup_animation_bin_end");

enum {
    SIDE = 466,
    PIXELS = SIDE * SIDE,
    PERIOD_US = 1000000 / 60,
    MAX_FRAMES = 240,
    MAX_FRAME_BYTES = PIXELS * 6, // sanity bound: every pixel in a span of its own
    QUEUE_DEPTH = 2,      // frames decoded ahead; the measured configuration
    DECODER_CORE = 1,     // core 0 was slower in the emulator and on the board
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
            if (packet.bytes) {
                tinfl_init(decoder);
                const tinfl_status status =
                    tinfl_decompress(decoder, f->input, &in, packet.bytes, packet.bytes, &out,
                                     TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
                packet.ok = status == TINFL_STATUS_DONE && out == f->h.raw;
            } else {
                packet.ok = false;
            }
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
        uint8_t *dst = canvas + first * 2;
        const uint8_t *src = data + used;
        for (size_t j = 0; j < bytes; j++) {
            dst[j] ^= src[j];
        }
        used += bytes;
    }
    return true;
}

void startup_animation_play(void)
{
    static lv_img_dsc_t image_data;
    const int64_t entry = esp_timer_get_time();
    uint8_t *canvas = NULL;
    lv_obj_t *image = NULL;
    TaskHandle_t worker = NULL;
    unsigned shown = 0, late = 0;
    int64_t slip = 0;
    bool complete = false;
    Packet packet;

    stop = false;
    ready = NULL;
    credit = finished = NULL;
    if (!index_frames()) {
        ESP_LOGE(TAG, "asset rejected; skipping");
        return;
    }
    canvas = heap_caps_calloc(PIXELS, 2, MALLOC_CAP_SPIRAM);
    ready = xQueueCreate(QUEUE_DEPTH, sizeof(Packet));
    credit = xSemaphoreCreateCounting(QUEUE_DEPTH, QUEUE_DEPTH);
    finished = xSemaphoreCreateBinary();
    if (!canvas || !ready || !credit || !finished) {
        ESP_LOGE(TAG, "no memory; skipping");
        goto cleanup;
    }
    image_data = (lv_img_dsc_t){.header = {.cf = LV_IMG_CF_TRUE_COLOR, .w = SIDE, .h = SIDE},
                                .data = canvas,
                                .data_size = PIXELS * 2};
    // Created last, so it covers the face; the canvas starts black.
    image = lv_img_create(lv_scr_act());
    lv_img_set_src(image, &image_data);
    lv_obj_set_pos(image, 0, 0);
    finish_refresh();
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
        for (unsigned j = 0; j < f->h.areas; j++) {
            uint16_t b[4];
            memcpy(b, f->bounds + j * 8, 8);
            if (b[0] <= b[2] && b[1] <= b[3] && b[2] < SIDE && b[3] < SIDE) {
                const lv_area_t area = {b[0], b[1], b[2], b[3]};
                lv_obj_invalidate_area(image, &area);
            }
        }
        finish_refresh();
        shown++;
        const int64_t over = esp_timer_get_time() - (release + PERIOD_US);
        if (over > 0) {
            slip += over;
            late++;
        }
    }
    complete = shown == frame_count;
    if (complete) {
        wait_until(epoch + slip + (int64_t)frame_count * PERIOD_US + HOLD_EXTRA_US);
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
    if (image) {
        lv_obj_del(image);
        lv_img_cache_invalidate_src(&image_data);
    }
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
    ESP_LOGI(TAG, "startup animation: complete=%d frames=%u/%u late=%u slip_us=%lld total_us=%lld", complete ? 1 : 0,
             shown, frame_count, late, (long long)slip, (long long)(esp_timer_get_time() - entry));
}
