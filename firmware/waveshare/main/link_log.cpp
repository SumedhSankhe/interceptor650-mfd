// Unified link log (link_log.h). Logging only; see include/mfd/link_stats.hpp for the counters and the line.
#include "link_log.h"
#include <cstdarg>
#include <cstdio>
#include "esp_log.h"
#include "esp_timer.h"
#include "mfd/link_stats.hpp"

namespace {
constexpr const char *TAG = "link";
mfd::link::Stats stats[2];  // indexed by link_src_t; about 80 bytes each

mfd::link::Stats &of(link_src_t s) { return stats[s == LINK_OBD ? 1 : 0]; }
std::uint32_t now_ms() { return static_cast<std::uint32_t>(esp_timer_get_time() / 1000); }
}  // namespace

extern "C" {

void link_event(link_src_t src, const char *ev, const char *fmt, ...) {
    char fields[152];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(fields, sizeof fields, fmt, ap);
    va_end(ap);
    ESP_LOGI(TAG, "LINK src=%s ev=%s %s", src == LINK_OBD ? "obd" : "phone", ev, fields);
}

void link_event_bare(link_src_t src, const char *ev) {
    ESP_LOGI(TAG, "LINK src=%s ev=%s", src == LINK_OBD ? "obd" : "phone", ev);
}

void link_note_connect(link_src_t src, int ready) {
    of(src).on_connect(ready ? mfd::link::State::Up : mfd::link::State::Linking);
}
void link_note_ready(link_src_t src) { of(src).set_state(mfd::link::State::Up); }
void link_note_down(link_src_t src) { of(src).set_state(mfd::link::State::Down); }
void link_note_disconnect(link_src_t src, int reason) { of(src).on_disconnect(reason); }
void link_note_rx(link_src_t src) { of(src).on_rx(now_ms()); }
void link_note_bad(link_src_t src) { of(src).on_bad(); }
void link_note_aux(link_src_t src) { of(src).on_aux(now_ms()); }

void link_stat_log(void) {
    char line[mfd::link::kMaxLine + 8];  // on the caller's stack: the OBD supervisor has 8 KB
    mfd::link::format_linkstat(line, sizeof line, of(LINK_PHONE), of(LINK_OBD), now_ms());
    ESP_LOGI(TAG, "%s", line);
}

}  // extern "C"
