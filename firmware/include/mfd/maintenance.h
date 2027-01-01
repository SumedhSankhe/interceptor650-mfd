#pragma once
// Wi-Fi maintenance mode decisions (issue #116): when the board may enter it, which boot to run, where a firmware
// update goes, whether an uploaded image is acceptable, and the small text rules of the web page. Everything here is
// a pure function: no I/O, no allocation, no ESP-IDF types, so the host tests (firmware/test/maintenance_test.cpp)
// run the same code the board runs. C and C++.
//
// The design is in docs/verification/radio/wifi-maintenance.md. In short: maintenance mode is a separate boot of the same
// image (a flag in NVS), in which NimBLE is never started and Wi-Fi comes up as a WPA2 access point.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------------------------------------------
// 1. Entry gesture gate (issue #116, owner decisions 2026-12-05). A long press in the centre of the Speed and RPM
//    screen. Two paths, by the real state of the OBD adapter link:
//      adapter linked now:      speed is a fresh, valid zero AND throttle position (PID 0111) is fresh, valid and at
//                               or below a closed-throttle threshold AND RPM is fresh and valid (no RPM limit: the
//                               idle is raised by opening the throttle, so the throttle, not the RPM, says "idle");
//      adapter never linked     allowed after MFD_MAINT_NO_ADAPTER_WAIT_MS since power-on and a longer press
//      since power-on:          (a bench, or a dead adapter: no speed, RPM or throttle is needed);
//      linked, values unknown:  refused. "Unknown" (missing, stale, error, unsupported) is not zero.
//      linked earlier, now lost: refused.
//    "Fresh" must hold for the whole press, not only at its end: the caller samples the readings while the finger is
//    down and passes data_ok_throughout = false if any sample was stale, missing, or failed the value checks.
//    The constants marked PLACEHOLDER are not measured values; they are to be set from logged data.
// ---------------------------------------------------------------------------------------------------------------
#define MFD_MAINT_HOLD_MS 3000u                 // minimum hold of the long press with the adapter linked
#define MFD_MAINT_NO_ADAPTER_HOLD_MS 8000u      // PLACEHOLDER: the longer hold of the no-adapter path
#define MFD_MAINT_NO_ADAPTER_WAIT_MS 60000u     // PLACEHOLDER: time since power-on before the no-adapter path opens
// Closed throttle reads 15.7 % (raw 0x28) or 16.1 % (raw 0x29) on 0111, 16.5 % (0x2A) rarely. Decoded as the firmware
// does (round(raw * 1000 / 255) / 10, mfd::obd::decode): 0x28 15.7, 0x29 16.1, 0x2A 16.5, 0x2B 16.9, 0x2C 17.3.
// Owner decisions, 2026-12-06: 20 % first; the owner's bike test overturned it (with the engine held up to 2200 RPM the
// gate never said "Close the throttle"); 17.0 % was tried next (build v0.1.0-49-g086297702c63) and is superseded by
// the owner's choice of 16.5 %, which admits raw 0x28 to 0x2A and refuses 0x2B and above. The value is compared with
// "<=" against the decoded number, and 16.5 is exact in binary, so 0x2A is inside. No RPM limit (the throttle, not
// the RPM, says "idle"). host test closed_throttle_limit_is_16_5_percent pins the 0x2A/0x2B boundary.
#define MFD_MAINT_CLOSED_THROTTLE_MAX_PCT 16.5
#define MFD_MAINT_FEEDBACK_MS 700u    // a press held this long in the centre is a real attempt: the counter shows, and a
                                      // release before the hold is met is answered on the panel (see release_feedback)
#define MFD_MAINT_CENTRE_RADIUS_PX 90 // the press must start and stay within this radius of the panel centre

typedef struct {
    bool fresh_valid; // the reading exists, is numeric, valid and not stale (the caller derives this)
    double value;     // meaningful only when fresh_valid
} mfd_maint_signal;

