#pragma once
// Compact raw IMU record (#150): the file format, its encoder and a block decoder, and the sample ring that hands
// samples from the sampling task to the writer. Portable; no file, RTOS or sensor access here.
//
// FILE (written by firmware/waveshare/main/imu_log_task.cpp as /sdcard/LOGS/LOGnnnnn.IMU, next to the boot's
// LOGnnnnn.TXT; `sd get LOGnnnnn.IMU` sends it like any log):
//   1. A text header of "key=value" lines, ending with the line "data=blocks". Everything needed to decode the
//      data is in it: format version, sensor identity as read, range and scale, output rate, register read-back. Since
//      ADR-019 it may also carry boot_id=<8 hex digits> (the id on the text log's reset-reason line) and
//      text_log=LOGnnnnn.TXT (this boot's text log), after app= and before data=blocks.
//   2. Binary blocks, back to back, all little-endian:
//        0      u8   sync, 0xA5
//        1      u8   n, the number of samples in this block (1..255; the writer uses block_samples)
//        2..3   u16  seq, the block number, from 0, wraps at 65536
//        4..7   u32  host_ms, the board's monotonic milliseconds (low 32 bits) when the first sample was read
//        8..10  u24  sensor_ts of the first sample (24-bit sensor counter, unit not stated by the vendor)
//        11..13 u24  sensor_ts of the last sample
//        14..15 i16  temperature of the first sample, 1/256 degC
//        16     u8   lost, samples dropped before this block because the writer fell behind (saturates at 255)
//        17..   n x 12 bytes: ax, ay, az, gx, gy, gz as i16 raw counts
//        end    u16  CRC-16/CCITT-FALSE over every byte of the block before it (poly 0x1021, init 0xFFFF)
// The raw counts are kept exactly; physical units are computed from the header's scale, never stored. Sizes and the
// choice of 25 samples per block are in docs/verification/board/imu.md.
#include "mfd/imu.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace mfd::imu {

constexpr std::uint8_t log_sync = 0xA5;
constexpr unsigned log_format_version = 1;
constexpr std::size_t block_samples = 25;
constexpr std::size_t sample_bytes = 12;
constexpr std::size_t block_header_bytes = 17;
constexpr std::size_t block_crc_bytes = 2;
constexpr std::size_t max_block_bytes = block_header_bytes + 255 * sample_bytes + block_crc_bytes;
constexpr const char *header_terminator = "data=blocks\n";

// CRC-16/CCITT-FALSE; check value for "123456789" is 0x29B1.
constexpr std::uint16_t crc16(const std::uint8_t *data, std::size_t length, std::uint16_t crc = 0xFFFF) {
    for (std::size_t i = 0; i < length; ++i) {
        crc = static_cast<std::uint16_t>(crc ^ (static_cast<std::uint16_t>(data[i]) << 8));
        for (int bit = 0; bit < 8; ++bit)
            crc = static_cast<std::uint16_t>((crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1));
    }
    return crc;
}

// Pairing keys of the shared log convention (ADR-019): the boot id printed on the text log's reset-reason line, and the
// name of this boot's text log. Both are additive header keys: the format version stays 1, and a file without them
// (the bench files written before ADR-019) still decodes.
struct Pairing {
    std::uint32_t boot_id = 0;
    const char *text_log = nullptr; // e.g. "LOG00049.TXT"; omitted from the header when null
};

