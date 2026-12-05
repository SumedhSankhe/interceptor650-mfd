#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Plays the startup animation once and returns (#75). Call with the LVGL lock held, after dashboard_start():
// the animation covers the face and removing it reveals the dashboard. On any failure it returns early and
// the dashboard appears as usual. Compiled only with -DMFD_STARTUP_ANIMATION=ON.
void startup_animation_play(void);

#ifdef MFD_FRAME_DUMP
// Emulator capture (MFD_FRAME_DUMP, virtual panel only): the flush callback passes each flushed area here.
void startup_frame_dump(int x1, int y1, int x2, int y2, const void *data);
#endif

#ifdef __cplusplus
}
#endif
