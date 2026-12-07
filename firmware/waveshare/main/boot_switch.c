// Boot slot switch between `live` and the scanner image (ota_0). See boot_switch.h.
//
// The scanner (#130) is entered from `live` and left with `live`. With update slots (#116) `live` may be running from
// ota_1 or ota_2 rather than factory, so before switching to the scanner the running update slot is remembered in NVS
// (namespace "mfd_maint", never the phone bond), and `live` selects that slot again if it still holds a confirmed image,
// and the factory image only if not (mfd_return_slot, host-tested). Reselecting marks the slot pending verification, so it
// is confirmed directly at its start (the "reselect" flag, maint_boot_early(): no maintenance boot, no Wi-Fi).
// esp_ota_set_boot_partition() on the factory slot erases otadata; on any other slot it writes otadata.
#include "boot_switch.h"
#include <stdio.h>
#include <string.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mfd/maintenance.h"
#include "nvs.h"

#define NS "mfd_maint"

static void nvs_put(const char *key, uint8_t value) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    nvs_set_u8(h, key, value);
    nvs_commit(h);
    nvs_close(h);
}

static uint8_t nvs_get(const char *key) {
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK)
        return 0;
    if (nvs_get_u8(h, key, &v) != ESP_OK)
        v = 0;
    nvs_close(h);
    return v;
}

static const esp_partition_t *update_slot(unsigned n) { // 1 = ota_1, 2 = ota_2
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP,
                                    (esp_partition_subtype_t)(ESP_PARTITION_SUBTYPE_APP_OTA_MIN + n), NULL);
}

static bool confirmed(const esp_partition_t *p) {
    esp_ota_img_states_t st;
    return p && esp_ota_get_state_partition(p, &st) == ESP_OK && st == ESP_OTA_IMG_VALID;
}

static esp_err_t select_and_restart(const esp_partition_t *part, const char *target, bool reselect) {
    esp_app_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    if (part->subtype != ESP_PARTITION_SUBTYPE_APP_FACTORY && esp_ota_get_partition_description(part, &desc) != ESP_OK) {
        printf("BOOT switch=%s error=no-valid-image-in-slot\n", target);
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = esp_ota_set_boot_partition(part);
    printf("BOOT switch=%s slot=%s version=%.31s set=%s restart=%d\n", target, part->label, desc.version,
           esp_err_to_name(err), err == ESP_OK);
    if (err != ESP_OK)
        return err; // nothing was selected, so no flag is left behind
    if (reselect)
        nvs_put("reselect", 1); // read by maint_boot_early(), which confirms the slot directly and clears it
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
    return ESP_OK;
}

esp_err_t boot_switch(const char *target) {
    const esp_partition_t *now = esp_ota_get_running_partition();
    if (!strcmp(target, "live")) {
        // `live` typed in an image that already is a live image (factory, ota_1 or ota_2) changes nothing: erasing otadata
        // would return to the factory image and discard an installed update that is running.
        if (now && now->subtype != ESP_PARTITION_SUBTYPE_APP_OTA_0) {
            printf("BOOT switch=live already-running=1 slot=%s\n", now->label);
            return ESP_OK;
        }
        // From the scanner: back to the update slot that was running before it, if it is still confirmed.
        const unsigned stored = nvs_get("ret_slot");
        const mfd_slot want = mfd_return_slot(stored, confirmed(update_slot(1)), confirmed(update_slot(2)));
        printf("BOOT switch=live remembered=%u return=%s\n", stored, mfd_slot_name(want));
        if (want == MFD_SLOT_OTA1 || want == MFD_SLOT_OTA2)
            return select_and_restart(update_slot(want == MFD_SLOT_OTA1 ? 1 : 2), "live", true);
        const esp_partition_t *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
        if (!factory) {
            printf("BOOT switch=live error=no-slot\n");
            return ESP_ERR_NOT_FOUND;
        }
        return select_and_restart(factory, "live", false);
    }
    if (!strcmp(target, "scanner")) {
        const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
        if (!part) {
            printf("BOOT switch=scanner error=no-slot hint=flash-the-partition-table-of-docs/research/did-scanner.md\n");
            return ESP_ERR_NOT_FOUND;
        }
        if (part == now) {
            printf("BOOT switch=scanner already-running=1\n");
            return ESP_OK;
        }
        // Remember where `live` was running (an update slot, or factory), for the way back.
        mfd_slot running = MFD_SLOT_FACTORY;
        if (now && now->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 1) running = MFD_SLOT_OTA1;
        else if (now && now->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 2) running = MFD_SLOT_OTA2;
        nvs_put("ret_slot", (uint8_t)mfd_slot_to_stored(running));
        return select_and_restart(part, "scanner", false);
    }
    return ESP_ERR_INVALID_ARG;
}
