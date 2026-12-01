// Draw-buffer and flush instrumentation for the display-buffer study (#34). Built only with
// -DMFD_FLUSH_TRACE=ON (needs CONFIG_HEAP_USE_HOOKS). It classifies each flush source, records
// transfer sizes and alignment, and catches allocations the SPI driver makes during a flush
// (hidden DMA staging). Logging is cumulative and printed once per completed LVGL refresh.
#include "flush_trace.h"

#include <inttypes.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "flush";

// Set by the NVS load (resource_monitor.c, MFD_NVS_STRESS) while a write and commit is in progress.
// Weak, so trace images without the NVS load still link.
extern volatile bool mfd_nvs_busy __attribute__((weak));
static bool nvs_busy(void)
{
    return &mfd_nvs_busy != NULL && mfd_nvs_busy;
}

// Draw-buffer flushes are split at this size: the narrow 40-column workload region sends squares of
// at most 5,408 B (virtual study); the rows-wide region sends rows x rows squares (6,728 B or more).
#define LARGE_SQUARE_BYTES 6000

static const uint8_t *buf[2];
static size_t buf_bytes;

static struct {
    uint32_t flushes, from_buf[2], from_other_internal, from_other_psram;
    uint32_t max_bytes_buf, max_bytes_other, unaligned16, unaligned64, tx_psram, bounced;
    uint32_t stage_count, stage_max, stage_internal_bytes;
    uint32_t flush_us_max;  // 32-bit so the ISR writer and the task reader cannot tear it
    uint32_t buf_large;     // draw-buffer flushes larger than LARGE_SQUARE_BYTES
    uint32_t buf_flush_us_max;
    uint32_t nvs_overlap;   // draw-buffer flushes with an NVS write in progress at start or completion
} t;

static volatile bool in_flight_buf, in_flight_overlap;

static volatile bool armed;
static TaskHandle_t armed_task;  // only allocations by the flushing task count as staging
static volatile uint32_t pending_count, pending_max, pending_internal;
static int64_t start_us;

void esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps)
{
    // Staging buffers are DMA-capable allocations of at least a few hundred bytes.
    if (!armed || !(caps & MALLOC_CAP_DMA) || size < 256 || xTaskGetCurrentTaskHandle() != armed_task) {
        return;
    }
    pending_count++;
    if (size > pending_max) {
        pending_max = size;
    }
    if (ptr && !esp_ptr_external_ram(ptr)) {
        pending_internal += size;
    }
}

void esp_heap_trace_free_hook(void *ptr)
{
    (void)ptr;
}

void flush_trace_buffers(const void *b1, const void *b2, size_t bytes)
{
    buf[0] = b1;
    buf[1] = b2;
    buf_bytes = bytes;
    ESP_LOGI(TAG, "buffers b1=%p b2=%p bytes=%u b1_external=%d b2_external=%d", b1, b2, (unsigned)bytes,
             b1 ? esp_ptr_external_ram(b1) : -1, b2 ? esp_ptr_external_ram(b2) : -1);
}

void flush_trace_begin(const void *src, const void *tx, size_t bytes)
{
    const uint8_t *p = src;
    if (tx != src) {
        t.bounced++;
    }
    if (esp_ptr_external_ram(tx)) {
        t.tx_psram++;
    }
    t.flushes++;
    bool in_buf = false;
    for (int i = 0; i < 2; i++) {
        if (buf[i] && p >= buf[i] && p < buf[i] + buf_bytes) {
            t.from_buf[i]++;
            in_buf = true;
        }
    }
    in_flight_buf = in_buf;
    in_flight_overlap = false;
    if (in_buf) {
        if (bytes > t.max_bytes_buf) {
            t.max_bytes_buf = bytes;
        }
        if (bytes > LARGE_SQUARE_BYTES) {
            t.buf_large++;
        }
        if (nvs_busy()) {
            in_flight_overlap = true;
            t.nvs_overlap++;
        }
    } else {
        if (esp_ptr_external_ram(p)) {
            t.from_other_psram++;
        } else {
            t.from_other_internal++;
        }
        if (bytes > t.max_bytes_other) {
            t.max_bytes_other = bytes;
        }
    }
    // Alignment of what the SPI driver receives (address and length).
    if (((uintptr_t)tx | bytes) & 15) {
        t.unaligned16++;
    }
    if (((uintptr_t)tx | bytes) & 63) {
        t.unaligned64++;
    }
    pending_count = pending_max = pending_internal = 0;
    start_us = esp_timer_get_time();
    armed_task = xTaskGetCurrentTaskHandle();
    armed = true;
}

void flush_trace_queued(void)
{
    armed = false;
    t.stage_count += pending_count;
    t.stage_internal_bytes += pending_internal;
    if (pending_max > t.stage_max) {
        t.stage_max = pending_max;
    }
}

void flush_trace_done(void)
{
    uint32_t us = (uint32_t)(esp_timer_get_time() - start_us);
    if (us > t.flush_us_max) {
        t.flush_us_max = us;
    }
    if (in_flight_buf) {
        if (us > t.buf_flush_us_max) {
            t.buf_flush_us_max = us;
        }
        if (!in_flight_overlap && nvs_busy()) {
            t.nvs_overlap++;
        }
        in_flight_buf = false;
    }
}

static size_t dma_largest_min = SIZE_MAX;

void flush_trace_report(void)
{
    size_t dma_largest = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
    if (dma_largest < dma_largest_min) {
        dma_largest_min = dma_largest;
    }
    ESP_LOGI(TAG,
             "flushes=%" PRIu32 " buf1=%" PRIu32 " buf2=%" PRIu32 " other_int=%" PRIu32 " other_psram=%" PRIu32
             " max_buf_bytes=%" PRIu32 " max_other_bytes=%" PRIu32 " tx_psram=%" PRIu32 " bounced=%" PRIu32
             " unaligned16=%" PRIu32 " unaligned64=%" PRIu32
             " staged=%" PRIu32 " stage_max=%" PRIu32 " stage_internal_total=%" PRIu32
             " flush_us_max=%" PRIu32 " buf_large=%" PRIu32 " buf_flush_us_max=%" PRIu32 " nvs_overlap=%" PRIu32
             " dma_free=%u dma_largest=%u dma_largest_min=%u",
             t.flushes, t.from_buf[0], t.from_buf[1], t.from_other_internal, t.from_other_psram, t.max_bytes_buf,
             t.max_bytes_other, t.tx_psram, t.bounced, t.unaligned16, t.unaligned64, t.stage_count, t.stage_max, t.stage_internal_bytes,
             t.flush_us_max, t.buf_large, t.buf_flush_us_max, t.nvs_overlap, (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA), (unsigned)dma_largest, (unsigned)dma_largest_min);
}
