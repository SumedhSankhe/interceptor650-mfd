#pragma once
// The rider's side of a fill-up (docs/research/fill-up-counter.md): the 3 s hold that opens the entry, the nudge wheel,
// and the text of the counter. Portable: no LVGL; times and touch facts are arguments.
#include "mfd/fillup_history.hpp"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace mfd::fillup {

inline constexpr std::uint32_t hold_ms = 3000;          // owner, 2027-01-01 (pairing on Radar is 5 s)
inline constexpr std::uint32_t hold_feedback_ms = 700;  // the counter shows from here, as for maintenance and pairing
inline constexpr std::uint32_t entry_idle_ms = 60000;   // no touch for this long cancels the entry
inline constexpr std::uint16_t max_tenths = 9999;       // 999.9
inline constexpr int step_px = 24;                      // finger travel for one wheel step

// The counter is shown and entered in miles (owner, 2027-01-01). The record carries the unit, so a change here does not
// change the stored format.
inline constexpr DistanceUnit entry_unit = DistanceUnit::Imperial;
inline constexpr const char *unit_text = entry_unit == DistanceUnit::Imperial ? "mi" : "km";

// Metres to tenths of entry_unit, to the nearest tenth, held at 999.9.
inline std::uint16_t tenths_of(std::uint32_t metres) {
    const double per_tenth = (entry_unit == DistanceUnit::Imperial ? metres_per_mile : 1000.0) / 10.0;
    const double t = std::floor(metres / per_tenth + 0.5);
    return t >= max_tenths ? max_tenths : static_cast<std::uint16_t>(t);
}

inline std::string tenths_text(std::uint16_t tenths) {
    char text[12];
    std::snprintf(text, sizeof(text), "%u.%u", unsigned(tenths / 10), unsigned(tenths % 10));
    return text;
}

// The line on the Telemetry page: "TRIP 12.3 mi", or dashes while the stored counter has not been read.
inline std::string counter_text(std::optional<std::uint32_t> metres) {
    return "TRIP " + (metres ? tenths_text(tenths_of(*metres)) : std::string("--")) + " " + unit_text;
}

// The press-and-hold. `eligible` says the finger is where the hold counts, now: on the fuel-trim page, in the centre.
// A hold that stops being eligible (the finger left the centre, a swipe changed the page) is abandoned and does not
// start again until the finger is lifted.
class Hold {
public:
    enum class Event : std::uint8_t {
        None,
        Progress,   // past hold_feedback_ms: show how long is left
        Done,       // hold_ms reached: open the entry (once per press)
        Abandoned,  // lifted or moved away after the counter showed
        Dropped     // lifted or moved away before that: say nothing
    };

    // Finger down. Returns true when a hold started.
    bool press(std::uint64_t now_ms, bool eligible) {
        active_ = eligible;
        start_ms_ = now_ms;
        return active_;
    }
    Event pressing(std::uint64_t now_ms, bool eligible) {
        if (!active_) return Event::None;
        if (!eligible) return end(now_ms);
        const auto held = held_ms(now_ms);
        if (held >= hold_ms) {
            active_ = false;
            return Event::Done;
        }
        return held >= hold_feedback_ms ? Event::Progress : Event::None;
    }
    Event release(std::uint64_t now_ms) { return active_ ? end(now_ms) : Event::None; }
    bool active() const { return active_; }
    std::uint32_t held_ms(std::uint64_t now_ms) const {
        return now_ms > start_ms_ ? static_cast<std::uint32_t>(now_ms - start_ms_) : 0;
    }

private:
    Event end(std::uint64_t now_ms) {
        active_ = false;
        return held_ms(now_ms) >= hold_feedback_ms ? Event::Abandoned : Event::Dropped;
    }
    bool active_ = false;
    std::uint64_t start_ms_ = 0;
};

// The nudge wheel: two columns, whole units and tenths. Dragging a column up increases the value, one step per step_px;
// a tap below the middle adds one step and a tap above takes one off. One value, so the tenths carry into the whole
// units. Confirming or cancelling is a separate button; entry_idle_ms without a touch cancels.
enum class Column : std::uint8_t { Whole, Tenths };

class Picker {
public:
    void open(std::uint16_t tenths, std::uint64_t now_ms) {
        value_ = tenths > max_tenths ? max_tenths : tenths;
        open_ = true;
        dragging_ = false;
        touched_ms_ = now_ms;
    }
    bool is_open() const { return open_; }
    std::uint16_t tenths() const { return value_; }

    void press(Column column, int y, std::uint64_t now_ms) {
        if (!open_) return;
        column_ = column;
        start_y_ = last_y_ = y;
        start_value_ = value_;
        dragging_ = true;
        moved_ = false;
        touched_ms_ = now_ms;
    }
    // The finger is at `y`. A finger that does not move does not hold off the timeout.
    void drag(int y, std::uint64_t now_ms) {
        if (!open_ || !dragging_ || y == last_y_) return;
        last_y_ = y;
        touched_ms_ = now_ms;
        const int steps = (start_y_ - y) / step_px;
        if (steps) moved_ = true;
        value_ = stepped(start_value_, column_, steps);
    }
    // Finger up. `above_middle` is where a tap landed, relative to the wheel's selected row.
    void release(bool above_middle, std::uint64_t now_ms) {
        if (!open_ || !dragging_) return;
        dragging_ = false;
        touched_ms_ = now_ms;
        if (!moved_) value_ = stepped(value_, column_, above_middle ? -1 : 1);
    }
    // The press was taken away (not lifted): keep what the drag set, no tap.
    void lost() { dragging_ = false; }

    // A touch on a button keeps the entry alive.
    void touch(std::uint64_t now_ms) { touched_ms_ = now_ms; }

    std::uint16_t confirm() {
        open_ = false;
        return value_;
    }
    void cancel() { open_ = false; }
    // True once, when the entry has just timed out and closed.
    bool tick(std::uint64_t now_ms) {
        if (!open_ || now_ms < touched_ms_ || now_ms - touched_ms_ < entry_idle_ms) return false;
        open_ = false;
        return true;
    }

private:
    static std::uint16_t stepped(std::uint16_t from, Column column, int steps) {
        const int v = int(from) + steps * (column == Column::Whole ? 10 : 1);
        return static_cast<std::uint16_t>(v < 0 ? 0 : v > max_tenths ? max_tenths : v);
    }
    bool open_ = false, dragging_ = false, moved_ = false;
    Column column_ = Column::Whole;
    int start_y_ = 0, last_y_ = 0;
    std::uint16_t value_ = 0, start_value_ = 0;
    std::uint64_t touched_ms_ = 0;
};

} // namespace mfd::fillup
