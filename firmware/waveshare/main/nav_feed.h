// Glue between the TripperDash++ navigation source (nav_wifi.hpp, nav_video.hpp) and the gen3 face (MFD_MAPNAV). C header: panel.c
// starts the navigation, the dashboard calls the feed. LVGL task only for the feed functions; nothing here draws.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Called once from app_main after the startup animation (the animation's internal RAM is free again) and after the Bluetooth host is up:
// the decoder task parked, the access point and K1G listener (with the RSA key), the decoder warm-up, the RTP receiver, in that order,
// each step logged with internal and DMA RAM ("NAV start step="). The sequence runs in its own task (core 1, priority 1). This call returns
// at once ("NAV start step=handoff"), so app_main ends and its 12 KB stack is freed while the Wi-Fi starts (memory pass Build B).
//
// `late_start` (may be NULL) starts the tasks that come after the navigation (IMU sampler and log, health log). Returns true when the
// navigation side takes it over: exactly once, either a short-lived task (4 KB) runs it after the sequence, once the start task's 8 KB
// stack and the main task's stack are freed ("NAV start late_start by=nav"), or a 15 s timer starts it while the sequence still runs
// ("NAV start step=wait_timeout", then "late_start by=timeout"). Returns false when the start task could not be created: the caller runs it.
bool nav_start_links(void (*late_start)(void));

// Before each render: the adapted navigation state for Nav and Hybrid (extras), the rider clock's phone time, the Nav++ state and
// the newest picture, and the decoder gate (decode only while Nav++ is the mode on screen).
void nav_feed_render(uint64_t now_ms);
// Every 100 ms: the decoder gate and the newest picture; true when the face needs a full render (the Nav++ state changed).
bool nav_feed_tick(uint64_t now_ms);

#ifdef __cplusplus
}
#endif
