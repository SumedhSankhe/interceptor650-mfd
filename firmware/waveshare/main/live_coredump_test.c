// Test-only crash triggers for proving the core dump on the real image: see live_coredump_test.h.
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "live_coredump_test.h"
#include "esp_core_dump.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static void __attribute__((noinline)) mfd_test_int_wdt_spin(void) {
    portDISABLE_INTERRUPTS(); // no tick interrupt on this core, so the interrupt watchdog (INT_WDT) fires
    for (volatile uint32_t spin = 0;; spin++) {
    }
}

static void __attribute__((noinline)) mfd_test_abort(void) {
    abort();
}

static void mfd_test_wdt1_task(void *param) {
    (void)param;
    mfd_test_int_wdt_spin();
}

void coredump_test_boot_line(void) {
    printf("CDT test-build coredump_test=1\n");
}

esp_err_t coredump_test_command(const char *line, const char *argument) {
    const char *arg = argument ? argument : "";
    if (!strcmp(line, "crash")) {
        if (!strcmp(arg, "wdt")) {
            printf("CDT crash wdt core=%d\n", xPortGetCoreID());
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(50));
            mfd_test_int_wdt_spin();
        }
        if (!strcmp(arg, "wdt1")) {
            printf("CDT crash wdt1 console-core=%d task-core=1\n", xPortGetCoreID());
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(50));
            xTaskCreatePinnedToCore(mfd_test_wdt1_task, "cdt_wdt1", 4096, NULL, 5, NULL, 1);
            return ESP_OK;
        }
        if (!strcmp(arg, "abort")) {
            printf("CDT crash abort\n");
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(50));
            mfd_test_abort();
        }
        return ESP_ERR_INVALID_ARG;
    }
    if (!strcmp(line, "dump")) {
        if (!strcmp(arg, "erase")) {
            const esp_err_t err = esp_core_dump_image_erase();
            printf("CDT erase=%s\n", esp_err_to_name(err));
            return err;
        }
        if (strcmp(arg, "info"))
            return ESP_ERR_INVALID_ARG;
        const esp_err_t check = esp_core_dump_image_check();
        printf("CDT check=%s\n", esp_err_to_name(check));
        size_t addr = 0, size = 0;
        const esp_err_t got = esp_core_dump_image_get(&addr, &size);
        printf("CDT image=%s addr=0x%x size=%u\n", esp_err_to_name(got), (unsigned)addr, (unsigned)size);
        if (check != ESP_OK)
            return check;
        esp_core_dump_summary_t *summary = malloc(sizeof(*summary)); // large: not on the console stack
        if (!summary)
            return ESP_ERR_NO_MEM;
        const esp_err_t sum = esp_core_dump_get_summary(summary);
        printf("CDT summary=%s\n", esp_err_to_name(sum));
        if (sum == ESP_OK) {
            printf("CDT task=%s tcb=0x%08" PRIx32 " pc=0x%08" PRIx32 "\n", summary->exc_task,
                   (uint32_t)summary->exc_tcb, (uint32_t)summary->exc_pc);
            printf("CDT backtrace depth=%u corrupted=%d", (unsigned)summary->exc_bt_info.depth,
                   summary->exc_bt_info.corrupted);
            for (uint32_t i = 0; i < summary->exc_bt_info.depth && i < 16; i++)
                printf(" 0x%08" PRIx32, summary->exc_bt_info.bt[i]);
            printf("\n");
        }
        free(summary);
        return sum;
    }
    return ESP_ERR_NOT_SUPPORTED;
}
