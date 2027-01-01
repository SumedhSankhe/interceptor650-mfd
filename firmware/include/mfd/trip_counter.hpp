#pragma once
// The fill-up trip counter: distance since the last fill-up, kept across power loss, and the fill-up itself
// (docs/research/fill-up-counter.md). Portable: storage is an interface, times are arguments.
//
// The totals are the distance, the gap time and how the tank was ridden (ride_stats.hpp).
//
// Saving. The board loses power with no warning, so the running totals are written as they change:
//   * when 100 m or more has been counted since the last write;
//   * else, when the distance or the ride statistics have changed and 10 s have passed since the last write;
//   * else, when only the gap time has changed and 60 s have passed.
// A power cut therefore loses at most the distance since the last write (under 100 m plus one sample interval of travel)
// and the part of the current interval not yet sampled, and at most 10 s of ride statistics. A failed write is tried again after 10 s.
//
// A fill-up writes the history record first, then the zeroed totals. The totals carry the sequence number of the last
// fill-up they follow, so a power cut between the two writes is recognised at the next start and the totals are zeroed.
#include "mfd/fillup_history.hpp"
#include "mfd/trip_distance.hpp"
#include <algorithm>

namespace mfd::fillup {

enum class Key : std::uint8_t { Totals, History };
enum class ReadResult : std::uint8_t { Ok, Absent, Failed };

class Storage {
public:
    virtual ~Storage() = default;
    // Reads the whole blob into `out` (capacity `cap`) and sets `size`. A blob larger than `cap` is Ok with `size` set
    // to its length and `out` not filled.
    virtual ReadResult read(Key key, std::uint8_t *out, std::size_t cap, std::size_t &size) = 0;
    // Replaces the blob atomically: after a power cut the old or the new one is read, never a mix.
    virtual bool write(Key key, const std::uint8_t *data, std::size_t size) = 0;
};

inline constexpr std::uint32_t save_distance_m = 100;
inline constexpr std::uint32_t save_interval_ms = 10000;
inline constexpr std::uint32_t save_gap_interval_ms = 60000;
inline constexpr std::uint8_t totals_version = 2;
// Totals, version 2: u8 version, 3 zero bytes, u32 distance_m, u32 gap_s, u32 last fill-up seq, then per signal (RPM,
// load, throttle, MAP, speed) u64 twice_raw_ms and u32 covered_ms, then u32 engine_running_ms and u32 zero_speed_ms.
inline constexpr std::size_t totals_size = 16 + signal_count * 12 + 8;

enum class Confirm : std::uint8_t {
    Saved,
    NotReady,           // storage has not been read yet
    HistoryUnreadable,  // stored history is not version 2: it is left as it is and the counter is not zeroed
    WriteFailed         // nothing changed
};

class TripCounter {
public:
    explicit TripCounter(Storage &storage) : storage_(storage) {}

    // Reads the stored totals and history. `started_ms` is the monotonic time counting (and gap time) starts from.
    // False when the storage could not be read: nothing is counted or written until a later call succeeds.
    bool load(std::uint64_t started_ms) {
        if (loaded_) return true;
        std::size_t size = 0;
        const auto h = storage_.read(Key::History, scratch_.data(), scratch_.size(), size);
        if (h == ReadResult::Failed) return false;
        history_ok_ = true;
        history_.count = 0;
        history_.next_seq = 1;
        if (h == ReadResult::Ok) history_ok_ = size <= scratch_.size() && decode_history(scratch_.data(), size, history_);

        std::array<std::uint8_t, totals_size> t{};
        const auto r = storage_.read(Key::Totals, t.data(), t.size(), size);
        if (r == ReadResult::Failed) return false;
        std::uint32_t distance_m = 0, gap_s = 0, seq = history_.last_seq();
        RideTotals ride;
        if (r == ReadResult::Ok && size == t.size() && t[0] == totals_version) {
            distance_m = le::get(t.data() + 4, 4);
            gap_s = le::get(t.data() + 8, 4);
            const std::uint32_t stored_seq = le::get(t.data() + 12, 4);
            if (history_ok_ && history_.last_seq() > stored_seq) {
                distance_m = gap_s = 0;  // power was cut between the record and the zeroed totals
            } else {
                seq = stored_seq;
                ride = decode_ride(t.data() + 16);
            }
        }
        trip_.restore(distance_m, gap_s, started_ms);
        stats_.restore(ride);
        saved_revision_ = stats_.revision();
        seq_ = seq;
        saved_m_ = distance_m;
        saved_gap_s_ = gap_s;
        written_ms_ = started_ms;
        failed_ = false;
        loaded_ = true;
        return true;
    }
    bool loaded() const { return loaded_; }

    // What the firmware calls fresh for each signal (ride_stats.hpp).
    void set_fresh_limits(const std::array<std::uint32_t, signal_count> &ms) { stats_.set_limits(ms); }

    // One valid reading: speed feeds the distance and the statistics, the others the statistics.
    void reading(Signal signal, std::uint64_t acquired_ms, std::uint16_t raw) {
        if (!loaded_) return;
        if (signal == Signal::Speed) trip_.speed(acquired_ms, raw);
        stats_.sample(signal, acquired_ms, raw);
    }
    void speed(std::uint64_t acquired_ms, std::uint16_t speed_kmh) { reading(Signal::Speed, acquired_ms, speed_kmh); }

