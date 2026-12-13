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
