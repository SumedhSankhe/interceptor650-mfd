// Targeted virtual-hardware probe for Espressif QEMU (issue #33).
// Every result line starts with "PROBE <id> <RESULT>" so the host harness can parse it.
// RESULT is PASS, FAIL, TIMEOUT or INFO. The probe never touches radios unless built with
// sdkconfig.radio.defaults, and it is never flashed to the physical board.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "driver/i2c.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_async_memcpy.h"
#include "esp_chip_info.h"
#include "esp_cpu.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_memory_utils.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "ble_frames.h"

#if CONFIG_BT_ENABLED
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "nvs_flash.h"
#include <errno.h>
#endif

// Board geometry used by firmware/waveshare/main/panel.c.
#define LCD_H_RES 466
#define LCD_V_RES 466
#define ROWS_58 (LCD_V_RES / 8)
#define ROWS_116 (LCD_V_RES / 4)
#define BUF_BYTES(rows) ((size_t)LCD_H_RES * (rows) * 2)
#define SPI_CHUNK 32000  // <= 32768 B (SPI_LL_DMA_MAX_BIT_LEN) and a multiple of 64

#define P(id, result, fmt, ...) printf("PROBE %s %s " fmt "\n", id, result, ##__VA_ARGS__)

// ---- allocation hook: records allocations made while armed (driver-internal staging) ----
#define HOOK_MAX 16
typedef struct {
    void *ptr;
    size_t size;
    uint32_t caps;
} hook_rec_t;
static DRAM_ATTR hook_rec_t hook_log[HOOK_MAX];
static DRAM_ATTR int hook_count;
static DRAM_ATTR bool hook_armed;

void esp_heap_trace_alloc_hook(void *ptr, size_t size, uint32_t caps)
{
    // Any task on either core may allocate while armed; the hook records them all, so a
    // result is attributed to the driver call only when the size and caps identify it.
    if (!__atomic_load_n(&hook_armed, __ATOMIC_ACQUIRE)) {
        return;
    }
    int i = __atomic_fetch_add(&hook_count, 1, __ATOMIC_RELAXED);
    if (i < HOOK_MAX) {
        hook_log[i].ptr = ptr;
        hook_log[i].size = size;
        hook_log[i].caps = caps;
    }
}

void esp_heap_trace_free_hook(void *ptr)
{
    (void)ptr;
}

static void hook_arm(void)
{
    __atomic_store_n(&hook_count, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&hook_armed, true, __ATOMIC_RELEASE);
}

static void hook_report(const char *id)
{
    __atomic_store_n(&hook_armed, false, __ATOMIC_RELEASE);
    int count = __atomic_load_n(&hook_count, __ATOMIC_ACQUIRE);
    size_t internal = 0, external = 0;
    int n = count < HOOK_MAX ? count : HOOK_MAX;
    for (int i = 0; i < n; i++) {
        if (esp_ptr_external_ram(hook_log[i].ptr)) {
            external += hook_log[i].size;
        } else {
            internal += hook_log[i].size;
        }
        if (hook_log[i].size >= 256) {
            P(id, "INFO", "hidden_alloc=%u caps=0x%08" PRIx32 " where=%s", (unsigned)hook_log[i].size,
              hook_log[i].caps, esp_ptr_external_ram(hook_log[i].ptr) ? "psram" : "internal");
        }
    }
    P(id, "INFO", "allocs=%d internal_bytes=%u psram_bytes=%u dropped=%d", count, (unsigned)internal, (unsigned)external,
      count > HOOK_MAX ? count - HOOK_MAX : 0);
}

static unsigned addr_align(const void *p)
{
    uintptr_t a = (uintptr_t)p;
    unsigned align = 1;
    while (align < 4096 && (a & align) == 0) {
        align <<= 1;
    }
    return align;
}