typedef struct {
    bool speed_rpm_screen_shown; // the Speed and RPM mode is on screen
    bool in_centre;              // the press is inside the centre circle
    uint32_t held_ms;
    bool adapter_linked_now;     // the adapter connection is up (the real link state, not telemetry)
    bool adapter_ever_linked;    // a connection to the adapter has been made at any time since power-on
    uint64_t uptime_ms;          // since power-on
    mfd_maint_signal speed_kmh;
    mfd_maint_signal rpm;
    mfd_maint_signal throttle_pct;
    bool data_ok_throughout;     // every sample during the press passed mfd_maint_data_check (linked path only)
} mfd_maint_entry_input;

typedef enum {
    MFD_MAINT_ENTRY_ALLOWED = 0,
    MFD_MAINT_ENTRY_WRONG_SCREEN,
    MFD_MAINT_ENTRY_OFF_CENTRE,
    MFD_MAINT_ENTRY_HOLD_TOO_SHORT,
    MFD_MAINT_ENTRY_SPEED_UNKNOWN,
    MFD_MAINT_ENTRY_RPM_UNKNOWN,
    MFD_MAINT_ENTRY_THROTTLE_UNKNOWN,
    MFD_MAINT_ENTRY_SPEED_NOT_ZERO,
    MFD_MAINT_ENTRY_THROTTLE_OPEN,
    MFD_MAINT_ENTRY_DATA_LOST_DURING_PRESS,
    MFD_MAINT_ENTRY_ADAPTER_LOST,    // linked earlier in this power cycle, now gone
    MFD_MAINT_ENTRY_NO_ADAPTER_WAIT, // never linked, but power-on was too recent
} mfd_maint_entry_result;

static inline const char *mfd_maint_entry_name(mfd_maint_entry_result r) {
    switch (r) {
    case MFD_MAINT_ENTRY_ALLOWED: return "allowed";
    case MFD_MAINT_ENTRY_WRONG_SCREEN: return "wrong-screen";
    case MFD_MAINT_ENTRY_OFF_CENTRE: return "off-centre";
    case MFD_MAINT_ENTRY_HOLD_TOO_SHORT: return "hold-too-short";
    case MFD_MAINT_ENTRY_SPEED_UNKNOWN: return "speed-unknown";
    case MFD_MAINT_ENTRY_RPM_UNKNOWN: return "rpm-unknown";
    case MFD_MAINT_ENTRY_THROTTLE_UNKNOWN: return "throttle-unknown";
    case MFD_MAINT_ENTRY_SPEED_NOT_ZERO: return "speed-not-zero";
    case MFD_MAINT_ENTRY_THROTTLE_OPEN: return "throttle-open";
    case MFD_MAINT_ENTRY_DATA_LOST_DURING_PRESS: return "data-lost-during-press";
    case MFD_MAINT_ENTRY_ADAPTER_LOST: return "adapter-lost";
    case MFD_MAINT_ENTRY_NO_ADAPTER_WAIT: return "no-adapter-wait";
    }
    return "?";
}

// What the panel says about a refused press, in plain words (at most 32 characters, so it fits the overlay).
static inline const char *mfd_maint_entry_text(mfd_maint_entry_result r) {
    switch (r) {
    case MFD_MAINT_ENTRY_ALLOWED: return "Starting maintenance";
    case MFD_MAINT_ENTRY_WRONG_SCREEN: return "Use the Speed and RPM screen";
    case MFD_MAINT_ENTRY_OFF_CENTRE: return "Press the centre";
    case MFD_MAINT_ENTRY_HOLD_TOO_SHORT: return "Hold longer";
    case MFD_MAINT_ENTRY_SPEED_UNKNOWN: return "No speed reading";
    case MFD_MAINT_ENTRY_RPM_UNKNOWN: return "No RPM reading";
    case MFD_MAINT_ENTRY_THROTTLE_UNKNOWN: return "No throttle reading";
    case MFD_MAINT_ENTRY_SPEED_NOT_ZERO: return "Stop the bike first";
    case MFD_MAINT_ENTRY_THROTTLE_OPEN: return "Close the throttle";
    case MFD_MAINT_ENTRY_DATA_LOST_DURING_PRESS: return "Readings dropped, try again";
    case MFD_MAINT_ENTRY_ADAPTER_LOST: return "Adapter lost, not allowed";
    case MFD_MAINT_ENTRY_NO_ADAPTER_WAIT: return "Wait after power-on";
    }
    return "Refused";
}

