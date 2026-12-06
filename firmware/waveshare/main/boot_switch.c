// Boot slot switch between `live` (factory, 0x10000) and the scanner image (ota_0). See boot_switch.h.
// esp_ota_set_boot_partition() on the factory slot erases otadata, which boots the factory app; on ota_0 it writes
// otadata. NVS (the phone bond) is never touched.
#include "boot_switch.h"
#include <stdio.h>
#include <string.h>
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

esp_err_t boot_switch(const char *target) {
    esp_partition_subtype_t subtype;
    if (!strcmp(target, "live"))
        subtype = ESP_PARTITION_SUBTYPE_APP_FACTORY;
    else if (!strcmp(target, "scanner"))
        subtype = ESP_PARTITION_SUBTYPE_APP_OTA_0;
    else
        return ESP_ERR_INVALID_ARG;
    // `live` typed in an image that already is a live image (factory, ota_1 or ota_2) changes nothing: erasing otadata would
    // return to the factory image and discard an installed update that is running (#116). Only the scanner (ota_0) goes
    // back to `live`, and then to the factory image: the update slot that was selected before the scanner is not recorded.
    if (subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY) {
        const esp_partition_t *now = esp_ota_get_running_partition();
        if (now && now->subtype != ESP_PARTITION_SUBTYPE_APP_OTA_0) {
            printf("BOOT switch=live already-running=1 slot=%s\n", now->label);
            return ESP_OK;
        }
    }
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_APP, subtype, NULL);
    if (!part) {
        printf("BOOT switch=%s error=no-slot hint=flash-the-partition-table-of-docs/research/did-scanner.md\n", target);
        return ESP_ERR_NOT_FOUND;
    }
    if (part == esp_ota_get_running_partition()) {
        printf("BOOT switch=%s already-running=1\n", target);
        return ESP_OK;
    }
    esp_app_desc_t desc;
    if (esp_ota_get_partition_description(part, &desc) != ESP_OK) {
        printf("BOOT switch=%s error=no-valid-image-in-slot\n", target);
        return ESP_ERR_INVALID_STATE;
    }
    const esp_err_t err = esp_ota_set_boot_partition(part);
    printf("BOOT switch=%s slot=%s version=%.31s set=%s restart=%d\n", target, part->label, desc.version,
           esp_err_to_name(err), err == ESP_OK);
    if (err != ESP_OK)
        return err;
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
    return ESP_OK;
}