static void heap_line(const char *id)
{
    P(id, "INFO", "internal_free=%u internal_largest=%u dma_free=%u dma_largest=%u psram_free=%u psram_largest=%u",
      (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
      (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
      (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
      (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

// ---- 1. boot and identity ----
static void probe_boot(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint32_t flash = 0;
    esp_flash_get_size(NULL, &flash);
    P("boot.identity", "INFO", "model=%d cores=%d revision=%d flash_bytes=%" PRIu32 " psram_bytes=%u idf=%s",
      chip.model, chip.cores, chip.revision, flash, (unsigned)esp_psram_get_size(), IDF_VER);
    P("boot.app_main", "PASS", "uptime_us=%lld", (long long)esp_timer_get_time());
}

// ---- 2. FreeRTOS SMP scheduling and timing ----
static volatile uint32_t spin_count[2];
static volatile int spin_core[2];

static void spin_task(void *arg)
{
    int idx = (int)arg;
    for (;;) {
        spin_count[idx]++;
        spin_core[idx] = esp_cpu_get_core_id();
        if ((spin_count[idx] & 0x3ff) == 0) {
            vTaskDelay(1);
        }
    }
}

static QueueHandle_t xq;
static volatile uint32_t xq_bad, xq_got;
static void xq_consumer(void *arg)
{
    uint32_t expect = 0, v;
    while (xQueueReceive(xq, &v, portMAX_DELAY) == pdTRUE) {
        if (v != expect) {
            xq_bad++;
        }
        expect = v + 1;
        xq_got++;
        if (v == 9999) {
            break;
        }
    }
    vTaskDelete(NULL);
}

static void probe_freertos(void)
{
    TaskHandle_t h[2];
    xTaskCreatePinnedToCore(spin_task, "spin0", 2048, (void *)0, 3, &h[0], 0);
    xTaskCreatePinnedToCore(spin_task, "spin1", 2048, (void *)1, 3, &h[1], 1);
    vTaskDelay(pdMS_TO_TICKS(500));
    vTaskDelete(h[0]);
    vTaskDelete(h[1]);
    bool ok = spin_count[0] > 0 && spin_count[1] > 0 && spin_core[0] == 0 && spin_core[1] == 1;
    P("rtos.smp", ok ? "PASS" : "FAIL", "core0_iter=%" PRIu32 " core1_iter=%" PRIu32 " core0_seen=%d core1_seen=%d",
      spin_count[0], spin_count[1], spin_core[0], spin_core[1]);

    xq = xQueueCreate(16, sizeof(uint32_t));
    xTaskCreatePinnedToCore(xq_consumer, "xq", 3072, NULL, 4, NULL, 1);
    for (uint32_t i = 0; i < 10000; i++) {
        xQueueSend(xq, &i, portMAX_DELAY);
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    P("rtos.crosscore_queue", (xq_got == 10000 && xq_bad == 0) ? "PASS" : "FAIL", "received=%" PRIu32 " out_of_order=%" PRIu32,
      xq_got, xq_bad);

    int64_t t0 = esp_timer_get_time();
    TickType_t k0 = xTaskGetTickCount();
    vTaskDelay(pdMS_TO_TICKS(1000));
    int64_t dt = esp_timer_get_time() - t0;
    P("rtos.tick_vs_esp_timer", "INFO", "ticks=%" PRIu32 " esp_timer_us=%lld", (uint32_t)(xTaskGetTickCount() - k0), (long long)dt);

    // CPU cycle counter against esp_timer: 240 cycles/us on hardware at 240 MHz.
    uint32_t c0 = esp_cpu_get_cycle_count();
    t0 = esp_timer_get_time();
    volatile uint32_t sink = 0;
    for (uint32_t i = 0; i < 2000000; i++) {
        sink += i;
    }
    uint32_t cycles = esp_cpu_get_cycle_count() - c0;
    dt = esp_timer_get_time() - t0;
    P("timing.cycles_per_us", "INFO", "loop_iterations=2000000 cycles=%" PRIu32 " esp_timer_us=%lld cycles_per_us=%lld",
      cycles, (long long)dt, dt ? (long long)cycles / dt : -1LL);
}

// ---- 3. heap and draw-buffer allocation ----
static void alloc_pair(const char *id, size_t bytes, uint32_t caps, bool keep, void **out)
{
    size_t int_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    void *a = heap_caps_malloc(bytes, caps);
    void *b = heap_caps_malloc(bytes, caps);
    size_t int_after = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    for (int i = 0; i < 2; i++) {
        void *p = i ? b : a;
        P(id, p ? "PASS" : "FAIL", "buf=%d bytes=%u caps=0x%08" PRIx32 " ptr=%p external=%d dma_capable=%d dma_ext_capable=%d align=%u",
          i + 1, (unsigned)bytes, caps, p, p ? esp_ptr_external_ram(p) : -1, p ? esp_ptr_dma_capable(p) : -1,
          p ? esp_ptr_dma_ext_capable(p) : -1, p ? addr_align(p) : 0);
    }
    P(id, "INFO", "internal_consumed=%d", (int)(int_before - int_after));
    if (keep && out) {
        out[0] = a;
        out[1] = b;
    } else {
        heap_caps_free(a);
        heap_caps_free(b);
    }
}

static void probe_alloc(void)
{
    heap_line("heap.baseline");
    alloc_pair("alloc.internal_dma_58", BUF_BYTES(ROWS_58), MALLOC_CAP_DMA, false, NULL);
    alloc_pair("alloc.internal_dma_116", BUF_BYTES(ROWS_116), MALLOC_CAP_DMA, false, NULL);
    alloc_pair("alloc.psram_58", BUF_BYTES(ROWS_58), MALLOC_CAP_SPIRAM, false, NULL);
    alloc_pair("alloc.psram_116", BUF_BYTES(ROWS_116), MALLOC_CAP_SPIRAM, false, NULL);
    alloc_pair("alloc.psram_dma_cap_58", BUF_BYTES(ROWS_58), MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA, false, NULL);
    void *al = heap_caps_aligned_alloc(64, BUF_BYTES(ROWS_58), MALLOC_CAP_SPIRAM);
    P("alloc.psram_aligned64_58", al ? "PASS" : "FAIL", "ptr=%p align=%u dma_ext_capable=%d", al, addr_align(al),
      al ? esp_ptr_dma_ext_capable(al) : -1);
    heap_caps_free(al);

    // Repeated allocate/release with interleaved small allocations.
    size_t li0 = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
    size_t lp0 = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    int failures = 0;
    for (int i = 0; i < 1000; i++) {
        void *small = heap_caps_malloc(96 + (i % 7) * 32, MALLOC_CAP_INTERNAL);
        void *x = heap_caps_malloc(BUF_BYTES(ROWS_58), (i & 1) ? MALLOC_CAP_SPIRAM : MALLOC_CAP_DMA);
        void *y = heap_caps_malloc(BUF_BYTES(ROWS_58), MALLOC_CAP_SPIRAM);
        failures += !x + !y + !small;
        heap_caps_free(x);
        heap_caps_free(y);
        heap_caps_free(small);
    }
    size_t li1 = heap_caps_get_largest_free_block(MALLOC_CAP_DMA);
    size_t lp1 = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    P("alloc.churn_1000", (failures == 0 && li1 == li0 && lp1 == lp0) ? "PASS" : "FAIL",
      "failures=%d dma_largest_before=%u after=%u psram_largest_before=%u after=%u", failures, (unsigned)li0,
      (unsigned)li1, (unsigned)lp0, (unsigned)lp1);
    heap_line("heap.after_alloc");
}

// ---- 4. GDMA memory-to-memory through esp_async_memcpy ----
static bool mcp_done(async_memcpy_handle_t h, async_memcpy_event_t *e, void *arg)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)arg, &woken);
    return woken == pdTRUE;
}

static void gdma_case(async_memcpy_handle_t mcp, SemaphoreHandle_t done, const char *id, uint32_t dst_caps, uint32_t src_caps)
{
    const size_t n = 4096;
    uint8_t *src = heap_caps_aligned_alloc(64, n, src_caps);
    uint8_t *dst = heap_caps_aligned_alloc(64, n, dst_caps);
    if (!src || !dst) {
        P(id, "FAIL", "alloc src=%p dst=%p", src, dst);
        goto out;
    }
    for (size_t i = 0; i < n; i++) {
        src[i] = (uint8_t)(i * 7 + 3);
    }
    memset(dst, 0, n);
    int64_t t0 = esp_timer_get_time();
    esp_err_t err = esp_async_memcpy(mcp, dst, src, n, mcp_done, done);
    if (err != ESP_OK) {
        P(id, "FAIL", "submit=%s src=%p dst=%p", esp_err_to_name(err), src, dst);
        goto out;
    }
    if (xSemaphoreTake(done, pdMS_TO_TICKS(2000)) != pdTRUE) {
        P(id, "TIMEOUT", "bytes=%u src=%p dst=%p data_moved_without_completion=%d", (unsigned)n, src, dst,
          memcmp(src, dst, n) == 0);
        src = dst = NULL;  // a pending descriptor may still reference them; leak deliberately
        goto out;
    }
    int64_t us = esp_timer_get_time() - t0;
    bool same = memcmp(src, dst, n) == 0;
    P(id, same ? "PASS" : "FAIL", "bytes=%u completion_us=%lld content_match=%d src=%p dst=%p", (unsigned)n, (long long)us, same, src, dst);
out:
    heap_caps_free(src);
    heap_caps_free(dst);
}

static void probe_gdma(void)
{
    async_memcpy_config_t cfg = ASYNC_MEMCPY_DEFAULT_CONFIG();
    async_memcpy_handle_t mcp = NULL;
    esp_err_t err = esp_async_memcpy_install_gdma_ahb(&cfg, &mcp);
    P("gdma.install", err == ESP_OK ? "PASS" : "FAIL", "err=%s", esp_err_to_name(err));
    if (err != ESP_OK) {
        return;
    }
    SemaphoreHandle_t done = xSemaphoreCreateBinary();
    gdma_case(mcp, done, "gdma.m2m_internal_to_internal", MALLOC_CAP_DMA, MALLOC_CAP_DMA);
    gdma_case(mcp, done, "gdma.m2m_internal_to_psram", MALLOC_CAP_SPIRAM, MALLOC_CAP_DMA);
    gdma_case(mcp, done, "gdma.m2m_psram_to_internal", MALLOC_CAP_DMA, MALLOC_CAP_SPIRAM);
    vSemaphoreDelete(done);
    esp_async_memcpy_uninstall(mcp);
}

// ---- 5. GP-SPI2 in the panel's QSPI configuration ----
static bool color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx)
{
    return false;
}

static esp_lcd_panel_io_handle_t poll_io;
static SemaphoreHandle_t poll_done;
static volatile esp_err_t poll_err;
static void poll_task(void *arg)
{
    poll_err = esp_lcd_panel_io_tx_param(poll_io, 0x02002900, NULL, 0);  // SH8601 display-on
    xSemaphoreGive(poll_done);
    vTaskDelete(NULL);
}

static void probe_spi(void)
{
    heap_line("spi.heap_before");
    const spi_bus_config_t bus = {
        .sclk_io_num = 10,
        .data0_io_num = 11,
        .data1_io_num = 12,
        .data2_io_num = 13,
        .data3_io_num = 14,
        .max_transfer_sz = LCD_H_RES * LCD_V_RES * 2,
    };
    hook_arm();
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    hook_report("spi.bus_init");
    P("spi.bus_init", err == ESP_OK ? "PASS" : "FAIL", "err=%s max_transfer_sz=%d", esp_err_to_name(err), bus.max_transfer_sz);
    if (err != ESP_OK) {
        return;
    }

    // The panel IO object exactly as SH8601_PANEL_IO_QSPI_CONFIG builds it.
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = 9,
        .dc_gpio_num = -1,
        .spi_mode = 0,
        .pclk_hz = 40 * 1000 * 1000,
        .trans_queue_depth = 10,
        .on_color_trans_done = color_done,
        .lcd_cmd_bits = 32,
        .lcd_param_bits = 8,
        .flags = {.quad_mode = true},
    };
    esp_lcd_panel_io_handle_t io = NULL;
    hook_arm();
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &io);
    hook_report("spi.panel_io");
    P("spi.panel_io", err == ESP_OK ? "PASS" : "FAIL", "err=%s", esp_err_to_name(err));



    // A second device (no CS) to submit queued QSPI data-phase transactions directly.
    spi_device_interface_config_t dev_cfg = {
        .mode = 0,
        .clock_speed_hz = 40 * 1000 * 1000,
        .spics_io_num = -1,
        .queue_size = 4,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    spi_device_handle_t dev = NULL;
    err = spi_bus_add_device(SPI2_HOST, &dev_cfg, &dev);
    P("spi.add_device", err == ESP_OK ? "PASS" : "FAIL", "err=%s", esp_err_to_name(err));
    if (err != ESP_OK) {
        return;
    }

    static spi_transaction_t t_int, t_ps;
    uint8_t *ibuf = heap_caps_malloc(BUF_BYTES(ROWS_58), MALLOC_CAP_DMA);
    uint8_t *pbuf = heap_caps_aligned_alloc(64, BUF_BYTES(ROWS_58), MALLOC_CAP_SPIRAM);
    memset(ibuf, 0x5a, BUF_BYTES(ROWS_58));
    memset(pbuf, 0xa5, BUF_BYTES(ROWS_58));

    t_int = (spi_transaction_t){.length = SPI_CHUNK * 8, .tx_buffer = ibuf, .flags = SPI_TRANS_MODE_QIO};
    hook_arm();
    err = spi_device_queue_trans(dev, &t_int, 0);
    hook_report("spi.queue_internal_32000");
    spi_transaction_t *r = NULL;
    esp_err_t res = err == ESP_OK ? spi_device_get_trans_result(dev, &r, pdMS_TO_TICKS(500)) : err;
    P("spi.queue_internal_32000", res == ESP_OK ? "PASS" : (res == ESP_ERR_TIMEOUT ? "TIMEOUT" : "FAIL"),
      "queue=%s completion=%s", esp_err_to_name(err), esp_err_to_name(res));

    // PSRAM source without SPI_TRANS_DMA_USE_PSRAM: the driver decides whether to stage.
    t_ps = (spi_transaction_t){.length = SPI_CHUNK * 8, .tx_buffer = pbuf, .flags = SPI_TRANS_MODE_QIO};
    hook_arm();
    err = spi_device_queue_trans(dev, &t_ps, 0);
    hook_report("spi.queue_psram_32000");
    res = err == ESP_OK ? spi_device_get_trans_result(dev, &r, pdMS_TO_TICKS(500)) : err;
    P("spi.queue_psram_32000", res == ESP_OK ? "PASS" : (res == ESP_ERR_TIMEOUT ? "TIMEOUT" : "FAIL"),
      "queue=%s completion=%s", esp_err_to_name(err), esp_err_to_name(res));
    heap_line("spi.heap_after_queue");

    // Polling command phase last: under QEMU it never returns and keeps the bus locked, which
    // would otherwise confound the queued tests. esp_lcd_panel_io_tx_param polls with portMAX_DELAY.
    poll_io = io;
    poll_done = xSemaphoreCreateBinary();
    int64_t poll_t0 = esp_timer_get_time();
    xTaskCreatePinnedToCore(poll_task, "poll", 3072, NULL, 5, NULL, 1);
    bool finished = xSemaphoreTake(poll_done, pdMS_TO_TICKS(2000)) == pdTRUE;
    P("spi.panel_tx_param", finished ? (poll_err == ESP_OK ? "PASS" : "FAIL") : "TIMEOUT",
      "cmd=0x29 err=%s elapsed_us=%lld limit_ms=2000", finished ? esp_err_to_name(poll_err) : "still-blocked",
      (long long)(esp_timer_get_time() - poll_t0));

}

// ---- 6. I2C bus shared by touch and the PCF85063 RTC ----
static void probe_i2c(void)
{
    const i2c_config_t cfg = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = 47,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_io_num = 48,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 400 * 1000,
    };
    esp_err_t err = i2c_param_config(I2C_NUM_0, &cfg);
    esp_err_t inst = i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER, 0, 0, 0);
    P("i2c.install", (err == ESP_OK && inst == ESP_OK) ? "PASS" : "FAIL", "config=%s install=%s", esp_err_to_name(err), esp_err_to_name(inst));
    const uint8_t addrs[] = {0x51, 0x38};  // PCF85063A RTC, FT3168 touch
    for (int i = 0; i < 2; i++) {
        uint8_t reg = i == 0 ? 0x04 : 0x02, buf[7] = {0};
        int64_t t0 = esp_timer_get_time();
        esp_err_t r = i2c_master_write_read_device(I2C_NUM_0, addrs[i], &reg, 1, buf, i == 0 ? 7 : 1, pdMS_TO_TICKS(200));
        P(i == 0 ? "i2c.rtc_pcf85063_read" : "i2c.touch_ft3168_read", r == ESP_OK ? "PASS" : (r == ESP_ERR_TIMEOUT ? "TIMEOUT" : "FAIL"),
          "addr=0x%02x err=%s elapsed_us=%lld data0=0x%02x", addrs[i], esp_err_to_name(r), (long long)(esp_timer_get_time() - t0), buf[0]);
    }
}

