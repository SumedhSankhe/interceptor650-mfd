#pragma once
// Link counters and the periodic LINKSTAT log line for the phone (Royal Enfield app, Tripper pod) link and the OBD
// adapter link. Portable: no ESP-IDF, no I/O, no allocation. The board side is firmware/waveshare/main/link_log.cpp.
//
// The line (one physical line, fields in this order; the log text after the logger's "+SSSSS.mmm " stamp and the
// ESP-IDF "I (ms) link: " prefix):
//
//   LINKSTAT phone=<down|linking|up> phone_age_ms=<n|-> phone_rx=<n> phone_bad=<n> phone_connects=<n>
//            phone_disconnects=<n> phone_last_reason=<0xH|-> obd=<down|linking|up> obd_age_ms=<n|->
//            obd_rx=<n> obd_adapter_age_ms=<n|-> obd_connects=<n> obd_disconnects=<n> obd_last_reason=<0xH|->
//
//   state     down: no link; linking: connected, not yet usable (adapter: GATT discovery); up: usable
//   *_age_ms  milliseconds since the last frame (phone: a pod frame written by the app, valid or not) or the last
//             ECU reply (obd: an OBD value the application accepted). "-" if there has been none since boot.
//             A quiet link has a growing age and state up; a dead one has state down.
//   phone_rx / phone_bad     frames received / of those, frames the pod frame check refused (CRC or length)
//   obd_rx                   OBD values the application accepted (telemetry and parameter events)
//   obd_adapter_age_ms       milliseconds since the adapter last answered anything (also "NO DATA" or an error text),
//                            so a silent ECU with a live adapter is told from a dead adapter
//   *_connects / *_disconnects  since boot (reconnects = connects - 1)
//   *_last_reason            the BLE disconnect reason of the last disconnect (BLE_HS_HCI_ERR = 0x200 + HCI reason,
//                            so 0x208 is supervision timeout and 0x213 is "remote user terminated"); "-" if none
//
// Counters are 32-bit and wrap; ages are computed from a 32-bit millisecond clock with unsigned subtraction, so they stay
// correct across the 49.7-day wrap of the clock. Writers are single tasks per field (the NimBLE host task for connects,
// disconnects and the phone's frames; the OBD supervisor for OBD values); readers may be any task. All fields are
// relaxed atomics: a line may mix values from two adjacent moments, never a torn word.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace mfd::link {

enum class State : std::uint8_t { Down, Linking, Up };

inline constexpr const char *name(State s) { return s == State::Up ? "up" : s == State::Linking ? "linking" : "down"; }

// How often the summary is logged. 5 s: a drop of the link is then visible within one line, at about 720 lines per
// ride hour. Not derived from a measurement.
inline constexpr std::uint32_t kIntervalMs = 5000;
// Longest LINKSTAT line, terminator excluded (every field at its widest). Pinned by a test.
inline constexpr std::size_t kMaxLine = 360;

struct Stats {
    std::atomic<std::uint8_t> state{static_cast<std::uint8_t>(State::Down)};
    std::atomic<std::uint32_t> connects{0}, disconnects{0};
    std::atomic<std::uint32_t> rx{0}, bad{0}, aux_rx{0};
    std::atomic<std::uint32_t> last_rx_ms{0}, last_aux_ms{0};  // valid only while rx / aux_rx != 0
    std::atomic<std::int32_t> last_reason{-1};                 // -1 = no disconnect yet

    void set_state(State s) { state.store(static_cast<std::uint8_t>(s), std::memory_order_relaxed); }
    State get_state() const { return static_cast<State>(state.load(std::memory_order_relaxed)); }
    void on_connect(State s) {
        connects.fetch_add(1, std::memory_order_relaxed);
        set_state(s);
    }
    void on_disconnect(int reason) {
        disconnects.fetch_add(1, std::memory_order_relaxed);
        if (reason >= 0) last_reason.store(reason, std::memory_order_relaxed);  // < 0: no HCI reason (host reset)
        set_state(State::Down);
    }
    // The time is stored before the count, so a reader that sees a non-zero count sees a time that belongs to it.
    void on_rx(std::uint32_t now_ms) {
        last_rx_ms.store(now_ms, std::memory_order_relaxed);
        rx.fetch_add(1, std::memory_order_relaxed);
    }
    void on_bad() { bad.fetch_add(1, std::memory_order_relaxed); }
    void on_aux(std::uint32_t now_ms) {
        last_aux_ms.store(now_ms, std::memory_order_relaxed);
        aux_rx.fetch_add(1, std::memory_order_relaxed);
    }
};