// Text header for one file. Returns the length written (without a terminating NUL), or 0 if `capacity` is too small.
// `pairing` is null for a header without the ADR-019 keys.
inline std::size_t header_text(char *out, std::size_t capacity, const Probe &p, const char *app_version,
                               const Pairing *pairing = nullptr) {
    const Config &c = p.config;
    char pair[64] = "";
    if (pairing) {
        const int m = std::snprintf(pair, sizeof(pair), "boot_id=%08x\n%s%s%s", static_cast<unsigned>(pairing->boot_id),
                                    pairing->text_log ? "text_log=" : "", pairing->text_log ? pairing->text_log : "",
                                    pairing->text_log ? "\n" : "");
        if (m < 0 || static_cast<std::size_t>(m) >= sizeof(pair)) return 0;
    }
    const int n = std::snprintf(
        out, capacity,
        "mfd_imu_log=%u\n"
        "sensor=QMI8658\n"
        "address=0x%02x\n"
        "who_am_i=0x%02x\n"
        "revision=0x%02x\n"
        "acc_range_g=%u\n"
        "acc_lsb_per_g=%u\n"
        "gyr_range_dps=%u\n"
        "gyr_lsb_per_dps=%u\n"
        "temperature_lsb_per_c=%u\n"
        "odr_hz=%g\n"
        "ctrl1=0x%02x\nctrl2=0x%02x\nctrl3=0x%02x\nctrl5=0x%02x\nctrl7=0x%02x\n"
        "config_verified=%d\n"
        "block_samples=%u\n"
        "sample_bytes=%u\n"
        "sample_order=ax,ay,az,gx,gy,gz\n"
        "sample_type=i16le\n"
        "axes=sensor_frame,mounting_not_calibrated\n"
        "app=%s\n"
        "%s%s",
        log_format_version, p.address, p.who_am_i, p.revision, acc_full_scale_g(c.acc_range),
        acc_lsb_per_g(c.acc_range), gyr_full_scale_dps(c.gyr_range), gyr_lsb_per_dps(c.gyr_range),
        temperature_lsb_per_c, odr_hz(c.odr), p.readback[0], p.readback[1], p.readback[2], p.readback[3],
        p.readback[4], p.config_verified ? 1 : 0, static_cast<unsigned>(block_samples),
        static_cast<unsigned>(sample_bytes), app_version ? app_version : "unknown", pair, header_terminator);
    return (n > 0 && static_cast<std::size_t>(n) < capacity) ? static_cast<std::size_t>(n) : 0;
}

// One sample as the writer receives it: the raw reading and the host time it was read.
struct LogSample {
    RawSample raw;
    std::uint32_t host_ms = 0;
};

// Collects samples into a block. add() returns true when the block is full (block_samples); take() ends the block
// (even a partial one) and returns its bytes, valid until the next add(). Lost samples are reported in the next block.
class BlockEncoder {
public:
    bool add(const LogSample &s) {
        if (count_ == 0) {
            first_host_ms_ = s.host_ms;
            first_ts_ = s.raw.sensor_ts;
            first_temperature_ = s.raw.temperature;
        }
        last_ts_ = s.raw.sensor_ts;
        std::uint8_t *p = &buffer_[block_header_bytes + count_ * sample_bytes];
        for (std::size_t i = 0; i < 3; ++i) put16(p + 2 * i, s.raw.acc[i]);
        for (std::size_t i = 0; i < 3; ++i) put16(p + 6 + 2 * i, s.raw.gyr[i]);
        ++count_;
        return count_ >= block_samples;
    }
    void note_lost(std::uint32_t samples) { lost_ += samples; }
    std::size_t pending() const { return count_; }

    // Returns the length of the finished block at data(), or 0 if no sample is pending.
    std::size_t take() {
        if (count_ == 0) return 0;
        std::uint8_t *h = buffer_.data();
        h[0] = log_sync;
        h[1] = static_cast<std::uint8_t>(count_);
        put16(h + 2, static_cast<std::uint16_t>(seq_++));
        for (int i = 0; i < 4; ++i) h[4 + i] = static_cast<std::uint8_t>(first_host_ms_ >> (8 * i));
        for (int i = 0; i < 3; ++i) h[8 + i] = static_cast<std::uint8_t>(first_ts_ >> (8 * i));
        for (int i = 0; i < 3; ++i) h[11 + i] = static_cast<std::uint8_t>(last_ts_ >> (8 * i));
        put16(h + 14, first_temperature_);
        h[16] = static_cast<std::uint8_t>(lost_ > 255 ? 255 : lost_);
        const std::size_t body = block_header_bytes + count_ * sample_bytes;
        put16(h + body, static_cast<std::int16_t>(crc16(h, body)));
        count_ = 0;
        lost_ = 0;
        return body + block_crc_bytes;
    }
    const std::uint8_t *data() const { return buffer_.data(); }

private:
    static void put16(std::uint8_t *p, std::int16_t v) {
        p[0] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(v) & 0xFF);
        p[1] = static_cast<std::uint8_t>(static_cast<std::uint16_t>(v) >> 8);
    }
    std::array<std::uint8_t, max_block_bytes> buffer_{};
    std::size_t count_ = 0;
    std::uint16_t seq_ = 0;
    std::uint32_t lost_ = 0;
    std::uint32_t first_host_ms_ = 0, first_ts_ = 0, last_ts_ = 0;
    std::int16_t first_temperature_ = 0;
};

