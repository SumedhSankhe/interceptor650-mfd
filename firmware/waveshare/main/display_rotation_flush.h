// Display rotation, board side (PROTOTYPE, MFD_DISPLAY_ROTATION; firmware/include/mfd/display_rotation.hpp has the maths
// and the sign convention). panel.c copies every LVGL flush into a full logical frame in PSRAM, and when the last area of
// a refresh arrives, rotates the covered part of it into small internal DMA strips and sends them.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define MFD_ROT_STRIP_ROWS 12 // the tile height of display_rotation.hpp: one strip is 466 x 12 x 2 = 11,184 B of internal DMA memory, two are used

// Allocate the PSRAM frame (466 x 466 x 2 = 434,312 B, cleared to black). False if PSRAM is short.
bool mfd_rot_init(void);
// The PSRAM frame as LVGL's draw buffer (MFD_DISPLAY_ROTATION_DIRECT): valid after mfd_rot_init.
uint16_t *mfd_rot_frame(void);
// Transient quality switch: while on, the rotation uses the nearest-pixel filter (about half the work), for the startup animation and
// its ribbon hand-off, whose frames move too fast to show the difference; the caller turns it off and the next full redraw is bilinear.
// Everything else the rider sees is bilinear.
void mfd_rot_set_fast(bool fast);
// An area LVGL has drawn into the frame itself (no copy): mark the physical tiles it touches dirty.
void mfd_rot_note(int x1, int y1, int x2, int y2);
// Walk the dirty tiles of the refresh, strip by strip: each call gives the next run (a box of one tile row, at most 12 rows,
// even start and odd end) and clears its tiles; false when none is left. Runs of tiles with one clean tile between are joined.
// Counters for the refresh log: runs and tiles handed out since the last call (and cleared).
void mfd_rot_stats(unsigned *runs, unsigned *tiles, unsigned *jobs_core0, unsigned *jobs_core1);
#ifdef MFD_DISPLAY_ROTATION_VERIFY
// Measurement only: a shadow of what has been sent, and a check that rotating the whole frame again gives the same picture
// (the dirty tracking missed nothing). verify_check uses scratch (one strip) and returns the number of differing pixels.
void mfd_rot_verify_sent(int x1, int y1, int x2, int y2, const uint16_t *strip);
unsigned mfd_rot_verify_check(uint16_t *scratch);
#endif
bool mfd_rot_runs_next(int *x1, int *y1, int *x2, int *y2);
// Copy a flushed logical area (LVGL's draw buffer, tightly packed) into the frame and widen the dirty area.
void mfd_rot_store(int x1, int y1, int x2, int y2, const uint16_t *pixels);
// Rotate physical rows y1..y2 (at most MFD_ROT_STRIP_ROWS) of columns x1..x2 into out.
void mfd_rot_render(int x1, int y1, int x2, int y2, uint16_t *out);
void mfd_rot_workers_start(void);
// The same, split in two row halves computed at once by this core and by a worker task on the other core (MFD_DISPLAY_ROTATION_PARALLEL).
// Returns when both halves are done. Falls back to mfd_rot_render when there is no worker.
void mfd_rot_render_par(int x1, int y1, int x2, int y2, uint16_t *out);
#if defined(MFD_PICTURES) || defined(MFD_STARTUP_TURNED)
#define MFD_ROT_COMPOSE 1
// For a screen that composes its own frames in the panel's frame (pictures.cpp). mfd_rot_picture turns a whole upright picture as the
// flush would (any task). mfd_rot_show_direct, LVGL task only and never from inside a flush, fills the panel strip by strip from
// `compose`, which is called on both cores at once, and returns when the last strip is sent. LVGL does not know what it showed:
// invalidate the screen afterwards.
typedef void (*mfd_rot_compose_fn)(void *context, int x1, int y1, int x2, int y2, uint16_t *out);
#define MFD_ROT_PICTURE_DEG (90 + MFD_DISPLAY_ROTATION_DEG) // the picture's clockwise turn in the panel's frame
void mfd_rot_picture(const uint16_t *upright, uint16_t *turned);
void mfd_rot_compose_par(mfd_rot_compose_fn compose, void *context, int x1, int y1, int x2, int y2, uint16_t *out);
void mfd_rot_show_direct(mfd_rot_compose_fn compose, void *context); // panel.c
// The same for part of the panel: a bit per 32-pixel tile (bit 0 leftmost) for each row of 12-pixel tiles.
#define MFD_ROT_TILE_ROWS 39
void mfd_rot_show_tiles(const uint16_t tiles[MFD_ROT_TILE_ROWS], mfd_rot_compose_fn compose, void *context); // panel.c
// While held, LVGL draws into the frame (mfd_rot_frame) but nothing is sent: the caller puts it on the panel. LVGL task only.
void mfd_rot_hold(bool held); // panel.c
#endif
// A raw touch (panel frame), to the logical position it means, clamped into the frame (LVGL no longer turns it). False outside the round panel.
bool mfd_rot_touch(int tx, int ty, int *lx, int *ly);
#ifdef __cplusplus
}
#endif
