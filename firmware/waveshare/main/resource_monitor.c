// Draw-buffer physical qualification (#34) diagnostics. Not part of the ordinary image.
//
// MFD_RESOURCE_MONITOR: once per second, CPU busy share per core and in total (FreeRTOS idle-task
// run time, as in the concurrent BLE image), internal, DMA-capable and PSRAM heap (free, lifetime
// minimum, largest block) and task stack high-water marks. Needs
// sdkconfig.resource-monitor.defaults (run-time statistics).
//
// MFD_NVS_STRESS: writes and commits one 512-byte blob in a dedicated NVS namespace about every
// 500 ms. Each write is triggered by the partial-update workload timer just before LVGL flushes the
// invalidated region, so flash program and erase operations land next to draw-buffer DMA; the flush
// trace counts the actual overlaps (mfd_nvs_busy). It never erases the NVS partition: if NVS cannot
// be opened as it is, the load is disabled and reported.
//
// MFD_CPU_CALIBRATE: a core-1 task that spins 500 ms of every 1,000 ms, to check that the monitor
// reports about +500 per mille on core 1.
#include "resource_monitor.h"

#include <inttypes.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifdef MFD_NVS_STRESS
#include "nvs.h"
#include "nvs_flash.h"
#endif

static const char *TAG = "res";

volatile bool mfd_nvs_busy;

#ifdef MFD_NVS_STRESS
static TaskHandle_t nvs_task;

void resource_monitor_nvs_kick(void)
{
    if (nvs_task) {
        xTaskNotifyGive(nvs_task);
    }
}

static volatile uint32_t nvs_writes, nvs_errors, nvs_max_us;
static volatile int nvs_state;  // 1 running, 0 not started, negative esp_err_t of the failed init

static void nvs_stress(void *arg)
{
    (void)arg;
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        // Never erase: the partition may hold other images' data.
        nvs_state = err > 0 ? -err : -1;
        ESP_LOGW(TAG, "nvs_stress disabled: nvs_flash_init %s (partition left unchanged)", esp_err_to_name(err));
        nvs_task = NULL;  // no more kicks to a deleted task
        vTaskDelete(NULL);
    }
    nvs_handle_t handle;
    err = nvs_open("drawbufq", NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        nvs_state = err > 0 ? -err : -1;
        ESP_LOGW(TAG, "nvs_stress disabled: nvs_open %s", esp_err_to_name(err));
        nvs_task = NULL;  // no more kicks to a deleted task
        vTaskDelete(NULL);
    }
    nvs_stats_t stats;
    if (nvs_get_stats(NULL, &stats) == ESP_OK) {
        ESP_LOGI(TAG, "nvs_stress start used=%u free=%u total=%u namespaces=%u", (unsigned)stats.used_entries,
                 (unsigned)stats.free_entries, (unsigned)stats.total_entries, (unsigned)stats.namespace_count);
    }
    nvs_state = 1;
    static uint8_t blob[512];
    for (uint32_t n = 0;; ++n) {
        // Kicked by the workload timer; fall back to a 1 s period if no kick arrives.
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        memset(blob, (int)(n & 0xff), sizeof(blob));
        memcpy(blob, &n, sizeof(n));
        mfd_nvs_busy = true;
        const int64_t begin = esp_timer_get_time();
        err = nvs_set_blob(handle, "blob", blob, sizeof(blob));
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        const uint32_t us = (uint32_t)(esp_timer_get_time() - begin);
        mfd_nvs_busy = false;
        if (err == ESP_OK) {
            nvs_writes++;
        } else {
            nvs_errors++;
            ESP_LOGW(TAG, "nvs_stress write %" PRIu32 ": %s", n, esp_err_to_name(err));
        }
        if (us > nvs_max_us) {
            nvs_max_us = us;
        }
    }
}
#endif