#if CONFIG_BT_ENABLED
// ---- 7. radios: how far each stack gets; with esp-emu, association, DHCP and one TCP echo ----
// Peer values are emulator defaults (docs/verification/build/virtual.md), never real networks.
#define PROBE_STA_SSID "myssid"
#define PROBE_STA_PASS "mypassword"
#define PROBE_ECHO_PORT 7777
static volatile int radio_stage;
static volatile esp_err_t radio_err[4];
static volatile bool got_ip, ap_client, ble_synced;
static volatile uint32_t sta_ip, sta_gw;

#if PROBE_RADIO_WIFI
static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        sta_ip = e->ip_info.ip.addr;
        sta_gw = e->ip_info.gw.addr;
        got_ip = true;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        ap_client = true;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
    }
}

static void tcp_echo(void)
{
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(PROBE_ECHO_PORT), .sin_addr.s_addr = sta_gw};
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct timeval tv = {.tv_sec = 5};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int64_t t0 = esp_timer_get_time();
    int ok = fd >= 0 && connect(fd, (struct sockaddr *)&to, sizeof to) == 0;
    char msg[] = "MFD-VIRTUAL-ECHO", back[sizeof msg] = {0};
    ok = ok && send(fd, msg, sizeof msg, 0) == (int)sizeof msg;
    int got = 0;
    while (ok && got < (int)sizeof msg) {
        int n = recv(fd, back + got, sizeof msg - got, 0);
        if (n <= 0) {
            break;
        }
        got += n;
    }
    ok = ok && got == (int)sizeof msg && memcmp(msg, back, sizeof msg) == 0;
    P("radio.wifi_tcp_echo", ok ? "PASS" : "FAIL", "bytes=%d rtt_us=%lld errno=%d", got, (long long)(esp_timer_get_time() - t0), errno);
    if (fd >= 0) {
        close(fd);
    }
}
#endif