// The value checks of the linked path, without the hold time: used for every sample during the press and again by the
// gate. Returns MFD_MAINT_ENTRY_ALLOWED when the readings qualify.
static inline mfd_maint_entry_result mfd_maint_data_check(const mfd_maint_entry_input *in) {
    if (!in->speed_kmh.fresh_valid) return MFD_MAINT_ENTRY_SPEED_UNKNOWN;
    if (!in->throttle_pct.fresh_valid) return MFD_MAINT_ENTRY_THROTTLE_UNKNOWN;
    if (!in->rpm.fresh_valid) return MFD_MAINT_ENTRY_RPM_UNKNOWN;
    if (!(in->speed_kmh.value == 0.0)) return MFD_MAINT_ENTRY_SPEED_NOT_ZERO; // also NaN
    if (!(in->throttle_pct.value >= 0.0 && in->throttle_pct.value <= MFD_MAINT_CLOSED_THROTTLE_MAX_PCT))
        return MFD_MAINT_ENTRY_THROTTLE_OPEN; // also NaN and negative
    return MFD_MAINT_ENTRY_ALLOWED; // RPM only has to be known
}

static inline mfd_maint_entry_result mfd_maint_entry_gate(const mfd_maint_entry_input *in) {
    if (!in->speed_rpm_screen_shown) return MFD_MAINT_ENTRY_WRONG_SCREEN;
    if (!in->in_centre) return MFD_MAINT_ENTRY_OFF_CENTRE;
    if (in->adapter_linked_now) {
        if (in->held_ms < MFD_MAINT_HOLD_MS) return MFD_MAINT_ENTRY_HOLD_TOO_SHORT;
        const mfd_maint_entry_result now = mfd_maint_data_check(in);
        if (now != MFD_MAINT_ENTRY_ALLOWED) return now;
        if (!in->data_ok_throughout) return MFD_MAINT_ENTRY_DATA_LOST_DURING_PRESS;
        return MFD_MAINT_ENTRY_ALLOWED;
    }
    if (in->adapter_ever_linked) return MFD_MAINT_ENTRY_ADAPTER_LOST;
    if (in->uptime_ms < MFD_MAINT_NO_ADAPTER_WAIT_MS) return MFD_MAINT_ENTRY_NO_ADAPTER_WAIT;
    if (in->held_ms < MFD_MAINT_NO_ADAPTER_HOLD_MS) return MFD_MAINT_ENTRY_HOLD_TOO_SHORT;
    return MFD_MAINT_ENTRY_ALLOWED;
}

// What the panel says when the finger is lifted before the hold was met. A press counts as a real attempt only when it
// started and ended in the centre of the Speed and RPM screen and had reached MFD_MAINT_FEEDBACK_MS (the point where the
// counter appears); a shorter tap, an off-centre press or another screen shows nothing here. The answer is the gate's own
// (so the no-adapter wait inside the first 60 s stays "Wait after power-on", and a lost adapter stays "Adapter lost"). A
// release can never say "Starting maintenance". Returns false for no feedback.
static inline bool mfd_maint_release_feedback(const mfd_maint_entry_input *in, bool started_in_centre,
                                              mfd_maint_entry_result *out) {
    if (!started_in_centre || !in->in_centre || !in->speed_rpm_screen_shown) return false;
    if (in->held_ms < MFD_MAINT_FEEDBACK_MS) return false;
    const mfd_maint_entry_result r = mfd_maint_entry_gate(in);
    if (r == MFD_MAINT_ENTRY_ALLOWED) return false;
    *out = r;
    return true;
}

// True when (x, y) is within radius_px of the centre of a width x height panel.
static inline bool mfd_maint_in_centre(int x, int y, int width, int height, int radius_px) {
    const long dx = (long)x - width / 2, dy = (long)y - height / 2;
    return dx * dx + dy * dy <= (long)radius_px * radius_px;
}

