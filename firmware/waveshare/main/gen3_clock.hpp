#pragma once
// The clock text every gen3 screen shows and the day/night choice, with the Royal Enfield app's local time standing in
// when the board has no trusted time (MFD_POD_LISTEN, ADR-018). Split out of the gen3 face so the off-board render
// (tools/render) can supply both without the pod listener.
#include "mfd/application.hpp"
#include <string>

// Hours and minutes; unknown, unverified or unzoned time is the placeholder `--:--` (ADR-014). Without trusted time and
// with MFD_POD_LISTEN, the app's local time (owner, 2026-12-02; see pod_listen.c).
std::string gen3_clock_text(const mfd::ApplicationSnapshot &snapshot);

// Whether the day palette applies. The day/night theme follows the same stand-in time, so the 07:00/17:00 switch keeps
// working in `live`.
bool gen3_is_day(const mfd::ApplicationSnapshot &snapshot);

#ifdef MFD_MAPNAV
#include <cstdint>
#include <optional>
// The phone's local time of day, in seconds, from the K1G connect burst (06/06, MFD_MAPNAV; owner, 2026-12-13: whichever of this and the
// Current Time Service arrives). Set by the board's feed before each render; nothing until the first. With no trusted time (CTS, RTC) the
// clock and the day/night theme follow it, as they followed the Royal Enfield app's time before.
void gen3_clock_set_phone_time(std::optional<std::uint32_t> seconds_of_day);
#endif
