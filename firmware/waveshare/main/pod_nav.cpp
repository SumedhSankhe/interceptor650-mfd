// Pod navigation into the application (MFD_POD_LISTEN only): the official app's navigation frames are translated
// by the portable mfd::pod::Translator (firmware/include/mfd/pod_navigation.hpp) into v1 navigation frames and
// ingested by the live application that the gen2 face draws. Only meanings the owner's captures confirm are used;
// everything else is "unavailable". Host task only (pod_listen.c calls in from the NimBLE host).
#include "obd_bench.hpp"
#include "pod_listen.h"
#include "pod_nav.hpp"
#include "mfd/pod_navigation.hpp"
#include "esp_timer.h"
#ifdef MFD_LINK_SPEED
#include "link_speed.h"
#endif
#include <mutex>

namespace {
mfd::pod::Translator translator;
std::uint64_t pod_link;  // the application's phone generation for the current pod link, 0 when none
std::mutex extras_lock;
PodNavExtras latest;     // guarded by extras_lock
} // namespace

extern "C" void pod_nav_link(bool up) {
    if (up == (pod_link != 0)) return;
    // The phone generation doubles as the v1 session id: it changes on every link, as Navigation requires.
    pod_link = obd_bench_phone_link(up);
    if (pod_link) translator.begin(static_cast<std::uint32_t>(pod_link));
    else translator.end();
    std::lock_guard<std::mutex> guard(extras_lock);
    latest = PodNavExtras{};  // extras belong to one link
}

extern "C" int pod_nav_frame(const uint8_t *frame, size_t size) {
    if (const auto fields = mfd::pod::split_navigation(frame, size)) {
        const auto extras = mfd::pod::extras_from(*fields);
        const auto now = std::uint64_t(esp_timer_get_time() / 1000);
        std::lock_guard<std::mutex> guard(extras_lock);
        if (extras.warning != mfd::pod::PhoneWarning::None) {
            latest.warning = extras.warning;
            latest.warning_ms = now;
        } else {
            latest.valid = true;
            latest.extras = extras;
            latest.received_ms = now;
#ifdef MFD_LINK_SPEED
            link_speed_note_guidance();  // navigation is active while guidance frames arrive (mfd/link_speed.hpp)
#endif
        }
    }
    const auto v1 = translator.translate(frame, size);
    if (!v1) return POD_NAV_NOT_APPLIED;
    mfd::NavigationEvent event{};
    event.bytes = *v1;
    event.size = v1->size();
    event.phone_link = pod_link;
    if (!obd_bench_navigation(event)) return POD_NAV_REJECTED;
    return (*v1)[1];  // the v1 state that was applied
}

PodNavExtras pod_nav_extras() {
    std::lock_guard<std::mutex> guard(extras_lock);
    return latest;
}
