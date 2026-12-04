#pragma once
// The gen2 LVGL face (docs/research/mfd-hmi-gen2.md): Telemetry (Oil, Engine, Fuel and ignition), Hybrid,
// Navigation and Codes, in the Night and Day (paper ground) palettes. It draws what the portable logic derives
// (mfd/hmi.hpp, mfd/hmi_navigator.hpp) and owns only the navigator instance and the LVGL objects.
//
// Called from the LVGL task only (the gesture callback and the render timer): there is no locking.
#include "mfd/application.hpp"
#include "mfd/hmi_navigator.hpp"
#include <cstdint>
#include <string>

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

// Draw one gen2 screen without the gen2 navigator: the gen3 face (gen3_face.hpp) uses it for Hybrid, Navigation and
// Codes until gen3 draws them. `mode` only decides whether the code count pill shows (hidden in Codes).
void gen2_face_render_screen(const mfd::ApplicationSnapshot &snapshot, mfd::hmi::Screen screen, mfd::hmi::Mode mode,
                             const Gen2FaceOptions &options);

// Endurance diagnostics, as dashboard_layout_conflicts() for the legacy faces: the clock, the footer label and the
// code count pill of the latest render, counted for every overlap with another object and every corner outside the
// radius-226 circle.
unsigned gen2_face_layout_conflicts();

// The clock text every screen shows (RE app time without trusted time, in `live`), and whether the day palette applies.
// Shared with the gen3 face so both faces show the same time and theme.
std::string gen2_face_clock_text(const mfd::ApplicationSnapshot &snapshot);
bool gen2_face_is_day(const mfd::ApplicationSnapshot &snapshot);
