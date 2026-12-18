#pragma once
// Phone pairing started at the board (issue #123; owner decisions 2026-12-18): a 5 s hold in the centre of the Radar
// screen, accepted only with the adapter linked, speed a fresh zero and the engine running (fresh RPM above zero). The
// board then shows its name and a 6-digit passkey for up to 60 s; the phone types it. The board keeps one phone: a
// pairing that completes in the window removes every other phone bond, and a window that fails or runs out changes
// nothing.
//
// Pure functions only (no I/O, no ESP-IDF types), so the host test (firmware/test/phone_pair_test.cpp) runs the same
// code as the board. C and C++.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MFD_PAIR_HOLD_MS 5000u      // owner, 2026-12-18
#define MFD_PAIR_FEEDBACK_MS 700u   // a hold this long is a real attempt: the counter shows (as maintenance)
#define MFD_PAIR_WINDOW_MS 60000u   // how long the passkey is shown and accepted
#define MFD_PAIR_NAME_MAX 16u       // longest board name, printable ASCII
#define MFD_PAIR_DEFAULT_NAME "I650" // owner, 2026-12-18: the bike board; the bench board stores "I650 Dev"

typedef struct {
    bool fresh_valid; // the application's own freshness: missing, stale, error or unsupported is not fresh
    double value;
} mfd_pair_signal;

typedef struct {
    bool radar_screen_shown;
    bool in_centre;          // the hold started and stayed in the centre
    uint32_t held_ms;
    bool adapter_linked_now; // the real adapter link state, not telemetry
    mfd_pair_signal speed_kmh;
    mfd_pair_signal rpm;
    bool data_ok_throughout; // no sample taken while the finger was down spoiled the hold (mfd_pair_sample_spoils)
} mfd_pair_entry_input;

typedef enum {
    MFD_PAIR_ENTRY_ALLOWED = 0,
    MFD_PAIR_ENTRY_NOT_RADAR,
    MFD_PAIR_ENTRY_NOT_CENTRE,
    MFD_PAIR_ENTRY_HOLD_SHORT,
    MFD_PAIR_ENTRY_NO_ADAPTER,
    MFD_PAIR_ENTRY_SPEED_UNKNOWN,
    MFD_PAIR_ENTRY_SPEED_NOT_ZERO,
    MFD_PAIR_ENTRY_RPM_UNKNOWN,
    MFD_PAIR_ENTRY_ENGINE_OFF,
    MFD_PAIR_ENTRY_DATA_LOST,
} mfd_pair_entry_result;

static inline const char *mfd_pair_entry_name(mfd_pair_entry_result r) {
    switch (r) {
    case MFD_PAIR_ENTRY_ALLOWED: return "allowed";
    case MFD_PAIR_ENTRY_NOT_RADAR: return "not-radar";
    case MFD_PAIR_ENTRY_NOT_CENTRE: return "not-centre";
    case MFD_PAIR_ENTRY_HOLD_SHORT: return "hold-short";
    case MFD_PAIR_ENTRY_NO_ADAPTER: return "no-adapter";
    case MFD_PAIR_ENTRY_SPEED_UNKNOWN: return "speed-unknown";
    case MFD_PAIR_ENTRY_SPEED_NOT_ZERO: return "speed-not-zero";
    case MFD_PAIR_ENTRY_RPM_UNKNOWN: return "rpm-unknown";
    case MFD_PAIR_ENTRY_ENGINE_OFF: return "engine-off";
    case MFD_PAIR_ENTRY_DATA_LOST: return "data-lost";
    }
    return "?";
}

// The rider-facing line for a verdict (ASCII, drawn in the 22 px font).
static inline const char *mfd_pair_entry_text(mfd_pair_entry_result r) {
    switch (r) {
    case MFD_PAIR_ENTRY_ALLOWED: return "Pairing";
    case MFD_PAIR_ENTRY_NOT_RADAR: return "Hold on the Radar screen";
    case MFD_PAIR_ENTRY_NOT_CENTRE: return "Hold in the centre";
    case MFD_PAIR_ENTRY_HOLD_SHORT: return "Hold longer";
    case MFD_PAIR_ENTRY_NO_ADAPTER: return "No OBD adapter link";
    case MFD_PAIR_ENTRY_SPEED_UNKNOWN: return "No speed reading";
    case MFD_PAIR_ENTRY_SPEED_NOT_ZERO: return "Stop the bike first";
    case MFD_PAIR_ENTRY_RPM_UNKNOWN: return "No RPM reading";
    case MFD_PAIR_ENTRY_ENGINE_OFF: return "Start the engine";
    case MFD_PAIR_ENTRY_DATA_LOST: return "Readings lost, try again";
    }
    return "?";
}

// One sample of the readings: the speed is a fresh zero and the RPM is fresh and above zero. "Unknown" is not zero.
static inline mfd_pair_entry_result mfd_pair_data_check(const mfd_pair_entry_input *in) {
    if (!in->adapter_linked_now) return MFD_PAIR_ENTRY_NO_ADAPTER;
    if (!in->speed_kmh.fresh_valid) return MFD_PAIR_ENTRY_SPEED_UNKNOWN;
    if (!(in->speed_kmh.value == 0.0)) return MFD_PAIR_ENTRY_SPEED_NOT_ZERO; // also NaN
    if (!in->rpm.fresh_valid) return MFD_PAIR_ENTRY_RPM_UNKNOWN;
    if (!(in->rpm.value > 0.0)) return MFD_PAIR_ENTRY_ENGINE_OFF;             // also NaN
    return MFD_PAIR_ENTRY_ALLOWED;
}

