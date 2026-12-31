// Display rotation, board side (PROTOTYPE; see display_rotation_flush.h).
#include "display_rotation_flush.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <cstdio>
#include <cstring>
#define MFD_ROTATE_ATTR IRAM_ATTR // the rotation loop runs from internal RAM (about 2 KB; see docs/verification/display/display-rotation.md)
#include "mfd/display_rotation.hpp"
#include <cstring>

namespace dr = mfd::display_rotation;

static uint16_t *logical_frame;
// Dirty tiles (display_rotation.hpp): one flag per tile, and each tile's source footprint, kept in PSRAM (4 x int16 per tile).
static uint8_t dirty_tile[dr::tiles_y][dr::tiles_x];
static int16_t (*footprint)[4];  // [ty * tiles_x + tx] = x1, y1, x2, y2
static bool any_dirty;
static unsigned st_runs, st_tiles, st_job[2];
static int run_ty;

extern "C" bool mfd_rot_init(void)
{
    logical_frame = static_cast<uint16_t *>(heap_caps_calloc(dr::panel_size * dr::panel_size, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    footprint = static_cast<int16_t(*)[4]>(heap_caps_malloc(sizeof(int16_t[4]) * dr::tiles_x * dr::tiles_y, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!logical_frame || !footprint) return false;
    for (int ty = 0; ty < dr::tiles_y; ++ty)
        for (int tx = 0; tx < dr::tiles_x; ++tx) {
            const dr::Rect f = dr::tile_visible(tx, ty) ? dr::tile_footprint(tx, ty) : dr::Rect{1, 1, 0, 0}; // invisible: empty
            int16_t *e = footprint[ty * dr::tiles_x + tx];
            e[0] = (int16_t)f.x1; e[1] = (int16_t)f.y1; e[2] = (int16_t)f.x2; e[3] = (int16_t)f.y2;
        }
    return true;
}

extern "C" uint16_t *mfd_rot_frame(void) { return logical_frame; }

extern "C" void mfd_rot_store(int x1, int y1, int x2, int y2, const uint16_t *pixels)
{
    dr::store_area(logical_frame, pixels, dr::Rect{x1, y1, x2, y2});
    mfd_rot_note(x1, y1, x2, y2);
}

extern "C" void mfd_rot_note(int x1, int y1, int x2, int y2)
{
    for (int ty = 0; ty < dr::tiles_y; ++ty)
        for (int tx = 0; tx < dr::tiles_x; ++tx) {
            const int16_t *e = footprint[ty * dr::tiles_x + tx];
            if (e[0] <= x2 && x1 <= e[2] && e[1] <= y2 && y1 <= e[3]) {
                dirty_tile[ty][tx] = 1;
                any_dirty = true;
            }
        }
}

extern "C" void mfd_rot_stats(unsigned *runs, unsigned *tiles, unsigned *j0, unsigned *j1)
{
    *runs = st_runs; *tiles = st_tiles; *j0 = st_job[0]; *j1 = st_job[1];
    st_runs = st_tiles = st_job[0] = st_job[1] = 0;
}

extern "C" bool mfd_rot_runs_next(int *x1, int *y1, int *x2, int *y2)
{
    if (!any_dirty) return false;
    for (; run_ty < dr::tiles_y; ++run_ty) {
        uint8_t *row = dirty_tile[run_ty];
        int tx = 0;
        while (tx < dr::tiles_x && !row[tx]) ++tx;
        if (tx == dr::tiles_x) continue;
        int end = tx;
        for (int t = tx + 1; t < dr::tiles_x; ++t) { // join across a gap of one clean tile
            if (row[t]) end = t;
            else if (t + 1 < dr::tiles_x && !row[t + 1]) break;
        }
        const dr::Rect a = dr::tile_rect(tx, run_ty), z = dr::tile_rect(end, run_ty);
        *x1 = a.x1; *y1 = a.y1; *x2 = z.x2; *y2 = a.y2;
        for (int t = tx; t <= end; ++t) row[t] = 0;
        ++st_runs;
        st_tiles += (unsigned)(end - tx + 1);
        return true;
    }
    any_dirty = false;
    run_ty = 0;
    return false;
}

// The filter's reach is one source pixel; the nearest-pixel rounding of a corner adds one more.
#ifdef MFD_DISPLAY_ROTATION_NEAREST
#define MFD_ROT_FILTER dr::Filter::Nearest
#else
#define MFD_ROT_FILTER dr::Filter::Bilinear
#endif

#ifdef MFD_DISPLAY_ROTATION_EXPERIMENT
// Measurement only (variant live-alerts-rotx): `rotx N` on the console picks the loop, then `swipe up|down` times a full
// refresh with it. 0 the shipped loop (tiled, bilinear); 1 tiled nearest; 2 row-wise bilinear (the previous loop);
// 3 no sampling (zero fill: the cost of everything but the loop); 4 row-wise bilinear with every source index folded into
// a 32 x 32 pixel corner of the frame (cache-hot: the same arithmetic without the PSRAM traffic); 5 as 4, nearest.
static int experiment_mode;
static unsigned long n_flat, n_mix;
static uint16_t hotbuf[40 * 40];  // internal copy of the 32 x 32 corner (6, 7: the same loop reading internal RAM instead of the PSRAM frame)
extern "C" void mfd_rot_experiment(int mode)
{
    if (mode == 9) {
        printf("ROTX flat=%lu mix=%lu\n", n_flat, n_mix);
        n_flat = n_mix = 0;
        return;
    }
    experiment_mode = mode;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 40; ++x) hotbuf[y * 40 + x] = logical_frame[y * dr::panel_size + x];
}

template <bool Hot, bool Nearest, bool Internal = false>
static void IRAM_ATTR rowwise(const uint16_t *logical, uint16_t *out, dr::Rect area)
{
    constexpr dr::Inverse inv = dr::to_logical<>();
    const int w = area.x2 - area.x1 + 1;
    for (int py = area.y1; py <= area.y2; ++py) {
        uint16_t *dst = out + (size_t)(py - area.y1) * w;
        const int32_t dy2 = 2 * py - (dr::panel_size - 1);
        const int32_t rem = dr::panel_size * dr::panel_size - dy2 * dy2;
        int lo = area.x2 + 1, hi = area.x2;
        if (rem >= 0) {
            const int dxmax = (int)dr::detail::isqrt((uint32_t)rem);
            lo = (dr::panel_size - dxmax) >> 1;
            hi = (dr::panel_size - 1 + dxmax) >> 1;
            if (lo < area.x1) lo = area.x1;
            if (hi > area.x2) hi = area.x2;
        }
        for (int i = 0; i < w; ++i) dst[i] = 0;
        if (lo > hi) continue;
        const dr::Sample s0 = dr::source_of(inv, lo, py);
        int32_t fx = (int32_t)s0.x, fy = (int32_t)s0.y;
        uint16_t *d = dst + (lo - area.x1);
        for (int i = 0; i <= hi - lo; ++i, fx += inv.c, fy -= inv.s) {
            int x0 = fx >> 16, y0 = fy >> 16;
            if (Hot) { x0 &= 31; y0 &= 31; }
            else {
                x0 = x0 < 0 ? 0 : (x0 > dr::panel_size - 2 ? dr::panel_size - 2 : x0);
                y0 = y0 < 0 ? 0 : (y0 > dr::panel_size - 2 ? dr::panel_size - 2 : y0);
            }
            const int stride = Internal ? 40 : dr::panel_size;
            const uint16_t *p = (Internal ? hotbuf : logical_frame) + (size_t)y0 * stride + x0;
            if (Nearest) { d[i] = p[0]; continue; }
            const uint16_t a = p[0], b = p[1], c = p[stride], e = p[stride + 1];
            if (__builtin_expect(a == b && b == c && c == e, 1)) { d[i] = a; ++n_flat; continue; }
            __asm__ volatile("" ::: "memory");
            ++n_mix;
            const uint32_t ax = (uint32_t)((fx >> 11) & 31), ay = (uint32_t)((fy >> 11) & 31);
            const uint16_t top = dr::detail::mix(dr::detail::load<true>(b), dr::detail::load<true>(a), ax);
            const uint16_t bot = dr::detail::mix(dr::detail::load<true>(e), dr::detail::load<true>(c), ax);
            d[i] = dr::detail::load<true>(dr::detail::mix(bot, top, ay));
        }
    }
    (void)logical;
}
#endif

#ifdef MFD_DISPLAY_ROTATION_VERIFY
static uint16_t *shadow;
extern "C" void mfd_rot_verify_sent(int x1, int y1, int x2, int y2, const uint16_t *strip)
{
    if (!shadow) shadow = static_cast<uint16_t *>(heap_caps_calloc(dr::panel_size * dr::panel_size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!shadow) return;
    const int w = x2 - x1 + 1;
    for (int y = y1; y <= y2; ++y)
        memcpy(&shadow[(size_t)y * dr::panel_size + x1], &strip[(size_t)(y - y1) * w], (size_t)w * 2);
}
extern "C" unsigned mfd_rot_verify_check(uint16_t *scratch)
{
    if (!shadow) return 0;
    unsigned bad = 0;
    for (int y = 0; y < dr::panel_size; y += 12) {
        const int ye = y + 11 < dr::panel_size ? y + 11 : dr::panel_size - 1;
        mfd_rot_render(0, y, dr::panel_size - 1, ye, scratch);
        for (int r = 0; r <= ye - y; ++r)
            for (int x = 0; x < dr::panel_size; ++x)
                if (dr::inside_circle(x, y + r) && scratch[(size_t)r * dr::panel_size + x] != shadow[(size_t)(y + r) * dr::panel_size + x]) ++bad;
    }
    return bad;
}
#endif

static volatile bool fast_quality;
extern "C" void mfd_rot_set_fast(bool fast) { fast_quality = fast; }

extern "C" void IRAM_ATTR mfd_rot_render(int x1, int y1, int x2, int y2, uint16_t *out)
{
#ifdef MFD_DISPLAY_ROTATION_EXPERIMENT
    const dr::Rect a{x1, y1, x2, y2};
    switch (experiment_mode) {
    case 1: dr::rotate_area<true, dr::Filter::Nearest>(logical_frame, out, a); return;
    case 2: rowwise<false, false>(logical_frame, out, a); return;
    case 3: for (int i = 0; i < (x2 - x1 + 1) * (y2 - y1 + 1); ++i) out[i] = 0; return;
    case 4: rowwise<true, false>(logical_frame, out, a); return;
    case 5: rowwise<true, true>(logical_frame, out, a); return;
    case 6: rowwise<true, false, true>(logical_frame, out, a); return;
    case 7: rowwise<true, true, true>(logical_frame, out, a); return;
    default: break;
    }
#endif
    if (fast_quality)
        dr::rotate_area<true, dr::Filter::Nearest>(logical_frame, out, dr::Rect{x1, y1, x2, y2});
    else
        dr::rotate_area<true, MFD_ROT_FILTER>(logical_frame, out, dr::Rect{x1, y1, x2, y2});
}

// ---- the second core ----------------------------------------------------------------------------------------------------
// One worker per core (priority above the LVGL task, blocked when idle); the caller hands the lower half of a strip to the one
// on the other core and does the upper half itself. Only this task talks to the panel; the workers only compute.
struct Job {
    int x1, y1, x2, y2; uint16_t *out;
#ifdef MFD_ROT_COMPOSE
    mfd_rot_compose_fn compose; void *context; // null: rotate the frame
#endif
};
static Job job[2];
static SemaphoreHandle_t go[2], done[2];

static void worker(void *arg)
{
    const int core = (int)(intptr_t)arg;
    for (;;) {
        xSemaphoreTake(go[core], portMAX_DELAY);
#ifdef MFD_ROT_COMPOSE
        if (job[core].compose) job[core].compose(job[core].context, job[core].x1, job[core].y1, job[core].x2, job[core].y2, job[core].out);
        else
#endif
        mfd_rot_render(job[core].x1, job[core].y1, job[core].x2, job[core].y2, job[core].out);
        xSemaphoreGive(done[core]);
    }
}

extern "C" void mfd_rot_workers_start(void)
{
    for (int c = 0; c < 2; ++c) {
        go[c] = xSemaphoreCreateBinary();
        done[c] = xSemaphoreCreateBinary();
        xTaskCreatePinnedToCore(worker, c ? "rotw1" : "rotw0", 2560, (void *)(intptr_t)c, 5, nullptr, c);
    }
}

extern "C" void mfd_rot_render_par(int x1, int y1, int x2, int y2, uint16_t *out)
{
    const int rows = y2 - y1 + 1;
    if (rows < 4 || !go[0]) {
        mfd_rot_render(x1, y1, x2, y2, out);
        return;
    }
    const int other = xPortGetCoreID() ? 0 : 1;
    int half = (rows / 2) & ~1; // even, as the panel needs
    const int w = x2 - x1 + 1;
    job[other] = Job{};
    job[other].x1 = x1; job[other].y1 = y1 + half; job[other].x2 = x2; job[other].y2 = y2; job[other].out = out + (size_t)half * w;
    ++st_job[other];
    xSemaphoreGive(go[other]);
    mfd_rot_render(x1, y1, x2, y1 + half - 1, out);
    xSemaphoreTake(done[other], portMAX_DELAY);
}

#ifdef MFD_ROT_COMPOSE
extern "C" void mfd_rot_picture(const uint16_t *upright, uint16_t *turned)
{
    for (int y = 0; y < dr::panel_size; y += 8) {
        const int ye = y + 7 < dr::panel_size ? y + 7 : dr::panel_size - 1;
        dr::rotate_area<true, MFD_ROT_FILTER>(upright, turned + (size_t)y * dr::panel_size, dr::Rect{0, y, dr::panel_size - 1, ye});
    }
}

extern "C" void mfd_rot_compose_par(mfd_rot_compose_fn compose, void *context, int x1, int y1, int x2, int y2, uint16_t *out)
{
    const int half = (y2 - y1 + 1) / 2, other = xPortGetCoreID() ? 0 : 1;
    if (!half || !go[0]) {
        compose(context, x1, y1, x2, y2, out);
        return;
    }
    job[other] = Job{x1, y1 + half, x2, y2, out + (size_t)half * (x2 - x1 + 1), compose, context};
    xSemaphoreGive(go[other]);
    compose(context, x1, y1, x2, y1 + half - 1, out);
    xSemaphoreTake(done[other], portMAX_DELAY);
}
#endif

extern "C" bool mfd_rot_touch(int tx, int ty, int *lx, int *ly)
{
    const dr::Touch t = dr::touch_to_logical(tx, ty);
    *lx = t.p.x;
    *ly = t.p.y;
    return t.valid;
}
