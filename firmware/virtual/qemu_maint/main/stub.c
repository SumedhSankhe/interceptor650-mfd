// Stand-in for the maintenance server's part of the boot flow, for Espressif QEMU. See ../CMakeLists.txt.
#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "boot_switch.h"
#include "maint_boot.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *ota_state(const esp_partition_t *p) {
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(p, &st) != ESP_OK) return "no-ota-state";
    switch (st) {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending-verify";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    default: return "undefined";
    }
}

static void report(const char *tag) {
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_partition_t *boot = esp_ota_get_boot_partition();
    printf("STUB %s running=%s boot=%s state=%s version=%.31s\n", tag, run->label, boot->label, ota_state(run),
           esp_app_get_description()->version);
    const char *labels[] = {"ota_0", "ota_1", "ota_2"};
    for (int i = 0; i < 3; ++i) {
        const esp_partition_t *p =
            esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, labels[i]);
        if (p) printf("STUB slot %s state=%s\n", labels[i], ota_state(p));
    }
}

static mfd_slot slot_of(const esp_partition_t *p) {
    if (p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0) return MFD_SLOT_OTA0;
    if (p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) return MFD_SLOT_OTA1;
    if (p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 2) return MFD_SLOT_OTA2;
    return MFD_SLOT_FACTORY;
}

// The /update handler's sequence (maint_server.c), reading the image from the `stage` partition instead of a socket.
static bool install_from_stage(const char *stage_label) {
    const esp_partition_t *stage = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, stage_label);
#ifdef STUB_TARGET_OTA0 // as boot_switch.c does for `scanner`: the image goes to ota_0 and that slot is selected
    const mfd_slot want = MFD_SLOT_OTA0;
    const esp_partition_t *target = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
#else
    const mfd_slot want = mfd_update_target(slot_of(esp_ota_get_running_partition()));
    const esp_partition_t *target = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP,
        want == MFD_SLOT_OTA1 ? ESP_PARTITION_SUBTYPE_APP_OTA_1 : (esp_partition_subtype_t)(ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 2),
        NULL);
#endif
    static uint8_t buf[4096];
    if (!stage || !target || esp_partition_read(stage, 0, buf, MFD_IMAGE_HEADER_BYTES) != ESP_OK) return false;
    const mfd_upload_result hdr = mfd_upload_check_header(buf, MFD_IMAGE_HEADER_BYTES);
    printf("STUB install target=%s header=%s\n", mfd_slot_name(want), mfd_upload_name(hdr));
    if (hdr != MFD_UPLOAD_OK) return false;
    size_t len = 0;
    esp_ota_handle_t h;
    if (esp_ota_begin(target, OTA_SIZE_UNKNOWN, &h) != ESP_OK) return false;
    for (size_t off = 0; off < stage->size; off += sizeof(buf)) {
        if (esp_partition_read(stage, off, buf, sizeof(buf)) != ESP_OK) break;
        static const uint8_t erased[8] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
        if (off > 0 && memcmp(buf, erased, 8) == 0) break; // erased flash: the end of the staged file
        if (esp_ota_write(h, buf, sizeof(buf)) != ESP_OK) {
            esp_ota_abort(h);
            return false;
        }
        len += sizeof(buf);
    }
    const esp_err_t end = esp_ota_end(h); // the image's own checksum and hash, as on the board
    printf("STUB install end=%s bytes_written=%u\n", esp_err_to_name(end), (unsigned)len);
    if (end != ESP_OK) return false;
    const esp_err_t set = esp_ota_set_boot_partition(target);
    printf("STUB install set_boot=%s\n", esp_err_to_name(set));
    return set == ESP_OK;
}

#ifdef STUB_SCANNER
// The scanner image (#130) has no maintenance layer: it never calls maint_boot_early. STUB_SCANNER=1 plays the scanner as it
// was (it never confirms itself); STUB_SCANNER=2 plays it with the fix (esp_ota_mark_app_valid_cancel_rollback at start).
// It restarts every 3 s, to show what the bootloader makes of the slot at each reset.
void app_main(void) {
    const esp_partition_t *run = esp_ota_get_running_partition();
    printf("SCANNER mode=%d running=%s state=%s\n", STUB_SCANNER, run->label, ota_state(run));
#if STUB_SCANNER == 2 || STUB_SCANNER == 3
    printf("SCANNER confirm=%s\n", esp_err_to_name(esp_ota_mark_app_valid_cancel_rollback()));
#endif
    vTaskDelay(pdMS_TO_TICKS(3000));
#if STUB_SCANNER == 3 // the scanner types `live`: the real boot_switch.c decides where to go
    nvs_flash_init();
    printf("SCANNER boot_switch(live)=%s\n", esp_err_to_name(boot_switch("live")));
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
#endif
    printf("SCANNER restart\n");
    fflush(stdout);
    esp_restart();
}
#else
void app_main(void) {
    const maint_boot_info info = maint_boot_early();
    report(mfd_boot_name(info.mode));
    nvs_handle_t h;
    uint8_t phase = 0;
    if (nvs_open("stub", NVS_READWRITE, &h) == ESP_OK) nvs_get_u8(h, "phase", &phase);
    if (info.mode == MFD_BOOT_NORMAL && esp_ota_get_running_partition()->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY &&
        phase == 0) {
        // First boot of the factory image: install the staged image, as the page's upload would, then restart.
        nvs_set_u8(h, "phase", 1);
        nvs_commit(h);
        if (install_from_stage("stage")) {
            printf("STUB restarting into the installed image\n");
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }
        printf("STUB install failed\n");
    }
    if (info.mode != MFD_BOOT_NORMAL) {
        // Pretend maintenance mode: the access point and page would come up here. Confirm, stay a while, then exit.
        vTaskDelay(pdMS_TO_TICKS(3000));
        if (info.pending_verify) {
            const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
            maint_boot_cancel_deadline();
            printf("STUB confirmed=%s\n", esp_err_to_name(err));
            report("after-confirm");
        }
        printf("STUB maintenance exit restart=1\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    }
#ifdef STUB_SWITCHER // the installed image types `scanner` once, from its update slot
    if (esp_ota_get_running_partition()->subtype != ESP_PARTITION_SUBTYPE_APP_FACTORY && phase == 1) {
        nvs_set_u8(h, "phase", 2);
        nvs_commit(h);
        vTaskDelay(pdMS_TO_TICKS(3000));
        printf("STUB boot_switch(scanner)=%s\n", esp_err_to_name(boot_switch("scanner")));
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    if (esp_ota_get_running_partition()->subtype != ESP_PARTITION_SUBTYPE_APP_FACTORY && phase == 2) {
        // Back from the scanner: this slot's recorded state is whatever the scanner left. Now install an update that crashes.
        nvs_set_u8(h, "phase", 3);
        nvs_commit(h);
        report("back-from-scanner");
        if (install_from_stage("stage2")) {
            printf("STUB restarting into the crashing update\n");
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }
        printf("STUB install of the crashing update failed\n");
    }
    if (esp_ota_get_running_partition()->subtype != ESP_PARTITION_SUBTYPE_APP_FACTORY && phase == 3) {
        report("after-crashing-update");
        printf("STUB final running=%s\n", esp_ota_get_running_partition()->label);
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }
#endif
    for (int s = 1; s <= 40; ++s) { // a normal boot: the healthy timer clears the counter at 30 s
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (s == 35) report("normal-35s");
    }
    printf("STUB normal run complete\n");
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}
#endif
