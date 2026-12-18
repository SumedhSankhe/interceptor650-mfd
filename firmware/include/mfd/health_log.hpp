#pragma once
// Board health log lines (issue #151, logging only). Portable: no ESP-IDF, no I/O, no allocation.
//
// Two line kinds, both written to the console and so to the SD ride log (the log text starts after the logger's
// "+SSSSS.mmm " stamp and the ESP-IDF "I (ms) health: " prefix):
//
//   health reset_reason=<enum> reset_name=<NAME> boot_id=<8 hex digits>   once per boot
//   health uptime_ms=<n> int_free=<B> int_min=<B> int_big=<B> psram_free=<B> psram_min=<B> psram_big=<B>
//          chip_temp_c=<C.t> sd=<on|off|-> sd_werr=<n> sd_wslow_ms=<n> sd_free_kb=<n>
//          obd=<up|down|-> obd_disc=<n> obd_rssi=<dBm> phone=<up|down|-> phone_disc=<n> phone_rssi=<dBm>
//          (one physical line, fields in this order)
//
// A value that could not be read is printed as "-", never as 0. Units: bytes (B), milliseconds (ms), kibibytes (kb),
// degrees Celsius of the CHIP (not the air), dBm. *_min is the lifetime minimum since boot; sd_wslow_ms is the slowest
// card write since the previous line; *_disc counts disconnects since boot; an RSSI is printed only while the link is up.
// boot_id is one 32-bit esp_random() word drawn once per boot, printed as 8 lower-case hex digits. It is an identifier that
// pairs the files of one boot (the text log and any sidecar such as LOGnnnnn.IMU, ADR-019); it is not secret and not unique
// by construction (a repeat is possible, about 1 in 4.3 billion per pair of boots, computed).
// The values are measurements of the board's own state. No threshold or limit is defined here or anywhere else.
#include <cstddef>
#include <cstdint>
#include <optional>

