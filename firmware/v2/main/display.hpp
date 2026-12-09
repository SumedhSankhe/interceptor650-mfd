#pragma once
// v2 bench display: a text-only navigation screen on the 466x466 round AMOLED. Bring-up follows the v1 maintenance
// screen (panel.c): QSPI bus, SH8601 or CO5300 by the id the board reports, LVGL 8 with two small draw buffers and
// software rotation. Glyph names are from the Tripper Dash glyph catalog (field-verified on a Guerrilla 450 by the
// TripperDash++ author); drawing the glyph shapes is a later step.
#include <cstdint>
#include <optional>
#include "mfd/k1g.hpp"

// maintenance = true builds the amber maintenance screen instead of the navigation screen (a maintenance boot).
void display_init(bool maintenance = false);

// Plays v1's startup animation over the screen (takes the LVGL lock for its whole run, about 3 s) and reveals the screen below it
// with the ribbon hand-off. Call once, after display_init(), from a task that is not the LVGL task.
void display_play_startup();

// Shows the navigation state. link = the phone is talking to the board; fresh = a navigation record arrived in the
// last few seconds. Safe to call from any task; the text is only redrawn when it changes.
void display_show(const mfd::k1g::ActiveNav &nav, bool link, bool fresh);

// Video: the decoder converts a picture into the back buffer (RGB565, bytes swapped), then commits it; the screen
// shows it behind the turn text. Without a new picture for 3 s the screen returns to the text-only layout.
std::uint16_t *display_video_back_buffer(int width, int height);
void display_video_commit();

// Telemetry screen (reached by an upward swipe, as in v1): three pages of four tiles, Health, Riding and Tuning, as in
// v1's gen3 face (docs/research/mfd-hmi-gen3.md). A horizontal swipe pages; the page also rotates every 5 s until a
// swipe pauses it for 30 s. Drawn only while the screen is up. A value that is not known is shown as a dash, never a number.
struct ObdView {
    std::optional<float> rpm, speed_kmh, oil_c, intake_c, volts, load_pct, throttle_pct, map_kpa, advance_deg, stft1_pct,
        stft2_pct;
    std::optional<std::uint64_t> ride_ms;  // from the first moment the engine was seen running since boot
    bool data_lost = true;                 // no adapter or no ECU data: the ECU chip is drawn in the alert colour
};
void display_show_obd(const ObdView &view);