namespace detail {
// "<name>=<n>" or "<name>=-" appended at buf[n]; the cursor never passes size - 1.
inline void put(char *buf, std::size_t size, std::size_t &n, const char *fmt, const char *name, unsigned long long v) {
    if (n + 1 >= size) return;
    const int w = std::snprintf(buf + n, size - n, fmt, name, v);
    if (w > 0) n += static_cast<std::size_t>(w) < size - n ? static_cast<std::size_t>(w) : size - n - 1;
}
inline void put_text(char *buf, std::size_t size, std::size_t &n, const char *name, const char *text) {
    if (n + 1 >= size) return;
    const int w = std::snprintf(buf + n, size - n, " %s=%s", name, text);
    if (w > 0) n += static_cast<std::size_t>(w) < size - n ? static_cast<std::size_t>(w) : size - n - 1;
}
inline void put_age(char *buf, std::size_t size, std::size_t &n, const char *name, std::uint32_t count,
                    std::uint32_t last_ms, std::uint32_t now_ms) {
    if (count == 0) put_text(buf, size, n, name, "-");
    else put(buf, size, n, " %s=%llu", name, static_cast<std::uint32_t>(now_ms - last_ms));
}
inline void put_source(char *buf, std::size_t size, std::size_t &n, const char *prefix, const Stats &s,
                       std::uint32_t now_ms, bool has_bad, bool has_aux) {
    char key[40];
    auto k = [&](const char *suffix) {
        std::snprintf(key, sizeof key, "%s%s", prefix, suffix);
        return key;
    };
    put_text(buf, size, n, prefix[0] == 'p' ? "phone" : "obd", name(s.get_state()));
    put_age(buf, size, n, k("_age_ms"), s.rx.load(std::memory_order_relaxed),
            s.last_rx_ms.load(std::memory_order_relaxed), now_ms);
    put(buf, size, n, " %s=%llu", k("_rx"), s.rx.load(std::memory_order_relaxed));
    if (has_bad) put(buf, size, n, " %s=%llu", k("_bad"), s.bad.load(std::memory_order_relaxed));
    if (has_aux)
        put_age(buf, size, n, k("_adapter_age_ms"), s.aux_rx.load(std::memory_order_relaxed),
                s.last_aux_ms.load(std::memory_order_relaxed), now_ms);
    put(buf, size, n, " %s=%llu", k("_connects"), s.connects.load(std::memory_order_relaxed));
    put(buf, size, n, " %s=%llu", k("_disconnects"), s.disconnects.load(std::memory_order_relaxed));
    const std::int32_t reason = s.last_reason.load(std::memory_order_relaxed);
    if (reason < 0) {
        put_text(buf, size, n, k("_last_reason"), "-");
    } else {
        char hex[16];
        std::snprintf(hex, sizeof hex, "0x%x", static_cast<unsigned>(reason));
        put_text(buf, size, n, k("_last_reason"), hex);
    }
}
}  // namespace detail

// Writes the LINKSTAT line (no newline) and returns its length. now_ms is the same clock as the on_rx/on_aux calls.
inline std::size_t format_linkstat(char *buf, std::size_t size, const Stats &phone, const Stats &obd,
                                   std::uint32_t now_ms) {
    if (size == 0) return 0;
    buf[0] = '\0';
    std::size_t n = 0;
    const int head = std::snprintf(buf, size, "LINKSTAT");
    if (head > 0) n = static_cast<std::size_t>(head) < size ? static_cast<std::size_t>(head) : size - 1;
    detail::put_source(buf, size, n, "phone", phone, now_ms, true, false);
    detail::put_source(buf, size, n, "obd", obd, now_ms, false, true);
    return n;
}

}  // namespace mfd::link