#ifdef MFD_RESOURCE_MONITOR
static int stack_left(const char *name)
{
    TaskHandle_t task = xTaskGetHandle(name);
    return task ? (int)uxTaskGetStackHighWaterMark(task) : -1;
}

static void monitor(void *arg)
{
    (void)arg;
    configRUN_TIME_COUNTER_TYPE idle_before[2] = {0, 0};
    int64_t before = 0;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(1000));
        const int64_t at = esp_timer_get_time();
        configRUN_TIME_COUNTER_TYPE idle[2];
        for (int core = 0; core < 2; ++core) {
            idle[core] = ulTaskGetIdleRunTimeCounterForCore(core);
        }
        // Busy share in per mille of one core: per core, and summed over both cores (0-2000), so a
        // 5-point limit on the sum is as strict as the original per-core limit for growth on one core.
        unsigned busy[2] = {0, 0}, total = 0;
        if (before) {
            const uint64_t span = (uint64_t)(at - before);
            uint64_t idled_sum = 0;
            for (int core = 0; core < 2; ++core) {
                const uint64_t idled = (configRUN_TIME_COUNTER_TYPE)(idle[core] - idle_before[core]);
                idled_sum += idled >= span ? span : idled;
                busy[core] = idled >= span ? 0 : (unsigned)(1000 - idled * 1000 / span);
            }
            total = (unsigned)(2000 - idled_sum * 1000 / span);
        }
        idle_before[0] = idle[0];
        idle_before[1] = idle[1];
        multi_heap_info_t in, dma, ex;
        heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        heap_caps_get_info(&dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        heap_caps_get_info(&ex, MALLOC_CAP_SPIRAM);
#ifdef MFD_NVS_STRESS
        const int nvs = nvs_state;
        const unsigned writes = nvs_writes, errors = nvs_errors, wmax = nvs_max_us;
#else
        const int nvs = 0;
        const unsigned writes = 0, errors = 0, wmax = 0;
#endif
        ESP_LOGI(TAG,
                 "res=1 us=%lld valid=%d cpu0=%u cpu1=%u cpu=%u free=%u min=%u largest=%u dfree=%u dmin=%u dlargest=%u "
                 "psram=%u psmin=%u pslargest=%u st_lvgl=%d st_timer=%d st_idle0=%d st_idle1=%d st_res=%d st_nvs=%d "
                 "nvs=%d nvs_writes=%u nvs_errors=%u nvs_max_us=%u",
                 (long long)at, before != 0, busy[0], busy[1], total, (unsigned)in.total_free_bytes,
                 (unsigned)in.minimum_free_bytes, (unsigned)in.largest_free_block, (unsigned)dma.total_free_bytes,
                 (unsigned)dma.minimum_free_bytes, (unsigned)dma.largest_free_block, (unsigned)ex.total_free_bytes,
                 (unsigned)ex.minimum_free_bytes, (unsigned)ex.largest_free_block, stack_left("LVGL"),
                 stack_left("esp_timer"), stack_left("IDLE0"), stack_left("IDLE1"), stack_left("res_mon"),
                 stack_left("nvs_stress"), nvs, writes, errors, wmax);
        before = at;
    }
}
#endif

#ifdef MFD_CPU_CALIBRATE
static void calibrate(void *arg)
{
    (void)arg;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        const int64_t until = esp_timer_get_time() + 500000;
        while (esp_timer_get_time() < until) {
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(1000));
    }
}
#endif

void resource_monitor_start(void)
{
#ifdef MFD_RESOURCE_MONITOR
    xTaskCreatePinnedToCore(monitor, "res_mon", 3072, NULL, 1, NULL, 1);
#endif
#ifdef MFD_NVS_STRESS
    xTaskCreatePinnedToCore(nvs_stress, "nvs_stress", 4096, NULL, 1, &nvs_task, 1);
#endif
#ifdef MFD_CPU_CALIBRATE
    xTaskCreatePinnedToCore(calibrate, "cpu_cal", 2048, NULL, 1, NULL, 1);
#endif
}
