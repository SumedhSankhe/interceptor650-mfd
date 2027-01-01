#pragma once
// Fill-up history: one record per confirmed fill-up, and its stored format (docs/research/fill-up-counter.md). This is
// the interface a history view reads. Portable: no I/O.
//
// Stored format, version 2, little endian, one blob (NVS namespace "fillup", key "history"; not on the SD card, so
// clearing ride logs does not remove it). Version 1 existed only while this was being built and never ran on a board.
//   header, 8 bytes:  'F', version = 2, record size = 40, count (0..100), u32 next_seq
//   then `count` records, oldest first, 40 bytes each:
//     0  u32 seq                   1 for the first fill-up ever, then +1 each time
//     4  u32 board_m               distance the board integrated since the previous fill-up, metres
//     8  u32 gap_s                 powered time without speed readings in that stretch, seconds (distance not counted)
//     12 u32 unix_s                time of the confirmation, UTC seconds; 0 when time_state is NotSet
//     16 u16 rider_tenths          the rider-entered distance, in tenths of `rider_unit` (0..9999)
//     18 u8  rider_unit            0 km, 1 miles
//     19 u8  time_state            0 clock not set, 1 set but unverified, 2 trusted
//     20 u16 fuel_us_gal_x100      fuel added, hundredths of a US gallon (0..999); 0xFFFF not entered
//     22 u16 avg_engine_rpm        these five: time-weighted over fresh readings (ride_stats.hpp); 0xFFFF no data
//     24 u16 avg_load_pct_x10
//     26 u16 avg_throttle_pct_x10
//     28 u16 avg_map_kpa_x10
//     30 u16 avg_speed_kmh_x10
//     32 u32 engine_running_s
//     36 u32 zero_speed_s
// Capacity 100 records; when full, a new record drops the oldest (seq keeps counting, so the drop is visible).
#include "mfd/record_format.hpp"
#include "mfd/ride_stats.hpp"
#include "mfd/settings.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace mfd::fillup {

inline constexpr std::size_t history_capacity = 100;
inline constexpr std::uint8_t history_version = 2;
inline constexpr std::size_t history_header_size = 8, record_size = 40;
inline constexpr std::size_t history_max_size = history_header_size + history_capacity * record_size;
inline constexpr double metres_per_mile = 1609.344;
inline constexpr std::uint16_t no_fuel = 0xFFFF, max_fuel_us_gal_x100 = 999;

enum class TimeState : std::uint8_t { NotSet, Unverified, Trusted };

struct Record {
    std::uint32_t seq = 0;
    std::uint32_t board_m = 0;
    std::uint32_t gap_s = 0;
    std::uint32_t unix_s = 0;
    std::uint16_t rider_tenths = 0;
    DistanceUnit rider_unit = DistanceUnit::Imperial;
    TimeState time_state = TimeState::NotSet;
    std::uint16_t fuel_us_gal_x100 = no_fuel;  // no_fuel: the rider skipped it
    RideAverages average{};
    std::uint32_t engine_running_s = 0;
    std::uint32_t zero_speed_s = 0;

    bool fuel_entered() const { return fuel_us_gal_x100 != no_fuel; }
    double rider_m() const { return rider_tenths / 10.0 * (rider_unit == DistanceUnit::Imperial ? metres_per_mile : 1000.0); }
};

struct History {
    std::uint32_t next_seq = 1;
    std::size_t count = 0;
    std::array<Record, history_capacity> records{};  // records[0] is the oldest

    std::uint32_t last_seq() const { return next_seq - 1; }

    // The longest stored tank, by the board's count and by the rider's number; nullopt with no records. Only the stored
    // records count, so the very first (which covers part of a tank) is among them.
    std::optional<std::uint32_t> longest_board_m() const {
        std::optional<std::uint32_t> longest;
        for (std::size_t i = 0; i < count; ++i)
            if (!longest || records[i].board_m > *longest) longest = records[i].board_m;
        return longest;
    }
    std::optional<double> longest_rider_m() const {
        std::optional<double> longest;
        for (std::size_t i = 0; i < count; ++i)
            if (!longest || records[i].rider_m() > *longest) longest = records[i].rider_m();
        return longest;
    }
    // The fuel amount of the newest record that has one.
    std::optional<std::uint16_t> last_fuel_us_gal_x100() const {
        for (std::size_t i = count; i > 0; --i)
            if (records[i - 1].fuel_entered()) return records[i - 1].fuel_us_gal_x100;
        return std::nullopt;
    }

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

    // Take back the last append. `dropped` is the record it pushed out of a full history, else nullptr.
    void undo_append(const Record *dropped) {
        --next_seq;
        if (!dropped) {
            --count;
            return;
        }
        for (std::size_t i = count - 1; i > 0; --i) records[i] = records[i - 1];
        records[0] = *dropped;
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
        le::put(p + 20, r.fuel_us_gal_x100, 2);
        le::put(p + 22, r.average.engine_rpm, 2);
        le::put(p + 24, r.average.load_pct_x10, 2);
        le::put(p + 26, r.average.throttle_pct_x10, 2);
        le::put(p + 28, r.average.map_kpa_x10, 2);
        le::put(p + 30, r.average.speed_kmh_x10, 2);
        le::put(p + 32, r.engine_running_s, 4);
        le::put(p + 36, r.zero_speed_s, 4);
    }
    return history_header_size + h.count * record_size;
}

// False (and `h` empty) for anything that is not a complete version 2 history. Sequence numbers must rise and stay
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
        r.fuel_us_gal_x100 = static_cast<std::uint16_t>(le::get(p + 20, 2));
        r.average.engine_rpm = static_cast<std::uint16_t>(le::get(p + 22, 2));
        r.average.load_pct_x10 = static_cast<std::uint16_t>(le::get(p + 24, 2));
        r.average.throttle_pct_x10 = static_cast<std::uint16_t>(le::get(p + 26, 2));
        r.average.map_kpa_x10 = static_cast<std::uint16_t>(le::get(p + 28, 2));
        r.average.speed_kmh_x10 = static_cast<std::uint16_t>(le::get(p + 30, 2));
        r.engine_running_s = le::get(p + 32, 4);
        r.zero_speed_s = le::get(p + 36, 4);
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
