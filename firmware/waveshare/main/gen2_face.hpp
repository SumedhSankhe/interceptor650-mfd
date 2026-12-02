#pragma once
// The gen2 LVGL face (docs/research/mfd-hmi-gen2.md): Telemetry (Oil, Engine, Fuel and ignition), Hybrid,
// Navigation and Codes, in the Night and Day (paper ground) palettes. It draws what the portable logic derives
// (mfd/hmi.hpp, mfd/hmi_navigator.hpp) and owns only the navigator instance and the LVGL objects.
//
// Called from the LVGL task only (the gesture callback and the render timer): there is no locking.
#include "mfd/application.hpp"
#include "mfd/hmi_navigator.hpp"
#include <cstdint>

struct Gen2FaceOptions {
    // Names a live bench image ("OBD BENCH"). Drawn in the footer slot on every screen. Must stay valid for the call.
    const char *bench_label = nullptr;
    // The navigation data is fixture data: draw the mock-navigation label on Hybrid and Navigation while guidance is
    // shown. Diagnostic and fixture images only.
    bool mock_navigation = false;
};

// Derive the display state from `snapshot`, apply it and the monotonic time `now_ms` to the navigator (hold,
// rotation, codes appearing and disappearing), and rebuild the whole screen.
void gen2_face_render(const mfd::ApplicationSnapshot &snapshot, std::uint64_t now_ms, const Gen2FaceOptions &options);

// A swipe on the glass. Only a vertical swipe changes mode; a horizontal swipe does nothing. Returns true when the
// mode changed. The caller redraws.
bool gen2_face_swipe(mfd::hmi::SwipeDirection direction, std::uint64_t now_ms);

mfd::hmi::Mode gen2_face_mode();

// Endurance diagnostics, as dashboard_layout_conflicts() for the legacy faces: the clock, the footer label and the
// code count pill of the latest render, counted for every overlap with another object and every corner outside the
// radius-226 circle.
unsigned gen2_face_layout_conflicts();
