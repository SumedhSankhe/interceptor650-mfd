#pragma once
// Fill-up history: one record per confirmed fill-up, and its stored format (docs/research/fill-up-counter.md). This is
// the interface a history view reads. Portable: no I/O.
//
// Stored format, version 1, little endian, one blob (NVS namespace "fillup", key "history"; not on the SD card, so
// clearing ride logs does not remove it):
//   header, 8 bytes:  'F', version = 1, record size = 20, count (0..100), u32 next_seq
//   then `count` records, oldest first, 20 bytes each:
//     0  u32 seq           1 for the first fill-up ever, then +1 each time
//     4  u32 board_m       distance the board integrated since the previous fill-up, metres
//     8  u32 gap_s         powered time without speed readings in that stretch, seconds (distance not counted)
//     12 u32 unix_s        time of the confirmation, UTC seconds; 0 when time_state is NotSet
//     16 u16 rider_tenths  the rider-entered distance, in tenths of `rider_unit` (0..9999)
//     18 u8  rider_unit    0 km, 1 miles
//     19 u8  time_state    0 clock not set, 1 set but unverified, 2 trusted
// Capacity 100 records; when full, a new record drops the oldest (seq keeps counting, so the drop is visible).
#include "mfd/record_format.hpp"
#include "mfd/settings.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace mfd::fillup {

inline constexpr std::size_t history_capacity = 100;
inline constexpr std::uint8_t history_version = 1;
inline constexpr std::size_t history_header_size = 8, record_size = 20;
inline constexpr std::size_t history_max_size = history_header_size + history_capacity * record_size;
inline constexpr double metres_per_mile = 1609.344;

enum class TimeState : std::uint8_t { NotSet, Unverified, Trusted };

struct Record {
    std::uint32_t seq = 0;
    std::uint32_t board_m = 0;
    std::uint32_t gap_s = 0;
    std::uint32_t unix_s = 0;
    std::uint16_t rider_tenths = 0;
    DistanceUnit rider_unit = DistanceUnit::Imperial;
    TimeState time_state = TimeState::NotSet;

    double rider_m() const { return rider_tenths / 10.0 * (rider_unit == DistanceUnit::Imperial ? metres_per_mile : 1000.0); }
};

struct History {
    std::uint32_t next_seq = 1;
    std::size_t count = 0;
    std::array<Record, history_capacity> records{};  // records[0] is the oldest

    std::uint32_t last_seq() const { return next_seq - 1; }

    // Append with the next sequence number, dropping the oldest record when full.
    const Record &append(Record r) {
        if (count == history_capacity) {
            for (std::size_t i = 1; i < count; ++i) records[i - 1] = records[i];
            --count;
        }
        r.seq = next_seq++;
        records[count] = r;
        return records[count++];
    }
};

// Record time from the application's clock: not set unless there is a time of known quality that fits the field.
inline void set_time(Record &r, const Timestamp &t) {
    r.unix_s = 0;
    r.time_state = TimeState::NotSet;
    if (!t.unix_ms || t.quality == ClockQuality::Unknown || *t.unix_ms <= 0 || *t.unix_ms / 1000 > UINT32_MAX) return;
    r.unix_s = static_cast<std::uint32_t>(*t.unix_ms / 1000);
    r.time_state = t.quality == ClockQuality::Trusted ? TimeState::Trusted : TimeState::Unverified;
}

namespace le {
inline void put(std::uint8_t *p, std::uint32_t v, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
inline std::uint32_t get(const std::uint8_t *p, unsigned bytes) {
    std::uint32_t v = 0;
    for (unsigned i = 0; i < bytes; ++i) v |= std::uint32_t(p[i]) << (8 * i);
    return v;
}
} // namespace le

// Writes at most history_max_size bytes and returns the length.
inline std::size_t encode_history(const History &h, std::uint8_t *out) {
    out[0] = 'F';
    out[1] = history_version;
    out[2] = record_size;
    out[3] = static_cast<std::uint8_t>(h.count);
    le::put(out + 4, h.next_seq, 4);
    for (std::size_t i = 0; i < h.count; ++i) {
        const Record &r = h.records[i];
        std::uint8_t *p = out + history_header_size + i * record_size;
        le::put(p, r.seq, 4);
        le::put(p + 4, r.board_m, 4);
        le::put(p + 8, r.gap_s, 4);
        le::put(p + 12, r.unix_s, 4);
        le::put(p + 16, r.rider_tenths, 2);
        p[18] = r.rider_unit == DistanceUnit::Imperial ? 1 : 0;
        p[19] = static_cast<std::uint8_t>(r.time_state);
    }
    return history_header_size + h.count * record_size;
}

// False (and `h` empty) for anything that is not a complete version 1 history. Sequence numbers must rise and stay
// below next_seq.
inline bool decode_history(const std::uint8_t *in, std::size_t size, History &h) {
    h.count = 0;
    h.next_seq = 1;
    if (size < history_header_size || in[0] != 'F' || in[1] != history_version || in[2] != record_size ||
        in[3] > history_capacity || size != history_header_size + std::size_t(in[3]) * record_size)
        return false;
    const std::uint32_t next = le::get(in + 4, 4);
    std::uint32_t previous = 0;
    for (std::size_t i = 0; i < in[3]; ++i) {
        const std::uint8_t *p = in + history_header_size + i * record_size;
        Record &r = h.records[i];
        r.seq = le::get(p, 4);
        r.board_m = le::get(p + 4, 4);
        r.gap_s = le::get(p + 8, 4);
        r.unix_s = le::get(p + 12, 4);
        r.rider_tenths = static_cast<std::uint16_t>(le::get(p + 16, 2));
        if (r.seq <= previous || r.seq >= next || p[18] > 1 || p[19] > 2) return false;
        r.rider_unit = p[18] ? DistanceUnit::Imperial : DistanceUnit::Metric;
        r.time_state = static_cast<TimeState>(p[19]);
        previous = r.seq;
    }
    if (next == 0) return false;
    h.count = in[3];
    h.next_seq = next;
    return true;
}

} // namespace mfd::fillup
