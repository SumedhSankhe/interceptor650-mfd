#include "esp_flash.h"
#include "esp_crc.h"
#include "esp_rom_sys.h"
#include "miniz.h"
#include "freertos/queue.h"

extern const uint8_t asset[] asm("_binary_approved_bin_start");
extern void start_init_load(void);
extern void report_init_load(void);

enum { FRAME_COUNT = 150, RATE = 60 };
typedef struct { uint32_t compressed, raw, areas, crc; } Header;
typedef struct { Header h; const uint8_t *bounds, *input; } Frame;
typedef struct { unsigned i; uint8_t *bytes; } Packet;
typedef struct { uint8_t depth, core, verify, load; } Settings;
static Settings experiment;
static Frame frames[FRAME_COUNT];
static QueueHandle_t ready;
static SemaphoreHandle_t credit, primed, finished;
static TaskHandle_t worker;
static int decoded[FRAME_COUNT], ready_at[FRAME_COUNT], completed[FRAME_COUNT];
static int64_t entry, epoch, end, handoff_start;
static unsigned misses, empty, late_supply, wrong, peak, cleanup_free, initial_free;
static unsigned before_ext, after_ext, actual_core, produced, released;
static unsigned payload_bytes;

static void finish_refresh(void) {
    lv_refr_now(NULL);
    while (lv_disp_get_default()->driver->draw_buf->flushing) taskYIELD();
}

static void wait_until(int64_t release) {
    int64_t left;
    while ((left = release - esp_timer_get_time()) > 0) {
        if (left > 12000) vTaskDelay(1);
        else esp_rom_delay_us(left > 500 ? 500 : left);
    }
}

