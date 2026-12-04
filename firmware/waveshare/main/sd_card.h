// microSD card on the Waveshare board (development logging). See sd_card.c.
#pragma once
#include <stdbool.h>
#include "esp_err.h"

#define SD_MOUNT_POINT "/sdcard"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t sd_command(const char *argument);  // "status" | "probe" | "format" (console task; work runs in its own task)
bool sd_mount_for_log(void);                 // mount without formatting and keep it mounted (sd_log.c)

#ifdef __cplusplus
}
#endif
