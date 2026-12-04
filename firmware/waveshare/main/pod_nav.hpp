#pragma once
// Gen3 navigation extras from the Royal Enfield app (MFD_POD_LISTEN only): what the v1 navigation frame cannot
// carry (the "then" maneuver, the proximity step, the route distance remaining, units, phone warnings). pod_nav.cpp
// records them from the host task; the face reads a copy from the LVGL task.
#include "mfd/pod_navigation.hpp"
#include <cstdint>

struct PodNavExtras {
    bool valid = false;                 // a guidance frame has been seen on the current link
    mfd::pod::Extras extras;            // from the latest guidance frame
    std::uint64_t received_ms = 0;      // monotonic time of that frame
    mfd::pod::PhoneWarning warning = mfd::pod::PhoneWarning::None;  // the latest warning frame, if any
    std::uint64_t warning_ms = 0;       // monotonic time of that warning frame
};

PodNavExtras pod_nav_extras();
