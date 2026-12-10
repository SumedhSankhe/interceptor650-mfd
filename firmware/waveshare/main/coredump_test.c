// Bench-only core dump test image (variant `coredump-test`, local only, never distributed).
//
// Runs from the ota_0 slot and proves that a panic writes a core dump to the `coredump` partition on this board, before
// the core-dump `live` is flashed. No display, radios, SD card, LVGL, ECU or adapter: the USB serial console only.
// Commands (one per line): crash wdt | crash wdt1 | crash abort | crash null | crash stack | dump info | dump erase |
// live | status | help. See docs/log-download.md, "Testing core dump on the bench".
#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_app_desc.h"
#include "esp_core_dump.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#define NS "mfd_maint" // the namespace live's boot code uses (boot_switch.c, maint_boot.c); only these two keys are written

static const char *reset_name(esp_reset_reason_t r) {
    switch (r) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_EXT: return "external";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT: return "other_wdt";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_BROWNOUT: return "brownout";
    default: return "other";
    }
}

static void flush_out(void) {
    fflush(stdout);
    usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(500));
}

// Panic and watchdog settings this image was built with. The INT_WDT values must match what `live` gets from the same
// sdkconfig layers (800 ms with PSRAM, CPU1 checked).
static void print_config(void) {
    const esp_app_desc_t *app = esp_app_get_description();
    char elf[17] = {0};
    esp_app_get_elf_sha256(elf, sizeof(elf));
    printf("CDT app version=%s elf=%s idf=%s\n", app->version, elf, app->idf_ver);
    int to_flash = 0, elf_format = 0, crc32 = 0, max_tasks = -1, own_stack = 0, own_stack_bytes = 0;
    int int_wdt = 0, int_wdt_ms = 0, int_wdt_cpu1 = 0, task_wdt_ms = 0, rollback = 0;
#ifdef CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
    to_flash = 1;
#endif
#ifdef CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
    elf_format = 1;
#endif
#ifdef CONFIG_ESP_COREDUMP_CHECKSUM_CRC32
    crc32 = 1;
#endif
#ifdef CONFIG_ESP_COREDUMP_MAX_TASKS_NUM
    max_tasks = CONFIG_ESP_COREDUMP_MAX_TASKS_NUM;
#endif
#ifdef CONFIG_ESP_COREDUMP_USE_STACK_SIZE
    own_stack = 1;
    own_stack_bytes = CONFIG_ESP_COREDUMP_STACK_SIZE;
#endif
#ifdef CONFIG_ESP_INT_WDT
    int_wdt = 1;
    int_wdt_ms = CONFIG_ESP_INT_WDT_TIMEOUT_MS;
#endif
#ifdef CONFIG_ESP_INT_WDT_CHECK_CPU1
    int_wdt_cpu1 = 1;
#endif
#ifdef CONFIG_ESP_TASK_WDT_TIMEOUT_S
    task_wdt_ms = CONFIG_ESP_TASK_WDT_TIMEOUT_S * 1000;
#endif
#ifdef CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
    rollback = 1;
#endif
    printf("CDT config coredump_to_flash=%d format_elf=%d crc32=%d max_tasks=%d own_stack=%d own_stack_bytes=%d "
           "int_wdt=%d int_wdt_ms=%d int_wdt_cpu1=%d task_wdt_ms=%d rollback=%d\n",
           to_flash, elf_format, crc32, max_tasks, own_stack, own_stack_bytes, int_wdt, int_wdt_ms, int_wdt_cpu1,
           task_wdt_ms, rollback);
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
    if (p)
        printf("CDT partition coredump offset=0x%" PRIx32 " size=0x%" PRIx32 "\n", p->address, p->size);
    else
        printf("CDT partition coredump=missing hint=flash-the-partition-table\n");
}

