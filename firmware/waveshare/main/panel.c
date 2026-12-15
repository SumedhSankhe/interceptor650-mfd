#ifdef MFD_WIFI_BENCH
#include "wifi_bench.h"
#endif
#ifdef MFD_BLE_BENCH
#include "ble_bench.h"
#endif
#ifdef MFD_BLE_DUAL
extern void dual_touch_sample(int64_t elapsed_us, bool pressed);
#endif
#ifdef MFD_RTC_BENCH
extern void rtc_bench_start(void);
#endif
#ifdef MFD_CTS_BENCH
#include "cts_bench.h"
#endif
#ifdef MFD_COEX_BENCH
extern void coex_bench_start(void);
#endif
#ifdef MFD_VGATE_BENCH
#include "vgate_bench.h"
#endif
#ifdef MFD_OBD_BENCH
extern void obd_bench_start(void);
#endif

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "driver/i2c.h"
#include "driver/spi_master.h"
#include "esp_timer.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_err.h"
#include "esp_log.h"

#include "lvgl.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#ifdef MFD_SCANNER
#include "esp_ota_ops.h"
#endif
#ifdef MFD_FLUSH_TRACE
#include "flush_trace.h"
#endif
#if defined(MFD_RESOURCE_MONITOR) || defined(MFD_NVS_STRESS)
#include "resource_monitor.h"
#endif
#ifdef MFD_HEAP_REFRESH_LOG
#include "lvgl_psram.h"
#include "gen3_mode.h"
#endif
extern void dashboard_start(void);
#ifdef MFD_MAINTENANCE
#include "maint_boot.h"
extern void maint_screen_create(void);
#define MAINT_DRAW_ROWS 16 // maintenance boot: a small status screen needs no large internal draw buffer
#endif
#ifdef MFD_STARTUP_ANIMATION
#include "startup_animation.h"
#endif
#include "esp_lcd_sh8601.h"
#include "touch_bsp.h"
#ifdef MFD_DISPLAY_ROTATION
#include "display_rotation_flush.h"
#endif
#include "i2c_bus.h"
#ifdef MFD_IMU
#include "imu_mem.h"
void imu_start(void); // imu_task.cpp
#ifdef MFD_MAPNAV
#ifdef MFD_HEALTH_LOG
void board_health_start(void);
#endif
// The tasks that start after the navigation (live-nav): run by the navigation start task once app_main has returned (nav_feed.h), or by
// app_main itself when the navigation start timed out. Same order as the image without MFD_MAPNAV.
static void nav_late_start(void)
{
#if defined(MFD_IMU) && MFD_IMU_DELAY_START
    imu_start();
#endif
#if defined(MFD_RESOURCE_MONITOR) || defined(MFD_NVS_STRESS)
    resource_monitor_start();
#endif
#ifdef MFD_HEAP_REFRESH_LOG
    mfd_lvp_start();
#endif
#ifdef MFD_HEALTH_LOG
    board_health_start();
#endif
}
#endif
void imu_start_maintenance(void); // imu_task.cpp: the sampler and the radar without the raw writer, for the maintenance page
#endif
#include "read_lcd_id_bsp.h"
static const char *TAG = "example";
static SemaphoreHandle_t lvgl_mux = NULL;

#define LCD_HOST    SPI2_HOST

#define EXAMPLE_Rotate_90
#define SH8601_ID 0x86
#define CO5300_ID 0xff
static uint8_t READ_LCD_ID = 0x00;


#if CONFIG_LV_COLOR_DEPTH == 32
#define LCD_BIT_PER_PIXEL       (24)
#elif CONFIG_LV_COLOR_DEPTH == 16
#define LCD_BIT_PER_PIXEL       (16)
#endif

#define EXAMPLE_LCD_BK_LIGHT_ON_LEVEL  1
#define EXAMPLE_LCD_BK_LIGHT_OFF_LEVEL !EXAMPLE_LCD_BK_LIGHT_ON_LEVEL
#define EXAMPLE_PIN_NUM_LCD_CS            (GPIO_NUM_9)
#define EXAMPLE_PIN_NUM_LCD_PCLK          (GPIO_NUM_10)
#define EXAMPLE_PIN_NUM_LCD_DATA0         (GPIO_NUM_11)
#define EXAMPLE_PIN_NUM_LCD_DATA1         (GPIO_NUM_12)
#define EXAMPLE_PIN_NUM_LCD_DATA2         (GPIO_NUM_13)
#define EXAMPLE_PIN_NUM_LCD_DATA3         (GPIO_NUM_14)
#define EXAMPLE_PIN_NUM_LCD_RST           (GPIO_NUM_21)
#define EXAMPLE_PIN_NUM_BK_LIGHT          (-1)

// The pixel number in horizontal and vertical
#define EXAMPLE_LCD_H_RES              466
#define EXAMPLE_LCD_V_RES              466


#if defined(MFD_DISPLAY_ROTATION)
// Rotation (ADR-021): one draw buffer of 40 rows (37,280 B) plus two 6-row strips (11,184 B) is about 5 KB less internal
// memory than the single 58-row buffer (54,056 B) of the image without rotation: internal RAM must not grow.
#define EXAMPLE_LVGL_BUF_HEIGHT        40
#elif defined(MFD_WIFI_BENCH) || defined(MFD_REDUCED_DRAW_BUFFERS)
// Leave contiguous internal DMA memory for the radio and the display.
#define EXAMPLE_LVGL_BUF_HEIGHT        (EXAMPLE_LCD_V_RES / 8)
#else
#define EXAMPLE_LVGL_BUF_HEIGHT        (EXAMPLE_LCD_V_RES / 4)
#endif
// Draw-buffer study options (#34, docs/research/psram-display-buffers.md). Without them the
// image keeps the reviewed layout: two internal DMA-capable draw buffers.
#define DRAW_BUF_BYTES ((size_t)EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_BUF_HEIGHT * sizeof(lv_color_t))
#ifdef MFD_DRAW_BUFFERS_PSRAM
// CPU-rendered buffers in PSRAM, aligned to the 64-byte data cache line and rounded up to whole
// lines so no line is shared with a neighbouring allocation.
#define DRAW_BUF_ALLOC() heap_caps_aligned_alloc(64, (DRAW_BUF_BYTES + 63) & ~(size_t)63, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define DRAW_BUF_WHERE "psram"
#else
#define DRAW_BUF_ALLOC() heap_caps_malloc(DRAW_BUF_BYTES, MALLOC_CAP_DMA)
#define DRAW_BUF_WHERE "internal"
#endif
#if defined(MFD_PSRAM_TX_DIRECT)
#define PSRAM_TX_MODE "direct"
#elif defined(MFD_PSRAM_TX_BOUNCE)
#define PSRAM_TX_MODE "bounce"
#else
#define PSRAM_TX_MODE "driver-staging"
#endif
#ifdef MFD_PSRAM_TX_BOUNCE
// With 90/270-degree software rotation LVGL 8.3.11 flushes either an in-place rotated square of
// at most rows x rows pixels from the draw buffer, or a chunk of its rotation buffer
// (CONFIG_LV_DISP_ROT_MAX_BUF). It waits for each flush to complete before the next one, so one
// internal bounce buffer of the larger size is never overwritten while in flight.
#define BOUNCE_SQUARE_BYTES ((size_t)EXAMPLE_LVGL_BUF_HEIGHT * EXAMPLE_LVGL_BUF_HEIGHT * sizeof(lv_color_t))
#define BOUNCE_BYTES (BOUNCE_SQUARE_BYTES > CONFIG_LV_DISP_ROT_MAX_BUF ? BOUNCE_SQUARE_BYTES : CONFIG_LV_DISP_ROT_MAX_BUF)
static uint8_t *bounce_buf;
#endif

