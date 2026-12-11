#pragma once
// The gen3 LVGL face (docs/research/mfd-hmi-gen3.md). It draws the Telemetry pages (Health, Riding, Tuning: four
// equal tiles each) and the Speed and RPM mode itself. Hybrid, Navigation and Codes are still drawn by the gen2 face
// (gen2_face_render_screen) until gen3 draws them. It owns the gen3 navigator, the ride timer and the voltage average.
//
// Called from the LVGL task only (the gesture callback and the render timer): there is no locking.
#include "gen2_face.hpp"
#include "mfd/application.hpp"
#include "mfd/gen3_navigator.hpp"
#include "mfd/phone_alert.hpp"
#include <cstdint>
#include <string_view>

// Feed the snapshot to the navigator, ride timer and voltage average at `now_ms`, and rebuild the whole screen.
void gen3_face_render(const mfd::ApplicationSnapshot &snapshot, std::uint64_t now_ms, const Gen2FaceOptions &options);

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

mfd::gen3::Mode gen3_face_mode();
mfd::gen3::Page gen3_face_page();

// Endurance diagnostics, as gen2_face_layout_conflicts(): text boxes of the latest gen3 render that overlap one
// another or reach outside the radius-226 circle. Screens drawn by gen2 are counted by the gen2 check.
unsigned gen3_face_layout_conflicts();
