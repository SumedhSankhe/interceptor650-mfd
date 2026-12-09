// v2 maintenance mode, boot side. The maintenance server and page are v1's own (firmware/waveshare/main/maint_server.c and
// maint_page.html, compiled unchanged); this file supplies what that server expects from v1's boot side and its SD card,
// in the smallest form v2 can afford.
//
// What differs from v1, and why:
//  - No NVS. Opening it costs about 24 KB of internal RAM, which v2's normal mode cannot spare, and v2 keeps no boot counters. The
//    only way into maintenance is therefore (a) the deliberate long press on the telemetry screen, which sets a flag in
//    RTC memory and restarts, and (b) a freshly installed or rolled-back image (state pending verify), as in v1.
//  - No stored access point password: the server then makes a random one at every maintenance boot and the screen shows it.
//  - No SD card: v2 does not log yet, so the card calls report "no card". When v2 starts logging, the log list, download and
//    clear handlers already in the server will work once these stubs are replaced.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "../../waveshare/main/maint_boot.h"

#define REQUEST_MAGIC 0x4D4E5432u  // "MNT2"
#define CONFIRM_DEADLINE_US (90LL * 1000000)  // v1's rule: an image that has not confirmed itself in 90 s is rolled back

static RTC_NOINIT_ATTR uint32_t request_magic;  // survives a software restart, never a power-on
static esp_timer_handle_t deadline;

static void deadline_fired(void *arg) {
    (void)arg;
    printf("MAINT confirm deadline passed: restarting so the bootloader rolls back\n");
    fflush(stdout);
    esp_restart();
}

maint_boot_info v2_maint_boot_early(void) {
    maint_boot_info info = {MFD_BOOT_NORMAL, false};
    const bool requested = request_magic == REQUEST_MAGIC && esp_reset_reason() == ESP_RST_SW;
    request_magic = 0;  // one shot
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    info.pending_verify = running && esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY;
    info.mode = info.pending_verify ? MFD_BOOT_MAINT_UPDATED : (requested ? MFD_BOOT_MAINT_REQUESTED : MFD_BOOT_NORMAL);
    if (info.pending_verify) {  // a hang cannot be caught by a reset-triggered rollback, so a timer ends it
        const esp_timer_create_args_t args = {.callback = deadline_fired, .name = "confirm_deadline"};
        if (esp_timer_create(&args, &deadline) == ESP_OK) esp_timer_start_once(deadline, CONFIRM_DEADLINE_US);
    }
    printf("MAINT boot mode=%d pending_verify=%d requested=%d\n", (int)info.mode, info.pending_verify, requested);
    return info;
}

// The deliberate way in: store the one-shot flag and restart into maintenance. Does not return.
void v2_maint_request_restart(void) {
    request_magic = REQUEST_MAGIC;
    printf("MAINT restart requested\n");
    fflush(stdout);
    esp_restart();
}

// ---- what v1's maintenance server calls --------------------------------------------------------------------------------
void maint_boot_cancel_deadline(void) {
    if (!deadline) return;
    esp_timer_stop(deadline);
    esp_timer_delete(deadline);
    deadline = NULL;
}

bool maint_get_password(char *out, size_t size) {  // none stored: the server makes a random one each time
    (void)out;
    (void)size;
    return false;
}

esp_err_t maint_set_password(const char *password) {
    (void)password;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t maint_request_restart(void) {
    v2_maint_request_restart();
    return ESP_FAIL;
}

// sd_card.h: no card in v2 yet.
esp_err_t sd_maint_mount(void) { return ESP_ERR_NOT_FOUND; }
void sd_maint_unmount(void) {}
bool sd_maint_info(uint64_t *total_bytes, uint64_t *free_bytes, char *name, size_t name_size) {
    (void)total_bytes;
    (void)free_bytes;
    (void)name;
    (void)name_size;
    return false;
}
