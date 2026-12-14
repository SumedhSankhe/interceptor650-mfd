// TripperDash++ navigation over Wi-Fi (MFD_MAPNAV, ADR-024): the board acts as the Royal Enfield Tripper Dash for the TripperDash++
// iPhone app. A WPA2 access point (192.168.1.1, no HTTP server, no log or SD access), the K1G control plane on UDP 2000 (the
// phone receives on 2002), and the RTP map video on UDP 5000 (nav_video.hpp). This module owns the access point, the K1G
// session and the navigation provider (mfd/k1g_nav.hpp); everything else reads it through the functions below.
//
// Only the normal boot starts it (panel.c, nav_feed.cpp: its own start task, after the Bluetooth host). The maintenance boot never does, and entering
// maintenance restarts the board, which tears the access point down.
//
// Read-only toward the phone's data and the vehicle: the board answers a public-key request, a session key and a heartbeat, and
// sends nothing else. Call, message, music and joystick records are never read, kept or logged (mfd/k1g.hpp).
#pragma once
#include "mfd/k1g_nav.hpp"
#include "mfd/nav_log.hpp"
#include <cstdint>
#include <optional>

namespace navwifi {

// The SSID the TripperDash++ app already has registered for the owner's bike (shaped like a dash's RE_XXXX_XXXXXX) and the one
// passphrase the app uses for every Tripper network (a public constant of the app, not a secret of this project).
inline constexpr char ssid[] = "RE_V2NV_000001";
inline constexpr char passphrase[] = "12345678";

// Starts the access point, generates the RSA key and starts the K1G task. Call once, after the Bluetooth host is up. False when the
// access point or the task could not be started: the dash then runs without navigation Wi-Fi.
bool start();
// One "NAV start step=<name> t_ms=<ms> int_free= int_min= int_largest=" ride-log line: the start-up order and what each step cost
// in internal RAM (BLE, then Wi-Fi and the K1G listener, then the decoder warm-up, then the other tasks).
void log_start_step(const char *step);

// The navigation provider's state at `now_ms` (esp_timer milliseconds). Before start() it is the default state (session down).
mfd::nav::NavState state(std::uint64_t now_ms);
// The phone's local time of day from the connect burst (06/06), advanced to `now_ms`; nothing before the first one.
std::optional<std::uint32_t> phone_seconds_of_day(std::uint64_t now_ms);
// The phone battery percent from the heartbeat, when one was received.
std::optional<std::uint8_t> phone_battery_percent();
// Wi-Fi stations joined to the access point now.
unsigned stations();
// The Nav++ state name (mapnav::name) for the NAV stat line; set by the render feed (nav_feed.cpp). A static string.
void note_map_state(const char *name);
// The K1G side of the NAV stat counters.
void fill_counters(mfd::navlog::NavCounters &c);
unsigned k1g_stack_hwm_bytes();

}  // namespace navwifi
