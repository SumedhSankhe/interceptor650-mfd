#pragma once
// Phone battery logging, the portable parts (firmware/waveshare/main/phone_battery.c): decoding the Battery Level value
// the iPhone serves and formatting the log line. C and C++, header only, no I/O, no allocation. Host-tested by
// firmware/test/phone_battery_test.cpp.
//
// Measured 2026-12-12 (read-only probe, docs/verification/phone/phone-battery.md): the iPhone's Battery Service (0x180F) holds
// one characteristic, Battery Level (0x2A19), properties read + notify, one byte; it read 0x1c (28 %). Battery Level
// Status (0x2BED) is not offered, so the phone does not say whether it is charging.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MFD_PHONE_BATTERY_SVC 0x180F
#define MFD_PHONE_BATTERY_LEVEL 0x2A19

// Battery Level (Bluetooth GATT Specification Supplement): one uint8, percent, 0 to 100. Anything else (no byte, more
// than one byte, a value above 100) is refused with -1 and logged raw, never guessed.
static inline int mfd_phone_battery_pct(const uint8_t *value, size_t len) {
    if (!value || len != 1 || value[0] > 100)
        return -1;
    return value[0];
}

enum mfd_phone_battery_src { MFD_PHONE_BATTERY_READ = 0, MFD_PHONE_BATTERY_NOTIFY = 1 };

// One log line, without the newline:
//   PHONEBATT level t_us=<monotonic us> pct=<0..100|-> src=<read|notify> raw=<hex, at most 4 bytes shown>
// pct is "-" when the value was refused; raw always carries what the phone sent (truncated after 4 bytes, with a "+").
// Returns the snprintf result for the whole line (the caller's buffer is always terminated).
static inline int mfd_phone_battery_line(char *out, size_t cap, long long t_us, const uint8_t *value, size_t len,
                                         enum mfd_phone_battery_src src) {
    char pct[12] = "-";  // room for any int, though only 0..100 is written
    const int p = mfd_phone_battery_pct(value, len);
    if (p >= 0)
        snprintf(pct, sizeof(pct), "%d", p);
    char raw[2 * 4 + 2] = "";
    size_t shown = len < 4 ? len : 4;
    for (size_t i = 0; value && i < shown; ++i)
        snprintf(raw + 2 * i, sizeof(raw) - 2 * i, "%02x", value[i]);
    if (len > 4)
        raw[2 * 4] = '+', raw[2 * 4 + 1] = '\0';
    if (!len)
        raw[0] = '-', raw[1] = '\0';
    return snprintf(out, cap, "PHONEBATT level t_us=%lld pct=%s src=%s raw=%s", t_us, pct,
                    src == MFD_PHONE_BATTERY_NOTIFY ? "notify" : "read", raw);
}

#ifdef __cplusplus
}
#endif