#define EXAMPLE_LVGL_TICK_PERIOD_MS    2
#define EXAMPLE_LVGL_TASK_MAX_DELAY_MS 500
#define EXAMPLE_LVGL_TASK_MIN_DELAY_MS 1
#define EXAMPLE_LVGL_TASK_STACK_SIZE   (16 * 1024)
#define EXAMPLE_LVGL_TASK_PRIORITY     2

static const sh8601_lcd_init_cmd_t sh8601_lcd_init_cmds[] =
{
    {0x11, (uint8_t []){0x00}, 0, 120},
    {0x44, (uint8_t []){0x01, 0xD1}, 2, 0},
    {0x35, (uint8_t []){0x00}, 1, 0},
    {0x53, (uint8_t []){0x20}, 1, 10},
    {0x51, (uint8_t []){0x00}, 1, 10},
    {0x29, (uint8_t []){0x00}, 0, 10},
    {0x51, (uint8_t []){0xFF}, 1, 0},
    //{0x36, (uint8_t []){0x80}, 1, 0},
};
static const sh8601_lcd_init_cmd_t co5300_lcd_init_cmds[] =
{
    {0x11, (uint8_t []){0x00}, 0, 80},
    {0xC4, (uint8_t []){0x80}, 1, 0},
    //{0x44, (uint8_t []){0x01, 0xD1}, 2, 0},
    //{0x35, (uint8_t []){0x00}, 1, 0},//TE ON
    {0x53, (uint8_t []){0x20}, 1, 1},
    {0x63, (uint8_t []){0xFF}, 1, 1},
    {0x51, (uint8_t []){0x00}, 1, 1},
    {0x29, (uint8_t []){0x00}, 0, 10},
    {0x51, (uint8_t []){0xFF}, 1, 0},
    //{0x36, (uint8_t []){0x60}, 1, 0},
};

#ifdef MFD_DISPLAY_ROTATION
// PROTOTYPE (firmware/include/mfd/display_rotation.hpp). LVGL draws upright into its draw buffer; each flush is copied into
// a PSRAM frame, and the last flush of a refresh sends the rotated strips. The transfer-done callback then counts strips
// instead of finishing LVGL's flush; example_lvgl_flush_cb finishes it after the last strip.
#ifdef MFD_REFRESH_TIMING
// Per-refresh split of the rotating flush, logged with "refresh_big": copy into the PSRAM frame, rotation (the loop), the wait for a
// free strip and for the last transfer, and the count of strips sent.
static int64_t rt_copy_us, rt_rot_us, rt_wait_us, rt_send_us;
static unsigned rt_strips, rt_flushes;
#endif
static SemaphoreHandle_t rot_strip_done;
static uint16_t *rot_strip[2];
static int rot_rows = MFD_ROT_STRIP_ROWS;
#endif

#if defined(MFD_REFRESH_TIMING) && !defined(MFD_DISPLAY_ROTATION)
// Without rotation: the time each flush spends from flush_cb to the end of its transfer, summed per refresh.
static volatile int64_t spi_start_us, spi_total_us;
#endif
static bool example_notify_lvgl_flush_ready(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_io_event_data_t *edata, void *user_ctx)
{
#if defined(MFD_REFRESH_TIMING) && !defined(MFD_DISPLAY_ROTATION)
    spi_total_us += esp_timer_get_time() - spi_start_us;
#endif
    lv_disp_drv_t *disp_driver = (lv_disp_drv_t *)user_ctx;
#ifdef MFD_DISPLAY_ROTATION
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(rot_strip_done, &woken);
    (void)disp_driver;
    return woken == pdTRUE;
#else
#ifdef MFD_FLUSH_TRACE
    flush_trace_done();
#endif
    lv_disp_flush_ready(disp_driver);
    return false;
#endif
}

