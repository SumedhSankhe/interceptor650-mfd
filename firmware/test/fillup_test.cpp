// Fill-up trip counter: integration (trip_distance.hpp), the riding averages (ride_stats.hpp), saving and fill-ups
// (trip_counter.hpp), the record format (fillup_history.hpp), the hold, the nudge wheel and the two-step entry
// (fillup_entry.hpp) and the rotation freeze (gen3_navigator.hpp).
// Deterministic: every time is supplied by the test.
#include "mfd/fillup_entry.hpp"
#include "mfd/gen3_navigator.hpp"
#include "mfd/trip_counter.hpp"
#include <cassert>
#include <iostream>
#include <map>
#include <memory>
#include <vector>

using namespace mfd;
using namespace mfd::fillup;

namespace {

// ---- Integration ----
void test_integration() {
    TripDistance t;
    t.restore(0, 0, 0);
    // 36 km/h is 10 m/s: one sample a second for 60 s is 600 m, with no gap.
    for (std::uint64_t ms = 0; ms <= 60000; ms += 1000) t.speed(ms, 36);
    assert(t.distance_m() == 600 && t.gap_s() == 0);
    // Real sample times, not a nominal period: 0 to 100 km/h over 2.5 s is the mean speed times 2.5 s.
    TripDistance r;
    r.restore(0, 0, 0);
    r.speed(0, 0);
    r.speed(2500, 100);
    assert(r.distance_m() == 34);  // 50 km/h x 2.5 s = 34.7 m, whole metres
    r.speed(5000, 100);            // 69.4 m more: the fraction was kept
    assert(r.distance_m() == 104);
    // Many short steps lose nothing: 100 km/h for an hour in 97 ms steps.
    TripDistance h;
    h.restore(0, 0, 0);
    std::uint64_t ms = 0;
    for (; ms < 3600000; ms += 97) h.speed(ms, 100);
    h.speed(3600000, 100);
    assert(h.distance_m() == 100000);
}

void test_gaps() {
    TripDistance t;
    t.restore(0, 0, 0);
    t.speed(0, 72);                                   // 20 m/s
    t.speed(TripDistance::max_interval_ms, 72);       // exactly 9 s: integrated
    assert(t.distance_m() == 180 && t.gap_s() == 0);
    t.speed(9000 + 9001, 72);                         // just over: no distance, all of it gap
    assert(t.distance_m() == 180 && t.gap_s() == 9);
    t.speed(19001, 72);                               // integration resumes from that sample
    assert(t.distance_m() == 200);
    // A gap still open at power-off is counted by tick, once, and not again by the next sample.
    t.tick(19001 + 9000);
    assert(t.gap_s() == 9);
    t.tick(19001 + 20000);
    assert(t.gap_s() == 29);
    t.tick(19001 + 30000);
    t.speed(19001 + 31000, 72);
    assert(t.gap_s() == 40 && t.distance_m() == 200);
    // Start-up with no reading counts from the start; a first reading inside 9 s counts its wait too.
    TripDistance s;
    s.restore(5000, 100, 0);
    s.speed(4000, 50);
    assert(s.distance_m() == 5000 && s.gap_s() == 104);
    TripDistance never;
    never.restore(0, 0, 0);
    never.tick(8000);
    assert(never.gap_s() == 0);
    never.tick(60000);
    assert(never.gap_s() == 60);
}

void test_rejected_samples() {
    TripDistance t;
    t.restore(0, 0, 0);
    t.speed(1000, 100);
    t.speed(1000, 100);  // same time
    t.speed(500, 100);   // older
    t.speed(2000, -1);
    t.speed(2000, 256);
    t.speed(2000, 0.0 / 0.0);
    assert(t.distance_m() == 0);
    t.speed(2000, 100);
    assert(t.distance_m() == 27);
}

// ---- Storage ----
struct Memory : Storage {
    std::map<Key, std::vector<std::uint8_t>> blobs;
    unsigned writes[2] = {0, 0};
    bool fail_read = false;
    int fail_write_of = -1;  // Key to refuse
    ReadResult read(Key key, std::uint8_t *out, std::size_t cap, std::size_t &size) override {
        if (fail_read) return ReadResult::Failed;
        const auto it = blobs.find(key);
        if (it == blobs.end()) return ReadResult::Absent;
        size = it->second.size();
        if (size <= cap) std::copy(it->second.begin(), it->second.end(), out);
        return ReadResult::Ok;
    }
    bool write(Key key, const std::uint8_t *data, std::size_t size) override {
        if (fail_write_of == int(key)) return false;
        ++writes[int(key)];
        blobs[key].assign(data, data + size);
        return true;
    }
};
constexpr int totals_key = int(Key::Totals), history_key = int(Key::History);

// The counter holds about 9 KB: on the heap.
std::unique_ptr<TripCounter> boot(Memory &m, std::uint64_t at = 0) {
    auto c = std::make_unique<TripCounter>(m);
    assert(c->load(at));
    return c;
}

// Ride at `kmh` with a sample and a tick each second from `from` to `to`.
void ride(TripCounter &c, std::uint16_t kmh, std::uint64_t from, std::uint64_t to) {
    for (auto ms = from; ms <= to; ms += 1000) {
        c.speed(ms, kmh);
        c.tick(ms);
    }
}

void test_save_cadence() {
    Memory m;
    auto c = boot(m);
    assert(c->distance_m() == 0 && m.writes[totals_key] == 0);
    // 36 km/h: 10 m a second. The 10 s rule writes every 10 s (100 m).
    ride(*c, 36, 0, 100000);
    assert(c->distance_m() == 1000 && m.writes[totals_key] == 10);
    // 180 km/h: 50 m a second. The 100 m rule writes every 2 s.
    Memory fast;
    auto f = boot(fast);
    ride(*f, 180, 0, 100000);
    assert(f->distance_m() == 5000 && fast.writes[totals_key] == 50);
    // A power cut at any moment loses less than 100 m plus one sample of travel.
    for (std::uint64_t cut = 1000; cut <= 30000; cut += 1000) {
        Memory p;
        auto a = boot(p);
        ride(*a, 180, 0, cut);
        const auto before = a->distance_m();
        auto b = boot(p);
        assert(b->distance_m() <= before && before - b->distance_m() < save_distance_m + 50);
    }
}

void test_idle_writes() {
    // Standing still with readings coming in: the time stood still is part of the tank, saved every 10 s.
    Memory m;
    auto c = boot(m);
    ride(*c, 0, 0, 600000);
    assert(c->distance_m() == 0 && m.writes[totals_key] == 60);
    // No speed at all: only the gap grows, and it is written once a minute.
    Memory n;
    auto g = boot(n);
    for (std::uint64_t ms = 0; ms <= 600000; ms += 100) g->tick(ms);
    assert(n.writes[totals_key] == 10);
    assert(boot(n)->gap_s() == g->gap_s() && g->gap_s() == 600);
    // Nothing coming in and nothing changing since the last save: no write.
    const auto writes = m.writes[totals_key];
    c->tick(600000 + 1000);
    assert(m.writes[totals_key] == writes);
}

void test_restore_and_failures() {
    Memory m;
    m.fail_read = true;
    TripCounter c(m);
    assert(!c.load(0) && !c.loaded());
    c.speed(0, 100);
    c.tick(100000);
    assert(c.confirm(10, entry_unit, std::nullopt, {}, 0) == Confirm::NotReady && m.writes[totals_key] == 0);
    m.fail_read = false;
    assert(c.load(100000));  // a later call succeeds
    // A failed write is retried after 10 s, not every tick.
    m.fail_write_of = totals_key;
    ride(c, 180, 100000, 105000);
    m.fail_write_of = -1;
    ride(c, 180, 106000, 111000);
    assert(m.writes[totals_key] == 0);
    ride(c, 180, 112000, 113000);
    assert(m.writes[totals_key] == 1);
    // A totals blob of an unknown version starts at zero.
    m.blobs[Key::Totals][0] = 9;
    assert(boot(m)->distance_m() == 0);
}

// ---- Fill-up ----
void test_confirm() {
    Memory m;
    auto c = boot(m);
    ride(*c, 100, 0, 360000);  // 10 km
    assert(c->distance_m() == 10000);
    const Timestamp when{1798800000123, ClockQuality::Trusted};
    assert(c->confirm(63, entry_unit, std::nullopt, when, 360000) == Confirm::Saved);
    assert(c->distance_m() == 0 && c->gap_s() == 0);
    const auto &h = c->history();
    assert(h.count == 1 && h.next_seq == 2);
    const Record &r = h.records[0];
    assert(r.seq == 1 && r.board_m == 10000 && r.rider_tenths == 63 && r.rider_unit == DistanceUnit::Imperial);
    assert(r.unix_s == 1798800000 && r.time_state == TimeState::Trusted);
    assert(r.rider_m() > 10138 && r.rider_m() < 10140);
    auto again = boot(m);
    assert(again->distance_m() == 0 && again->history().count == 1 && again->history().records[0].board_m == 10000);
    // Clock not set.
    assert(again->confirm(0, entry_unit, std::nullopt, {}, 1000) == Confirm::Saved);
    assert(again->history().records[1].time_state == TimeState::NotSet && again->history().records[1].unix_s == 0);
    assert(again->confirm(1, entry_unit, std::nullopt, {5000, ClockQuality::Unknown}, 1000) == Confirm::Saved);
    assert(again->history().records[2].time_state == TimeState::NotSet);
}

void test_confirm_failures() {
    Memory m;
    auto c = boot(m);
    ride(*c, 100, 0, 36000);  // 1 km
    // The record cannot be written: nothing changes.
    m.fail_write_of = history_key;
    assert(c->confirm(6, entry_unit, std::nullopt, {}, 36000) == Confirm::WriteFailed);
    assert(c->distance_m() == 1000 && c->history().count == 0 && c->history().next_seq == 1);
    // The record is written but the zeroed totals are not (power cut there): the next start zeroes them.
    m.fail_write_of = totals_key;
    assert(c->confirm(6, entry_unit, std::nullopt, {}, 36000) == Confirm::Saved);
    m.fail_write_of = -1;
    auto b = boot(m);
    assert(b->distance_m() == 0 && b->gap_s() == 0 && b->history().count == 1);
    // ... and distance ridden afterwards survives the start after that.
    ride(*b, 100, 0, 36000);
    assert(boot(m)->distance_m() == 1000);
    // A history of another version is left alone and the counter is not zeroed.
    m.blobs[Key::History][1] = 1;
    const auto kept = m.blobs[Key::History];
    auto u = boot(m);
    assert(!u->history_readable() && u->distance_m() == 1000);
    assert(u->confirm(6, entry_unit, std::nullopt, {}, 0) == Confirm::HistoryUnreadable);
    assert(u->distance_m() == 1000 && m.blobs[Key::History] == kept);
    // So is one larger than this firmware reads.
    m.blobs[Key::History].assign(history_max_size + 20, 0);
    assert(!boot(m)->history_readable());
}

void test_capacity_and_format() {
    Memory m;
    auto c = boot(m);
    for (unsigned i = 0; i < history_capacity + 5; ++i)
        assert(c->confirm(std::uint16_t(i), entry_unit, std::nullopt, {}, i) == Confirm::Saved);
    const auto &h = boot(m)->history();
    assert(h.count == history_capacity && h.records[0].seq == 6 && h.records[history_capacity - 1].seq == 105);
    assert(h.next_seq == 106 && h.records[0].rider_tenths == 5);
    assert(m.blobs[Key::History].size() == history_max_size && history_max_size == 4008);
    // A write that fails on a full history puts the dropped record back.
    auto full = boot(m);
    m.fail_write_of = history_key;
    assert(full->confirm(1, entry_unit, std::nullopt, {}, 0) == Confirm::WriteFailed);
    m.fail_write_of = -1;
    const auto &k = full->history();
    assert(k.count == history_capacity && k.next_seq == 106 && k.records[0].seq == 6 && k.records[1].seq == 7 &&
           k.records[history_capacity - 1].seq == 105);

    // Exact version 2 bytes of one record.
    History one;
    Record r;
    r.board_m = 0x01020304;
    r.gap_s = 5;
    r.unix_s = 0x6a000000;
    r.rider_tenths = 1234;
    r.rider_unit = DistanceUnit::Imperial;
    r.time_state = TimeState::Unverified;
    r.fuel_us_gal_x100 = 345;
    r.average = {3000, 250, no_average, 415, 805};
    r.engine_running_s = 3600;
    r.zero_speed_s = 61;
    one.append(r);
    std::array<std::uint8_t, history_max_size> bytes{};
    const auto size = encode_history(one, bytes.data());
    const std::uint8_t want[] = {'F',  2,    40,   1,    2,    0,    0,    0,                       // header
                                 1,    0,    0,    0,    4,    3,    2,    1,    5, 0,    0, 0,     // seq, board_m, gap_s
                                 0,    0,    0,    0x6a, 0xd2, 0x04, 1,    1,                       // time, rider
                                 0x59, 0x01, 0xb8, 0x0b, 0xfa, 0x00, 0xff, 0xff, 0x9f, 0x01, 0x25, 0x03,  // fuel, averages
                                 0x10, 0x0e, 0,    0,    61,   0,    0,    0};                      // times
    assert(size == sizeof(want) && std::equal(want, want + size, bytes.begin()));
    History back;
    assert(decode_history(bytes.data(), size, back) && back.count == 1);
    const Record &b = back.records[0];
    assert(b.board_m == 0x01020304 && b.rider_tenths == 1234 && b.time_state == TimeState::Unverified);
    assert(b.fuel_entered() && b.fuel_us_gal_x100 == 345 && b.average.engine_rpm == 3000 && b.average.load_pct_x10 == 250);
    assert(b.average.throttle_pct_x10 == no_average && b.average.map_kpa_x10 == 415 && b.average.speed_kmh_x10 == 805);
    assert(b.engine_running_s == 3600 && b.zero_speed_s == 61);
    // Damaged forms are refused; so is version 1.
    for (std::size_t cut = 0; cut < size; ++cut) assert(!decode_history(bytes.data(), cut, back) && back.count == 0);
    for (const auto &[at, value] : std::vector<std::pair<int, int>>{{0, 'G'}, {1, 1}, {2, 20}, {3, 2}, {4, 1}, {26, 2}, {27, 3}}) {
        auto bad = bytes;
        bad[std::size_t(at)] = std::uint8_t(value);
        assert(!decode_history(bad.data(), size, back));
    }
}

void test_history_queries() {
    History h;
    assert(!h.longest_board_m() && !h.longest_rider_m() && !h.last_fuel_us_gal_x100());
    const auto add = [&h](std::uint32_t board_m, std::uint16_t tenths, std::uint16_t fuel) {
        Record r;
        r.board_m = board_m;
        r.rider_tenths = tenths;
        r.rider_unit = DistanceUnit::Imperial;
        r.fuel_us_gal_x100 = fuel;
        h.append(r);
    };
    add(150000, 1000, 310);
    add(200000, 900, 275);
    add(100000, 1500, no_fuel);
    assert(*h.longest_board_m() == 200000);
    assert(*h.longest_rider_m() > 241401 && *h.longest_rider_m() < 241402);  // 150.0 mi
    assert(*h.last_fuel_us_gal_x100() == 275);  // the skipped one has none
}

// ---- Riding averages ----
void test_ride_stats() {
    RideStats s;
    assert(averages(s.totals()).engine_rpm == no_average && averages(s.totals()).speed_kmh_x10 == no_average);
    // Time-weighted: 1 s between 1000 and 2000 rpm, then 3 s at 2000 = (1500 x 1 + 2000 x 3) / 4 = 1875.
    s.sample(Signal::Rpm, 0, 4000);
    s.sample(Signal::Rpm, 1000, 8000);
    s.sample(Signal::Rpm, 4000, 8000);  // exactly the limit: counted
    assert(averages(s.totals()).engine_rpm == 1875 && s.totals().engine_running_ms == 4000);
    // A stale gap adds nothing: not to the average, not to the running time.
    s.sample(Signal::Rpm, 7001, 40000);
    assert(averages(s.totals()).engine_rpm == 1875 && s.totals().engine_running_ms == 4000);
    // An older or repeated time is ignored.
    s.sample(Signal::Rpm, 7001, 0);
    s.sample(Signal::Rpm, 100, 0);
    s.sample(Signal::Rpm, 8001, 40000);
    assert(s.totals().engine_running_ms == 5000);
    // Engine stopped is not running time.
    s.sample(Signal::Rpm, 9001, 0);
    s.sample(Signal::Rpm, 10001, 0);
    assert(s.totals().engine_running_ms == 5000);
    // Scaling of the others: load and throttle A x 100 / 255 %, MAP kPa, speed km/h.
    s.sample(Signal::Load, 0, 255);
    s.sample(Signal::Load, 1000, 255);
    s.sample(Signal::Throttle, 0, 51);
    s.sample(Signal::Throttle, 1000, 51);
    s.sample(Signal::Map, 0, 40);
    s.sample(Signal::Map, 1000, 41);
    s.sample(Signal::Speed, 0, 0);
    s.sample(Signal::Speed, 1000, 0);
    s.sample(Signal::Speed, 2000, 100);
    s.sample(Signal::Speed, 3000, 100);
    const auto a = averages(s.totals());
    assert(a.load_pct_x10 == 1000 && a.throttle_pct_x10 == 200 && a.map_kpa_x10 == 405);
    assert(a.speed_kmh_x10 == 500 && s.totals().zero_speed_ms == 1000);
    // Per-signal limits.
    RideStats slow;
    slow.set_limits({3000, 9000, 9000, 9000, 9000});
    slow.sample(Signal::Rpm, 0, 400);
    slow.sample(Signal::Rpm, 5000, 400);
    slow.sample(Signal::Map, 0, 30);
    slow.sample(Signal::Map, 5000, 30);
    assert(averages(slow.totals()).engine_rpm == no_average && averages(slow.totals()).map_kpa_x10 == 300);
    // A fill-up zeroes the totals and keeps the last reading.
    slow.zero();
    assert(averages(slow.totals()).map_kpa_x10 == no_average);
    slow.sample(Signal::Map, 6000, 30);
    assert(slow.totals().signals[std::size_t(Signal::Map)].covered_ms == 1000);

    // The readings the counter takes, and their raw form.
    const std::uint8_t two[2] = {0x2e, 0xe0};
    assert(raw_reading(0x0C, two, 2)->raw == 12000 && raw_reading(0x0C, two, 2)->signal == Signal::Rpm);
    assert(raw_reading(0x04, two, 1)->signal == Signal::Load && raw_reading(0x11, two, 1)->signal == Signal::Throttle);
    assert(raw_reading(0x0B, two, 1)->signal == Signal::Map && raw_reading(0x0D, two, 1)->signal == Signal::Speed);
    assert(!raw_reading(0x0C, two, 1) && !raw_reading(0x0D, two, 2) && !raw_reading(0x05, two, 1));
}

void test_ride_saved_and_recorded() {
    Memory m;
    auto c = boot(m);
    const auto tank = [](TripCounter &t, std::uint64_t from, std::uint64_t to) {
        for (auto ms = from; ms <= to; ms += 1000) {
            t.reading(Signal::Rpm, ms, 12000);     // 3000 rpm
            t.reading(Signal::Load, ms, 102);      // 40 %
            t.reading(Signal::Throttle, ms, 51);   // 20 %
            t.reading(Signal::Map, ms, 55);
            t.reading(Signal::Speed, ms, 72);
            t.tick(ms);
        }
    };
    tank(*c, 0, 60000);
    // Power cut: the sums come back, and at most 10 s of them are lost.
    auto b = boot(m);
    const auto rpm = std::size_t(Signal::Rpm);
    assert(b->ride().signals[rpm].covered_ms >= 50000 && b->ride().engine_running_ms >= 50000);
    assert(b->ride().signals[rpm].twice_raw_ms == std::uint64_t(24000) * b->ride().signals[rpm].covered_ms);
    // The other side of the cut adds to them; the time the power was off is not bridged.
    const auto before = b->ride().signals[rpm].covered_ms;
    tank(*b, 1000, 31000);
    assert(b->ride().signals[rpm].covered_ms == before + 30000);
    // The record takes the averages, and the next tank starts empty.
    assert(b->confirm(100, entry_unit, std::uint16_t(280), {}, 31000) == Confirm::Saved);
    const Record &r = b->history().records[0];
    assert(r.fuel_us_gal_x100 == 280 && r.average.engine_rpm == 3000 && r.average.load_pct_x10 == 400);
    assert(r.average.throttle_pct_x10 == 200 && r.average.map_kpa_x10 == 550 && r.average.speed_kmh_x10 == 720);
    assert(r.engine_running_s == (before + 30000) / 1000 && r.zero_speed_s == 0);
    assert(b->ride().signals[rpm].covered_ms == 0 && b->ride().engine_running_ms == 0);
    assert(boot(m)->ride().signals[rpm].covered_ms == 0);
    // A tank with no readings says so in every average; an amount over the wheel's range is clamped.
    assert(b->confirm(0, entry_unit, std::uint16_t(5000), {}, 32000) == Confirm::Saved);
    const Record &e = b->history().records[1];
    assert(e.average.engine_rpm == no_average && e.average.load_pct_x10 == no_average &&
           e.average.throttle_pct_x10 == no_average && e.average.map_kpa_x10 == no_average &&
           e.average.speed_kmh_x10 == no_average && e.fuel_us_gal_x100 == max_fuel_us_gal_x100);
}

// ---- Hold ----
void test_hold() {
    using E = Hold::Event;
    Hold h;
    assert(h.press(1000, true));
    assert(h.pressing(1000 + hold_feedback_ms - 1, true) == E::None);
    assert(h.pressing(1000 + hold_feedback_ms, true) == E::Progress);
    assert(h.pressing(1000 + hold_ms - 1, true) == E::Progress);
    assert(h.pressing(1000 + hold_ms, true) == E::Done);
    assert(h.pressing(1000 + hold_ms + 100, true) == E::None && h.release(9000) == E::None);  // once per press
    // Lifted early: silent for a tap, answered once the counter showed.
    h.press(0, true);
    assert(h.release(200) == E::Dropped);
    h.press(0, true);
    assert(h.release(2999) == E::Abandoned);
    // Leaving the centre or the page abandons it, and coming back does not restart it.
    h.press(0, true);
    assert(h.pressing(1000, false) == E::Abandoned);
    assert(h.pressing(5000, true) == E::None && !h.active());
    // A press that starts elsewhere never counts.
    assert(!h.press(0, false) && h.pressing(5000, true) == E::None);
}

// ---- Nudge wheel ----
constexpr std::uint16_t whole = 10, tenth = 1;  // the distance wheel's columns
void test_picker() {
    Picker p;
    assert(!p.is_open());
    p.open(1372, max_tenths, 0);
    assert(p.is_open() && p.value() == 1372);
    // Drag the whole-units column up two steps and a bit: +2.0.
    p.press(whole, 300, 100);
    p.drag(300 - 2 * step_px - 5, 200);
    assert(p.value() == 1392);
    p.drag(300 - step_px, 250);  // the drag is measured from where it started, so it can be taken back
    assert(p.value() == 1382);
    p.release(true, 300);        // a drag is not also a tap
    assert(p.value() == 1382);
    // Tenths: dragged down, and it borrows from the whole units.
    p.press(tenth, 100, 400);
    p.drag(100 + 3 * step_px, 500);
    p.release(false, 500);
    assert(p.value() == 1379);
    // Taps: below the middle adds one step, above takes one off.
    p.press(tenth, 300, 600);
    p.release(false, 600);
    assert(p.value() == 1380);
    p.press(whole, 100, 700);
    p.release(true, 700);
    assert(p.value() == 1370);
    // A press that is taken away keeps the drag and adds no tap.
    p.press(tenth, 300, 800);
    p.lost();
    p.release(false, 900);
    assert(p.value() == 1370);
    // Held at both ends.
    p.open(5, max_tenths, 0);
    p.press(whole, 0, 0);
    p.drag(100 * step_px, 1);
    assert(p.value() == 0);
    p.drag(-2000 * step_px, 2);
    assert(p.value() == max_tenths);
    p.open(60000, max_tenths, 0);
    assert(p.value() == max_tenths);
    // Closed: input is ignored.
    p.close();
    p.press(whole, 0, 0);
    p.release(false, 0);
    assert(p.value() == max_tenths && !p.tick(10 * entry_idle_ms));
}

void test_picker_timeout() {
    Picker p;
    p.open(100, max_tenths, 1000);
    assert(!p.tick(1000 + entry_idle_ms - 1));
    p.touch(30000);
    assert(!p.tick(30000 + entry_idle_ms - 1));
    p.press(whole, 200, 80000);
    p.drag(200, 120000);  // a finger that does not move does not keep it open
    assert(p.tick(80000 + entry_idle_ms) && !p.is_open());
    assert(!p.tick(80000 + entry_idle_ms));
}

// ---- Two-step entry: distance, then fuel ----
void test_entry() {
    Entry e;
    assert(!e.is_open() && e.step() == Step::Closed);
    e.open(1372, default_fuel_us_gal_x100, 0);
    assert(e.step() == Step::Distance && e.wheel().value() == 1372 && e.wheel().max() == max_tenths);
    assert(!e.save() && !e.skip() && e.is_open());  // nothing is stored from the first step
    e.wheel().press(tenth, 300, 10);
    e.wheel().release(false, 10);
    e.next(20);
    assert(e.step() == Step::Fuel && e.wheel().value() == 300 && e.wheel().max() == max_fuel_us_gal_x100);
    // Gallons, tenths and hundredths; held at 0.00 and 9.99.
    e.wheel().press(100, 100, 30);
    e.wheel().release(false, 30);
    e.wheel().press(10, 100, 40);
    e.wheel().release(true, 40);
    e.wheel().press(1, 100, 50);
    e.wheel().release(false, 50);
    assert(e.wheel().value() == 391);
    const auto saved = e.save();
    assert(saved && saved->rider_tenths == 1373 && saved->fuel_us_gal_x100 == std::uint16_t(391) && !e.is_open());
    assert(!e.save() && !e.skip());  // once
    e.open(1, 900, 0);
    e.next(0);
    e.wheel().press(100, 100, 0);
    e.wheel().release(false, 0);
    assert(e.wheel().value() == max_fuel_us_gal_x100);
    // Skip: the distance, and no fuel amount.
    const auto skipped = e.skip();
    assert(skipped && skipped->rider_tenths == 1 && !skipped->fuel_us_gal_x100 && !e.is_open());
    // Cancel and the timeout give nothing, at either step.
    e.open(10, 300, 0);
    e.cancel();
    assert(!e.is_open() && !e.save() && !e.skip());
    e.open(10, 300, 0);
    e.next(5000);
    assert(!e.tick(5000 + entry_idle_ms - 1) && e.tick(5000 + entry_idle_ms) && !e.is_open() && !e.save() && !e.skip());
    e.open(10, 300, 100000);
    assert(e.tick(100000 + entry_idle_ms) && e.step() == Step::Closed);
    e.next(0);
    assert(!e.is_open());
}

void test_text() {
    assert(counter_text(std::nullopt) == "TRIP -- mi");
    assert(counter_text(0) == "TRIP 0.0 mi");
    assert(counter_text(80) == "TRIP 0.0 mi" && counter_text(81) == "TRIP 0.1 mi");
    assert(counter_text(220788) == "TRIP 137.2 mi");
    assert(tenths_of(2000000) == max_tenths && tenths_text(max_tenths) == "999.9");
}

// ---- Rotation freeze ----
void test_freeze() {
    using namespace mfd::gen3;
    constexpr std::uint64_t dwell = 10000;
    Navigator nav(0);
    nav.tick(2 * dwell + 8000);  // Tuning, 2 s left
    assert(nav.page() == Page::Tuning);
    nav.freeze(true, 2 * dwell + 8000);
    nav.freeze(true, 2 * dwell + 9000);  // repeats change nothing
    nav.tick(200000);
    assert(nav.page() == Page::Tuning && nav.page_left_ms() == 2000);
    nav.freeze(false, 200000);
    assert(nav.page() == Page::Tuning && nav.page_left_ms() == 2000);
    assert(!nav.tick(201999) && nav.tick(202000) && nav.page() == Page::Health);
    // Frozen during a manual pause: still on the page afterwards, with a dwell of its own.
    Navigator paged(0);
    paged.swipe(SwipeDirection::Right, 1000);
    assert(paged.page() == Page::Tuning);
    paged.freeze(true, 2000);
    paged.freeze(false, 100000);
    assert(paged.page() == Page::Tuning && !paged.tick(100000 + dwell - 1) && paged.tick(100000 + dwell));
    // Gestures still work while frozen, and the new page stays put until the freeze ends.
    Navigator swiped(0);
    swiped.freeze(true, 0);
    swiped.swipe(SwipeDirection::Up, 1000);
    swiped.swipe(SwipeDirection::Down, 2000);
    swiped.tick(60000);
    assert(swiped.mode() == Mode::Telemetry && swiped.page() == Page::Health);
    swiped.freeze(false, 60000);
    assert(swiped.page_left_ms() == dwell);
}

} // namespace

int main() {
    test_integration();
    test_gaps();
    test_rejected_samples();
    test_save_cadence();
    test_idle_writes();
    test_restore_and_failures();
    test_confirm();
    test_confirm_failures();
    test_capacity_and_format();
    test_history_queries();
    test_ride_stats();
    test_ride_saved_and_recorded();
    test_hold();
    test_picker();
    test_picker_timeout();
    test_entry();
    test_text();
    test_freeze();
    std::cout << "fillup_test passed\n";
}
