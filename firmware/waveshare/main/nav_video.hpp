// The map video of the TripperDash++ navigation (MFD_MAPNAV, ADR-024): RTP H.264 in on UDP port 5000, one picture out in a PSRAM
// buffer the Nav++ canvas shows. Acquisition is independent of rendering and logging: the receiver and decoder tasks only
// fill the buffer and counters; the face reads the newest picture when it draws, and the ride log reads counters.
//
// Decoding happens only while Nav++ is on screen (set_active). The RTP packets are received on every screen, so the radio load
// and the coexistence behaviour do not depend on the screen; while inactive they are counted and dropped before assembly. On
// becoming active again the receiver waits for the next keyframe (the phone sends one about every second and there is no
// way to request one), and the last decoded picture stays in the buffer, to be shown marked stale until then.
//
// A picture's content is never logged. Picture buffers are PSRAM; the decoder's working memory (about 15 KB of internal RAM and
// 0.5 MB of PSRAM) is taken once, at start(), by decoding a built-in access unit (video_warmup.h) after the radios have started.
#pragma once
#include "mfd/nav_log.hpp"
#include <cstdint>

namespace navvideo {

struct Picture {
    const std::uint16_t *pixels = nullptr;  // RGB565, bytes swapped (LV_COLOR_16_SWAP), width * height
    int width = 0, height = 0;
    std::uint32_t serial = 0;               // increases with every decoded picture; 0 = none yet
    std::uint64_t decoded_ms = 0;           // esp_timer time of the newest picture
};

// prepare(): allocates the assembly buffer and the queue and creates the decoder task, PARKED, so its stack (9 KB, pending a real-stream mark) is taken early (before the
// Wi-Fi uses internal RAM). start(): releases it to warm up (after the radios) and waits (at most 3 s). cancel(): ends the parked task (the Wi-Fi
// did not start). prepare() False: nothing was started.
bool prepare();
void cancel();
// Releases the parked decoder task, which warms up and allocates the picture buffers (PSRAM), and waits (at most 3 s) for it. Returns false
// when anything could not be started (what was allocated is freed unless the decoder task may still run; the RTP assembly objects the stat reader uses are then left allocated); the image then runs without the
// map (Nav++ shows its text states).
bool start();
// The RTP receiver task (UDP 5000, stack in internal RAM). Only after a successful start(); false (and nothing started) otherwise.
bool start_receiver();
// After a start() that gave up on the decoder warm-up: true once, when the decoder has finished late and the receiver was started now;
// ready_ms is the time since start(). Call it periodically (the K1G task does). False otherwise.
bool poll_late_start(std::uint64_t &ready_ms);

void set_active(bool on);
bool active();
// The newest picture. False when none has been decoded since boot. Call it from the LVGL task between refreshes: the buffer it returns is
// then held back from the decoder (three buffers) until the next call, so the canvas never shows a buffer being rewritten.
bool latest(Picture &out);
// When the decoder last resumed (set_active(true)), and the picture serial at that moment; both 0 before the first resume.
std::uint64_t resumed_ms();
std::uint32_t serial_at_resume();

// The video part of the NAV stat counters. With `reset_averages`, the per-interval decode and conversion times start again.
void fill_counters(mfd::navlog::NavCounters &c, bool reset_averages);
unsigned decoder_stack_hwm_bytes();
unsigned receiver_stack_hwm_bytes();
// One "NAV decoder alloc" line: what the decoder task has allocated since boot, by pool (see the wrappers in nav_video.cpp).
void log_decoder_alloc();
// Decode time by picture kind and the conversions done and skipped over the last 60 s (one line; resets the window).
void log_video_timing();

}  // namespace navvideo