#ifdef MFD_REFRESH_LOG
// Default-off diagnostic (docs/verification-speedrpm-redraw.md): count the flush calls of each refresh and keep the
// bounding box of what was sent (physical panel coordinates, after LVGL's software rotation). Logged by monitor_refresh.
static unsigned refresh_flushes;
static lv_area_t refresh_box;
#ifdef MFD_VIRTUAL_PANEL
// Emulator only: keep a shadow of the physical frame so a checksum of the whole panel can be logged after every
// refresh. Two builds that draw the same pixels log the same checksum, which is how a change of drawing method is
// compared (the emulator's panel is otherwise discarded).
#include "esp_rom_crc.h"
static uint16_t *shadow;
static void shadow_copy(const lv_area_t *area, const lv_color_t *color_map)
{
    if (!shadow) shadow = heap_caps_calloc(EXAMPLE_LCD_H_RES * EXAMPLE_LCD_H_RES, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    if (!shadow) return;
    const int w = area->x2 - area->x1 + 1;
    for (int y = area->y1; y <= area->y2; ++y)
        memcpy(&shadow[y * EXAMPLE_LCD_H_RES + area->x1], &color_map[(y - area->y1) * w], (size_t)w * sizeof(uint16_t));
}
static uint32_t shadow_crc(void)
{
    return shadow ? esp_rom_crc32_le(0, (const uint8_t *)shadow, EXAMPLE_LCD_H_RES * EXAMPLE_LCD_H_RES * sizeof(uint16_t)) : 0;
}
#endif
static void refresh_log_flush(const lv_area_t *area)
{
    if (refresh_flushes++ == 0) {
        refresh_box = *area;
        return;
    }
    if (area->x1 < refresh_box.x1) refresh_box.x1 = area->x1;
    if (area->y1 < refresh_box.y1) refresh_box.y1 = area->y1;
    if (area->x2 > refresh_box.x2) refresh_box.x2 = area->x2;
    if (area->y2 > refresh_box.y2) refresh_box.y2 = area->y2;
}
#endif

static void example_lvgl_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map)
{
#ifdef MFD_REFRESH_LOG
    refresh_log_flush(area);
#ifdef MFD_VIRTUAL_PANEL
    shadow_copy(area, color_map);
#endif
#endif
#ifdef MFD_VIRTUAL_PANEL
    // Emulator-only build (docs/verification-virtual.md): Espressif QEMU has no GP-SPI2
    // model, so the rendered area is discarded and the flush completes immediately.
#ifdef MFD_FRAME_DUMP
    startup_frame_dump(area->x1, area->y1, area->x2, area->y2, color_map);
#endif
    lv_disp_flush_ready(drv);
    return;
#endif
    esp_lcd_panel_handle_t panel_handle = (esp_lcd_panel_handle_t) drv->user_data;
#if defined(MFD_REFRESH_TIMING) && !defined(MFD_DISPLAY_ROTATION)
    spi_start_us = esp_timer_get_time();
#endif
#ifdef MFD_DISPLAY_ROTATION
#ifdef MFD_REFRESH_TIMING
    const int64_t rt0 = esp_timer_get_time();
#endif
#ifdef MFD_DISPLAY_ROTATION_DIRECT
    // LVGL drew into the frame itself. In direct mode it calls flush_cb with the whole screen as the area for every pass, so the
    // changed areas are read from its invalid-area list (the areas of this refresh that were not merged into another), once,
    // at the last flush. Each is grown by a pixel and made even-aligned like rounder_cb does.
    if (lv_disp_flush_is_last(drv)) {
        const lv_disp_t *refreshing = _lv_refr_get_disp_refreshing();
        bool any = false;
        for (int i = 0; refreshing && i < refreshing->inv_p; ++i) {
            if (refreshing->inv_area_joined[i]) continue;
            const lv_area_t *a = &refreshing->inv_areas[i];
            int x1 = a->x1 - 1, y1 = a->y1 - 1, x2 = a->x2 + 1, y2 = a->y2 + 1;
            if (x1 < 0) x1 = 0;
            if (y1 < 0) y1 = 0;
            if (x2 > EXAMPLE_LCD_H_RES - 1) x2 = EXAMPLE_LCD_H_RES - 1;
            if (y2 > EXAMPLE_LCD_V_RES - 1) y2 = EXAMPLE_LCD_V_RES - 1;
            mfd_rot_note(x1 & ~1, y1 & ~1, x2 | 1, y2 | 1);
            any = true;
        }
        if (!any) mfd_rot_note(area->x1, area->y1, area->x2, area->y2); // no list to read: treat the whole area as changed
    }
#else
    mfd_rot_store(area->x1, area->y1, area->x2, area->y2, (const uint16_t *)color_map);
#endif
#ifdef MFD_REFRESH_TIMING
    rt_copy_us += esp_timer_get_time() - rt0;
    ++rt_flushes;
#endif
#ifdef MFD_REFRESH_TIMING
    {
        static int area_log = 40;
        if (area_log > 0 && (area->x2 - area->x1 + 1) * (area->y2 - area->y1 + 1) > 5000) {
            --area_log;
            ESP_LOGI(TAG, "flush_area %d,%d,%d,%d last=%d", area->x1, area->y1, area->x2, area->y2, (int)lv_disp_flush_is_last(drv));
        }
    }
#endif
    if (!lv_disp_flush_is_last(drv)) {
        lv_disp_flush_ready(drv);
        return;
    }
    int bx1, by1, bx2, by2;
    {
        const int xo = (READ_LCD_ID == SH8601_ID) ? 0 : 0x06;
        int pending = 0, k = 0;
        // One run per dirty row of tiles (display_rotation.hpp): only what changed is rotated and sent.
        while (mfd_rot_runs_next(&bx1, &by1, &bx2, &by2)) {
            const int y = by1, ye = by2;
#ifdef MFD_REFRESH_TIMING
            int64_t ta = esp_timer_get_time();
#endif
            if (pending == 2) { // both strips are in flight: wait for the older one before refilling it
                xSemaphoreTake(rot_strip_done, portMAX_DELAY);
                pending--;
            }
#ifdef MFD_REFRESH_TIMING
            int64_t tb = esp_timer_get_time();
            rt_wait_us += tb - ta;
#endif
#ifdef MFD_DISPLAY_ROTATION_PARALLEL
            mfd_rot_render_par(bx1, y, bx2, ye, rot_strip[k]);
#else
            mfd_rot_render(bx1, y, bx2, ye, rot_strip[k]);
#endif
#ifdef MFD_REFRESH_TIMING
            int64_t tc = esp_timer_get_time();
            rt_rot_us += tc - tb;
#endif
#ifdef MFD_DISPLAY_ROTATION_VERIFY
            mfd_rot_verify_sent(bx1, y, bx2, ye, rot_strip[k]);
#endif
            ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel_handle, bx1 + xo, y, bx2 + xo + 1, ye + 1, rot_strip[k]));
#ifdef MFD_REFRESH_TIMING
            rt_send_us += esp_timer_get_time() - tc;
            ++rt_strips;
#endif
            pending++;
            k ^= 1;
        }
#ifdef MFD_REFRESH_TIMING
        const int64_t td = esp_timer_get_time();
#endif
        while (pending-- > 0) xSemaphoreTake(rot_strip_done, portMAX_DELAY);
#ifdef MFD_REFRESH_TIMING
        rt_wait_us += esp_timer_get_time() - td;
#endif
#ifdef MFD_DISPLAY_ROTATION_VERIFY
        {
            static unsigned checks, bad_total, bad_checks;
            const unsigned bad = mfd_rot_verify_check(rot_strip[0]);
            ++checks;
            bad_total += bad;
            if (bad) {
                ++bad_checks;
                ESP_LOGW(TAG, "ROTVERIFY refresh mismatch pixels=%u", bad);
            }
            if (checks % 20 == 0) ESP_LOGI(TAG, "ROTVERIFY checks=%u bad_checks=%u bad_pixels=%u", checks, bad_checks, bad_total);
        }
#endif
    }
    lv_disp_flush_ready(drv);
    return;
#endif
    const int offsetx1 = (READ_LCD_ID == SH8601_ID) ? area->x1 : area->x1 + 0x06;
    const int offsetx2 = (READ_LCD_ID == SH8601_ID) ? area->x2 : area->x2 + 0x06;
    const int offsety1 = area->y1;
    const int offsety2 = area->y2;
#if LCD_BIT_PER_PIXEL == 24
    uint8_t *to = (uint8_t *)color_map;
    uint8_t temp = 0;
    uint16_t pixel_num = (offsetx2 - offsetx1 + 1) * (offsety2 - offsety1 + 1);

    // Special dealing for first pixel
    temp = color_map[0].ch.blue;
    *to++ = color_map[0].ch.red;
    *to++ = color_map[0].ch.green;
    *to++ = temp;
    // Normal dealing for other pixels
    for (int i = 1; i < pixel_num; i++) {
        *to++ = color_map[i].ch.red;
        *to++ = color_map[i].ch.green;
        *to++ = color_map[i].ch.blue;
    }
#endif

    const void *tx = color_map;
