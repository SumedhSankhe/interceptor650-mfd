// v2 maintenance mode, boot side. The maintenance server and page are v1's own (firmware/waveshare/main/maint_server.c and
// maint_page.html, compiled unchanged); this file supplies what that server expects from v1's boot side and its SD card,
// in the smallest form v2 can afford.
//
// What differs from v1, and why:
//  - No NVS in normal running. Opening it costs about 24 KB of internal RAM, which v2 cannot spare, and v2 keeps no boot counters. The
//    only way into maintenance is therefore (a) the deliberate long press on the telemetry screen, which sets a flag in
//    RTC memory and restarts, and (b) a freshly installed or rolled-back image (state pending verify), as in v1.
//  - The access point password is v1's stored one when there is one (read in the maintenance boot only), else a random one.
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
#include "nvs.h"
#include "../../waveshare/main/sd_log.h"
#include "nvs_flash.h"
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
    // As v1 does: PENDING_VERIFY is set by a rollback bootloader; NEW is the same fresh image under one without it.
    info.pending_verify = running && esp_ota_get_state_partition(running, &state) == ESP_OK &&
                          (state == ESP_OTA_IMG_PENDING_VERIFY || state == ESP_OTA_IMG_NEW);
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
    sd_log_flush(1500);  // the lines before the restart reach the card, as in v1's maint_boot.c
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

// The access point password v1 stores (NVS namespace "mfd_maint", key "pass"), so both images share it. NVS is opened here, in a
// maintenance boot only, where no radio links or decoder run and internal RAM is plentiful; normal v2 never opens it. It is
// never erased: if it cannot be opened as it is, the server makes a random password and the screen shows it.
#define NS "mfd_maint"
static bool nvs_ready, nvs_tried;

static bool open_nvs(void) {
    if (!nvs_tried) {
        nvs_tried = true;
        nvs_ready = nvs_flash_init() == ESP_OK;
    }
    return nvs_ready;
}

bool maint_get_password(char *out, size_t size) {
    if (!open_nvs()) return false;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t n = size;
    const bool ok = nvs_get_str(h, "pass", out, &n) == ESP_OK && mfd_ap_password_valid(out);
    nvs_close(h);
    return ok;
}

esp_err_t maint_set_password(const char *password) {
    if (!open_nvs()) return ESP_FAIL;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    if (!password || !password[0]) {
        err = nvs_erase_key(h, "pass");
    } else if (!mfd_ap_password_valid(password)) {
        err = ESP_ERR_INVALID_ARG;
    } else {
        err = nvs_set_str(h, "pass", password);
    }
    if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t maint_request_restart(void) {
    v2_maint_request_restart();
    return ESP_FAIL;
}
