// MFD_LVGL_PSRAM (docs/verification/display/lvgl-psram.md): LVGL's custom allocator (CONFIG_LV_MEM_CUSTOM=y) takes its
// object memory from PSRAM and falls back to internal RAM when PSRAM cannot satisfy a request. Only LVGL's own
// lv_mem_alloc, lv_mem_realloc and lv_mem_free are redirected, through LV_MEM_CUSTOM_ALLOC, LV_MEM_CUSTOM_REALLOC and
// LV_MEM_CUSTOM_FREE, which firmware/waveshare/CMakeLists.txt defines. No sdkconfig value changes, and the draw buffers
// are allocated by panel.c, not by LVGL, so they stay internal.
//
// The same option adds periodic instrumentation (lvgl_psram.c): per refresh time and per second heap lines.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void *mfd_lvgl_malloc(size_t size);
void *mfd_lvgl_realloc(void *ptr, size_t size);
void mfd_lvgl_free(void *ptr);

// Instrumentation. render_started and refresh_done are called from LVGL's render_start_cb and monitor_cb (LVGL task).
void mfd_lvp_render_started(void);
void mfd_lvp_refresh_done(unsigned mode, unsigned page, uint32_t pixels);
void mfd_lvp_start(void);  // the 1 Hz heap line task

#ifdef __cplusplus
}
#endif
