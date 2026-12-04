#pragma once
// The gen3 LVGL face (docs/research/mfd-hmi-gen3.md). It draws the Telemetry pages (Health, Riding, Tuning: four
// equal tiles each) and the Speed and RPM mode itself. Hybrid, Navigation and Codes are still drawn by the gen2 face
// (gen2_face_render_screen) until gen3 draws them. It owns the gen3 navigator, the ride timer and the voltage average.
//
// Called from the LVGL task only (the gesture callback and the render timer): there is no locking.
#include "gen2_face.hpp"
#include "mfd/application.hpp"
#include "mfd/gen3_navigator.hpp"
#include <cstdint>

// Feed the snapshot to the navigator, ride timer and voltage average at `now_ms`, and rebuild the whole screen.
void gen3_face_render(const mfd::ApplicationSnapshot &snapshot, std::uint64_t now_ms, const Gen2FaceOptions &options);

// A swipe on the glass: vertical changes mode, horizontal pages Telemetry. Returns true when the mode or page changed.
bool gen3_face_swipe(mfd::gen3::SwipeDirection direction, std::uint64_t now_ms);

mfd::gen3::Mode gen3_face_mode();
mfd::gen3::Page gen3_face_page();

// Endurance diagnostics, as gen2_face_layout_conflicts(): text boxes of the latest gen3 render that overlap one
// another or reach outside the radius-226 circle. Screens drawn by gen2 are counted by the gen2 check.
unsigned gen3_face_layout_conflicts();
