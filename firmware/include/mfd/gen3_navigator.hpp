#pragma once
// Gen3 display navigation: the mode cycle, the telemetry page rotation and manual paging
// (docs/research/mfd-hmi-gen3.md, owner decisions of 2026-12-03). Portable and deterministic: no I/O, no clock of
// its own, no allocation. The caller supplies the monotonic time on every call.
//
// Modes and their cycle: Telemetry, SpeedRpm, Hybrid, Navigation, Codes, then back to Telemetry. Codes is in the
// cycle only while trouble codes are present (Conditions::codes_present).
//
// Gestures. SwipeDirection names the direction the finger travels across the glass.
//   * Vertical swipes change mode: Up moves to the NEXT mode, Down to the PREVIOUS one (as gen2).
//   * Horizontal swipes page the telemetry pages, only while the mode is Telemetry: Left moves to the NEXT page,
//     Right to the PREVIOUS one, wrapping (Health, Riding, Tuning). In any other mode they do nothing.
//   * Taps do nothing but advance time.
//
// Rotation. While the mode is Telemetry and rotation is not paused, the pages advance by one every `dwell_ms`
// (5 s), wrapping. Ticks may be sparse: the page advances by floor(elapsed / dwell) pages, so the result does not
// depend on how often tick() is called. There are no holds: no telemetry condition stops the rotation.
//
// Manual paging pauses the rotation. A horizontal swipe in Telemetry moves the page and pauses rotation for
// `resume_after_ms` (30 s, placeholder) counted from that swipe; each further horizontal swipe restarts the count.
// When the pause runs out, rotation resumes with a fresh dwell on the current page, counted from the moment the
// pause ended (not from the tick that noticed it). Leaving Telemetry ends the pause.
//
// Entering Telemetry from another mode starts on Health with a fresh dwell and rotation running. If the mode is
// Codes and codes_present becomes false, the next update moves to Telemetry the same way. Mode and page are not
// persisted across reboots: a new Navigator starts in Telemetry on Health.
#include <cstdint>

namespace mfd::gen3 {

enum class Mode : std::uint8_t { Telemetry, SpeedRpm, Hybrid, Navigation, Codes };
enum class Page : std::uint8_t { Health, Riding, Tuning };
inline constexpr unsigned mode_count = 5;
inline constexpr unsigned page_count = 3;

enum class SwipeDirection : std::uint8_t { Up, Down, Left, Right };

struct Conditions {
    bool codes_present = false;  // the trouble-code summary says codes are present and known
};

class Navigator {
public:
    static constexpr std::uint64_t default_dwell_ms = 5000;
    static constexpr std::uint64_t default_resume_after_ms = 30000;  // placeholder (gen3 record)

    explicit Navigator(std::uint64_t now_ms = 0, std::uint64_t dwell_ms = default_dwell_ms,
                       std::uint64_t resume_after_ms = default_resume_after_ms)
        : now_(now_ms), since_(now_ms), dwell_(dwell_ms ? dwell_ms : default_dwell_ms),
          resume_after_(resume_after_ms ? resume_after_ms : default_resume_after_ms) {}

    Mode mode() const { return mode_; }
    Page page() const { return page_; }
    // True while manual paging has paused the telemetry rotation.
    bool paused() const { return mode_ == Mode::Telemetry && paused_; }

    // Store the current conditions and apply them at `now`. Returns true if the mode or page changed.
    bool set_conditions(const Conditions &conditions, std::uint64_t now) {
        conditions_ = conditions;
        return tick(now);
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
            if (mode_ != Mode::Telemetry) break;
            page_ = static_cast<Page>((static_cast<unsigned>(page_) + (direction == SwipeDirection::Left ? 1 : page_count - 1)) %
                                      page_count);
            paused_ = true;
            pause_until_ = now_ + resume_after_;
            break;
        }
        apply();
        return state() != before;
    }

    void tap(std::uint64_t now) { tick(now); }

private:
    unsigned state() const { return static_cast<unsigned>(mode_) * page_count + static_cast<unsigned>(page_); }

    Mode step_mode(int delta) const {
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
        page_ = Page::Health;
        since_ = now_;
        paused_ = false;
    }

    void apply() {
        if (mode_ == Mode::Codes && !conditions_.codes_present) enter(Mode::Telemetry);
        if (mode_ != Mode::Telemetry) return;
        if (paused_) {
            if (now_ < pause_until_) return;
            paused_ = false;
            since_ = pause_until_;  // a fresh dwell from the end of the pause
        }
        const auto pages = (now_ - since_) / dwell_;
        if (pages) {
            page_ = static_cast<Page>((static_cast<std::uint64_t>(page_) + pages) % page_count);
            since_ += pages * dwell_;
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