namespace mfd::health {

// How often the periodic line is written. 10 s: about 360 lines (roughly 90 KB, see health_log_test.cpp) per ride hour,
// fine enough to see a link drop or a heap step in the context of the ride, and slow enough that the sampling work
// (two heap walks, two RSSI queries, a few loads) stays far below one percent of a core. Not derived from a measurement of
// the board; the owner may change it after the bench run (docs/verification/board/health-log.md).
inline constexpr std::uint32_t kIntervalMs = 10000;

// Longest line the formatter can produce, terminator excluded (every field at its widest).
inline constexpr std::size_t kMaxLine = 384;

enum class LinkState : std::uint8_t { Unknown, Down, Up };
enum class CardState : std::uint8_t { Unknown, Off, On };

struct Link {
    LinkState state = LinkState::Unknown;
    std::optional<std::uint32_t> disconnects; // since boot
    std::optional<int> rssi_dbm;              // only meaningful (and only printed) while the link is up
};

struct Heap {
    std::optional<std::uint32_t> free_bytes, min_free_bytes, largest_block_bytes;
};

struct Card {
    CardState state = CardState::Unknown;
    std::optional<std::uint32_t> write_errors;     // cumulative since boot
    std::optional<std::uint32_t> slowest_write_ms; // since the previous line
    std::optional<std::uint32_t> free_kb;
};

struct Sample {
    std::optional<std::uint64_t> uptime_ms;
    Heap internal, psram;
    std::optional<int> chip_temp_decic; // chip temperature in tenths of a degree Celsius
    Card sd;
    Link obd, phone;
};

namespace detail {
// Bounded appender. No printf: the line is built from strings and decimal numbers only, so no format string can be
// wrong and the compiler's format-truncation analysis has nothing to flag. Output never passes cap - 1 bytes and is
// always NUL-terminated.
struct Out {
    char *buf;
    std::size_t cap, len = 0;
    void ch(char c) {
        if (len + 1 < cap)
            buf[len++] = c;
        buf[len] = '\0';
    }
    void str(const char *text) {
        for (; *text; ++text)
            ch(*text);
    }
    void u64(std::uint64_t v) {
        char digits[20];
        int n = 0;
        do {
            digits[n++] = static_cast<char>('0' + v % 10);
            v /= 10;
        } while (v);
        while (n)
            ch(digits[--n]);
    }
    void i32(int v) {
        if (v < 0) {
            ch('-');
            u64(static_cast<std::uint64_t>(-(static_cast<std::int64_t>(v))));
        } else {
            u64(static_cast<std::uint64_t>(v));
        }
    }
    void key(const char *name) { // " name="
        ch(' ');
        str(name);
        ch('=');
    }
    void dash() { ch('-'); }
    void hex32(std::uint32_t v) { // exactly 8 lower-case hex digits
        for (int shift = 28; shift >= 0; shift -= 4)
            ch("0123456789abcdef"[(v >> shift) & 0xF]);
    }
    void u32(const char *name, const std::optional<std::uint32_t> &v) {
        key(name);
        if (v)
            u64(*v);
        else
            dash();
    }
};
} // namespace detail

inline const char *link_word(LinkState s) {
    return s == LinkState::Up ? "up" : s == LinkState::Down ? "down" : "-";
}

inline const char *card_word(CardState s) {
    return s == CardState::On ? "on" : s == CardState::Off ? "off" : "-";
}

// esp_reset_reason_t of ESP-IDF 5.5 (components/esp_hw_support/include/esp_system.h). board_health.cpp static-asserts
// these numbers against the SDK header, so a renumbering fails the build instead of mislabelling a reset.
inline const char *reset_reason_name(int reason) {
    switch (reason) {
    case 0: return "UNKNOWN";
    case 1: return "POWERON";
    case 2: return "EXT";
    case 3: return "SW";
    case 4: return "PANIC";
    case 5: return "INT_WDT";
    case 6: return "TASK_WDT";
    case 7: return "WDT";
    case 8: return "DEEPSLEEP";
    case 9: return "BROWNOUT";
    case 10: return "SDIO";
    case 11: return "USB";
    case 12: return "JTAG";
    case 13: return "EFUSE";
    case 14: return "PWR_GLITCH";
    case 15: return "CPU_LOCKUP";
    default: return "UNRECOGNISED";
    }
}

// Returns the length written (always NUL-terminated when cap > 0).
inline std::size_t format_reset_line(char *buf, std::size_t cap, int reason, std::uint32_t boot_id) {
    if (cap == 0)
        return 0;
    detail::Out o{buf, cap};
    o.str("health");
    o.key("reset_reason");
    o.i32(reason);
    o.key("reset_name");
    o.str(reset_reason_name(reason));
    o.key("boot_id");
    o.hex32(boot_id);
    return o.len;
}

inline std::size_t format_line(char *buf, std::size_t cap, const Sample &s) {
    if (cap == 0)
        return 0;
    detail::Out o{buf, cap};
    o.str("health");
    o.key("uptime_ms");
    if (s.uptime_ms)
        o.u64(*s.uptime_ms);
    else
        o.dash();
    o.u32("int_free", s.internal.free_bytes);
    o.u32("int_min", s.internal.min_free_bytes);
    o.u32("int_big", s.internal.largest_block_bytes);
    o.u32("psram_free", s.psram.free_bytes);
    o.u32("psram_min", s.psram.min_free_bytes);
    o.u32("psram_big", s.psram.largest_block_bytes);
    o.key("chip_temp_c");
    if (s.chip_temp_decic) {
        const int t = *s.chip_temp_decic;
        const std::int64_t a = t < 0 ? -static_cast<std::int64_t>(t) : t;
        if (t < 0)
            o.ch('-');
        o.u64(static_cast<std::uint64_t>(a / 10));
        o.ch('.');
        o.u64(static_cast<std::uint64_t>(a % 10));
    } else {
        o.dash();
    }
    o.key("sd");
    o.str(card_word(s.sd.state));
    o.u32("sd_werr", s.sd.write_errors);
    o.u32("sd_wslow_ms", s.sd.slowest_write_ms);
    o.u32("sd_free_kb", s.sd.free_kb);
    const struct {
        const char *name, *disc, *rssi;
        const Link &link;
    } links[] = {{"obd", "obd_disc", "obd_rssi", s.obd}, {"phone", "phone_disc", "phone_rssi", s.phone}};
    for (const auto &l : links) {
        o.key(l.name);
        o.str(link_word(l.link.state));
        o.u32(l.disc, l.link.disconnects);
        o.key(l.rssi);
        if (l.link.state == LinkState::Up && l.link.rssi_dbm)
            o.i32(*l.link.rssi_dbm);
        else
            o.dash();
    }
    return o.len;
}

} // namespace mfd::health
