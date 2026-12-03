#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Plays the startup animation once and returns (#75). Call with the LVGL lock held, after dashboard_start():
// the animation covers the face and removing it reveals the dashboard. On any failure it returns early and
// the dashboard appears as usual. Compiled only with -DMFD_STARTUP_ANIMATION=ON.
void startup_animation_play(void);

#ifdef __cplusplus
}
#endif
