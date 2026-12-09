#pragma once
// v2 bench display: a text-only navigation screen on the 466x466 round AMOLED. Bring-up follows the v1 maintenance
// screen (panel.c): QSPI bus, SH8601 or CO5300 by the id the board reports, LVGL 8 with two small draw buffers and
// software rotation. Glyph names are from the Tripper Dash glyph catalog (field-verified on a Guerrilla 450 by the
// TripperDash++ author); drawing the glyph shapes is a later step.
#include <cstdint>
#include <optional>
#include "mfd/k1g.hpp"

void display_init();

// Shows the navigation state. link = the phone is talking to the board; fresh = a navigation record arrived in the
// last few seconds. Safe to call from any task; the text is only redrawn when it changes.
void display_show(const mfd::k1g::ActiveNav &nav, bool link, bool fresh);

// Video: the decoder converts a picture into the back buffer (RGB565, bytes swapped), then commits it; the screen
// shows it behind the turn text. Without a new picture for 3 s the screen returns to the text-only layout.
std::uint16_t *display_video_back_buffer(int width, int height);
void display_video_commit();

// OBD screen (reached by an upward swipe, as in v1). Values are shown only while that screen is up; a value that is not
// known is shown as "--", never as a number.
struct ObdView {
    std::optional<float> rpm, speed_kmh, oil_c, volts;
    const char *status = nullptr;  // short line at the bottom, for example the adapter link state
};
void display_show_obd(const ObdView &view);