#if defined(MFD_PSRAM_TX_BOUNCE) || defined(MFD_FLUSH_TRACE)
    const size_t tx_bytes = (size_t)(area->x2 - area->x1 + 1) * (area->y2 - area->y1 + 1) * sizeof(lv_color_t);
#endif
#ifdef MFD_PSRAM_TX_BOUNCE
    if (esp_ptr_external_ram(color_map)) {
        assert(tx_bytes <= BOUNCE_BYTES);  // sized for LVGL's square and rotation chunks
        memcpy(bounce_buf, color_map, tx_bytes);
        tx = bounce_buf;
    }
#endif
#ifdef MFD_FLUSH_TRACE
    flush_trace_begin(color_map, tx, tx_bytes);
#endif
    // copy a buffer's content to a specific area of the display
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel_handle, offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, tx));
#ifdef MFD_FLUSH_TRACE
    flush_trace_queued();
#endif
}

void example_lvgl_rounder_cb(struct _lv_disp_drv_t *disp_drv, lv_area_t *area)
{
    uint16_t x1 = area->x1;
    uint16_t x2 = area->x2;

    uint16_t y1 = area->y1;
    uint16_t y2 = area->y2;

    // round the start of coordinate down to the nearest 2M number
    area->x1 = (x1 >> 1) << 1;
    area->y1 = (y1 >> 1) << 1;
    // round the end of coordinate up to the nearest 2N+1 number
    area->x2 = ((x2 >> 1) << 1) + 1;
    area->y2 = ((y2 >> 1) << 1) + 1;
}