// ---------------------------------------------------------------------------------------------------------------
// 2. Which boot to run. Inputs are persisted by the caller (NVS namespace "mfd_maint", never the Wi-Fi or BLE
//    namespaces): a one-shot request flag and counts of consecutive normal boots that did not become healthy.
//    A normal boot is healthy once the application has run MFD_MAINT_HEALTHY_MS without a reset.
//
//    Each normal boot is counted by why it started (esp_reset_reason(), mapped by the caller to mfd_reset_class):
//      power-on (also brown-out)  an ignition cycle, or the board's supply dropped
//      crash (panic or watchdog)  the previous run died
//      other (software, USB reset, external) counted only in the total
//    Three limits decide when the board goes into maintenance by itself. 0 turns a limit off. Owner's numbers
//    (2026-12-06): 3 crashes in a row, 5 short power-on boots in a row, and the total off. Five is deliberate: three
//    quick engine stalls (each a power cycle) must not enter maintenance by accident, while five deliberate power
//    cycles are the touch-free way in for an image whose display or touch is dead. With the total off, "other"
//    resets (software restart, USB or external reset) are counted but never enter maintenance by themselves.
// ---------------------------------------------------------------------------------------------------------------
#ifndef MFD_MAINT_TOTAL_LIMIT
#define MFD_MAINT_TOTAL_LIMIT 0u         // consecutive unhealthy normal boots of any kind; 0 = off (owner, 2026-12-06)
#endif
#ifndef MFD_MAINT_CRASH_LIMIT
#define MFD_MAINT_CRASH_LIMIT 3u         // consecutive boots after a panic or watchdog reset (owner, 2026-12-06)
#endif
#ifndef MFD_MAINT_POWER_CYCLE_LIMIT
#define MFD_MAINT_POWER_CYCLE_LIMIT 5u   // consecutive power-on boots that did not last (owner, 2026-12-06)
#endif
#define MFD_MAINT_FAIL_LIMIT MFD_MAINT_TOTAL_LIMIT
#define MFD_MAINT_HEALTHY_MS 30000u      // normal uptime after which the boot counts as healthy
#define MFD_MAINT_IDLE_EXIT_MS 180000u   // no page activity for this long: restart into normal operation (the
                                         // engine idles for the whole session and the mode cannot see the bike)
#define MFD_MAINT_CONFIRM_MS 90000u      // an image that has not confirmed itself by then is reset (rollback)

typedef enum {
    MFD_BOOT_NORMAL = 0,
    MFD_BOOT_MAINT_REQUESTED,    // console command or the gated long press
    MFD_BOOT_MAINT_UPDATED,      // the image was just installed by an upload and is pending verification
    MFD_BOOT_MAINT_FAILED_BOOTS, // too many normal boots in a row did not become healthy (total or crash limit)
    MFD_BOOT_MAINT_POWER_CYCLES  // too many short power-on boots in a row (the deliberate touch-free entry)
} mfd_boot_mode;

typedef enum { MFD_RESET_POWER_ON = 0, MFD_RESET_CRASH, MFD_RESET_OTHER } mfd_reset_class;

typedef struct {
    uint32_t total, crash, power; // consecutive unhealthy normal boots, this boot excluded
} mfd_boot_counts;

typedef struct {
    bool request;        // the one-shot flag
    bool pending_verify; // the running image is an OTA image that has not been confirmed yet
    mfd_boot_counts counts;
} mfd_boot_input;

static inline bool mfd_limit_hit(uint32_t count, uint32_t limit) { return limit != 0u && count >= limit; }

static inline mfd_boot_mode mfd_boot_decide(const mfd_boot_input *in) {
    if (in->pending_verify) return MFD_BOOT_MAINT_UPDATED;
    if (in->request) return MFD_BOOT_MAINT_REQUESTED;
    if (mfd_limit_hit(in->counts.power, MFD_MAINT_POWER_CYCLE_LIMIT)) return MFD_BOOT_MAINT_POWER_CYCLES;
    if (mfd_limit_hit(in->counts.crash, MFD_MAINT_CRASH_LIMIT)) return MFD_BOOT_MAINT_FAILED_BOOTS;
    if (mfd_limit_hit(in->counts.total, MFD_MAINT_TOTAL_LIMIT)) return MFD_BOOT_MAINT_FAILED_BOOTS;
    return MFD_BOOT_NORMAL;
}

