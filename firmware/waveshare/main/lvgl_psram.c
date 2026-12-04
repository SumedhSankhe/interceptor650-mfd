// MFD_LVGL_PSRAM: LVGL's object allocator in PSRAM, plus its instrumentation. See lvgl_psram.h.
//
// Log lines (tag "lvp"), every field an integer:
//   lvp=refresh mode=<gen3 Mode> page=<gen3 Page> pixels=<n> us=<render_start_cb to monitor_cb>
//   lvp=heap us=<uptime> free= min= largest=   internal, 8-bit capable (heap_caps_get_info; lifetime minimum)
//            dfree= dmin= dlargest=            internal, DMA capable
//            psfree= psmin= pslargest=         PSRAM
//            ps_alloc= fb_alloc= LVGL allocations served from PSRAM / from the internal fallback, count
//            ps_realloc= fb_realloc=
#include "lvgl_psram.h"

#include <inttypes.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef MFD_HEAP_REFRESH_LOG
static const char *TAG = "lvp";
#endif

static uint32_t ps_alloc, fb_alloc, ps_realloc, fb_realloc;

#ifdef MFD_LVGL_PSRAM
void *mfd_lvgl_malloc(size_t size)
{
    void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) {
        __atomic_fetch_add(&ps_alloc, 1, __ATOMIC_RELAXED);
        return p;
    }
    __atomic_fetch_add(&fb_alloc, 1, __ATOMIC_RELAXED);
    return heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

// heap_caps_realloc moves a block between heaps when the capabilities differ, so a block that fell back to internal
// RAM may move to PSRAM here. On failure the old block stays valid, as with realloc.
void *mfd_lvgl_realloc(void *ptr, size_t size)
{
    void *p = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p || size == 0) {
        __atomic_fetch_add(&ps_realloc, 1, __ATOMIC_RELAXED);
        return p;
    }
    __atomic_fetch_add(&fb_realloc, 1, __ATOMIC_RELAXED);
    return heap_caps_realloc(ptr, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void mfd_lvgl_free(void *ptr)
{
    heap_caps_free(ptr);
}
#endif  // MFD_LVGL_PSRAM

#ifdef MFD_HEAP_REFRESH_LOG

static int64_t render_start_us;

void mfd_lvp_render_started(void)
{
    render_start_us = esp_timer_get_time();
}

void mfd_lvp_refresh_done(unsigned mode, unsigned page, uint32_t pixels)
{
    ESP_LOGI(TAG, "lvp=refresh mode=%u page=%u pixels=%" PRIu32 " us=%lld", mode, page, pixels,
             (long long)(esp_timer_get_time() - render_start_us));
}

static void heap_task(void *arg)
{
    (void)arg;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(1000));
        multi_heap_info_t in, dma, ex;
        heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        heap_caps_get_info(&dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        heap_caps_get_info(&ex, MALLOC_CAP_SPIRAM);
        ESP_LOGI(TAG,
                 "lvp=heap us=%lld free=%u min=%u largest=%u dfree=%u dmin=%u dlargest=%u psfree=%u psmin=%u "
                 "pslargest=%u ps_alloc=%" PRIu32 " fb_alloc=%" PRIu32 " ps_realloc=%" PRIu32 " fb_realloc=%" PRIu32,
                 (long long)esp_timer_get_time(), (unsigned)in.total_free_bytes, (unsigned)in.minimum_free_bytes,
                 (unsigned)in.largest_free_block, (unsigned)dma.total_free_bytes, (unsigned)dma.minimum_free_bytes,
                 (unsigned)dma.largest_free_block, (unsigned)ex.total_free_bytes, (unsigned)ex.minimum_free_bytes,
                 (unsigned)ex.largest_free_block, __atomic_load_n(&ps_alloc, __ATOMIC_RELAXED),
                 __atomic_load_n(&fb_alloc, __ATOMIC_RELAXED), __atomic_load_n(&ps_realloc, __ATOMIC_RELAXED),
                 __atomic_load_n(&fb_realloc, __ATOMIC_RELAXED));
    }
}

void mfd_lvp_start(void)
{
    xTaskCreatePinnedToCore(heap_task, "lvp_heap", 8192, NULL, 1, NULL, 1);
}
#endif  // MFD_HEAP_REFRESH_LOG