static void example_lvgl_touch_cb(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    uint16_t tp_x;
    uint16_t tp_y;
#ifdef MFD_VIRTUAL_PANEL
    // No I2C controller is emulated; each touch read would wait for the 1 s driver timeout.
    uint8_t win = 0;
    tp_x = tp_y = 0;
#else
#ifdef MFD_BLE_DUAL
    const int64_t touch_begin = esp_timer_get_time();
#endif
    // The shared bus (i2c_bus.h): a no-op without MFD_IMU. On a timeout this poll reports "released".
    uint8_t win = 0;
    // Counters only (i2c_bus.h): getTouch() is vendor code that discards the driver's return code, so the outcome of
    // its one or two transfers is not observable here (MFD_I2C_UNKNOWN); the time covers the whole call.
    const uint32_t t_wait = mfd_i2c_now_us();
    if (mfd_i2c_lock(20)) {
        const uint32_t t0 = mfd_i2c_now_us();
        win = getTouch(&tp_x,&tp_y);
        const uint32_t t1 = mfd_i2c_now_us();
        mfd_i2c_unlock();
        mfd_i2c_stat_transfer(MFD_I2C_TOUCH, MFD_I2C_UNKNOWN, t1 - t0, t0 - t_wait);
    } else {
        mfd_i2c_stat_lock_fail(MFD_I2C_TOUCH, mfd_i2c_now_us() - t_wait);
    }
#ifdef MFD_BLE_DUAL
    dual_touch_sample(esp_timer_get_time() - touch_begin, win);
#endif
#endif
    if (win)
    {
#ifdef MFD_DISPLAY_ROTATION
        // Raw touch is in the panel frame; with sw_rotate off LVGL no longer turns it, so map it here (clamped into the frame).
        int lx, ly;
        (void)mfd_rot_touch(tp_x, tp_y, &lx, &ly);
        tp_x = (uint16_t)lx;
        tp_y = (uint16_t)ly;
#endif
        data->point.x = tp_x;
        data->point.y = tp_y;
        data->state = LV_INDEV_STATE_PRESSED;
    }
    else
    {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void example_increase_lvgl_tick(void *arg)
{
    /* Tell LVGL how many milliseconds has elapsed */
    lv_tick_inc(EXAMPLE_LVGL_TICK_PERIOD_MS);
}

static bool example_lvgl_lock(int timeout_ms)
{
    assert(lvgl_mux && "bsp_display_start must be called first");

    const TickType_t timeout_ticks = (timeout_ms == -1) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTake(lvgl_mux, timeout_ticks) == pdTRUE;
}

static void example_lvgl_unlock(void)
{
    assert(lvgl_mux && "bsp_display_start must be called first");
    xSemaphoreGive(lvgl_mux);
}

// Exposed for bench tasks that share I2C port 0 with the touch callback.
bool mfd_lvgl_lock(int timeout_ms)
{
    return example_lvgl_lock(timeout_ms);
}

void mfd_lvgl_unlock(void)
{
    example_lvgl_unlock();
}

static void example_lvgl_port_task(void *arg)
{
    ESP_LOGI(TAG, "Starting LVGL task");
    uint32_t task_delay_ms = EXAMPLE_LVGL_TASK_MAX_DELAY_MS;
    while (1) {
        // Lock the mutex due to the LVGL APIs are not thread-safe
        if (example_lvgl_lock(-1)) {
            task_delay_ms = lv_timer_handler();
            // Release the mutex
            example_lvgl_unlock();
        }
        if (task_delay_ms > EXAMPLE_LVGL_TASK_MAX_DELAY_MS) {
            task_delay_ms = EXAMPLE_LVGL_TASK_MAX_DELAY_MS;
        } else if (task_delay_ms < EXAMPLE_LVGL_TASK_MIN_DELAY_MS) {
            task_delay_ms = EXAMPLE_LVGL_TASK_MIN_DELAY_MS;
        }
        vTaskDelay(pdMS_TO_TICKS(task_delay_ms));
    }
}

#if defined(MFD_FLUSH_TRACE) || defined(MFD_PARTIAL_STRESS)
// Study workload: the mock dashboard redraws full-width stripes, which LVGL always rotates
// through its internal rotation buffer, so it never sends from a draw buffer. A narrow, tall
// dirty area makes LVGL take its in-place square path, which sends straight from the draw
// buffer, as partial updates would. Trace builds always include it; MFD_PARTIAL_STRESS adds it
// to a plain build for timing.
static void trace_partial_invalidate(lv_timer_t *timer)
{
    const lv_area_t narrow = {.x1 = 100, .y1 = 60, .x2 = 139, .y2 = 179};
    lv_obj_invalidate_area(lv_scr_act(), &narrow);
#ifdef MFD_NVS_STRESS
    // Every second invalidation (500 ms): start an NVS write just before LVGL flushes this region.
    static unsigned count;
    if (++count % 2 == 0) {
        resource_monitor_nvs_kick();
    }
#endif
}

// Physical qualification addition: a region as wide as the draw buffer is tall and twice as high,
// once per second. Its first square, rows x rows pixels, is the largest LVGL sends straight from a
// draw buffer (6,728 B for 58 rows, 26,912 B for 116), so 116-row images exercise their full-size
// transfer. The narrow region above keeps the virtual study's count.
static void trace_rows_invalidate(lv_timer_t *timer)
{
    const lv_area_t wide = {.x1 = 300, .y1 = 60, .x2 = 300 + EXAMPLE_LVGL_BUF_HEIGHT - 1,
                            .y2 = 60 + 2 * EXAMPLE_LVGL_BUF_HEIGHT - 1};
    lv_obj_invalidate_area(lv_scr_act(), &wide);
}
#endif

static bool dashboard_ready;
// LVGL's own elapsed time has the 2 ms tick resolution; time render and flush with esp_timer.
static int64_t render_start_us;

static void render_started(lv_disp_drv_t *driver)
{
    render_start_us = esp_timer_get_time();
#ifdef MFD_HEAP_REFRESH_LOG
    mfd_lvp_render_started();
#endif
}
static uint32_t first_dashboard_ms;
#ifdef MFD_REFRESH_TIMING
static unsigned internal_used_boot; // the draw-buffer line's figure, repeated at the first dashboard refresh
#endif

uint32_t dashboard_boot_ms(void)
{
    return first_dashboard_ms;
}
static void monitor_refresh(lv_disp_drv_t *driver, uint32_t elapsed_ms, uint32_t pixels)
{
#ifdef MFD_REFRESH_LOG
#ifdef MFD_VIRTUAL_PANEL
    const uint32_t frame_crc = shadow_crc();
#else
    const uint32_t frame_crc = 0;
#endif
    ESP_LOGI(TAG, "refresh_log pixels=%lu flushes=%u box=%d,%d,%d,%d refresh_us=%lld crc=%08lx", (unsigned long)pixels,
             refresh_flushes, refresh_box.x1, refresh_box.y1, refresh_box.x2, refresh_box.y2,
             (long long)(esp_timer_get_time() - render_start_us), (unsigned long)frame_crc);
    refresh_flushes = 0;
#endif
#ifdef MFD_HEAP_REFRESH_LOG
    mfd_lvp_refresh_done(mfd_gen3_mode(), mfd_gen3_page(), pixels);
#endif
#ifdef MFD_FLUSH_TRACE
    flush_trace_report();
#endif
#ifdef MFD_ENDURANCE
    ESP_LOGI(TAG, "refresh_ms=%lu pixels=%lu refresh_us=%lu", (unsigned long)elapsed_ms, (unsigned long)pixels,
             (unsigned long)(esp_timer_get_time() - render_start_us));
#endif
#ifdef MFD_REFRESH_TIMING
    // Every large refresh (a mode change, the first dashboard, a full-screen transition frame): pixels and the time from the
    // start of the render to the end of the flush, in microseconds (esp_timer). Parsed by the overnight rotation analysis.
    if (pixels >= 40000) {
#ifdef MFD_DISPLAY_ROTATION
        unsigned st_r, st_t, st_j0, st_j1;
        mfd_rot_stats(&st_r, &st_t, &st_j0, &st_j1);
        ESP_LOGI(TAG, "refresh_big pixels=%lu us=%lld flushes=%u strips=%u copy_us=%lld rot_us=%lld send_us=%lld wait_us=%lld core=%d runs=%u tiles=%u jobs0=%u jobs1=%u",
                 (unsigned long)pixels, (long long)(esp_timer_get_time() - render_start_us), rt_flushes, rt_strips,
                 (long long)rt_copy_us, (long long)rt_rot_us, (long long)rt_send_us, (long long)rt_wait_us, xPortGetCoreID(), st_r, st_t, st_j0, st_j1);
#else
        ESP_LOGI(TAG, "refresh_big pixels=%lu us=%lld spi_us=%lld", (unsigned long)pixels, (long long)(esp_timer_get_time() - render_start_us),
                 (long long)spi_total_us);
#endif
    }
#ifndef MFD_DISPLAY_ROTATION
    spi_total_us = 0;
#endif
#ifdef MFD_DISPLAY_ROTATION
    rt_copy_us = rt_rot_us = rt_wait_us = rt_send_us = 0;
    rt_strips = rt_flushes = 0;
#endif
#endif
    static bool first = true;
    if (first && dashboard_ready && pixels > 0) {
        first = false;
        first_dashboard_ms = esp_log_timestamp();
        ESP_LOGI(TAG, "first dashboard refresh: uptime_us=%lld render_ms=%lu pixels=%lu",
                 (long long)esp_timer_get_time(), (unsigned long)elapsed_ms, (unsigned long)pixels);
#ifdef MFD_REFRESH_TIMING
        ESP_LOGI(TAG, "first dashboard refresh_us=%lld internal_used=%u int_free=%u int_min=%u",
                 (long long)(esp_timer_get_time() - render_start_us), internal_used_boot,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
#endif
    }
}

#ifdef MFD_SD_LOG
#include "sd_log.h"
#endif
#ifdef MFD_HEALTH_LOG
#include "board_health.h"
#endif
#ifdef MFD_MAPNAV
#include "nav_feed.h"
#endif

#ifdef MFD_MAPNAV
static bool links_started_early; // the fallback in app_main already started the links and the navigation, ahead of the other tasks
#endif

#ifdef MFD_STARTUP_PARALLEL_LINKS
// Option, default OFF (#75, docs/verification-parallel-links.md): start NimBLE and both links (the Vgate central and
// the phone/pod peripheral) during the startup animation instead of after it. A one-shot task on core 0, the core the
// BLE controller and host already use; the decoder stays on core 1. The animation, its timing and the ribbon are
// unchanged.
#ifndef MFD_STARTUP_LINKS_CORE
#define MFD_STARTUP_LINKS_CORE 0 // test option (docs/verification-parallel-links.md): the core of the links task
#endif
static bool links_in_task = true;
#ifdef MFD_MAPNAV
static volatile bool links_done; // the links task has finished starting Bluetooth: the navigation starts after it (app_main)
#endif
static void links_task(void *unused)
{
    (void)unused;
    const int64_t begin = esp_timer_get_time();
    cts_bench_start();
    ESP_LOGI(TAG, "links: core=%d started during playback begin_us=%lld took_us=%lld stack_hwm=%u int_min=%u",
             xPortGetCoreID(), (long long)begin, (long long)(esp_timer_get_time() - begin),
             (unsigned)uxTaskGetStackHighWaterMark(NULL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
#ifdef MFD_MAPNAV
    links_done = true;
#endif
    vTaskDelete(NULL);
}
#endif

#ifdef MFD_MAPNAV
// The shared I2C driver reinstalled from core 1 (see app_main, MFD_MAPNAV only).
static SemaphoreHandle_t i2c_c1_done;
static esp_err_t i2c_c1_result;
static const char *i2c_c1_flags = "none"; // the interrupt flags the surviving install used
static void i2c_core1_install(void *arg)
{
    const i2c_config_t *cfg = (const i2c_config_t *)arg;
    // The old driver is deleted first (one driver per port), so a failed install here would leave touch, RTC and IMU without a bus: the
    // IRAM-safe install (internal-RAM driver objects) is tried first, then once more with no flags (the vendor Touch_Init's own flags, objects
    // from the default pool), both on this core-1 task so that either interrupt lands on core 1. Every failure is logged as an error.
    const esp_err_t del = i2c_driver_delete(I2C_NUM_0);
    if (del != ESP_OK) ESP_LOGE(TAG, "I2C core-1 reinstall: i2c_driver_delete: %s (installing anyway)", esp_err_to_name(del));
    esp_err_t r = i2c_param_config(I2C_NUM_0, cfg);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "I2C core-1 reinstall: i2c_param_config: %s", esp_err_to_name(r));
    } else {
        r = i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER, 0, 0, ESP_INTR_FLAG_IRAM);
        if (r == ESP_OK) {
            i2c_c1_flags = "ESP_INTR_FLAG_IRAM";
        } else {
            ESP_LOGE(TAG, "I2C core-1 reinstall with ESP_INTR_FLAG_IRAM failed: %s; retrying with flags 0", esp_err_to_name(r));
            r = i2c_param_config(I2C_NUM_0, cfg);  // a failed install may leave the port's pin and clock setup undone: repeat it
            if (r != ESP_OK) ESP_LOGE(TAG, "I2C core-1 reinstall: i2c_param_config before the retry: %s", esp_err_to_name(r));
            else r = i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER, 0, 0, 0);
            if (r == ESP_OK) i2c_c1_flags = "0 (not IRAM-safe)";
            else if (r != ESP_OK) ESP_LOGE(TAG, "I2C core-1 reinstall with flags 0 failed: %s; the shared I2C bus is NOT installed", esp_err_to_name(r));
        }
    }
    i2c_c1_result = r;
    xSemaphoreGive(i2c_c1_done);
    vTaskDelete(NULL);
}
#endif

void app_main(void)
{
#ifdef MFD_SCANNER
    // The scanner (#130) is switched to by boot_switch.c under the rollback bootloader that `live` needs for updates (#116).
    // A slot selected that way starts pending verification and would be rolled back at its next reset, so the scanner
    // confirms itself at once: its sessions are meant to resume across resets.
    esp_ota_mark_app_valid_cancel_rollback();
#endif
#ifdef MFD_MAINTENANCE
    // First of all: decide between the normal boot and a maintenance boot (issue #116). A maintenance boot starts no
    // ride logger (the card is the page's), no NimBLE and no OBD link, and draws a status screen instead of the faces.
    const maint_boot_info maint = maint_boot_early();
    const bool maint_boot = maint.mode != MFD_BOOT_NORMAL;
#else
    const bool maint_boot = false;
#endif
#ifdef MFD_SD_LOG
    if (!maint_boot)
        sd_log_start(); // first: every later console line is also written to the card
#endif
#ifdef MFD_HEALTH_LOG
    board_health_boot(); // the reset reason, as the first board line of the ride log (#151)
#endif
    READ_LCD_ID = read_lcd_id();
    ESP_LOGI(TAG, "panel selector=0x%02x", READ_LCD_ID);
    static lv_disp_draw_buf_t disp_buf; // contains internal graphic buffer(s) called draw buffer(s)
    static lv_disp_drv_t disp_drv;      // contains callback functions

#if EXAMPLE_PIN_NUM_BK_LIGHT >= 0
    ESP_LOGI(TAG, "Turn off LCD backlight");
    gpio_config_t bk_gpio_config = {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << EXAMPLE_PIN_NUM_BK_LIGHT
    };
    ESP_ERROR_CHECK(gpio_config(&bk_gpio_config));
#endif

    esp_lcd_panel_handle_t panel_handle = NULL;
#ifdef MFD_VIRTUAL_PANEL
    ESP_LOGW(TAG, "virtual panel: SPI bus, panel IO and SH8601 commands skipped (emulator build)");
    (void)sh8601_lcd_init_cmds;
    (void)co5300_lcd_init_cmds;
    (void)example_notify_lvgl_flush_ready;
#else
    ESP_LOGI(TAG, "Initialize SPI bus");
    const spi_bus_config_t buscfg = SH8601_PANEL_BUS_QSPI_CONFIG(EXAMPLE_PIN_NUM_LCD_PCLK,
                                                                 EXAMPLE_PIN_NUM_LCD_DATA0,
                                                                 EXAMPLE_PIN_NUM_LCD_DATA1,
                                                                 EXAMPLE_PIN_NUM_LCD_DATA2,
                                                                 EXAMPLE_PIN_NUM_LCD_DATA3,
                                                                 EXAMPLE_LCD_H_RES * EXAMPLE_LCD_V_RES * LCD_BIT_PER_PIXEL / 8);
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO));

    ESP_LOGI(TAG, "Install panel IO");
    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_io_spi_config_t io_config = SH8601_PANEL_IO_QSPI_CONFIG(EXAMPLE_PIN_NUM_LCD_CS,
                                                                                example_notify_lvgl_flush_ready,
                                                                                &disp_drv);
    sh8601_vendor_config_t vendor_config = {
        .flags = {
            .use_qspi_interface = 1,
        },
    };
