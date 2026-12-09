// LVGL's custom allocator (CONFIG_LV_MEM_CUSTOM=y) takes object memory from PSRAM and falls back to internal RAM when PSRAM
// cannot satisfy a request, as v1's MFD_LVGL_PSRAM does (firmware/waveshare/main/lvgl_psram.c). Internal RAM is short once
// Wi-Fi, Bluetooth, the decoder and the display are all running. The draw buffers are allocated by display.cpp and stay internal.
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif
void *mfd_lvgl_malloc(size_t size);
void *mfd_lvgl_realloc(void *ptr, size_t size);
void mfd_lvgl_free(void *ptr);
#ifdef __cplusplus
}
#endif
