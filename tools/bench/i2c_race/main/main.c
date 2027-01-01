// Cross-core race in the legacy I2C driver: transfers from core 1, the I2C interrupt on core 0, and a level 3 interrupt on
// core 0 (the Bluetooth controller's level) that holds the core for a while. Reads the RTC seconds register only.
#include <stdio.h>
#include "driver/gptimer.h"
#include "driver/i2c.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifndef FIXED
#define FIXED 0
#endif
static volatile uint32_t done, failed, slow;
static RTC_NOINIT_ATTR uint32_t magic, boots, wdt;
static bool IRAM_ATTR hold(gptimer_handle_t t, const gptimer_alarm_event_data_t *e, void *a) {
    static uint32_t x = 2463534242u; // random spacing, or the transfers lock in step with the timer
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    const gptimer_alarm_config_t next = {.alarm_count = e->alarm_value + 120 + x % 401};
    gptimer_set_alarm_action(t, &next);
    const uint32_t c = esp_cpu_get_cycle_count();
    while (esp_cpu_get_cycle_count() - c < 60 * 240) {}
    return false;
}
static void reader(void *a) {
    const uint8_t reg = 4; uint8_t v;
    for (;;) {
        const int64_t t = esp_timer_get_time();
        if (i2c_master_write_read_device(I2C_NUM_0, 0x51, &reg, 1, &v, 1, pdMS_TO_TICKS(20)) == ESP_OK) ++done; else ++failed;
        if (esp_timer_get_time() - t > 5000) ++slow;
    }
}
void app_main(void) {
    if (magic != 0x12ace001) { magic = 0x12ace001; boots = wdt = 0; }
    ++boots;
    if (esp_reset_reason() == ESP_RST_INT_WDT) ++wdt;
    const i2c_config_t c = {.mode = I2C_MODE_MASTER, .sda_io_num = 47, .scl_io_num = 48, .sda_pullup_en = 1, .scl_pullup_en = 1,
                            .master.clk_speed = 400000};
    i2c_param_config(I2C_NUM_0, &c);
    ESP_ERROR_CHECK(i2c_driver_install(I2C_NUM_0, I2C_MODE_MASTER, 0, 0, 0));
    printf("RACE start fixed=%d core=%d boots=%u int_wdt=%u\n", FIXED, xPortGetCoreID(), (unsigned)boots, (unsigned)wdt);
    xTaskCreatePinnedToCore(reader, "reader", 4096, NULL, 4, NULL, 1);
    for (int s = 0; s < 1000000; ++s) {
        if (s == 15) {
            gptimer_handle_t t;
            const gptimer_config_t g = {.clk_src = GPTIMER_CLK_SRC_DEFAULT, .direction = GPTIMER_COUNT_UP, .resolution_hz = 1000000, .intr_priority = 3};
            const gptimer_alarm_config_t al = {.alarm_count = 157};
            const gptimer_event_callbacks_t cb = {.on_alarm = hold};
            gptimer_new_timer(&g, &t); gptimer_set_alarm_action(t, &al); gptimer_register_event_callbacks(t, &cb, NULL);
            gptimer_enable(t); gptimer_start(t);
        }
        if (s % 5 == 0) printf("RACE s=%d load=%d ok=%u failed=%u slow=%u int_wdt=%u\n", s, s > 15, (unsigned)done, (unsigned)failed, (unsigned)slow, (unsigned)wdt);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