#ifdef MFD_PSRAM_TX_DIRECT
    // Send PSRAM color data by GDMA without an internal copy (ESP-IDF 5.5.6 esp_lcd_io_spi.h).
    io_config.flags.psram_dma_direct = 1;
#endif
    // Attach the LCD to the SPI bus
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io_handle));

    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = EXAMPLE_PIN_NUM_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = LCD_BIT_PER_PIXEL,
        .vendor_config = &vendor_config,
    };
    vendor_config.init_cmds = (READ_LCD_ID == SH8601_ID) ? sh8601_lcd_init_cmds : co5300_lcd_init_cmds;
    vendor_config.init_cmds_size = (READ_LCD_ID == SH8601_ID) ? sizeof(sh8601_lcd_init_cmds) / sizeof(sh8601_lcd_init_cmds[0]) : sizeof(co5300_lcd_init_cmds) / sizeof(co5300_lcd_init_cmds[0]);
    ESP_LOGI(TAG, "Install SH8601 panel driver");
    ESP_ERROR_CHECK(esp_lcd_new_panel_sh8601(io_handle, &panel_config, &panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));
    // Both init command lists end with display-on at full brightness, about 260 ms before LVGL draws anything,
    // so the panel showed whatever its memory held at power-on (#75: a grey area on a cold start). Keep it off
    // until app_main has written a full black frame, below.
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, false));
#endif

    mfd_i2c_bus_init();
    Touch_Init(); //Touch initialization
    // The vendor touch helper sets 600 kHz on the shared bus. The PCF85063A RTC on the same
    // lines is specified to 400 kHz (NXP data sheet Rev. 7.3), so lower the shared clock.
    const i2c_config_t shared_i2c = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = GPIO_NUM_47,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_io_num = GPIO_NUM_48,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 400 * 1000,
    };
    esp_err_t i2c_result = i2c_param_config(I2C_NUM_0, &shared_i2c);
    ESP_LOGI(TAG, "shared I2C 400 kHz: %s", esp_err_to_name(i2c_result));
