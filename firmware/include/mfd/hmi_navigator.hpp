#pragma once
// Gen2 display navigation: the mode cycle and the telemetry page rotation (docs/research/mfd-hmi-gen2.md, owner
// decisions of 2026-12-02). Portable and deterministic: no I/O, no clock of its own, no allocation. The caller
// supplies the monotonic time on every call and the current hold and codes conditions.
//
// Modes and their cycle: Telemetry, Hybrid, Navigation, Codes, then back to Telemetry. Codes is in the cycle
// only while the trouble-code summary says codes are present (Conditions::codes_present).
//
// Gestures.
//   * A vertical swipe changes mode. SwipeDirection names the direction the finger travels across the glass:
//     Up (towards the top edge) moves to the NEXT mode, Down to the PREVIOUS one. This is the document's choice
//     (like paging a feed) and is one line to flip in step().
//   * A horizontal swipe does nothing. A tap does nothing. Both only advance time, like tick().
//
// Telemetry pages and rotation. Telemetry has the pages Oil, Engine, FuelIgnition. They rotate automatically,
// each for `dwell_ms` (10 s), wrapping. Entering Telemetry from another mode starts on Oil with a fresh dwell.
// Ticks may be sparse: the page is advanced by floor(elapsed / dwell) pages, so the result does not depend on
// how often tick() is called.
//
// Hold. While Telemetry is the current mode and any of oil_hot, no_adapter or ecu_stale is true, the page is Oil
// and stays Oil. Cold oil is not a hold condition (it is not even an input). When the last hold condition clears,
// rotation resumes with a fresh dwell on Oil measured from the update that saw the hold clear. A hold has no
// effect on the other modes.
//
// Codes disappearing. If the current mode is Codes and codes_present becomes false, the next update moves to
// Telemetry on Oil with a fresh dwell. Mode and page are not persisted across reboots: a new Navigator starts
// in Telemetry on Oil.
//
// Call order each render tick: set_conditions(latest derived conditions, now); the gesture calls tick first, so
// a rotation due before a swipe is applied before the swipe.
#include <cstdint>

namespace mfd::hmi {

enum class Mode : std::uint8_t { Telemetry, Hybrid, Navigation, Codes };
enum class Page : std::uint8_t { Oil, Engine, FuelIgnition };
inline constexpr unsigned page_count = 3;

// The single screen being shown. Oil, Engine and FuelIgnition are the three Telemetry pages.
enum class Screen : std::uint8_t { Oil, Engine, FuelIgnition, Hybrid, Navigation, Codes };

// Screens that draw the oil temperature (the others show an OIL HOT chip instead, see hmi.hpp).
constexpr bool shows_oil(Screen screen) { return screen == Screen::Oil || screen == Screen::Hybrid; }

enum class SwipeDirection : std::uint8_t { Up, Down, Left, Right };

struct Conditions {
    bool oil_hot = false;       // oil above the hot edge (hmi.hpp)
    bool no_adapter = false;    // the adapter link is not up
    bool ecu_stale = false;     // link up, ECU answered earlier and has gone quiet
    bool codes_present = false; // trouble-code summary status is Present
    constexpr bool holds() const { return oil_hot || no_adapter || ecu_stale; }
};

class Navigator {
public:
    static constexpr std::uint64_t default_dwell_ms = 10000;

    explicit Navigator(std::uint64_t now_ms = 0, std::uint64_t dwell_ms = default_dwell_ms)
        : now_(now_ms), since_(now_ms), dwell_(dwell_ms ? dwell_ms : default_dwell_ms) {}

    Mode mode() const { return mode_; }
    Page page() const { return page_; }
    Screen screen() const {
        switch (mode_) {
        case Mode::Telemetry: return page_ == Page::Oil ? Screen::Oil : page_ == Page::Engine ? Screen::Engine : Screen::FuelIgnition;
        case Mode::Hybrid: return Screen::Hybrid;
        case Mode::Navigation: return Screen::Navigation;
        case Mode::Codes: return Screen::Codes;
        }
        return Screen::Oil;
    }
    // True while Telemetry is pinned to Oil by a hold condition.
    bool holding() const { return mode_ == Mode::Telemetry && holding_; }

    // Store the current conditions and apply them at `now`. Returns true if the screen changed.
    bool set_conditions(const Conditions &conditions, std::uint64_t now) {
        conditions_ = conditions;
        return tick(now);
    }

    // Advance time. A `now` earlier than the last one is treated as equal to it. Returns true if the screen changed.
    bool tick(std::uint64_t now) {
        const auto before = screen();
        if (now > now_) now_ = now;
        apply();
        return screen() != before;
    }

    // Returns true if the mode changed. Horizontal swipes never change anything.
    bool swipe(SwipeDirection direction, std::uint64_t now) {
        tick(now);
        if (direction != SwipeDirection::Up && direction != SwipeDirection::Down) return false;
        const auto next = step(direction == SwipeDirection::Up ? 1 : -1);
        if (next == mode_) return false;
        enter(next);
        apply();
        return true;
    }

    // Taps do nothing but advance time.
    void tap(std::uint64_t now) { tick(now); }

private:
    static constexpr unsigned mode_count = 4;

    Mode step(int delta) const {
        int index = static_cast<int>(mode_);
        for (unsigned i = 0; i < mode_count; ++i) {
            index = (index + delta + static_cast<int>(mode_count)) % static_cast<int>(mode_count);
            const auto candidate = static_cast<Mode>(index);
            if (candidate != Mode::Codes || conditions_.codes_present) return candidate;
        }
        return mode_;
    }

    void enter(Mode mode) {
        mode_ = mode;
        page_ = Page::Oil;
        since_ = now_;
        holding_ = false;
    }

    void apply() {
        if (mode_ == Mode::Codes && !conditions_.codes_present) enter(Mode::Telemetry);
        if (mode_ != Mode::Telemetry) return;
        if (conditions_.holds()) {
            page_ = Page::Oil;
            since_ = now_;
            holding_ = true;
            return;
        }
        if (holding_) {  // the hold just cleared: a fresh dwell on Oil, counted from now
            holding_ = false;
            since_ = now_;
            return;
        }
        const auto pages = (now_ - since_) / dwell_;
        if (pages) {
            page_ = static_cast<Page>((static_cast<std::uint64_t>(page_) + pages) % page_count);
            since_ += pages * dwell_;
        }
    }

    Mode mode_ = Mode::Telemetry;
    Page page_ = Page::Oil;
    bool holding_ = false;
    Conditions conditions_{};
    std::uint64_t now_;
    std::uint64_t since_;
    std::uint64_t dwell_;
};
} // namespace mfd::hmi
