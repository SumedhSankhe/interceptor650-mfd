// Wi-Fi maintenance mode, boot side (issue #116). See maint_boot.h.
#include "maint_boot.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#ifdef MFD_SD_LOG
#include "sd_log.h"
#endif

#define NS "mfd_maint"
static const char *TAG = "maint";
static bool nvs_ok;

static bool get_u8(const char *key, uint8_t *out) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK)
        return false;
    const bool ok = nvs_get_u8(h, key, out) == ESP_OK;
    nvs_close(h);
    return ok;
}

static esp_err_t set_u8(const char *key, uint8_t value) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    err = nvs_set_u8(h, key, value);
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static mfd_boot_counts get_counts(void) {
    uint8_t t = 0, c = 0, p = 0;
    get_u8("unh_total", &t);
    get_u8("unh_crash", &c);
    get_u8("unh_power", &p);
    const mfd_boot_counts counts = {t, c, p};
    return counts;
}

static esp_err_t set_counts(mfd_boot_counts counts) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    err = nvs_set_u8(h, "unh_total", (uint8_t)counts.total);
    if (err == ESP_OK) err = nvs_set_u8(h, "unh_crash", (uint8_t)counts.crash);
    if (err == ESP_OK) err = nvs_set_u8(h, "unh_power", (uint8_t)counts.power);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

// Why this boot started, as the portable decision sees it (mfd/maintenance.h).
static mfd_reset_class reset_class(esp_reset_reason_t r) {
    switch (r) {
    case ESP_RST_POWERON:
    case ESP_RST_BROWNOUT:
        return MFD_RESET_POWER_ON;
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
        return MFD_RESET_CRASH;
    default:
        return MFD_RESET_OTHER; // software restart, USB or external reset, deep sleep
    }
}

// Normal boots only: the application has run long enough, so this boot counts as healthy.
static void healthy_timer(void *arg) {
    (void)arg;
    if (nvs_ok && set_counts(mfd_boot_counts_cleared()) == ESP_OK)
        printf("MAINT healthy=1 uptime_ms=%d counts=0\n", (int)MFD_MAINT_HEALTHY_MS);
}

// A freshly installed image that has not confirmed itself within MFD_MAINT_CONFIRM_MS is reset. The bootloader then
// sees the image still pending verification and returns to the previous slot (rollback). This also covers a hang
// that never resets by itself. Armed before anything else can fail; cancelled by maint_confirm() in maint_server.c.
static esp_timer_handle_t confirm_timer;
static void confirm_expired(void *arg) {
    (void)arg;
    printf("MAINT confirm-deadline-expired=1 action=restart-for-rollback\n");
    fflush(stdout);
    esp_restart();
}

void maint_boot_cancel_deadline(void) {
    if (confirm_timer) {
        esp_timer_stop(confirm_timer);
        esp_timer_delete(confirm_timer);
        confirm_timer = NULL;
    }
}

static bool image_pending_verify(void) {
    esp_ota_img_states_t state;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running || esp_ota_get_state_partition(running, &state) != ESP_OK)
        return false; // the factory slot, or no OTA data: nothing to confirm
    // PENDING_VERIFY: set by the rollback bootloader. NEW: the same image under a bootloader without rollback.
    return state == ESP_OTA_IMG_PENDING_VERIFY || state == ESP_OTA_IMG_NEW;
}

