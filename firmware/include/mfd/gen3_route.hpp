#pragma once
// Gen3 route switch: which mode the face goes to when a route starts and at each turn, and when a phone call shrinks to a
// banner (owner-agreed spec, 2026-12-13; docs/research/mfd-hmi-gen3.md "Route start and per-turn pull-back").
// Portable and deterministic: no I/O, no clock, no allocation. The caller feeds it the outputs of GuidanceHold and
// CruiseGate (mfd/gen3.hpp) on every render and applies the mode it returns with Navigator::jump_to.
//
// Route start. Guidance goes Live when no route was running: after Status or Offline, at boot with a route already running,
// or when the link comes back after the Reconnecting grace has run out. NOT a start: the link returning inside the grace
// (Reconnecting, then Live; including the render or two in which the link is back and the app has sent no frame yet, which
// the Navigation model reports as Unavailable), the app moving to its next step, or a reroute (the app's Rerouting state sits
// between two Live spells and does not end the route). On a start Telemetry, SpeedRpm, Radar and Codes go to Navigation; Navigation, Hybrid
// and Nav++ (the map, MFD_MAPNAV images only) stay.
//
// Route end. Nothing switches.
//
// Pull-back. During a route, a step that has handed over from the cruise view to the turn arrow (CruiseGate::turn_shown:
// about 1 mi or 60 s, placeholders) pulls a rider who is on Telemetry, SpeedRpm, Radar or Codes back to the last-used nav screen,
// once for that step. A step already inside that range when it arrives has no cruise phase and is pulled at once. A rider
// who swipes away again during the same step stays there until the next step. Navigation, Hybrid and Nav++ are never pulled
// off. The last-used nav screen is tracked per route: Navigation, unless the rider was on Hybrid or Nav++ when the route
// started, and after that whichever of the three they were last on (owner, 2026-12-13: "whatever was previous, it should jump
// there"; Nav++ only exists in MFD_MAPNAV images, so `live` is unchanged). Steps are told apart as CruiseGate tells them apart, so a distance
// that drops out and returns, or a reroute, counts as a new step.
//
// Call banner. A call during a route stays a full-screen takeover while the next turn is far away, and becomes a compact
// banner once the step has handed over to the turn arrow (and stays one for the rest of the step). The banner exists only
// on Navigation and Hybrid, whose layouts have room for it; anywhere else, Nav++ included, the call stays full screen.
#include "mfd/gen3.hpp"
#include "mfd/gen3_navigator.hpp"
#include <cstdint>
#include <optional>

namespace mfd::gen3 {

class RouteSwitch {
public:
    static constexpr std::uint64_t default_grace_ms = GuidanceHold::default_grace_ms;

    explicit RouteSwitch(std::uint64_t grace_ms = default_grace_ms) : grace_(grace_ms) {}

    // True when a route that is running survives this render: the guidance is live, or held greyed inside its grace, or the
    // app is rerouting, or the link has come back and the app has sent no frame yet (the Navigation model reports
    // Unavailable until the first frame of the new link; measured on the board, 2026-12-13) and the grace since the drop has
    // not run out. The face keeps its CruiseGate step across such renders, so a step is the same step after a short drop.
    bool holds_route(GuidanceView view, NavState state, std::uint64_t now_ms) const {
        if (view == GuidanceView::Live || view == GuidanceView::Reconnecting) return true;
        if (!in_route_ || view != GuidanceView::Status) return false;
        if (state == NavState::Rerouting) return true;
        return state == NavState::Unavailable && lost_at_ && now_ms - *lost_at_ < grace_;
    }

    // Call after GuidanceHold::update and CruiseGate::update on every render. `state` is the app's navigation state. Returns
    // the mode to switch to, if any.
    std::optional<Mode> update(GuidanceView view, NavState state, const CruiseGate &gate, Mode mode, std::uint64_t now_ms) {
        if (now_ms < now_) now_ms = now_;  // an earlier time counts as the latest seen
        else now_ = now_ms;
        const bool held = holds_route(view, state, now_ms);
        bool start = false;
        if (view == GuidanceView::Live) {
            start = !in_route_;
            in_route_ = true;
            lost_at_.reset();
        } else if (held) {
            if (view == GuidanceView::Reconnecting && !lost_at_) lost_at_ = now_ms;
        } else {
            in_route_ = false;
            lost_at_.reset();
        }
        if (!in_route_) return std::nullopt;

        if (start) {
            last_nav_ = (mode == Mode::Hybrid || mode == Mode::MapNav) ? mode : Mode::Navigation;
            handled_ = 0;
        } else if (pull_target(mode)) {
            last_nav_ = mode;
        }
        if (view != GuidanceView::Live) return std::nullopt;  // the gate is not updated outside Live

        const auto step = gate.step_serial();
        const bool due = step != 0 && gate.turn_shown() && step != handled_;
        if (due) handled_ = step;  // used up even when the rider is already on a nav screen
        if ((start || due) && away(mode)) return last_nav_;
        return std::nullopt;
    }

    // True while a call is drawn as a banner: a route is running, the step's turn arrow is showing, and the mode has a banner
    // layout. Not meant for use before update() has run for the same render.
    bool call_banner(GuidanceView view, const CruiseGate &gate, Mode mode) const {
        return in_route_ && (view == GuidanceView::Live || view == GuidanceView::Reconnecting) && gate.turn_shown() && is_nav(mode);
    }

    bool in_route() const { return in_route_; }
    Mode last_nav() const { return last_nav_; }

private:
    static bool is_nav(Mode m) { return m == Mode::Navigation || m == Mode::Hybrid; }  // the modes with a call-banner layout
    static bool pull_target(Mode m) { return is_nav(m) || m == Mode::MapNav; }      // the screens a route returns the rider to
    static bool away(Mode m) { return !pull_target(m); }

    bool in_route_ = false;
    Mode last_nav_ = Mode::Navigation;
    std::uint32_t handled_ = 0;  // the step serial that has had its pull-back
    std::optional<std::uint64_t> lost_at_;  // when the guidance was first held greyed in this drop
    std::uint64_t now_ = 0, grace_;
};

}  // namespace mfd::gen3