#ifdef MFD_MAPNAV
    // The shared I2C driver (touch, RTC, IMU) is reinstalled from a task pinned to core 1, so its interrupt is allocated on core 1 (an
    // interrupt is allocated on the core that installs it), IRAM-safe (ESP_INTR_FLAG_IRAM with CONFIG_I2C_ISR_IRAM_SAFE; IDF then also keeps
    // the driver object and queue in internal RAM). Measured on the board, 2026-12-13 (docs/verification-live-nav-i2c-2026-12-13.md): with
    // the interrupt on core 0, beside the Bluetooth controller, and the IMU sampler on core 1 at priority 6, live-nav took interrupt-watchdog
    // resets (the Bluetooth controller task interrupted by the I2C handler, the #165 signature) within 0.5 to 3 minutes; with the interrupt on
    // core 1 the same image ran 11.8 minutes clean. The vendor Touch_Init installed it on core 0 with flags 0. `live` is not changed.
    {
        static i2c_config_t cfg1;
        cfg1 = shared_i2c;
        i2c_c1_done = xSemaphoreCreateBinary();
        if (i2c_c1_done && xTaskCreatePinnedToCore(i2c_core1_install, "i2c_c1", 4096, &cfg1, 10, NULL, 1) == pdPASS) {
            xSemaphoreTake(i2c_c1_done, portMAX_DELAY);
            if (i2c_c1_result == ESP_OK) ESP_LOGI(TAG, "I2C driver reinstalled on core 1, interrupt flags %s: %s", i2c_c1_flags, esp_err_to_name(i2c_c1_result));
            else ESP_LOGE(TAG, "I2C driver reinstall on core 1 FAILED: %s (touch, RTC and IMU have no bus)", esp_err_to_name(i2c_c1_result));
        } else {
            ESP_LOGE(TAG, "I2C core-1 reinstall not started; the driver stays as Touch_Init installed it");
        }
    }
#endif
#if defined(MFD_IMU) && !MFD_IMU_DELAY_START
    imu_start(); // the early start of the first slice; see imu_mem.h
#endif

#if EXAMPLE_PIN_NUM_BK_LIGHT >= 0
    ESP_LOGI(TAG, "Turn on LCD backlight");
    gpio_set_level(EXAMPLE_PIN_NUM_BK_LIGHT, EXAMPLE_LCD_BK_LIGHT_ON_LEVEL);
#endif

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();
    // alloc draw buffers used by LVGL
    // it's recommended to choose the size of the draw buffer(s) to be at least 1/10 screen sized
    const size_t internal_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
#if defined(MFD_DISPLAY_ROTATION) && defined(MFD_DISPLAY_ROTATION_DIRECT)
    // Direct mode: LVGL draws into the PSRAM frame itself (display_rotation_flush.cpp), so there is no internal draw buffer, no
    // copy at flush time, and a full screen is one render pass. The rotated strips are the only internal buffers.
    const bool rot_frame_ok = mfd_rot_init();
    assert(rot_frame_ok);
    (void)rot_frame_ok;
    size_t draw_pixels = (size_t)EXAMPLE_LCD_H_RES * EXAMPLE_LCD_V_RES;
    lv_color_t *buf1 = (lv_color_t *)mfd_rot_frame();
#elif defined(MFD_MAINTENANCE)
    size_t draw_pixels = (size_t)EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_BUF_HEIGHT;
    lv_color_t *buf1 = maint_boot ? heap_caps_malloc((size_t)EXAMPLE_LCD_H_RES * MAINT_DRAW_ROWS * sizeof(lv_color_t), MALLOC_CAP_DMA)
                                  : DRAW_BUF_ALLOC();
    if (maint_boot)
        draw_pixels = (size_t)EXAMPLE_LCD_H_RES * MAINT_DRAW_ROWS;
#else
    lv_color_t *buf1 = DRAW_BUF_ALLOC();
#endif
    assert(buf1);
#if defined(MFD_SINGLE_DRAW_BUFFER) || defined(MFD_DISPLAY_ROTATION)
    lv_color_t *buf2 = NULL; // with rotation the flush is a copy into PSRAM, so one buffer is enough
#else
    lv_color_t *buf2 = DRAW_BUF_ALLOC();
    assert(buf2);