static inline const char *mfd_boot_name(mfd_boot_mode m) {
    switch (m) {
    case MFD_BOOT_NORMAL: return "normal";
    case MFD_BOOT_MAINT_REQUESTED: return "maintenance-requested";
    case MFD_BOOT_MAINT_UPDATED: return "maintenance-update-confirm";
    case MFD_BOOT_MAINT_FAILED_BOOTS: return "maintenance-failed-boots";
    case MFD_BOOT_MAINT_POWER_CYCLES: return "maintenance-power-cycles";
    }
    return "?";
}

static inline uint32_t mfd_sat_inc(uint32_t v) { return v < 255u ? v + 1u : 255u; }

// The counts to store before a normal boot continues (this boot has not proved itself yet), saturating.
static inline mfd_boot_counts mfd_boot_counts_on_normal_start(mfd_boot_counts c, mfd_reset_class why) {
    c.total = mfd_sat_inc(c.total);
    if (why == MFD_RESET_CRASH) c.crash = mfd_sat_inc(c.crash);
    else if (why == MFD_RESET_POWER_ON) c.power = mfd_sat_inc(c.power);
    return c;
}
// Entering any maintenance boot, and a healthy normal boot, clear the counts: leaving maintenance retries the normal image.
static inline mfd_boot_counts mfd_boot_counts_cleared(void) {
    mfd_boot_counts c = {0u, 0u, 0u};
    return c;
}
// Compatibility with the first prototype's single counter.
static inline uint32_t mfd_boot_counter_on_normal_start(uint32_t unhealthy_boots) { return mfd_sat_inc(unhealthy_boots); }
static inline uint32_t mfd_boot_counter_on_maintenance_start(void) { return 0u; }
static inline bool mfd_boot_is_healthy(uint32_t uptime_ms) { return uptime_ms >= MFD_MAINT_HEALTHY_MS; }

// Maintenance exit: an explicit action on the page, or no activity for the idle period. Times in ms, same clock.
static inline bool mfd_maint_should_exit(bool exit_requested, uint64_t now_ms, uint64_t last_activity_ms) {
    if (exit_requested) return true;
    return now_ms >= last_activity_ms && now_ms - last_activity_ms >= MFD_MAINT_IDLE_EXIT_MS;
}

// ---------------------------------------------------------------------------------------------------------------
// 3. Slot plan (partitions.csv). factory = the USB-flashed recovery image, never written by an update.
//    ota_0 = the #130 scanner (local), never written by an update. ota_1 and ota_2 alternate as update targets:
//    an update always writes the one that is not running, so the running (known-good) image is never overwritten.
// ---------------------------------------------------------------------------------------------------------------
typedef enum { MFD_SLOT_FACTORY = 0, MFD_SLOT_OTA0, MFD_SLOT_OTA1, MFD_SLOT_OTA2 } mfd_slot;

static inline mfd_slot mfd_update_target(mfd_slot running) {
    return running == MFD_SLOT_OTA1 ? MFD_SLOT_OTA2 : MFD_SLOT_OTA1;
}
static inline const char *mfd_slot_name(mfd_slot s) {
    switch (s) {
    case MFD_SLOT_FACTORY: return "factory";
    case MFD_SLOT_OTA0: return "ota_0";
    case MFD_SLOT_OTA1: return "ota_1";
    case MFD_SLOT_OTA2: return "ota_2";
    }
    return "?";
}

// Where `live` goes when the scanner (ota_0, #130) hands back. Before switching to the scanner the running update slot is
// remembered (NVS "ret_slot": 0 none, 1 ota_1, 2 ota_2); on the way back that slot is selected again if it still holds a
// confirmed image, and the factory image only if not. (The factory image of a sealed unit is the old USB-flashed
// firmware, so it must not be the default return.)
static inline mfd_slot mfd_return_slot(unsigned stored, bool ota1_confirmed, bool ota2_confirmed) {
    if (stored == 1u && ota1_confirmed) return MFD_SLOT_OTA1;
    if (stored == 2u && ota2_confirmed) return MFD_SLOT_OTA2;
    return MFD_SLOT_FACTORY;
}
static inline unsigned mfd_slot_to_stored(mfd_slot running) {
    return running == MFD_SLOT_OTA1 ? 1u : running == MFD_SLOT_OTA2 ? 2u : 0u;
}

