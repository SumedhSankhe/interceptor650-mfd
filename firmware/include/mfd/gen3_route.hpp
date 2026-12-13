#pragma once
// Gen3 route switch: which mode the face goes to when a route starts and at each turn, and when a phone call shrinks to a
// banner (owner-agreed spec, 2026-12-13; docs/research/mfd-hmi-gen3.md "Route start and per-turn pull-back").
// Portable and deterministic: no I/O, no clock, no allocation. The caller feeds it the outputs of GuidanceHold and
// CruiseGate (mfd/gen3.hpp) on every render and applies the mode it returns with Navigator::jump_to.
//
// Route start. Guidance goes Live when no route was running: after Status or Offline, at boot with a route already running,
// or when the link comes back after the Reconnecting grace has run out. NOT a start: the link returning inside the grace
// (Reconnecting, then Live), the app moving to its next step, or a reroute (the app's Rerouting state sits between two Live
// spells and does not end the route). On a start Telemetry, SpeedRpm and Codes go to Navigation; Navigation and Hybrid stay.
//
// Route end. Nothing switches.
//
// Pull-back. During a route, a step that has handed over from the cruise view to the turn arrow (CruiseGate::turn_shown:
// about 1 mi or 60 s, placeholders) pulls a rider who is on Telemetry, SpeedRpm or Codes back to the last-used nav screen,
// once for that step. A step already inside that range when it arrives has no cruise phase and is pulled at once. A rider
// who swipes away again during the same step stays there until the next step. Navigation and Hybrid are never pulled off.
// The last-used nav screen is tracked per route: Navigation, unless the rider was on Hybrid when the route started, and
// after that whichever of the two they were last on. Steps are told apart as CruiseGate tells them apart, so a distance
// that drops out and returns, or a reroute, counts as a new step.
//
// Call banner. A call during a route stays a full-screen takeover while the next turn is far away, and becomes a compact
// banner once the step has handed over to the turn arrow (and stays one for the rest of the step). The banner exists only
// on Navigation and Hybrid, whose layouts have room for it; anywhere else the call stays full screen.
#include "mfd/gen3.hpp"
#include "mfd/gen3_navigator.hpp"
#include <cstdint>
#include <optional>

namespace mfd::gen3 {

class RouteSwitch {
public:
    // Call after GuidanceHold::update and CruiseGate::update on every render. `state` is the app's navigation state (only
    // Rerouting matters here). Returns the mode to switch to, if any.
    std::optional<Mode> update(GuidanceView view, NavState state, const CruiseGate &gate, Mode mode) {
        bool start = false;
        if (view == GuidanceView::Live) {
            start = !in_route_;
            in_route_ = true;
        } else if (view == GuidanceView::Reconnecting || (view == GuidanceView::Status && state == NavState::Rerouting && in_route_)) {
            // the route is still running: a short drop inside the grace, or a reroute
        } else {
            in_route_ = false;
        }
        if (!in_route_) return std::nullopt;

        if (start) {
            last_nav_ = mode == Mode::Hybrid ? Mode::Hybrid : Mode::Navigation;
            handled_ = 0;
        } else if (is_nav(mode)) {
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
    static bool is_nav(Mode m) { return m == Mode::Navigation || m == Mode::Hybrid; }
    static bool away(Mode m) { return !is_nav(m); }

    bool in_route_ = false;
    Mode last_nav_ = Mode::Navigation;
    std::uint32_t handled_ = 0;  // the step serial that has had its pull-back
};

}  // namespace mfd::gen3