// The dump check: valid image, its flash address and size, and the summary the dump holds (the crashed task, the PC and
// a short backtrace as raw addresses; decode them against the ELF, or read the whole dump back as in the doc).
static void dump_info(void) {
    const esp_err_t check = esp_core_dump_image_check();
    size_t addr = 0, size = 0;
    const esp_err_t got = esp_core_dump_image_get(&addr, &size);
    printf("CDT dump valid=%d check=%s", check == ESP_OK, esp_err_to_name(check));
    if (got == ESP_OK)
        printf(" address=0x%zx size=%zu", addr, size);
    else
        printf(" image_get=%s", esp_err_to_name(got));
    printf("\n");
    if (check != ESP_OK)
        return;
    static esp_core_dump_summary_t summary; // large; static so it is not on the console task's stack
    const esp_err_t s = esp_core_dump_get_summary(&summary);
    if (s != ESP_OK) {
        printf("CDT dump summary=%s\n", esp_err_to_name(s));
        return;
    }
    printf("CDT dump task=%.15s pc=0x%08" PRIx32 " bt_depth=%" PRIu32 " bt_corrupted=%d elf=%.16s\n", summary.exc_task,
           summary.exc_pc, summary.exc_bt_info.depth, summary.exc_bt_info.corrupted, (const char *)summary.app_elf_sha256);
    for (uint32_t i = 0; i < summary.exc_bt_info.depth && i < 16; i++)
        printf("CDT dump bt[%u]=0x%08" PRIx32 "\n", (unsigned)i, summary.exc_bt_info.bt[i]);
}

// ---- The deliberate crashes. noinline and distinct names, so each shows in the backtrace. ----

// The ride's failure type: an interrupt-watchdog reset. With interrupts masked on this CPU the FreeRTOS tick interrupt
// that feeds INT_WDT cannot run, so the watchdog fires after CONFIG_ESP_INT_WDT_TIMEOUT_MS.
static void __attribute__((noinline, noreturn)) crash_int_wdt_spin(void) {
    printf("CDT crash=int_wdt core=%d interrupts=off spin=crash_int_wdt_spin\n", xPortGetCoreID());
    flush_out();
    portDISABLE_INTERRUPTS();
    volatile uint32_t counter = 0;
    for (;;)
        counter++;
}

static void crash_int_wdt_core1_task(void *arg) {
    (void)arg;
    crash_int_wdt_spin();
}

static void __attribute__((noinline)) crash_abort(void) {
    printf("CDT crash=abort\n");
    flush_out();
    abort();
}

static void __attribute__((noinline)) crash_null_deref(void) {
    printf("CDT crash=null_deref\n");
    flush_out();
    volatile int *volatile null_pointer = NULL;
    *null_pointer = 1;
}

// Each frame holds a 128 B buffer and yields, so the FreeRTOS stack canary is checked at the next context switch.
static volatile int stack_depth_limit = 1000000; // volatile: the compiler must not see the recursion as endless
static int __attribute__((noinline)) crash_stack_recurse(int depth) {
    volatile char frame[128];
    memset((void *)frame, depth, sizeof(frame));
    taskYIELD();
    if (depth >= stack_depth_limit)
        return frame[0];
    return crash_stack_recurse(depth + 1) + frame[depth % sizeof(frame)];
}

static void crash_stack_task(void *arg) {
    (void)arg;
    printf("CDT crash=stack_overflow task=crash_stack stack=1536 B\n");
    flush_out();
    crash_stack_recurse(0);
    vTaskDelete(NULL);
}

// Back to the clean v1 `live` in ota_2, explicitly: esp_ota_set_boot_partition(ota_2). otadata is not erased (that would
// boot the factory slot). Same hand-over flags as boot_switch.c, so `live` confirms the reselected slot directly and
// starts normally (no maintenance boot): ret_slot=2 and reselect=1, in `live`'s own NVS namespace.
static esp_err_t go_live(void) {
    const esp_partition_t *slot = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 2, NULL);
    esp_app_desc_t desc;
    if (!slot || esp_ota_get_partition_description(slot, &desc) != ESP_OK) {
        printf("CDT live error=no-valid-image-in-ota_2\n");
        return ESP_ERR_NOT_FOUND;
    }
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "ret_slot", 2);
        nvs_set_u8(h, "reselect", 1);
        nvs_commit(h);
        nvs_close(h);
    } else {
        printf("CDT live note=nvs-unavailable, live will confirm ota_2 on its own schedule\n");
    }
    const esp_err_t err = esp_ota_set_boot_partition(slot);
    printf("CDT live slot=%s version=%.31s set=%s restart=%d\n", slot->label, desc.version, esp_err_to_name(err), err == ESP_OK);
    if (err != ESP_OK)
        return err;
    flush_out();
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
    return ESP_OK;
}