    // Count any open gap and write the totals when due. Call often (the board: every loop of the OBD task).
    void tick(std::uint64_t now_ms) {
        if (!loaded_) return;
        trip_.tick(now_ms);
        const auto m = trip_.distance_m(), g = trip_.gap_s();
        const auto since = now_ms > written_ms_ ? now_ms - written_ms_ : 0;
        const bool ridden = stats_.revision() != saved_revision_;
        const bool due = failed_ ? since >= save_interval_ms && (m != saved_m_ || g != saved_gap_s_ || ridden)
                                 : (m >= saved_m_ && m - saved_m_ >= save_distance_m) ||
                                       ((m != saved_m_ || ridden) && since >= save_interval_ms) ||
                                       (g != saved_gap_s_ && since >= save_gap_interval_ms);
        if (due) save(now_ms);
    }

    std::uint32_t distance_m() const { return trip_.distance_m(); }
    std::uint32_t gap_s() const { return trip_.gap_s(); }
    const RideTotals &ride() const { return stats_.totals(); }

    // The rider confirmed a fill-up: append the record and zero the counter. `fuel` is nullopt when skipped.
    Confirm confirm(std::uint16_t rider_tenths, DistanceUnit unit, std::optional<std::uint16_t> fuel_us_gal_x100,
                    const Timestamp &time, std::uint64_t now_ms) {
        if (!loaded_) return Confirm::NotReady;
        if (!history_ok_) return Confirm::HistoryUnreadable;
        trip_.tick(now_ms);
        Record r;
        r.board_m = trip_.distance_m();
        r.gap_s = trip_.gap_s();
        r.rider_tenths = rider_tenths;
        r.rider_unit = unit;
        set_time(r, time);
        if (fuel_us_gal_x100) r.fuel_us_gal_x100 = std::min(*fuel_us_gal_x100, max_fuel_us_gal_x100);
        r.average = averages(stats_.totals());
        r.engine_running_s = stats_.totals().engine_running_ms / 1000;
        r.zero_speed_s = stats_.totals().zero_speed_ms / 1000;
        const bool full = history_.count == history_capacity;
        const Record dropped = history_.records[0];
        history_.append(r);
        const auto size = encode_history(history_, scratch_.data());
        if (!storage_.write(Key::History, scratch_.data(), size)) {
            history_.undo_append(full ? &dropped : nullptr);
            return Confirm::WriteFailed;
        }
        seq_ = history_.last_seq();
        trip_.zero(now_ms);
        stats_.zero();
        save(now_ms);  // if this fails, the record's higher seq zeroes the totals at the next start
        return Confirm::Saved;
    }

    // The stored fill-ups, oldest first. Empty when history_readable() is false.
    const History &history() const { return history_; }
    bool history_readable() const { return loaded_ && history_ok_; }

private:
    static RideTotals decode_ride(const std::uint8_t *p) {
        RideTotals t;
        for (auto &s : t.signals) {
            s.twice_raw_ms = le::get(p, 4) | std::uint64_t(le::get(p + 4, 4)) << 32;
            s.covered_ms = le::get(p + 8, 4);
            p += 12;
        }
        t.engine_running_ms = le::get(p, 4);
        t.zero_speed_ms = le::get(p + 4, 4);
        return t;
    }
    static void encode_ride(const RideTotals &t, std::uint8_t *p) {
        for (const auto &s : t.signals) {
            le::put(p, static_cast<std::uint32_t>(s.twice_raw_ms), 4);
            le::put(p + 4, static_cast<std::uint32_t>(s.twice_raw_ms >> 32), 4);
            le::put(p + 8, s.covered_ms, 4);
            p += 12;
        }
        le::put(p, t.engine_running_ms, 4);
        le::put(p + 4, t.zero_speed_ms, 4);
    }

    void save(std::uint64_t now_ms) {
        std::array<std::uint8_t, totals_size> t{};
        const auto m = trip_.distance_m(), g = trip_.gap_s();
        t[0] = totals_version;
        le::put(t.data() + 4, m, 4);
        le::put(t.data() + 8, g, 4);
        le::put(t.data() + 12, seq_, 4);
        encode_ride(stats_.totals(), t.data() + 16);
        const auto revision = stats_.revision();
        written_ms_ = now_ms;
        failed_ = !storage_.write(Key::Totals, t.data(), t.size());
        if (!failed_) {
            saved_m_ = m;
            saved_gap_s_ = g;
            saved_revision_ = revision;
        }
    }

    Storage &storage_;
    TripDistance trip_;
    RideStats stats_;
    History history_;
    std::array<std::uint8_t, history_max_size> scratch_{};
    std::uint64_t written_ms_ = 0;
    std::uint32_t saved_m_ = 0, saved_gap_s_ = 0, seq_ = 0, saved_revision_ = 0;
    bool loaded_ = false, history_ok_ = false, failed_ = false;
};

} // namespace mfd::fillup
