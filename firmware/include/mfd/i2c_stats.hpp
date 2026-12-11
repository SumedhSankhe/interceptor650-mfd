#pragma once
// Counters for the shared I2C bus (port 0: the QMI8658 IMU, the FT3168 touch controller and the PCF85063A RTC) and
// the periodic I2CSTAT log line. Portable: no ESP-IDF, no I/O, no allocation. The board side is
// firmware/waveshare/main/i2c_bus.c (MFD_IMU images); logging only, it changes no transfer, lock or timeout.
//
// The line (one physical line, fields in this order; the log text after the logger's "+SSSSS.mmm " stamp and the
// ESP-IDF "I (ms) i2c: " prefix). <d> is imu, touch, rtc in that order:
//
//   I2CSTAT <d>_n=<n> <d>_err=<n|-> <d>_tmo=<n|-> <d>_lockfail=<n> <d>_max_us=<n> <d>_wait_max_us=<n> ...
//           int_st=0x<hex|->
//
//   <d>_n           transfers issued (the lock was held and the driver call was made), since boot
//   <d>_tmo         of those, how many returned ESP_ERR_TIMEOUT ("-" where the caller cannot tell, see below)
//   <d>_err         of those, how many failed in any other way (a NACK, a bus error, an invalid state): the driver's
//                   error code is not kept, so NACK and the rest are one count ("-" where the caller cannot tell)
//   <d>_lockfail    times the bus lock was not obtained within the caller's bounded wait (no transfer was made)
//   <d>_max_us      longest single transfer in microseconds since the previous I2CSTAT line (0 if none)
//   <d>_wait_max_us longest wait for the bus lock, in microseconds, since the previous line, counted for a wait that
//                   succeeded and for one that gave up
//   int_st          the I2C port 0 interrupt status register as read at the moment of the line (hex), "-" if not read.
//                   A bit that stays set across lines points at an interrupt that was raised and not cleared.
//
// The touch controller is read by the vendor function getTouch(), which discards the driver's return code and makes one
// or two transfers per call with a 1000-tick timeout. For it, n counts getTouch calls (one or two transfers each),
// max_us is the whole call, and tmo and err are "-" (not observable) in this design.
// The sum ok = n - err - tmo is not printed; it is derived by the reader.
//
// Counters are 32-bit and wrap. All fields are relaxed atomics: a line may mix two adjacent moments, never a torn word.
// Each device has one writing task at a time (the IMU task; the LVGL task for touch; any task holding the LVGL lock for
// the RTC), and max is updated with a compare-exchange so concurrent writers cannot lose a larger value.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace mfd::i2c {

enum class Device : std::uint8_t { Imu, Touch, Rtc };
inline constexpr std::size_t kDevices = 3;
inline constexpr const char *name(Device d) { return d == Device::Imu ? "imu" : d == Device::Touch ? "touch" : "rtc"; }
// Whether the caller can tell a timeout from another failure (see the header comment; touch cannot).
inline constexpr bool outcome_observable(Device d) { return d != Device::Touch; }

enum class Outcome : std::uint8_t { Ok, Timeout, Error, Unknown };

// How often the line is logged. 5 s, like LINKSTAT: a stuck interrupt bit shows within a few lines. Not derived from a measurement.
inline constexpr std::uint32_t kIntervalMs = 5000;
// Longest line, terminator excluded (every field at its widest). Pinned by a test.
inline constexpr std::size_t kMaxLine = 460;

struct DeviceStats {
    std::atomic<std::uint32_t> n{0}, timeouts{0}, errors{0}, lock_fails{0};
    std::atomic<std::uint32_t> max_us{0}, wait_max_us{0};  // since the last take_max()

    static void raise(std::atomic<std::uint32_t> &m, std::uint32_t v) {
        std::uint32_t cur = m.load(std::memory_order_relaxed);
        while (v > cur && !m.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
        }
    }
};