#if PROBE_RADIO_BLE
// Minimal peripheral: one readable characteristic, so a virtual central can connect,
// discover and read. Synthetic value; not the project's diagnostic service.
static volatile int ble_connects, ble_reads;
static const ble_uuid128_t probe_svc = BLE_UUID128_INIT(0x01, 0x00, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x10, 0x00, 0x00, 0x00);
static const ble_uuid128_t probe_chr = BLE_UUID128_INIT(0x02, 0x00, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x10, 0x00, 0x00, 0x00);
static int probe_read(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    ble_reads++;
    P("radio.ble_gatt_read", "PASS", "conn=%u count=%d", conn, ble_reads);
    return os_mbuf_append(ctxt->om, "MFD-PROBE", 9) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}
static const struct ble_gatt_svc_def probe_svcs[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = &probe_svc.u,
     .characteristics = (struct ble_gatt_chr_def[]){{.uuid = &probe_chr.u, .access_cb = probe_read, .flags = BLE_GATT_CHR_F_READ}, {0}}},
    {0},
};
static int gap_event(struct ble_gap_event *event, void *arg);
static void advertise(void)
{
    struct ble_hs_adv_fields f = {0};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.name = (uint8_t *)"MFD-PROBE";
    f.name_len = 9;
    f.name_is_complete = 1;
    ble_gap_adv_set_fields(&f);
    struct ble_gap_adv_params p = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN};
    uint8_t own;
    ble_hs_id_infer_auto(0, &own);
    int rc = ble_gap_adv_start(own, NULL, BLE_HS_FOREVER, &p, gap_event, NULL);
    P("radio.ble_advertise", rc == 0 ? "PASS" : "FAIL", "rc=%d", rc);
}
static int gap_event(struct ble_gap_event *event, void *arg)
{
    if (event->type == BLE_GAP_EVENT_CONNECT) {
        if (event->connect.status == 0) {
            ble_connects++;
        }
        P("radio.ble_connect", event->connect.status == 0 ? "PASS" : "FAIL", "status=%d", event->connect.status);
    } else if (event->type == BLE_GAP_EVENT_DISCONNECT) {
        P("radio.ble_disconnect", "INFO", "reason=0x%x", event->disconnect.reason);
    }
    return 0;
}
static void ble_sync(void)
{
    ble_synced = true;
    advertise();
}
static void ble_host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}
#endif

