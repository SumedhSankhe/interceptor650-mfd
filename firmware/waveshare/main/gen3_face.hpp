#pragma once
// The gen3 LVGL face (docs/research/mfd-hmi-gen3.md): Telemetry (Health, Riding, Tuning and Codes pages), Speed and RPM,
// the IMU radar, Hybrid, Navigation and the Codes mode. It owns the gen3 navigator, the ride timer and the voltage average.
//
// Called from the LVGL task only (the gesture callback and the render timer): there is no locking.
#include "mfd/application.hpp"
#include "mfd/gen3_navigator.hpp"
#include "mfd/phone_alert.hpp"
#include "mfd/radar_state.hpp"
#ifdef MFD_MAPNAV
#include "mfd/k1g_nav.hpp"
#include "mfd/map_view.hpp"
#endif
#include <cstdint>
#include <string_view>

struct Gen3FaceOptions {
    // Names a live bench image ("OBD BENCH"). Drawn in the footer slot on every screen. Must stay valid for the call.
    const char *bench_label = nullptr;
};

// Feed the snapshot to the navigator, ride timer and voltage average at `now_ms`, and rebuild the whole screen.
void gen3_face_render(const mfd::ApplicationSnapshot &snapshot, std::uint64_t now_ms, const Gen3FaceOptions &options);

// A swipe on the glass: vertical changes mode, horizontal pages Telemetry. Returns true when the mode or page changed.
bool gen3_face_swipe(mfd::gen3::SwipeDirection direction, std::uint64_t now_ms);

// Phone alerts (docs/research/phone-alerts.md): the face owns the alert model and draws it over the current mode for
// mfd::alerts::message_duration_ms. The caller (the render task) passes events in as they arrive; `sender` and `caller` are
// the cleaned printable-ASCII name (the caller may be empty). A removal of the notification on show clears the alert.
// An incoming call takes the whole screen in every mode until its notification is removed, the phone link is lost, or
// mfd::alerts::call_max_ms has passed; it beats messages (docs/research/phone-alerts.md). LVGL task only, like everything here.
// Compiled only with MFD_PHONE_ALERTS (the live-alerts variant); `live` has no alert drawing.
#ifdef MFD_PHONE_ALERTS
void gen3_face_alert_message(mfd::alerts::App app, std::string_view sender, std::uint32_t uid, std::uint64_t now_ms);
void gen3_face_alert_call(mfd::alerts::App app, std::string_view caller, std::uint32_t uid, std::uint64_t now_ms);
void gen3_face_alert_removed(std::uint32_t uid, std::uint64_t now_ms);
void gen3_face_alert_link_lost(std::uint64_t now_ms);
// The missed-call count for the badge beside the clock (docs/research/phone-alerts.md, Stage 3): set before each render. Zero
// draws no badge. The face shows min(count, 9) and "9+" above that.
void gen3_face_set_missed(unsigned count);
#endif

// The IMU radar (mfd/radar_state.hpp): give the face the latest view before each render, and call gen3_face_radar_tick() between
// renders (the board: every 100 ms) so the dot and trail move at more than the render's rate. The tick changes nothing unless the
// mode is Radar with its scene built and no phone alert on show, and returns whether it applied the view. LVGL task only.
void gen3_face_set_radar(const mfd::radar::RadarView &view);
bool gen3_face_radar_tick(std::uint64_t now_ms);

#ifdef MFD_MAPNAV
// Nav++, the phone's map video (MFD_MAPNAV, ADR-024). The board's feed (nav_feed.cpp) gives the face, before each render and each tick:
//  * the navigation extras from the K1G source, for Navigation and Hybrid (the snapshot itself reaches the face through the
//    application, Application::set_navigation_source);
//  * the Nav++ state and the newest picture (RGB565 with swapped bytes, owned by the video module: valid for about two more pictures).
// gen3_face_map_tick() points the canvas at a new picture and redraws only that area; it returns true when the state changed and a
// full render is needed. It changes nothing unless the mode is MapNav and no phone alert is on show. LVGL task only.
struct Gen3MapView {
    mfd::mapnav::MapState state = mfd::mapnav::MapState::NoPhone;
    const std::uint16_t *pixels = nullptr;
    int width = 0, height = 0;
    std::uint32_t serial = 0;  // changes with each new picture
};
void gen3_face_set_k1g(const mfd::nav::FaceExtras &extras);
void gen3_face_set_map(const Gen3MapView &view);
bool gen3_face_map_tick(std::uint64_t now_ms);
// Whether Nav++ is in the vertical cycle. True from the start in an image built with MFD_MAPNAV; the off-board render turns it off for
// the scenes that show the cycle of an image without it.
void gen3_face_enable_map(bool enabled);
// True while a phone alert (message or call) is on screen, covering the current mode. False in an image without phone alerts.
bool gen3_face_alert_on_screen(std::uint64_t now_ms);
#endif

mfd::gen3::Mode gen3_face_mode();
mfd::gen3::Page gen3_face_page();

// Endurance diagnostics: text boxes of the latest gen3 render that overlap one another or reach outside the radius-226 circle.
unsigned gen3_face_layout_conflicts();