static void status(void) {
    const esp_partition_t *run = esp_ota_get_running_partition();
    printf("CDT status slot=%s uptime_ms=%lld core=%d heap_free=%u\n", run ? run->label : "?",
           (long long)(esp_timer_get_time() / 1000), xPortGetCoreID(), (unsigned)esp_get_free_heap_size());
}

static esp_err_t command(char *line) {
    if (!strcmp(line, "help")) {
        printf("CDT commands: crash wdt | crash wdt1 | crash abort | crash null | crash stack | dump info | dump erase | "
               "live | status\n");
        return ESP_OK;
    }
    if (!strcmp(line, "status")) {
        status();
        return ESP_OK;
    }
    if (!strcmp(line, "dump info")) {
        dump_info();
        return ESP_OK;
    }
    if (!strcmp(line, "dump erase")) { // erases the coredump partition only; to start a test from a known-empty state
        const esp_err_t err = esp_core_dump_image_erase();
        printf("CDT dump erase=%s\n", esp_err_to_name(err));
        return err;
    }
    if (!strcmp(line, "live"))
        return go_live();
    if (!strcmp(line, "crash wdt"))
        crash_int_wdt_spin(); // on the console task's own CPU
    if (!strcmp(line, "crash wdt1")) {
        if (xTaskCreatePinnedToCore(crash_int_wdt_core1_task, "crash_wdt1", 4096, NULL, 5, NULL, 1) != pdPASS)
            return ESP_ERR_NO_MEM;
        return ESP_OK;
    }
    if (!strcmp(line, "crash abort"))
        crash_abort();
    if (!strcmp(line, "crash null"))
        crash_null_deref();
    if (!strcmp(line, "crash stack")) {
        if (xTaskCreate(crash_stack_task, "crash_stack", 1536, NULL, 5, NULL) != pdPASS)
            return ESP_ERR_NO_MEM;
        return ESP_OK;
    }
    return ESP_ERR_NOT_SUPPORTED;
}

static void console(void *param) {
    (void)param;
    char line[64];
    size_t used = 0;
    bool discard = false;
    printf("CDT ready (type help)\n");
    for (;;) {
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1)
            continue;
        if (ch == '\r')
            continue;
        if (ch != '\n') {
            if (isprint((unsigned char)ch) && used + 1 < sizeof(line))
                line[used++] = ch;
            else
                discard = true;
            continue;
        }
        if (used && !discard) {
            line[used] = '\0';
            const esp_err_t err = command(line);
            printf("CDT done cmd=%s error=%s\n", line, esp_err_to_name(err));
        } else if (discard) {
            printf("CDT done cmd=? error=%s\n", esp_err_to_name(ESP_ERR_INVALID_ARG));
        }
        memset(line, 0, sizeof(line));
        used = 0;
        discard = false;
        fflush(stdout);
    }
}

void app_main(void) {
    // This slot was selected by `scanner` in live under the rollback bootloader, so it starts pending verification and
    // would be rolled back at its next reset: confirm at once, or the reset after `crash wdt` would return to live
    // before the dump could be checked.
    const esp_err_t valid = esp_ota_mark_app_valid_cancel_rollback();
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    usb_serial_jtag_vfs_use_driver();
    vTaskDelay(pdMS_TO_TICKS(300)); // let the host's serial monitor attach before the banner
    const esp_partition_t *run = esp_ota_get_running_partition();
    printf("\nCDT boot slot=%s reset=%s confirm=%s\n", run ? run->label : "?", reset_name(esp_reset_reason()),
           esp_err_to_name(valid));
    print_config();
    // A dump from the previous crash is reported here, after the reset, before the prompt.
    dump_info();
    // Never erase NVS: it holds the phone bond. Only `live` (go_live) opens it, to hand over to ota_2.
    const esp_err_t nvs = nvs_flash_init();
    printf("CDT nvs=%s\n", esp_err_to_name(nvs));
    fflush(stdout);
    xTaskCreatePinnedToCore(console, "cdt_console", 4096, NULL, 1, NULL, 0);
}