// ---------------------------------------------------------------------------------------------------------------
// 4. Upload validation. The first bytes of the body are checked as an ESP-IDF application image header before
//    anything is written; the whole-image SHA-256 is compared after the last byte (the page sends the digest it
//    computed from the release SHA256SUMS or the file).
// ---------------------------------------------------------------------------------------------------------------
#define MFD_IMAGE_MIN_BYTES 65536u    // smaller than any real image
#define MFD_IMAGE_HEADER_BYTES 24u
#define MFD_IMAGE_MAGIC 0xE9u
#define MFD_IMAGE_CHIP_ESP32S3 0x0009u
#define MFD_IMAGE_MAX_SEGMENTS 16u

typedef enum {
    MFD_UPLOAD_OK = 0,
    MFD_UPLOAD_UNKNOWN_SIZE, // no usable Content-Length
    MFD_UPLOAD_TOO_SMALL,
    MFD_UPLOAD_TOO_LARGE,
    MFD_UPLOAD_SHORT_HEADER,
    MFD_UPLOAD_BAD_MAGIC,
    MFD_UPLOAD_BAD_CHIP,
    MFD_UPLOAD_BAD_SEGMENTS,
    MFD_UPLOAD_BAD_DIGEST_FORMAT,
    MFD_UPLOAD_DIGEST_MISMATCH,
} mfd_upload_result;

static inline const char *mfd_upload_name(mfd_upload_result r) {
    switch (r) {
    case MFD_UPLOAD_OK: return "ok";
    case MFD_UPLOAD_UNKNOWN_SIZE: return "unknown-size";
    case MFD_UPLOAD_TOO_SMALL: return "too-small";
    case MFD_UPLOAD_TOO_LARGE: return "too-large";
    case MFD_UPLOAD_SHORT_HEADER: return "short-header";
    case MFD_UPLOAD_BAD_MAGIC: return "bad-magic";
    case MFD_UPLOAD_BAD_CHIP: return "wrong-chip";
    case MFD_UPLOAD_BAD_SEGMENTS: return "bad-segment-count";
    case MFD_UPLOAD_BAD_DIGEST_FORMAT: return "bad-digest-format";
    case MFD_UPLOAD_DIGEST_MISMATCH: return "digest-mismatch";
    }
    return "?";
}

// Size checks that need no body bytes. content_length < 0 means unknown.
static inline mfd_upload_result mfd_upload_check_size(long long content_length, size_t slot_bytes) {
    if (content_length < 0) return MFD_UPLOAD_UNKNOWN_SIZE;
    if (content_length < (long long)MFD_IMAGE_MIN_BYTES) return MFD_UPLOAD_TOO_SMALL;
    if ((unsigned long long)content_length > (unsigned long long)slot_bytes) return MFD_UPLOAD_TOO_LARGE;
    return MFD_UPLOAD_OK;
}

// The first MFD_IMAGE_HEADER_BYTES bytes of the body (esp_image_header_t, little-endian).
static inline mfd_upload_result mfd_upload_check_header(const uint8_t *data, size_t len) {
    if (len < MFD_IMAGE_HEADER_BYTES) return MFD_UPLOAD_SHORT_HEADER;
    if (data[0] != MFD_IMAGE_MAGIC) return MFD_UPLOAD_BAD_MAGIC;
    if (data[1] == 0 || data[1] > MFD_IMAGE_MAX_SEGMENTS) return MFD_UPLOAD_BAD_SEGMENTS;
    const unsigned chip = (unsigned)data[12] | ((unsigned)data[13] << 8);
    if (chip != MFD_IMAGE_CHIP_ESP32S3) return MFD_UPLOAD_BAD_CHIP;
    return MFD_UPLOAD_OK;
}

