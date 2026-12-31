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
// Calls `each` for every plain file of a folder ("LOGS"), with its size from the folder entry itself. stat() per file searches the folder
// from its start every time, which took 11 s for 629 logs. False if the folder cannot be read.
bool sd_maint_list(const char *folder, void (*each)(void *context, const char *name, uint32_t bytes), void *context);
bool sd_maint_info(uint64_t *total_bytes, uint64_t *free_bytes, char *name, size_t name_size);

#ifdef __cplusplus
}
#endif
