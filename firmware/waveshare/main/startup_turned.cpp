// The ribbon of the pre-turned startup animation (MFD_STARTUP_TURNED), straight to the panel. Timing as in startup_animation.c.
#include "startup_turned.h"
#include "display_rotation_flush.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mfd/ribbon_turned.hpp"
#include <algorithm>
#include <cstdlib>
#include <new>

using Ribbon = mfd::RibbonTurned<>;
static_assert(MFD_ROT_TILE_ROWS == mfd::display_rotation::tiles_y);

extern "C" bool startup_turned_ribbon(const uint16_t *cover, const uint16_t *under) {
    constexpr int side = mfd::display_rotation::panel_size;
    constexpr int64_t total_us = 900000, span_us = total_us * 55 / 100, max_delay_us = total_us - span_us;
    void *memory = heap_caps_malloc(sizeof(Ribbon), MALLOC_CAP_INTERNAL);
    if (!memory) return false;
    auto *ribbon = new (memory) Ribbon;
    ribbon->begin(cover, under);
    unsigned frames = 0;
    int64_t longest = 0, last = 0, busy = 0;
    const int64_t start = esp_timer_get_time();
    for (bool end = false; !end;) {
        const int64_t t = esp_timer_get_time() - start;
        end = t >= total_us;
        unsigned moved = 0;
        for (int i = 0; i < Ribbon::strips; ++i) {
            const int rank = std::abs(2 * i - (Ribbon::strips - 1)); // the middle strips leave first
            const int64_t delay = (rank - 1) * max_delay_us / (Ribbon::strips - 2);
            const float p = std::clamp(float(t - delay) / float(span_us), 0.f, 1.f);
            const int x = (i % 2 ? -1 : 1) * int(p * p * p * side + .5f);
            if (x == ribbon->at(i)) continue;
            ribbon->move(i, x);
            moved |= 1u << i;
        }
        if (!moved) {
            vTaskDelay(1);
            continue;
        }
        uint16_t tiles[MFD_ROT_TILE_ROWS];
        for (int ty = 0; ty < MFD_ROT_TILE_ROWS; ++ty) tiles[ty] = ribbon->tiles(ty, moved);
        mfd_rot_show_tiles(tiles, [](void *r, int x1, int y1, int x2, int y2, uint16_t *out) { static_cast<const Ribbon *>(r)->compose(x1, y1, x2, y2, out); }, ribbon);
        const int64_t now = esp_timer_get_time();
        busy += now - start - t;
        if (last) longest = std::max(longest, now - last);
        last = now;
        ++frames;
    }
    ESP_LOGI("startup", "ribbon turned: frames=%u duration_us=%lld draw_avg_us=%lld gap_max_us=%lld", frames,
             (long long)(esp_timer_get_time() - start), (long long)(busy / (frames ? frames : 1)), (long long)longest);
    heap_caps_free(memory);
    return true;
}
