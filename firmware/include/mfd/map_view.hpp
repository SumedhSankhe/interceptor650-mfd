#pragma once
// States of the Nav++ screen (the phone's map video, owner decision 2026-12-13, ADR-024): which of seven explicit
// pictures the face draws, decided from the Wi-Fi/K1G link, the navigation source and the age of the newest decoded
// picture. Portable and deterministic: no I/O, no clock of its own, no allocation. Nothing here shows stale data as
// fresh: a held picture is only ever "Live" when a picture was decoded after the decoder last resumed and is young.
//
//   NoPhone     the access point is up and no phone has joined (no station, no session)
//   Connecting  a phone has joined, or a handshake is under way, but no K1G session is up yet
//   LinkLost    the session is up and the phone has stopped sending packets
//   Live        link up and a picture decoded since the decoder resumed, no older than live_max_age_ms
//   Stalled     link up, a picture is held but not fresh: shown with a stale mark. Either the decoder has just resumed
//               (the next keyframe is at most about 1 s away, the phone sends one a second) or pictures stopped coming
//   TextArrow   link up, no usable picture, a fresh navigation step: the arrow and the distance in text
//   NoRoute     link up, no usable picture and no fresh step (no route yet, or nothing received yet)
//
// Thresholds are PLACEHOLDERS (4 pictures a second, a keyframe each second: 6-app-source.md); the ride log records the
// picture ages so they can be tuned.
#include <cstdint>

namespace mfd::mapnav {

enum class MapState : std::uint8_t { NoPhone, Connecting, LinkLost, Live, Stalled, TextArrow, NoRoute };

inline constexpr std::uint64_t live_max_age_ms = 2000;   // PLACEHOLDER: a picture younger than this, decoded while shown, is live
inline constexpr std::uint64_t hold_max_age_ms = 10000;  // PLACEHOLDER: a held picture older than this is not shown at all
inline constexpr std::uint64_t resume_grace_ms = 3000;   // PLACEHOLDER: after the decoder resumes, an old picture is held this long for the next keyframe

struct MapInputs {
    unsigned stations = 0;            // Wi-Fi stations joined to the access point
    bool session_up = false;          // the K1G handshake completed and the session was not dropped
    bool link_up = false;             // session up and a packet arrived recently (nav::NavState::link_up)
    bool guidance_fresh = false;      // a published navigation step is on show (Availability::Fresh)
    bool frame_held = false;          // a decoded picture is in the picture buffer
    bool frame_since_resume = false;  // that picture was decoded after the decoder last resumed (Nav++ came on screen)
    std::uint64_t frame_age_ms = 0;   // time since the newest picture was decoded (meaningful when frame_held)
    std::uint64_t resumed_ago_ms = 0; // time since the decoder last resumed (meaningful when frame_held)
};

inline constexpr MapState classify(const MapInputs &in) {
    if (!in.session_up) return in.stations ? MapState::Connecting : MapState::NoPhone;
    if (!in.link_up) return MapState::LinkLost;
    if (in.frame_held) {
        if (in.frame_since_resume && in.frame_age_ms <= live_max_age_ms) return MapState::Live;
        if (in.frame_age_ms <= hold_max_age_ms || in.resumed_ago_ms <= resume_grace_ms) return MapState::Stalled;
    }
    return in.guidance_fresh ? MapState::TextArrow : MapState::NoRoute;
}

inline constexpr const char *name(MapState s) {
    switch (s) {
    case MapState::NoPhone: return "no_phone";
    case MapState::Connecting: return "connecting";
    case MapState::LinkLost: return "link_lost";
    case MapState::Live: return "live";
    case MapState::Stalled: return "stalled";
    case MapState::TextArrow: return "text_arrow";
    case MapState::NoRoute: return "no_route";
    }
    return "?";
}

// Wording of each state, PLACEHOLDER (the owner will redo all labels): a headline and a subline, printable ASCII so the face's
// 32 and 22 px ASCII fonts draw them. Live has none; Stalled is the mark on the held picture; TextArrow's mark goes under the
// arrow.
inline constexpr const char *headline(MapState s) {
    switch (s) {
    case MapState::NoPhone: return "NO PHONE";
    case MapState::Connecting: return "CONNECTING";
    case MapState::LinkLost: return "LINK LOST";
    case MapState::NoRoute: return "NO ROUTE";
    case MapState::Stalled: return "OLD MAP";
    case MapState::TextArrow: return "NO MAP";
    case MapState::Live: break;
    }
    return "";
}
inline constexpr const char *subline(MapState s) {
    switch (s) {
    case MapState::NoPhone: return "Join the Wi-Fi";
    case MapState::Connecting: return "Phone joined";
    case MapState::LinkLost: return "No data from the phone";
    case MapState::NoRoute: return "Start a route in the app";
    case MapState::Stalled:
    case MapState::TextArrow:
    case MapState::Live: break;
    }
    return "";
}

// True when the picture is drawn (live or held).
inline constexpr bool shows_picture(MapState s) { return s == MapState::Live || s == MapState::Stalled; }

}  // namespace mfd::mapnav
