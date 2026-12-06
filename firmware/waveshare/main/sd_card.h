// microSD card on the Waveshare board (development logging). See sd_card.c.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define SD_MOUNT_POINT "/sdcard"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t sd_command(const char *argument);  // "status" | "probe" | "format" (console task; work runs in its own task)
bool sd_mount_for_log(void);                 // mount without formatting and keep it mounted (sd_log.c)

// Maintenance mode only (maint_server.c). Mounts without formatting; the ride logger is not running there.
esp_err_t sd_maint_mount(void);
void sd_maint_unmount(void);
bool sd_maint_info(uint64_t *total_bytes, uint64_t *free_bytes, char *name, size_t name_size);

#ifdef __cplusplus
}
#endif
