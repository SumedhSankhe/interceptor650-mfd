// Display rotation, board side (PROTOTYPE, MFD_DISPLAY_ROTATION; firmware/include/mfd/display_rotation.hpp has the maths
// and the sign convention). panel.c copies every LVGL flush into a full logical frame in PSRAM, and when the last area of
// a refresh arrives, rotates the covered part of it into small internal DMA strips and sends them.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define MFD_ROT_STRIP_ROWS 12 // even; one strip is 466 x 12 x 2 = 11,184 B of internal DMA memory, two are used (a maintenance boot uses 4 rows)

// Allocate the PSRAM frame (466 x 466 x 2 = 434,312 B, cleared to black). False if PSRAM is short.
bool mfd_rot_init(void);
// Copy a flushed logical area (LVGL's draw buffer, tightly packed) into the frame and widen the dirty area.
void mfd_rot_store(int x1, int y1, int x2, int y2, const uint16_t *pixels);
// The physical box (inclusive, even-aligned) to send for the dirty area; false when nothing is dirty. Clears the area.
bool mfd_rot_take_box(int *x1, int *y1, int *x2, int *y2);
// Rotate physical rows y1..y2 (at most MFD_ROT_STRIP_ROWS) of columns x1..x2 into out.
void mfd_rot_render(int x1, int y1, int x2, int y2, uint16_t *out);
// A raw touch (panel frame), to the logical position it means, clamped into the frame (LVGL no longer turns it). False outside the round panel.
bool mfd_rot_touch(int tx, int ty, int *lx, int *ly);
#ifdef __cplusplus
}
#endif
