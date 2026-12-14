#pragma once
// Gen3 display navigation: the mode cycle, the telemetry page rotation and manual paging
// (docs/research/mfd-hmi-gen3.md, owner decisions of 2026-12-03). Portable and deterministic: no I/O, no clock of
// its own, no allocation. The caller supplies the monotonic time on every call.
//
// Modes and their vertical cycle: Telemetry, SpeedRpm, Hybrid, Navigation, MapNav, Codes, then back to Telemetry. Codes is in the
// cycle only while trouble codes are present (Conditions::codes_present). MapNav (Nav++, the phone's map video of the TripperDash++
// image, ADR-024) is in the cycle only while Conditions::map_nav is set, which only the MFD_MAPNAV image sets, so the cycle of every
// other image is unchanged. Radar (the IMU friction circle) is NOT in the vertical cycle:
// it is the sideways page of Speed and RPM (owner, 2026-12-13): a Left or Right swipe on SpeedRpm goes to Radar and on Radar back
// to SpeedRpm; a vertical swipe from Radar goes where one from SpeedRpm would (Up to Hybrid, Down to Telemetry).
//
// Gestures. SwipeDirection names the direction the finger travels across the glass.
//   * Vertical swipes change mode: Up moves to the NEXT mode, Down to the PREVIOUS one (as gen2).
//   * Horizontal swipes page the telemetry pages while the mode is Telemetry: Left moves to the NEXT page,
//     Right to the PREVIOUS one, wrapping (Health, Riding, Tuning). On SpeedRpm and Radar they switch between the two. In any
//     other mode they do nothing.
//   * Taps do nothing but advance time.
//
// Rotation. While the mode is Telemetry and rotation is not paused, the pages advance by one every `dwell_ms`
// (10 s, owner 2026-12-13: four values in 5 s were too hard to read on the bike), wrapping. Ticks may be sparse: the page advances by floor(elapsed / dwell) pages, so the result does not
// depend on how often tick() is called. There are no holds: no telemetry condition stops the rotation.
//
// Manual paging pauses the rotation. A horizontal swipe in Telemetry moves the page and pauses rotation for
// `resume_after_ms` (30 s, placeholder) counted from that swipe; each further horizontal swipe restarts the count.
// When the pause runs out, rotation resumes with a fresh dwell on the current page, counted from the moment the
// pause ended (not from the tick that noticed it). Leaving Telemetry ends the pause.
//
// Codes page. While trouble codes are present and known (Conditions::codes_present), the Telemetry rotation and the
// horizontal paging gain a fourth page, Codes, after Tuning, so a rider sees the codes without a gesture. When the
// codes go away while that page is shown, the next update moves to Health with a fresh dwell. Without codes the
// pages and their order are exactly as before.
//
// jump_to() changes the mode the way a swipe does, for the route switch (mfd/gen3_route.hpp). The route switch never targets MapNav.
//
// Entering Telemetry from another mode starts on Health with a fresh dwell and rotation running. If the mode is
// Codes and codes_present becomes false, the next update moves to Telemetry the same way. Mode and page are not
// persisted across reboots: a new Navigator starts in Telemetry on Health.
#include <cstdint>

namespace mfd::gen3 {

// The numeric values are fixed (Codes stays 5, as logged by the refresh line): MapNav was added last, and the vertical order is the
// `cycle` table of Navigator::step_mode, not the numeric order.
enum class Mode : std::uint8_t { Telemetry, SpeedRpm, Radar, Hybrid, Navigation, Codes, MapNav };
enum class Page : std::uint8_t { Health, Riding, Tuning, Codes };
inline constexpr unsigned mode_count = 7;
inline constexpr unsigned page_count = 3;      // the pages always in the rotation
inline constexpr unsigned max_page_count = 4;  // with the Codes page

enum class SwipeDirection : std::uint8_t { Up, Down, Left, Right };

struct Conditions {
    bool codes_present = false;  // the trouble-code summary says codes are present and known
    bool map_nav = false;        // the image carries Nav++ (MFD_MAPNAV): MapNav is in the vertical cycle
};

class Navigator {
public:
    static constexpr std::uint64_t default_dwell_ms = 10000;
    static constexpr std::uint64_t default_resume_after_ms = 30000;  // placeholder (gen3 record)

    explicit Navigator(std::uint64_t now_ms = 0, std::uint64_t dwell_ms = default_dwell_ms,
                       std::uint64_t resume_after_ms = default_resume_after_ms)
        : now_(now_ms), since_(now_ms), dwell_(dwell_ms ? dwell_ms : default_dwell_ms),
          resume_after_(resume_after_ms ? resume_after_ms : default_resume_after_ms) {}

    Mode mode() const { return mode_; }
    Page page() const { return page_; }
    // True while manual paging has paused the telemetry rotation.
    bool paused() const { return mode_ == Mode::Telemetry && paused_; }
    // Time left on the current Telemetry page, as of the last time the Navigator was given. Only meaningful while
    // the mode is Telemetry and the rotation runs; otherwise (paused, or another mode) it returns 0 and callers
    // use paused() / mode(). Always in 0..dwell_ms().
    std::uint64_t page_left_ms() const {
        if (mode_ != Mode::Telemetry || paused_ || now_ < since_) return 0;
        const auto spent = now_ - since_;
        return spent >= dwell_ ? 0 : dwell_ - spent;
    }
    std::uint64_t dwell_ms() const { return dwell_; }