struct BlockInfo {
    unsigned count = 0;
    std::uint16_t seq = 0;
    std::uint32_t host_ms = 0;
    std::uint32_t ts_first = 0, ts_last = 0;
    std::int16_t temperature = 0;
    unsigned lost = 0;
    std::size_t bytes = 0; // total length of the block, to advance by
};

// Decodes the block at the start of [data, data+length). Returns false when the bytes are not a whole block with a
// valid sync and CRC. Samples are written to `out` (room for 255).
inline bool decode_block(const std::uint8_t *data, std::size_t length, BlockInfo &info, RawSample *out) {
    if (length < block_header_bytes + block_crc_bytes || data[0] != log_sync || data[1] == 0) return false;
    const std::size_t n = data[1];
    const std::size_t body = block_header_bytes + n * sample_bytes;
    if (length < body + block_crc_bytes) return false;
    const std::uint16_t stored = static_cast<std::uint16_t>(data[body] | (data[body + 1] << 8));
    if (stored != crc16(data, body)) return false;
    info.count = static_cast<unsigned>(n);
    info.seq = static_cast<std::uint16_t>(data[2] | (data[3] << 8));
    info.host_ms = static_cast<std::uint32_t>(data[4]) | static_cast<std::uint32_t>(data[5]) << 8 |
                   static_cast<std::uint32_t>(data[6]) << 16 | static_cast<std::uint32_t>(data[7]) << 24;
    info.ts_first = static_cast<std::uint32_t>(data[8]) | static_cast<std::uint32_t>(data[9]) << 8 |
                    static_cast<std::uint32_t>(data[10]) << 16;
    info.ts_last = static_cast<std::uint32_t>(data[11]) | static_cast<std::uint32_t>(data[12]) << 8 |
                   static_cast<std::uint32_t>(data[13]) << 16;
    info.temperature = le16(data + 14);
    info.lost = data[16];
    info.bytes = body + block_crc_bytes;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t *p = data + block_header_bytes + i * sample_bytes;
        RawSample s;
        for (std::size_t a = 0; a < 3; ++a) {
            s.acc[a] = le16(p + 2 * a);
            s.gyr[a] = le16(p + 6 + 2 * a);
        }
        out[i] = s;
    }
    return true;
}

// Single-producer, single-consumer ring between the sampling task (push) and the writer (pop). A full ring drops the
// new sample and counts it; the writer reads and clears the count (take_dropped) and passes it to the encoder.
template <std::size_t N>
class SampleRing {
public:
    bool push(const LogSample &s) {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        const std::size_t next = (head + 1) % N;
        if (next == tail_.load(std::memory_order_acquire)) {
            dropped_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        slots_[head] = s;
        head_.store(next, std::memory_order_release);
        return true;
    }
    bool pop(LogSample &out) {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail == head_.load(std::memory_order_acquire)) return false;
        out = slots_[tail];
        tail_.store((tail + 1) % N, std::memory_order_release);
        return true;
    }
    std::uint32_t take_dropped() { return dropped_.exchange(0, std::memory_order_relaxed); }
    static constexpr std::size_t capacity() { return N - 1; }

private:
    std::array<LogSample, N> slots_{};
    std::atomic<std::size_t> head_{0}, tail_{0};
    std::atomic<std::uint32_t> dropped_{0};
};

} // namespace mfd::imu