struct Stats {
    DeviceStats dev[kDevices];
    DeviceStats &of(Device d) { return dev[static_cast<std::size_t>(d)]; }
    const DeviceStats &of(Device d) const { return dev[static_cast<std::size_t>(d)]; }

    // A transfer was issued after waiting wait_us for the lock and took transfer_us.
    void transfer(Device d, Outcome o, std::uint32_t transfer_us, std::uint32_t wait_us) {
        DeviceStats &s = of(d);
        s.n.fetch_add(1, std::memory_order_relaxed);
        if (o == Outcome::Timeout) s.timeouts.fetch_add(1, std::memory_order_relaxed);
        else if (o == Outcome::Error) s.errors.fetch_add(1, std::memory_order_relaxed);
        DeviceStats::raise(s.max_us, transfer_us);
        DeviceStats::raise(s.wait_max_us, wait_us);
    }
    // The lock was not obtained after wait_us; no transfer was made.
    void lock_fail(Device d, std::uint32_t wait_us) {
        DeviceStats &s = of(d);
        s.lock_fails.fetch_add(1, std::memory_order_relaxed);
        DeviceStats::raise(s.wait_max_us, wait_us);
    }
};

namespace detail {
inline void put(char *buf, std::size_t size, std::size_t &n, const char *name, const char *dev, unsigned long long v) {
    if (n + 1 >= size) return;
    const int w = std::snprintf(buf + n, size - n, " %s_%s=%llu", dev, name, v);
    if (w > 0) n += static_cast<std::size_t>(w) < size - n ? static_cast<std::size_t>(w) : size - n - 1;
}
inline void put_dash(char *buf, std::size_t size, std::size_t &n, const char *name, const char *dev) {
    if (n + 1 >= size) return;
    const int w = std::snprintf(buf + n, size - n, " %s_%s=-", dev, name);
    if (w > 0) n += static_cast<std::size_t>(w) < size - n ? static_cast<std::size_t>(w) : size - n - 1;
}
}  // namespace detail

// Writes the I2CSTAT line (no newline) and returns its length, and starts a new max window (the two max fields are read
// and reset). int_st is the register value, or a negative number if it was not read.
inline std::size_t format_i2cstat(char *buf, std::size_t size, Stats &stats, long long int_st) {
    if (size == 0) return 0;
    std::size_t n = 0;
    const int head = std::snprintf(buf, size, "I2CSTAT");
    n = head > 0 ? (static_cast<std::size_t>(head) < size ? static_cast<std::size_t>(head) : size - 1) : 0;
    for (std::size_t i = 0; i < kDevices; ++i) {
        const Device d = static_cast<Device>(i);
        DeviceStats &s = stats.dev[i];
        const char *dev = name(d);
        detail::put(buf, size, n, "n", dev, s.n.load(std::memory_order_relaxed));
        if (outcome_observable(d)) {
            detail::put(buf, size, n, "err", dev, s.errors.load(std::memory_order_relaxed));
            detail::put(buf, size, n, "tmo", dev, s.timeouts.load(std::memory_order_relaxed));
        } else {
            detail::put_dash(buf, size, n, "err", dev);
            detail::put_dash(buf, size, n, "tmo", dev);
        }
        detail::put(buf, size, n, "lockfail", dev, s.lock_fails.load(std::memory_order_relaxed));
        detail::put(buf, size, n, "max_us", dev, s.max_us.exchange(0, std::memory_order_relaxed));
        detail::put(buf, size, n, "wait_max_us", dev, s.wait_max_us.exchange(0, std::memory_order_relaxed));
    }
    if (n + 1 < size) {
        const int w = int_st >= 0 ? std::snprintf(buf + n, size - n, " int_st=0x%llx", static_cast<unsigned long long>(int_st))
                                  : std::snprintf(buf + n, size - n, " int_st=-");
        if (w > 0) n += static_cast<std::size_t>(w) < size - n ? static_cast<std::size_t>(w) : size - n - 1;
    }
    return n;
}

}  // namespace mfd::i2c
