// Glue between the TripperDash++ navigation source (nav_wifi.hpp, nav_video.hpp) and the gen3 face (MFD_MAPNAV). C header: panel.c
// starts the navigation, the dashboard calls the feed. LVGL task only for the feed functions; nothing here draws.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Called once from the links task (panel.c) after the Bluetooth host is up: the access point and the K1G listener, then the decoder
// warm-up, then the RTP receiver (see nav_feed.cpp).
void nav_start_links(void);
// Waits up to timeout_ms for nav_start_links() to finish (panel.c: the other tasks start after it, so they do not allocate while the Wi-Fi,
// the RSA key and the decoder are taking their memory). Logs "NAV start step=wait_done|wait_timeout wait_ms=<ms>". True when it finished.
bool nav_wait_started(uint32_t timeout_ms);

// Before each render: the adapted navigation state for Nav and Hybrid (extras), the rider clock's phone time, the Nav++ state and
// the newest picture, and the decoder gate (decode only while Nav++ is the mode on screen).
void nav_feed_render(uint64_t now_ms);
// Every 100 ms: the decoder gate and the newest picture; true when the face needs a full render (the Nav++ state changed).
bool nav_feed_tick(uint64_t now_ms);

#ifdef __cplusplus
}
#endif