maint_boot_info maint_boot_early(void) {
    maint_boot_info info = {MFD_BOOT_NORMAL, false};
    info.pending_verify = image_pending_verify();
    if (info.pending_verify) {
        const esp_timer_create_args_t args = {.callback = confirm_expired, .name = "maint_confirm"};
        if (esp_timer_create(&args, &confirm_timer) == ESP_OK)
            esp_timer_start_once(confirm_timer, (uint64_t)MFD_MAINT_CONFIRM_MS * 1000);
    }
#if defined(MFD_MAINT_TEST_FAULT) && MFD_MAINT_TEST_FAULT == 1
    // Test image (never distribute): fails before it can confirm itself.
    printf("MAINT test-fault=crash-before-confirm\n");
    fflush(stdout);
    abort();
#elif defined(MFD_MAINT_TEST_FAULT) && MFD_MAINT_TEST_FAULT == 2
    printf("MAINT test-fault=hang-before-confirm\n");
    fflush(stdout);
    for (;;)
        vTaskDelay(pdMS_TO_TICKS(1000));
#endif
    // Never erase NVS automatically: it holds the phone bond. Without it the flags cannot be kept, so boot normally.
    const esp_err_t err = nvs_flash_init();
    nvs_ok = err == ESP_OK;
    uint8_t request = 0;
    mfd_boot_counts counts = {0, 0, 0};
    if (nvs_ok) {
        get_u8("req", &request);
        counts = get_counts();
    } else {
        printf("MAINT nvs=%s flags-unavailable=1\n", esp_err_to_name(err));
    }
    // A slot reselected by boot_switch.c on the way back from the scanner was confirmed before the visit; it starts pending
    // verification only because esp_ota_set_boot_partition() marks every selected slot so. Confirm it directly and boot
    // normally: no access point, no maintenance boot. The flag counts only for the slot that was remembered, and is cleared
    // either way, so a later real update can never be mistaken for a reselect. The unhealthy-boot counts stay the safety net.
    uint8_t reselect = 0, ret_slot = 0;
    if (nvs_ok) {
        get_u8("reselect", &reselect);
        get_u8("ret_slot", &ret_slot);
        if (reselect) set_u8("reselect", 0);
    }
    if (reselect && info.pending_verify) {
        const esp_partition_t *now = esp_ota_get_running_partition();
        const unsigned here = now && now->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 1   ? 1u
                              : now && now->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 2 ? 2u
                                                                                              : 0u;
        if (here != 0 && here == ret_slot) {
            const esp_err_t ok = esp_ota_mark_app_valid_cancel_rollback();
            maint_boot_cancel_deadline();
            printf("MAINT reselected slot=%s confirmed-directly=%s\n", now->label, esp_err_to_name(ok));
            if (ok == ESP_OK) info.pending_verify = false;
        }
    }
    const mfd_boot_input input = {request != 0, info.pending_verify, counts};
    info.mode = mfd_boot_decide(&input);
    const esp_partition_t *running = esp_ota_get_running_partition();
    const mfd_reset_class why = reset_class(esp_reset_reason());
    printf("MAINT boot=%s slot=%s request=%u unhealthy_boots=%u crash=%u power=%u reset_class=%s pending_verify=%d\n",
           mfd_boot_name(info.mode), running ? running->label : "?", request, (unsigned)counts.total,
           (unsigned)counts.crash, (unsigned)counts.power,
           why == MFD_RESET_POWER_ON ? "power-on" : why == MFD_RESET_CRASH ? "crash" : "other", info.pending_verify);
    if (info.mode == MFD_BOOT_NORMAL) {
        if (nvs_ok)
            set_counts(mfd_boot_counts_on_normal_start(counts, why));
        const esp_timer_create_args_t args = {.callback = healthy_timer, .name = "maint_healthy"};
        esp_timer_handle_t timer;
        if (esp_timer_create(&args, &timer) == ESP_OK)
            esp_timer_start_once(timer, (uint64_t)MFD_MAINT_HEALTHY_MS * 1000);
#if defined(MFD_MAINT_TEST_FAULT) && MFD_MAINT_TEST_FAULT == 3
        // Test image: the maintenance mode works, the normal mode crashes at once (counted as unhealthy boots).
        printf("MAINT test-fault=crash-in-normal-boot\n");
        fflush(stdout);
        abort();
#endif
    } else if (nvs_ok) {
        set_u8("req", 0);
        set_counts(mfd_boot_counts_cleared());
    }
    return info;
}

esp_err_t maint_request_restart(void) {
    if (!nvs_ok)
        return ESP_ERR_INVALID_STATE;
    const esp_err_t err = set_u8("req", 1);
    printf("MAINT request=%s restart=%d\n", esp_err_to_name(err), err == ESP_OK);
    if (err != ESP_OK)
        return err;
    fflush(stdout);
#ifdef MFD_SD_LOG
    sd_log_flush(1500); // the decision line and this one reach the card before the restart (no log had them, 2026-12-06)
#endif
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
    return ESP_OK;
}

esp_err_t maint_set_password(const char *password) {
    if (!nvs_ok)
        return ESP_ERR_INVALID_STATE;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    if (!password || !*password)
        err = nvs_erase_key(h, "pass");
    else if (!mfd_ap_password_valid(password))
        err = ESP_ERR_INVALID_ARG;
    else
        err = nvs_set_str(h, "pass", password);
    if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND)
        err = nvs_commit(h);
    nvs_close(h);
    return err;
}

// The stored password (maint_server.c), or false when none is set.
bool maint_get_password(char *out, size_t size) {
    nvs_handle_t h;
    if (!nvs_ok || nvs_open(NS, NVS_READONLY, &h) != ESP_OK)
        return false;
    size_t n = size;
    const bool ok = nvs_get_str(h, "pass", out, &n) == ESP_OK && mfd_ap_password_valid(out);
    nvs_close(h);
    return ok;
}