#endif
#ifdef MFD_PSRAM_TX_BOUNCE
    bounce_buf = heap_caps_malloc(BOUNCE_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    assert(bounce_buf);
#endif
#ifdef MFD_DISPLAY_ROTATION
    rot_strip_done = xSemaphoreCreateCounting(2, 0);
    rot_strip[0] = heap_caps_malloc((size_t)EXAMPLE_LCD_H_RES * rot_rows * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    rot_strip[1] = heap_caps_malloc((size_t)EXAMPLE_LCD_H_RES * rot_rows * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    assert(rot_strip_done && rot_strip[0] && rot_strip[1]);
#ifndef MFD_DISPLAY_ROTATION_DIRECT
    const bool rot_frame_ok = mfd_rot_init();
    assert(rot_frame_ok);
    (void)rot_frame_ok;
#endif
#ifdef MFD_DISPLAY_ROTATION_PARALLEL
    mfd_rot_workers_start();
#endif
    ESP_LOGI(TAG, "display rotation: %d deg clockwise, strips 2 x %d rows, frame in psram", MFD_DISPLAY_ROTATION_DEG, rot_rows);
#endif
#ifdef MFD_REFRESH_TIMING
    internal_used_boot = (unsigned)(internal_before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
#endif
    ESP_LOGI(TAG, "draw buffers: rows=%d count=%d bytes=%u where=%s psram_tx=%s internal_used=%u",
             EXAMPLE_LVGL_BUF_HEIGHT, buf2 ? 2 : 1, (unsigned)DRAW_BUF_BYTES, DRAW_BUF_WHERE, PSRAM_TX_MODE,
             (unsigned)(internal_before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
#ifdef MFD_FLUSH_TRACE
    flush_trace_buffers(buf1, buf2, DRAW_BUF_BYTES);
#endif
    // initialize LVGL draw buffers
#if defined(MFD_MAINTENANCE) || defined(MFD_DISPLAY_ROTATION_DIRECT)
    lv_disp_draw_buf_init(&disp_buf, buf1, buf2, draw_pixels);
#else
    lv_disp_draw_buf_init(&disp_buf, buf1, buf2, EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_BUF_HEIGHT);
#endif

    ESP_LOGI(TAG, "Register display driver to LVGL");
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = EXAMPLE_LCD_H_RES;
    disp_drv.ver_res = EXAMPLE_LCD_V_RES;
    disp_drv.flush_cb = example_lvgl_flush_cb;
    disp_drv.rounder_cb = example_lvgl_rounder_cb;
    disp_drv.draw_buf = &disp_buf;
    disp_drv.monitor_cb = monitor_refresh;
    disp_drv.render_start_cb = render_started;
    disp_drv.user_data = panel_handle;
#if defined(MFD_DISPLAY_ROTATION) && defined(MFD_DISPLAY_ROTATION_DIRECT)
    disp_drv.direct_mode = 1; // the draw buffer is the whole frame; flush_cb gets each refreshed area
#endif
#if defined(EXAMPLE_Rotate_90) && !defined(MFD_DISPLAY_ROTATION)
    disp_drv.sw_rotate = 1;
    disp_drv.rotated = LV_DISP_ROT_270;
#endif
    lv_disp_t *disp = lv_disp_drv_register(&disp_drv);
#if defined(MFD_FLUSH_TRACE) || defined(MFD_PARTIAL_STRESS)
    lv_timer_create(trace_partial_invalidate, 250, NULL);
    lv_timer_create(trace_rows_invalidate, 1000, NULL);
#endif

    ESP_LOGI(TAG, "Install LVGL tick timer");
    // Tick interface for LVGL (using esp_timer to generate 2ms periodic event)
    const esp_timer_create_args_t lvgl_tick_timer_args = {
        .callback = &example_increase_lvgl_tick,
        .name = "lvgl_tick"
    };
    esp_timer_handle_t lvgl_tick_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&lvgl_tick_timer_args, &lvgl_tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(lvgl_tick_timer, EXAMPLE_LVGL_TICK_PERIOD_MS * 1000));

    static lv_indev_drv_t indev_drv;    // Input device driver (Touch)
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.disp = disp;
    indev_drv.read_cb = example_lvgl_touch_cb;
    lv_indev_drv_register(&indev_drv);


    lvgl_mux = xSemaphoreCreateMutex();
    assert(lvgl_mux);
    // The LVGL task draws once before app_main takes the lock below. The default theme's screen is white, which
    // showed as a white flash at power-on (#75), so start from a black screen.
    lv_obj_set_style_bg_color(lv_scr_act(), lv_color_black(), 0);
    xTaskCreate(example_lvgl_port_task, "LVGL", EXAMPLE_LVGL_TASK_STACK_SIZE, NULL, EXAMPLE_LVGL_TASK_PRIORITY, NULL);

    ESP_LOGI(TAG, "Start MFD mock timeline");
    // Lock the mutex due to the LVGL APIs are not thread-safe
    if (example_lvgl_lock(-1)) {

#ifndef MFD_VIRTUAL_PANEL
        // Write one full black frame, wait for its last transfer, then switch the panel on (see panel init).
        lv_obj_invalidate(lv_scr_act());
        lv_refr_now(NULL);
        while (disp_buf.flushing) {
            taskYIELD();
        }
        ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_handle, true));
#endif
#ifdef MFD_MAINTENANCE
        if (maint_boot) {
            maint_screen_create();
            dashboard_ready = true;
            example_lvgl_unlock();
#ifdef MFD_IMU
            imu_start_maintenance(); // the sampler and the radar only, for the page's tilt calibration; no raw log
#endif
            maint_server_start(maint); // the access point, the page, the card and the update; no radio links
            return;
        }
#endif
        dashboard_start();
#ifdef MFD_STARTUP_PARALLEL_LINKS
        if (xTaskCreatePinnedToCore(links_task, "links", 6144, NULL, 1, NULL, MFD_STARTUP_LINKS_CORE) != pdPASS) {
            ESP_LOGE(TAG, "links task not created; radios start after the animation");
            links_in_task = false;
        }
#endif
#ifdef MFD_STARTUP_ANIMATION
        // Covers the face, plays once and reveals the dashboard (#75). The radio starts afterwards, below.
        startup_animation_play();
#endif
        dashboard_ready = true;




        // Release the mutex
        example_lvgl_unlock();
    }
#ifdef MFD_MAPNAV
    // Start-up order (ADR-024): Bluetooth first (the links task, during the animation), then the navigation here, AFTER the animation: the
    // animation holds about 25 KB of internal RAM until it ends, and the first-boot measurement of aeaf466 showed the Wi-Fi, the RSA key
    // and the decoder task did not fit beside it (decoder task not created, int_min 14,268 B). The phone retries the handshake for about
    // 26 s after it joins, so starting about 6.5 s in is early enough. The other tasks start after it.
#ifdef MFD_STARTUP_PARALLEL_LINKS
    if (links_in_task) {
        int waited_ms = 0;
        while (!links_done && waited_ms < 5000) {
            vTaskDelay(pdMS_TO_TICKS(10)); // Bluetooth is up (it took 46 ms): bounded at 5 s
            waited_ms += 10;
        }
        if (!links_done) ESP_LOGE(TAG, "links task did not finish in %d ms; the navigation starts without waiting for Bluetooth", waited_ms);
    } else
#endif
    {
        cts_bench_start();
        links_started_early = true;
    }
    const bool late_by_nav = nav_start_links(nav_late_start);
#endif
#ifdef MFD_MAPNAV
    if (!late_by_nav) nav_late_start();  // the navigation start task could not be created: start them here, as before
#else
#if defined(MFD_IMU) && MFD_IMU_DELAY_START
    // QMI8658 sampler (imu_task.cpp); never takes the LVGL lock, takes the bus lock per transfer. Started here, after
    // the startup animation and the parallel radio start, not before LVGL: the animation and the Bluetooth bring-up
    // are the boot's memory peak (about 100 KB of internal heap in `live`), and the sampler's and writer's task
    // stacks held across that peak took the internal-heap low-water from about 40 KB to about 10 KB (#150).
    imu_start();
#endif
#if defined(MFD_RESOURCE_MONITOR) || defined(MFD_NVS_STRESS)
    resource_monitor_start();
#endif
#ifdef MFD_HEAP_REFRESH_LOG
    mfd_lvp_start();
#endif
#ifdef MFD_HEALTH_LOG
    board_health_start();
#endif
#endif  // MFD_MAPNAV
#ifdef MFD_WIFI_BENCH

    wifi_bench_start();
#endif
#ifdef MFD_BLE_BENCH
    ble_bench_start();
#endif
#ifdef MFD_RTC_BENCH
    rtc_bench_start();
#endif
#ifdef MFD_CTS_BENCH
#ifdef MFD_STARTUP_PARALLEL_LINKS
    if (!links_in_task)
#endif
#ifdef MFD_MAPNAV
    if (!links_started_early)
#endif
    {
    cts_bench_start();
    }
#endif
#ifdef MFD_COEX_BENCH
    coex_bench_start();
#endif
#if defined(MFD_VGATE_BENCH) && !defined(MFD_VGATE_CTS_BENCH) // the combined image starts it from cts_bench.c
    vgate_bench_start();
#endif
#if defined(MFD_OBD_BENCH) && !defined(MFD_OBD_PHONE) // the combined image starts it from cts_bench.c
    obd_bench_start();
#endif
}