    // Store the current conditions and apply them at `now`. Time up to `now` is first run under the previous
    // conditions (the rotation's page count depends on them), so the result does not depend on how often tick() ran.
    // Returns true if the mode or page changed.
    bool set_conditions(const Conditions &conditions, std::uint64_t now) {
        const auto before = state();
        if (now > now_) now_ = now;
        apply();
        conditions_ = conditions;
        apply();
        return state() != before;
    }

    // Advance time. A `now` earlier than the last one is treated as equal to it. Returns true if the mode or page
    // changed.
    bool tick(std::uint64_t now) {
        const auto before = state();
        if (now > now_) now_ = now;
        apply();
        return state() != before;
    }

    // Returns true if the mode or page changed.
    bool swipe(SwipeDirection direction, std::uint64_t now) {
        const auto before = state();
        tick(now);
        switch (direction) {
        case SwipeDirection::Up:
        case SwipeDirection::Down: {
            const auto next = step_mode(direction == SwipeDirection::Up ? 1 : -1);
            if (next != mode_) enter(next);
            break;
        }
        case SwipeDirection::Left:
        case SwipeDirection::Right:
            if (mode_ == Mode::SpeedRpm || mode_ == Mode::Radar) {
                enter(mode_ == Mode::SpeedRpm ? Mode::Radar : Mode::SpeedRpm);
                break;
            }
            if (mode_ != Mode::Telemetry) break;
            page_ = static_cast<Page>((static_cast<unsigned>(page_) + (direction == SwipeDirection::Left ? 1 : pages() - 1)) %
                                      pages());
            paused_ = true;
            pause_until_ = now_ + resume_after_;
            break;
        }
        apply();
        return state() != before;
    }

    void tap(std::uint64_t now) { tick(now); }

    // Go to `mode` without a gesture (the route switch of mfd/gen3_route.hpp). Entering Telemetry starts on Health with a
    // fresh dwell, as a swipe does. Codes is refused (and nothing changes) while no codes are present. Returns true if the
    // mode or page changed.
    bool jump_to(Mode mode, std::uint64_t now) {
        const auto before = state();
        tick(now);
        if (mode != mode_ && allowed(mode)) enter(mode);
        apply();
        return state() != before;
    }

private:
    unsigned state() const { return static_cast<unsigned>(mode_) * max_page_count + static_cast<unsigned>(page_); }
    unsigned pages() const { return conditions_.codes_present ? max_page_count : page_count; }

    bool allowed(Mode m) const {
        return (m != Mode::Codes || conditions_.codes_present) && (m != Mode::MapNav || conditions_.map_nav);
    }

    // The vertical order. Radar steps from Speed and RPM's place and is never a stop of its own.
    Mode step_mode(int delta) const {
        static constexpr Mode cycle[] = {Mode::Telemetry, Mode::SpeedRpm, Mode::Hybrid, Mode::Navigation, Mode::MapNav, Mode::Codes};
        constexpr int n = static_cast<int>(sizeof(cycle) / sizeof(cycle[0]));
        const Mode from = mode_ == Mode::Radar ? Mode::SpeedRpm : mode_;
        int index = 0;
        for (int i = 0; i < n; ++i)
            if (cycle[i] == from) index = i;
        for (int i = 0; i < n; ++i) {
            index = (index + delta + n) % n;
            if (allowed(cycle[index])) return cycle[index];
        }
        return mode_;
    }

    void enter(Mode mode) {
        mode_ = mode;
        page_ = Page::Health;
        since_ = now_;
        paused_ = false;
    }

    void apply() {
        if (mode_ == Mode::Codes && !conditions_.codes_present) enter(Mode::Telemetry);
        if (mode_ == Mode::MapNav && !conditions_.map_nav) enter(Mode::Telemetry);
        if (mode_ != Mode::Telemetry) return;
        if (page_ == Page::Codes && !conditions_.codes_present) {
            page_ = Page::Health;
            since_ = now_;
        }
        if (paused_) {
            if (now_ < pause_until_) return;
            paused_ = false;
            since_ = pause_until_;  // a fresh dwell from the end of the pause
        }
        const auto steps = (now_ - since_) / dwell_;
        if (steps) {
            page_ = static_cast<Page>((static_cast<std::uint64_t>(page_) + steps) % pages());
            since_ += steps * dwell_;
        }
    }

    Mode mode_ = Mode::Telemetry;
    Page page_ = Page::Health;
    bool paused_ = false;
    Conditions conditions_{};
    std::uint64_t now_;
    std::uint64_t since_;
    std::uint64_t pause_until_ = 0;
    std::uint64_t dwell_;
    std::uint64_t resume_after_;
};
} // namespace mfd::gen3