static void radio_task(void *arg)
{
    esp_err_t nvs = nvs_flash_init();  // PHY calibration data; the probe image has the board's NVS partition
    P("radio.nvs_init", nvs == ESP_OK ? "PASS" : "FAIL", "err=%s", esp_err_to_name(nvs));
#if PROBE_RADIO_BLE
    radio_err[0] = nimble_port_init();
    if (radio_err[0] == ESP_OK) {
        ble_hs_cfg.sync_cb = ble_sync;
        ble_svc_gap_init();
        ble_svc_gatt_init();
        ble_gatts_count_cfg(probe_svcs);
        ble_gatts_add_svcs(probe_svcs);
        nimble_port_freertos_init(ble_host_task);
    }
#endif
    radio_stage = 1;
#if PROBE_RADIO_WIFI
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL);
    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    radio_err[1] = esp_wifi_init(&wcfg);
    radio_stage = 2;
    if (radio_err[1] == ESP_OK) {
        wifi_config_t sta = {0}, ap = {0};
        strcpy((char *)sta.sta.ssid, PROBE_STA_SSID);
        strcpy((char *)sta.sta.password, PROBE_STA_PASS);
        strcpy((char *)ap.ap.ssid, "MFD-PROBE-AP");
        ap.ap.ssid_len = strlen("MFD-PROBE-AP");
        strcpy((char *)ap.ap.password, "probe-ap-pass");
        ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
        ap.ap.max_connection = 2;
        ap.ap.channel = 6;
        radio_err[2] = esp_wifi_set_mode(WIFI_MODE_APSTA);
        esp_wifi_set_config(WIFI_IF_STA, &sta);
        esp_wifi_set_config(WIFI_IF_AP, &ap);
        radio_stage = 3;
        radio_err[3] = esp_wifi_start();
        if (radio_err[3] == ESP_OK) {
            esp_wifi_connect();
        }
        radio_stage = 4;
    }
