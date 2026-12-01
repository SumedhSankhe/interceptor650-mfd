// Display-buffer study instrumentation (#34); see flush_trace.c. Only built with MFD_FLUSH_TRACE.
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void flush_trace_buffers(const void *b1, const void *b2, size_t bytes);
// src: pointer LVGL passed to flush_cb; tx: pointer handed to esp_lcd (differs with a bounce buffer).
void flush_trace_begin(const void *src, const void *tx, size_t bytes);  // before esp_lcd_panel_draw_bitmap
void flush_trace_queued(void);                           // after esp_lcd_panel_draw_bitmap returns
void flush_trace_done(void);                             // in the color-transfer-done callback
void flush_trace_report(void);                           // once per completed LVGL refresh

#ifdef __cplusplus
}
#endif