// A SHA-256 as 64 hexadecimal characters (either case).
static inline bool mfd_hex64_valid(const char *s) {
    if (!s) return false;
    for (int i = 0; i < 64; ++i) {
        const char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return s[64] == '\0';
}

// Compares a computed digest (32 bytes) with the expected 64-character hex string.
static inline mfd_upload_result mfd_upload_check_digest(const uint8_t digest[32], const char *expected_hex) {
    if (!mfd_hex64_valid(expected_hex)) return MFD_UPLOAD_BAD_DIGEST_FORMAT;
    for (int i = 0; i < 32; ++i) {
        const char hi = expected_hex[2 * i], lo = expected_hex[2 * i + 1];
        const int h = hi <= '9' ? hi - '0' : (hi | 0x20) - 'a' + 10;
        const int l = lo <= '9' ? lo - '0' : (lo | 0x20) - 'a' + 10;
        if (digest[i] != (uint8_t)(h * 16 + l)) return MFD_UPLOAD_DIGEST_MISMATCH;
    }
    return MFD_UPLOAD_OK;
}

// ---------------------------------------------------------------------------------------------------------------
// 4b. Requests that come from a web page the client has open elsewhere. The access point leaves the client's own internet
//     route alone, so a page on any site can aim a request at the board's address. A state-changing request must carry a
//     custom header (a browser will not send one across sites without a preflight, which the board never answers), and a
//     request whose Host header is not the board's own address is refused (DNS rebinding).
// ---------------------------------------------------------------------------------------------------------------
#define MFD_MAINT_ACTION_HEADER "X-Mfd-Action"
#define MFD_MAINT_ACTION_VALUE "maintenance"

static inline bool mfd_str_eq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static inline bool mfd_action_header_ok(const char *value) { return mfd_str_eq(value, MFD_MAINT_ACTION_VALUE); }

// host is the request's Host header; ip is the board's address as text ("192.168.4.1"). Accepts "ip" and "ip:80" only.
static inline bool mfd_host_header_ok(const char *host, const char *ip) {
    if (!host || !ip || !*ip) return false;
    while (*ip && *host == *ip) { ++host; ++ip; }
    if (*ip) return false;
    return *host == '\0' || (host[0] == ':' && host[1] == '8' && host[2] == '0' && host[3] == '\0');
}

// ---------------------------------------------------------------------------------------------------------------
// 5. Page rules: log file names, byte ranges, the access point password.
// ---------------------------------------------------------------------------------------------------------------

// LOGnnnnn.TXT as the ride logger writes them (sd_log.c): 3 letters, up to 5 digits then ".TXT", or a legacy short
// form. Only upper-case letters, digits and one dot, no path separators, so a name can never leave /sdcard/LOGS.
static inline bool mfd_log_name_valid(const char *name) {
    if (!name) return false;
    size_t n = 0;
    while (name[n]) ++n;
    if (n < 5 || n > 12) return false;
    if (name[0] != 'L' || name[1] != 'O' || name[2] != 'G') return false;
    int dots = 0;
    for (size_t i = 0; i < n; ++i) {
        const char c = name[i];
        if (c == '.') ++dots;
        else if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z'))) return false;
    }
    return dots <= 1;
}

// A saved crash dump (/sdcard/COREDUMP, coredump_save.cpp): "CD", 5 digits, then ".BIN" (the dump) or ".TXT" (its summary).
static inline bool mfd_crash_name_valid(const char *name) {
    if (!name || name[0] != 'C' || name[1] != 'D') return false;
    for (int i = 2; i < 7; ++i)
        if (name[i] < '0' || name[i] > '9') return false;
    return mfd_str_eq(name + 7, ".BIN") || mfd_str_eq(name + 7, ".TXT");
}

// A picture file of the Pictures screen (/sdcard/PICS, docs/research/pictures-screen.md): 1 to 8 of A-Z 0-9, then ".565". No
// separators, so a name can never leave the folder.
#define MFD_PICTURE_SIDE 466u
#define MFD_PICTURE_BYTES (MFD_PICTURE_SIDE * MFD_PICTURE_SIDE * 2u)
#define MFD_PICTURES_MAX 64u // the screen lists no more than this
static inline bool mfd_picture_name_valid(const char *name) {
    if (!name) return false;
    size_t n = 0;
    while ((name[n] >= '0' && name[n] <= '9') || (name[n] >= 'A' && name[n] <= 'Z')) ++n;
    return n >= 1 && n <= 8 && name[n] == '.' && name[n + 1] == '5' && name[n + 2] == '6' && name[n + 3] == '5' && name[n + 4] == '\0';
}

// "bytes=a-b", "bytes=a-" or "bytes=-n" (one range only) against a file of `size` bytes. On success returns true and
// sets [*first, *last] inclusive, last < size. false: unsupported or unsatisfiable (the caller answers 416 or sends
// the whole file for a header it does not understand).
static inline bool mfd_parse_range(const char *header, uint64_t size, uint64_t *first, uint64_t *last) {
    if (!header || size == 0) return false;
    const char prefix[] = "bytes=";
    for (size_t i = 0; i < sizeof(prefix) - 1; ++i)
        if (header[i] != prefix[i]) return false;
    const char *p = header + sizeof(prefix) - 1;
    uint64_t a = 0, b = 0;
    bool has_a = false, has_b = false;
    while (*p >= '0' && *p <= '9') {
        if (a > (UINT64_MAX - 9) / 10) return false;
        a = a * 10 + (uint64_t)(*p++ - '0');
        has_a = true;
    }
    if (*p++ != '-') return false;
    while (*p >= '0' && *p <= '9') {
        if (b > (UINT64_MAX - 9) / 10) return false;
        b = b * 10 + (uint64_t)(*p++ - '0');
        has_b = true;
    }
    if (*p != '\0') return false; // a second range, spaces or junk
    if (!has_a && !has_b) return false;
    if (!has_a) { // suffix: the last b bytes
        if (b == 0) return false;
        *first = b >= size ? 0 : size - b;
        *last = size - 1;
        return true;
    }
    if (a >= size) return false;
    if (!has_b || b >= size) b = size - 1;
    if (b < a) return false;
    *first = a;
    *last = b;
    return true;
}

// Access point password: WPA2-PSK passphrase, 8 to 63 printable ASCII characters.
static inline bool mfd_ap_password_valid(const char *s) {
    if (!s) return false;
    size_t n = 0;
    for (; s[n]; ++n)
        if ((unsigned char)s[n] < 0x20 || (unsigned char)s[n] > 0x7e) return false;
    return n >= 8 && n <= 63;
}

// A generated password character from one random byte, from an alphabet without look-alike characters
// (no 0/O, 1/l/I). 32 symbols, so a byte maps without bias (256 / 32).
static inline char mfd_ap_password_char(uint8_t random_byte) {
    static const char alphabet[32 + 1] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    return alphabet[random_byte & 31u];
}

// ---- Wi-Fi join QR code ---------------------------------------------------------------------------------------------------
// The text a phone camera reads as "join this network": "WIFI:T:WPA;S:<ssid>;P:<password>;;" (the format Android and iOS both
// read). The characters the format reserves (backslash, semicolon, comma, colon, double quote) are escaped with a backslash. The
// generated password alphabet never contains one; a password set over USB (maint pass) may. Returns the length written, or 0
// (with an empty buffer) when an argument is missing or the text does not fit in `size` bytes including the terminator.
static inline size_t mfd_qr_put(char *out, size_t size, size_t n, const char *s, bool escape) {
    for (; *s; ++s) {
        const bool special = escape && (*s == '\\' || *s == ';' || *s == ',' || *s == ':' || *s == '"');
        if (n + (special ? 2u : 1u) + 1u > size) return (size_t)-1;
        if (special) out[n++] = '\\';
        out[n++] = *s;
    }
    return n;
}

static inline size_t mfd_wifi_qr_payload(const char *ssid, const char *password, char *out, size_t size) {
    if (!out || size == 0) return 0;
    out[0] = '\0';
    if (!ssid || !password) return 0;
    size_t n = 0;
    n = mfd_qr_put(out, size, n, "WIFI:T:WPA;S:", false);
    if (n != (size_t)-1) n = mfd_qr_put(out, size, n, ssid, true);
    if (n != (size_t)-1) n = mfd_qr_put(out, size, n, ";P:", false);
    if (n != (size_t)-1) n = mfd_qr_put(out, size, n, password, true);
    if (n != (size_t)-1) n = mfd_qr_put(out, size, n, ";;", false);
    if (n == (size_t)-1) {
        out[0] = '\0';
        return 0;
    }
    out[n] = '\0';
    return n;
}

#ifdef __cplusplus
}
#endif