// One sample taken while the finger is down. It spoils the hold only when the adapter link is gone or a reading is
// fresh and wrong (moving, or engine stopped). A reading that is briefly stale between two polls does not: on the bench
// the adapter link polled speed about every 3.15 s against a 3 s staleness limit, so speed went stale for a moment in
// every cycle and every hold was refused (2026-12-18). The decision at the end still needs both readings fresh.
static inline bool mfd_pair_sample_spoils(const mfd_pair_entry_input *in) {
    if (!in->adapter_linked_now) return true;
    if (in->speed_kmh.fresh_valid && !(in->speed_kmh.value == 0.0)) return true;
    if (in->rpm.fresh_valid && !(in->rpm.value > 0.0)) return true;
    return false;
}

// The whole decision at the end of the hold. There is no path without the adapter (owner, 2026-12-18).
static inline mfd_pair_entry_result mfd_pair_entry_gate(const mfd_pair_entry_input *in) {
    if (!in->radar_screen_shown) return MFD_PAIR_ENTRY_NOT_RADAR;
    if (!in->in_centre) return MFD_PAIR_ENTRY_NOT_CENTRE;
    if (in->held_ms < MFD_PAIR_HOLD_MS) return MFD_PAIR_ENTRY_HOLD_SHORT;
    const mfd_pair_entry_result now = mfd_pair_data_check(in);
    if (now != MFD_PAIR_ENTRY_ALLOWED) return now;
    if (!in->data_ok_throughout) return MFD_PAIR_ENTRY_DATA_LOST;
    return MFD_PAIR_ENTRY_ALLOWED;
}

// A board name is 1 to MFD_PAIR_NAME_MAX printable ASCII characters, not starting or ending with a space.
static inline bool mfd_pair_name_valid(const char *name) {
    if (!name || !name[0] || name[0] == ' ') return false;
    size_t n = 0;
    for (; name[n]; ++n)
        if (n >= MFD_PAIR_NAME_MAX || name[n] < 0x20 || name[n] > 0x7e) return false;
    return name[n - 1] != ' ';
}

// The passkey as six digits with leading zeros, from any 32-bit random number. out needs 7 bytes.
static inline uint32_t mfd_pair_passkey_from(uint32_t random) { return random % 1000000u; }
static inline void mfd_pair_passkey_text(uint32_t passkey, char out[7]) {
    passkey %= 1000000u;
    for (int i = 5; i >= 0; --i) {
        out[i] = (char)('0' + passkey % 10u);
        passkey /= 10u;
    }
    out[6] = '\0';
}

// The pairing window as the panel shows it.
typedef enum {
    MFD_PAIR_IDLE = 0,
    MFD_PAIR_WAITING,  // window open, no phone linked yet
    MFD_PAIR_PROMPTED, // the board asked the linked phone to pair; the phone shows the passkey prompt
    MFD_PAIR_ALREADY,  // the linked phone is already paired (encrypted with a stored key)
    MFD_PAIR_PAIRED,   // a new pairing completed; other phones were forgotten
    MFD_PAIR_FAILED,   // a pairing attempt failed; the window stays open until it runs out
    MFD_PAIR_EXPIRED,  // the window ran out with no new pairing; nothing changed
} mfd_pair_state;

static inline const char *mfd_pair_state_name(mfd_pair_state s) {
    switch (s) {
    case MFD_PAIR_IDLE: return "idle";
    case MFD_PAIR_WAITING: return "waiting";
    case MFD_PAIR_PROMPTED: return "prompted";
    case MFD_PAIR_ALREADY: return "already";
    case MFD_PAIR_PAIRED: return "paired";
    case MFD_PAIR_FAILED: return "failed";
    case MFD_PAIR_EXPIRED: return "expired";
    }
    return "?";
}

// The status line under the passkey (ASCII, 22 px).
static inline const char *mfd_pair_state_text(mfd_pair_state s) {
    switch (s) {
    case MFD_PAIR_IDLE: return "";
    case MFD_PAIR_WAITING: return "Connect from the iPhone";
    case MFD_PAIR_PROMPTED: return "Enter this code on the iPhone";
    case MFD_PAIR_ALREADY: return "This iPhone is already paired";
    case MFD_PAIR_PAIRED: return "Paired";
    case MFD_PAIR_FAILED: return "Not paired, try again";
    case MFD_PAIR_EXPIRED: return "Timed out, nothing changed";
    }
    return "";
}

// Whether the passkey is still shown: only while a new pairing can still complete.
static inline bool mfd_pair_shows_passkey(mfd_pair_state s) {
    return s == MFD_PAIR_WAITING || s == MFD_PAIR_PROMPTED || s == MFD_PAIR_FAILED || s == MFD_PAIR_ALREADY;
}

// Seconds left in the window, rounded up, for the panel; 0 once it has run out.
static inline uint32_t mfd_pair_seconds_left(uint64_t opened_ms, uint64_t now_ms) {
    if (now_ms < opened_ms) return MFD_PAIR_WINDOW_MS / 1000u;
    const uint64_t used = now_ms - opened_ms;
    if (used >= MFD_PAIR_WINDOW_MS) return 0;
    return (uint32_t)((MFD_PAIR_WINDOW_MS - used + 999u) / 1000u);
}

#ifdef __cplusplus
}
#endif