static int64_t batch_us;
static void inflate_one(const Frame *f, uint8_t *dst, tinfl_decompressor *decoder) {
    size_t in = f->h.compressed, out = f->h.raw;
    tinfl_init(decoder);
    tinfl_status status = tinfl_decompress(decoder, f->input, &in, dst, dst, &out,
        TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (status != TINFL_STATUS_DONE || out != f->h.raw) abort();
}

static void producer(void *unused) {
    actual_core = xPortGetCoreID();
    tinfl_decompressor *decoder = malloc(sizeof(*decoder));
    assert(decoder);
    if (experiment.verify == 2) {
        int64_t begin = esp_timer_get_time();
        for (unsigned round=0; round<8; round++) {
            for (int i=0; i<FRAME_COUNT; i++) {
                if (!frames[i].h.raw) continue;
                uint8_t *out = heap_caps_malloc(frames[i].h.raw, MALLOC_CAP_SPIRAM);
                assert(out);
                inflate_one(&frames[i], out, decoder);
                free(out);
            }
        }
        batch_us = esp_timer_get_time() - begin;
    }
    for (unsigned i = 0; i < FRAME_COUNT; i++) {
        xSemaphoreTake(credit, portMAX_DELAY);
        int64_t begin = esp_timer_get_time();
        const Frame *f = &frames[i];
        Packet packet = { .i = i };
        if (f->h.raw) {
            packet.bytes = heap_caps_malloc(f->h.raw, MALLOC_CAP_SPIRAM);
            assert(packet.bytes);
            inflate_one(f, packet.bytes, decoder);
        }
        int64_t now = esp_timer_get_time();
        decoded[i] = now - begin;
        ready_at[i] = now - entry;
        produced++;
        xQueueSend(ready, &packet, portMAX_DELAY);
        if (i + 1 == experiment.depth) xSemaphoreGive(primed);
    }
    free(decoder);
    xSemaphoreGive(finished);
    vTaskSuspend(NULL);
}

static void boot_test(void) {
    ESP_ERROR_CHECK(esp_flash_read(NULL, &experiment, 0xf00000, sizeof(experiment)));
    assert(experiment.depth > 0 && experiment.depth <= 32 && experiment.core <= 1);
    misses = empty = late_supply = wrong = produced = released = payload_bytes = 0;
    initial_free = esp_get_free_heap_size();
    before_ext = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    heap_caps_monitor_local_minimum_free_size_start();
    entry = esp_timer_get_time();
    const uint8_t *cursor = asset;
    for (unsigned i = 0; i < FRAME_COUNT; i++) {
        Frame *f = &frames[i];
        memcpy(&f->h, cursor, sizeof(Header));
        f->bounds = cursor + sizeof(Header);
        f->input = f->bounds + f->h.areas * 8;
        cursor = f->input + f->h.compressed;
        payload_bytes += f->h.raw;
    }
    uint8_t *canvas = heap_caps_calloc(466 * 466, 2, MALLOC_CAP_SPIRAM);
    assert(canvas);
    lv_img_dsc_t image_data = {.header = {.cf = LV_IMG_CF_TRUE_COLOR, .w = 466, .h = 466},
        .data = canvas, .data_size = 466 * 466 * 2};
    lv_obj_t *image = lv_img_create(lv_scr_act());
    lv_img_set_src(image, &image_data);
    lv_obj_set_pos(image, 0, 0);
    finish_refresh();
    ready = xQueueCreate(experiment.depth, sizeof(Packet));
    credit = xSemaphoreCreateCounting(experiment.depth, experiment.depth);
    primed = xSemaphoreCreateBinary();
    finished = xSemaphoreCreateBinary();
    assert(ready && credit && primed && finished);
    BaseType_t ok = xTaskCreatePinnedToCore(producer, "decode", 4096, NULL, 2, &worker, experiment.core);
    assert(ok == pdPASS);
    xSemaphoreTake(primed, portMAX_DELAY);
    epoch = esp_timer_get_time();
    if (experiment.load) start_init_load();
    for (unsigned i = 0; i < FRAME_COUNT; i++) {
        int64_t release = epoch + (int64_t)i * 1000000 / RATE;
        if (!experiment.verify) wait_until(release);
        Packet packet;
        if (xQueueReceive(ready, &packet, 0) != pdTRUE) {
            empty++;
            xQueueReceive(ready, &packet, portMAX_DELAY);
        }
        assert(packet.i == i);
        if (entry + ready_at[i] > release) late_supply++;
        Frame *f = &frames[i];
        unsigned used = 0;
        while (used < f->h.raw) {
            uint32_t token;
            memcpy(&token, packet.bytes + used, 4);
            unsigned bytes = (token & 511) * 2;
            uint8_t *dst = canvas + (token >> 9) * 2;
            const uint8_t *src = packet.bytes + used + 4;
#ifdef STARTUP_XOR
            for (unsigned j=0; j<bytes; j++) dst[j] ^= src[j];
#else
            memcpy(dst, src, bytes);
#endif
            used += 4 + bytes;
        }
        free(packet.bytes);
        released++;
        xSemaphoreGive(credit);
        if (experiment.verify && esp_crc32_le(0, canvas, image_data.data_size) != f->h.crc) wrong++;
        for (unsigned j = 0; j < f->h.areas; j++) {
            uint16_t b[4];
            memcpy(b, f->bounds + j * 8, 8);
            lv_area_t area = {b[0], b[1], b[2], b[3]};
            lv_obj_invalidate_area(image, &area);
        }
        finish_refresh();
        completed[i] = esp_timer_get_time() - epoch;
        if (completed[i] > (int64_t)(i+1)*1000000/RATE) misses++;
    }
    if (!experiment.verify) wait_until(epoch + 2500000);
    end = esp_timer_get_time();
    xSemaphoreTake(finished, portMAX_DELAY);
    vTaskDelete(worker);
    vSemaphoreDelete(finished);
    vSemaphoreDelete(primed);
    vSemaphoreDelete(credit);
    vQueueDelete(ready);
    lv_obj_del(image);
    lv_img_cache_invalidate_src(&image_data);
    free(canvas);
    peak = initial_free - esp_get_minimum_free_heap_size();
    heap_caps_monitor_local_minimum_free_size_stop();
    cleanup_free = esp_get_free_heap_size();
    after_ext = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    handoff_start = esp_timer_get_time();
    if (experiment.verify == 3) {
        printf("CLEAN initial=%u after=%u ext_before=%u ext_after=%u wrong=%u returned=%u\n",
            initial_free, cleanup_free, before_ext, after_ext, wrong, released);
    }
}

static void bench_report(void) {
    int64_t dash = esp_timer_get_time();
    printf("RESULT depth=%u core=%u verify=%u load=%u misses=%u empty=%u late=%u wrong=%u setup=%lld duration=%lld handoff=%lld boot=%lld peak=%u net=%d psnet=%d produced=%u released=%u raw=%u cleanup=%lld\n",
        experiment.depth, actual_core, experiment.verify, experiment.load, misses, empty,
        late_supply, wrong, epoch-entry, end-epoch, dash-end, dash, peak,
        (int)(initial_free-cleanup_free), (int)(before_ext-after_ext),produced,released,payload_bytes,handoff_start-end);
    if (batch_us) printf("BATCH frames=1200 bytes=%u elapsed_us=%lld\n",payload_bytes*8,batch_us);
    if (experiment.load) { printf("WINDOW begin=%lld end=%lld\n",epoch,end); report_init_load(); }
    for (int i=0;i<FRAME_COUNT;i++) printf("ROW %d %d %d %d\n",i,decoded[i],ready_at[i],completed[i]);
    printf("BENCH_DONE\n"); fflush(stdout);
}
