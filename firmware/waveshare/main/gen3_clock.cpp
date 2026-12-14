#include "gen3_clock.hpp"
#ifdef MFD_POD_LISTEN
#include "pod_listen.h"
#endif
#include "mfd/gen2_format.hpp"
#include "mfd/hmi.hpp"
#include <cstdio>

using namespace mfd;
using namespace mfd::gen2;

std::string gen3_clock_text(const ApplicationSnapshot &s) {
    auto clock = display_clock(s.timestamp, s.clock);
#ifdef MFD_POD_LISTEN
    // Pod stand-in: without trusted time, show the RE app's local time. Without MFD_POD_LISTEN (live-nav) no pod symbol
    // is referenced and the clock is the trusted time only (CTS, RTC), or the `--:--` placeholder.
    unsigned pod_hour, pod_minute;
    if (clock.availability != ClockAvailability::Shown && pod_local_time(&pod_hour, &pod_minute)) {
        char text[24];
        if (s.clock.format == HourFormat::H24) {
            std::snprintf(text, sizeof(text), "%02u:%02u", pod_hour, pod_minute);
            clock.suffix.clear();
        } else {
            std::snprintf(text, sizeof(text), "%u:%02u", pod_hour % 12 == 0 ? 12 : pod_hour % 12, pod_minute);
            clock.suffix = pod_hour < 12 ? "AM" : "PM";
        }
        clock.text = text;
    }
#endif
    return clock_text(clock);
}

bool gen3_is_day(const ApplicationSnapshot &s) {
    auto d = hmi::derive(s);
#ifdef MFD_POD_LISTEN
    // Without trusted time the day/night theme follows the app's local time, as the clock does.
    unsigned app_hour, app_minute;
    if (display_clock(s.timestamp, s.clock).availability != ClockAvailability::Shown &&
        pod_local_time(&app_hour, &app_minute))
        d.theme = hmi::theme_for_minute(app_hour * 60u + app_minute, hmi::HmiConfig{}.schedule);
#endif
    return d.theme == hmi::Theme::Day;
}