#else
    radio_stage = 4;
#endif
    vTaskDelete(NULL);
}

static void probe_radio(void)
{
    heap_line("radio.heap_before");
    // Core 1, so a stack that never returns cannot starve the reporting task on core 0.
    xTaskCreatePinnedToCore(radio_task, "radio", 6144, NULL, 5, NULL, 1);
    for (int i = 0; i < 200 && radio_stage < 4 && !(radio_stage == 2 && radio_err[1] != ESP_OK); i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    const char *names[] = {"radio.nimble_port_init", "radio.esp_wifi_init", "radio.wifi_set_mode_apsta", "radio.wifi_start"};
    for (int i = 0; i < 4; i++) {
#if !PROBE_RADIO_BLE
        if (i == 0) continue;
#endif
#if !PROBE_RADIO_WIFI
        if (i > 0) continue;
#endif
        if (radio_stage > i) {
            P(names[i], radio_err[i] == ESP_OK ? "PASS" : "FAIL", "err=%s", esp_err_to_name(radio_err[i]));
        } else if (radio_stage == i) {
            P(names[i], "TIMEOUT", "seconds=20");
        }
    }
#if PROBE_RADIO_BLE
    for (int i = 0; i < 200 && !ble_synced; i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    P("radio.ble_host_sync", ble_synced ? "PASS" : "TIMEOUT", "waited_s=20");
    // Give a virtual central time to scan, connect, discover and read (emulated seconds).
    for (int i = 0; i < 600 && ble_reads == 0; i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    P("radio.ble_peer_session", ble_reads ? "PASS" : "TIMEOUT", "connects=%d reads=%d", ble_connects, ble_reads);
#endif
#if PROBE_RADIO_WIFI
    for (int i = 0; i < 300 && !(got_ip && ap_client); i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    P("radio.wifi_sta_got_ip", got_ip ? "PASS" : "TIMEOUT", "ip=" IPSTR " gw=" IPSTR, IP2STR((esp_ip4_addr_t *)&sta_ip),
      IP2STR((esp_ip4_addr_t *)&sta_gw));
    P("radio.wifi_ap_client_joined", ap_client ? "PASS" : "TIMEOUT", "waited_s=30");
    if (got_ip) {
        tcp_echo();
    }
#endif
    heap_line("radio.heap_after");
}
#endif

// ---- 8. virtual serial: ping and deterministic frame fault injection ----
static void serial_loop(void)
{
    uart_driver_install(UART_NUM_0, 4096, 0, 0, NULL, 0);
    uart_vfs_dev_use_driver(UART_NUM_0);
    struct seq_track track = {0};
    char line[2 * FRAME_MAX + 8];
    size_t used = 0;
    P("serial.ready", "INFO", "commands=P,F,S");
    for (;;) {
        uint8_t c;
        if (uart_read_bytes(UART_NUM_0, &c, 1, portMAX_DELAY) != 1) {
            continue;
        }
        if (c != '\n') {
            if (c != '\r' && used < sizeof line - 1) {
                line[used++] = (char)c;
            }
            continue;
        }
        line[used] = 0;
        used = 0;
        if (line[0] == 'P' && line[1] == ' ') {
            printf("PONG %s\n", line + 2);
        } else if (line[0] == 'F' && line[1] == ' ') {
            uint8_t frame[FRAME_MAX];
            size_t n = 0;
            const char *h = line + 2;
            while (h[0] && h[1] && n < FRAME_MAX) {
                unsigned v;
                if (sscanf(h, "%2x", &v) != 1) {
                    break;
                }
                frame[n++] = (uint8_t)v;
                h += 2;
            }
            char kind = 0;
            uint32_t seq = 0;
            bool valid = frame_check(frame, n, &kind, &seq);
            seq_track_add(&track, valid, seq, n, esp_timer_get_time());
            printf("ACK valid=%d kind=%c seq=%" PRIu32 " size=%u\n", valid, valid ? kind : '-', seq, (unsigned)n);
        } else if (line[0] == 'S') {
            printf("SUMMARY count=%" PRIu32 " missing=%" PRIu32 " duplicate=%" PRIu32 " reordered=%" PRIu32 " corrupt=%" PRIu32 " bytes=%llu\n",
                   track.count, track.missing, track.duplicate, track.reordered, track.corrupt, (unsigned long long)track.bytes);
        }
    }
}

void app_main(void)
{
    probe_boot();
    probe_freertos();
    probe_alloc();
#if CONFIG_BT_ENABLED
    probe_radio();
#endif
    probe_i2c();
    probe_spi();
    probe_gdma();
    heap_line("heap.final");
    P("probe.done", "INFO", "uptime_us=%lld", (long long)esp_timer_get_time());
    serial_loop();
}
