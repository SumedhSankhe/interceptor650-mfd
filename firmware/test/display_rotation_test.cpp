// Host tests for mfd/display_rotation.hpp (ADR-021): the coordinate maths of the display rotation and of the touch
// inverse. No LVGL, no board. The key identities:
//  - at 0 degrees the display mapping is exactly LVGL's LV_DISP_ROT_270 (checked against a verbatim copy of LVGL
//    8.3.11's draw_buf_rotate_90), and the touch mapping is the identity;
//  - at 60 degrees the picture is turned 60 degrees clockwise as the rider sees it, and a swipe keeps its meaning;
//  - a partial update of the rotated picture equals the full rotation of the changed frame, pixel for pixel.
#include "mfd/display_rotation.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace mfd::display_rotation;

namespace {
int failures;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

constexpr int N = panel_size;

std::uint32_t rng_state = 12345;
std::uint32_t rnd() {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}
std::vector<std::uint16_t> random_frame() {
    std::vector<std::uint16_t> f(N * N);
    for (auto &v : f) v = static_cast<std::uint16_t>(rnd());
    return f;
}
std::uint16_t bswap(std::uint16_t v) { return static_cast<std::uint16_t>((v >> 8) | (v << 8)); }

// LVGL 8.3.11 lv_refr.c draw_buf_rotate_90, copied verbatim, with invert_i = true (LV_DISP_ROT_270). It turns an
// area_w x area_h chunk into an area_h x area_w one in rot_buf.
void lvgl_rotate_270(int area_w, int area_h, const std::uint16_t *orig, std::uint16_t *rot_buf) {
    const std::uint32_t invert = static_cast<std::uint32_t>(area_w * area_h) - 1;
    const std::uint32_t initial_i = static_cast<std::uint32_t>((area_w - 1) * area_h);
    for (int y = 0; y < area_h; y++) {
        std::uint32_t i = initial_i + static_cast<std::uint32_t>(y);
        i = invert - i; // invert_i
        for (int x = 0; x < area_w; x++) {
            rot_buf[i] = *(orig++);
            i += static_cast<std::uint32_t>(area_h);
        }
    }
}

template <int Deg> void identity_at_zero() {
    static_assert(Deg == 0, "");
    // The inverse step is the exact quarter turn: no rounding in the table.
    static_assert(to_logical<0>().c == 0 && to_logical<0>().s == one, "wiring only");
    // Mapping, every pixel: physical (px, py) shows logical (py, N-1-px) (LVGL: logical (lx, ly) goes to (N-1-ly, lx)).
    for (int py = 0; py < N; ++py)
        for (int px = 0; px < N; ++px) {
            const Mapped m = physical_to_logical<0>(px, py);
            CHECK(m.valid && m.p.x == py && m.p.y == N - 1 - px);
        }
    for (int ly = 0; ly < N; ++ly)
        for (int lx = 0; lx < N; ++lx) {
            const Point p = logical_to_physical<0>(lx, ly);
            CHECK(p.x == N - 1 - ly && p.y == lx);
        }
    // Pixels, against LVGL's own routine on a whole frame (inside the circle: nothing shows outside it). Both filters;
    // bilinear has zero fractions at 0 degrees so it must be exact too. Swapped and plain byte order.
    const std::vector<std::uint16_t> frame = random_frame();
    std::vector<std::uint16_t> ref(N * N), out(N * N);
    lvgl_rotate_270(N, N, frame.data(), ref.data());
    const Rect all{0, 0, N - 1, N - 1};
    for (int variant = 0; variant < 4; ++variant) {
        std::fill(out.begin(), out.end(), 0xFFFF);
        std::vector<std::uint16_t> src = frame;
        if (variant & 2)
            for (auto &v : src) v = bswap(v);
        if (variant == 0) rotate_area<false, Filter::Nearest, 0>(src.data(), out.data(), all);
        if (variant == 1) rotate_area<false, Filter::Bilinear, 0>(src.data(), out.data(), all);
        if (variant == 2) rotate_area<true, Filter::Nearest, 0>(src.data(), out.data(), all);
        if (variant == 3) rotate_area<true, Filter::Bilinear, 0>(src.data(), out.data(), all);
        int bad = 0;
        for (int py = 0; py < N; ++py)
            for (int px = 0; px < N; ++px) {
                const std::uint16_t want = inside_circle(px, py) ? (variant & 2 ? bswap(ref[py * N + px]) : ref[py * N + px]) : 0;
                if (out[py * N + px] != want) ++bad;
            }
        CHECK(bad == 0);
    }
    // Touch, against LVGL 8.3.11's own formula (lv_indev.c, indev_pointer_proc, LV_DISP_ROT_270): a half turn, then the
    // quarter-turn swap. Every raw point of the panel.
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            int lx = N - x - 1, ly = N - y - 1; // the ROT_180 / ROT_270 half turn
            const int tmp = ly;                 // the ROT_90 / ROT_270 swap
            ly = lx;
            lx = N - tmp - 1;
            const Touch t = touch_to_logical<0>(x, y);
            CHECK(t.p.x == lx && t.p.y == ly);
            CHECK(t.valid == inside_circle(x, y));
        }
}

// Where the rider sees a logical point, through the module's quarter turn (see gen3_render.cpp save()): the module shows
// physical (px, py) at view position (py, N-1-px). View = the picture as seen with the port at 6 o'clock.
Point rider_view_of_logical(int lx, int ly) {
    const Point p = logical_to_physical<60>(lx, ly);
    return {p.y, N - 1 - p.x};
}

void sign_at_sixty() {
    // Logical top-centre goes 60 degrees clockwise about the middle: to the upper right. Radius 212.5, centre 232.5.
    const Point top = rider_view_of_logical(232, 20);
    CHECK(std::abs(top.x - 416) <= 2 && std::abs(top.y - 126) <= 2);
    // Logical right-centre (3 o'clock) goes to 5 o'clock (down and right).
    const Point right = rider_view_of_logical(445, 232);
    CHECK(std::abs(right.x - (233 + 106)) <= 2 && std::abs(right.y - (233 + 184)) <= 2);
    // Turning the picture 60 degrees clockwise and then the board 60 anticlockwise is level: the 12 o'clock mark of the
    // picture and the 12 o'clock of the view are 60 degrees apart, and the view of the top is 60 degrees clockwise.
}

void circle_maps_onto_itself() {
    for (int deg : {0, 30, 45, 60, 90, 150, 210}) {
        int outside = 0;
        // template over a few angles through a switch, so each is a compile-time constant
        for (int py = 0; py < N; ++py)
            for (int px = 0; px < N; ++px) {
                if (!inside_circle(px, py)) continue;
                const Sample s = source_of(inverse_for(wiring_deg + deg), px, py);
                if (!in_frame(nearest(s.x)) || !in_frame(nearest(s.y))) ++outside;
            }
        CHECK(outside == 0);
    }
}

void round_trip() {
    int worst = 0;
    for (int ly = 0; ly < N; ++ly)
        for (int lx = 0; lx < N; ++lx) {
            if (!inside_circle(lx, ly)) continue;
            const Point p = logical_to_physical<60>(lx, ly);
            if (!in_frame(p.x) || !in_frame(p.y)) continue; // the rounded corner of the circle
            const Mapped m = physical_to_logical<60>(p.x, p.y);
            worst = std::max(worst, std::max(std::abs(m.p.x - lx), std::abs(m.p.y - ly)));
        }
    CHECK(worst <= 1);
}

// The raw touch point for a position in the module view (x, y): the module shows physical (px, py) at view position
// (py, N-1-px), so view (x, y) is raw (N-1-y, x).
Touch touch_in_view(int vx, int vy) { return touch_to_logical<60>(N - 1 - vy, vx); }

void touch_at_sixty() {
    // A finger sees the picture upright; the module's own view is the picture turned 60 degrees clockwise. Swipe up in
    // the rider's frame: from the middle to 100 px above it; the view position of a rider-frame offset (0, -100) is
    // R60(0, -100) = (86.6, -50).
    const Touch start = touch_in_view(233, 233);
    const Touch up = touch_in_view(233 + 87, 233 - 50);
    CHECK(start.valid && up.valid);
    CHECK(std::abs(up.p.x - start.p.x) <= 1);                  // straight up in the picture
    CHECK(std::abs((start.p.y - up.p.y) - 100) <= 2);
    // Swipe right: offset (100, 0) is R60(100, 0) = (50, 86.6).
    const Touch right = touch_in_view(233 + 50, 233 + 87);
    CHECK(std::abs(right.p.y - start.p.y) <= 1);
    CHECK(std::abs((right.p.x - start.p.x) - 100) <= 2);
    const Touch down = touch_in_view(233 - 87, 233 + 50);
    CHECK(std::abs(down.p.x - start.p.x) <= 1 && std::abs((down.p.y - start.p.y) - 100) <= 2);
    const Touch left = touch_in_view(233 - 50, 233 - 87);
    CHECK(std::abs(left.p.y - start.p.y) <= 1 && std::abs((start.p.x - left.p.x) - 100) <= 2);
    // Every raw point is clamped into the frame (rounding at the rim), and only the round panel is valid.
    int outside_frame = 0, valid_mismatch = 0;
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            const Touch t = touch_to_logical<60>(x, y);
            if (!in_frame(t.p.x) || !in_frame(t.p.y)) ++outside_frame;
            if (t.valid != inside_circle(x, y)) ++valid_mismatch;
        }
    CHECK(outside_frame == 0 && valid_mismatch == 0);
    // The finger and the picture agree: the logical pixel a touch means is the one the display draws at that spot.
    int bad = 0;
    for (int py = 0; py < N; py += 3)
        for (int px = 0; px < N; px += 3) {
            if (!inside_circle(px, py)) continue;
            const Mapped shown = physical_to_logical<60>(px, py);
            const Touch t = touch_to_logical<60>(px, py);
            if (std::abs(shown.p.x - t.p.x) > 1 || std::abs(shown.p.y - t.p.y) > 1) ++bad;
        }
    CHECK(bad == 0);
}

template <Filter F, int Deg> void partial_equals_full() {
    std::vector<std::uint16_t> frame = random_frame();
    std::vector<std::uint16_t> full(N * N), partial(N * N);
    const Rect all{0, 0, N - 1, N - 1};
    rotate_area<true, F, Deg>(frame.data(), full.data(), all);
    partial = full;
    for (int trial = 0; trial < 40; ++trial) {
        // A random logical rectangle, even-aligned like the panel's rounder_cb.
        int x1 = static_cast<int>(rnd() % N), x2 = static_cast<int>(rnd() % N), y1 = static_cast<int>(rnd() % N), y2 = static_cast<int>(rnd() % N);
        if (x1 > x2) std::swap(x1, x2);
        if (y1 > y2) std::swap(y1, y2);
        const Rect r{x1 & ~1, y1 & ~1, x2 | 1, y2 | 1};
        const Rect lr{r.x1, r.y1, std::min(r.x2, N - 1), std::min(r.y2, N - 1)};
        for (int y = lr.y1; y <= lr.y2; ++y)
            for (int x = lr.x1; x <= lr.x2; ++x) frame[y * N + x] = static_cast<std::uint16_t>(rnd());
        // Send only the box: rotate it into a strip and write it over the old output.
        const Rect b = physical_bounds<Deg>(lr, 2);
        CHECK(b.x1 % 2 == 0 && b.y1 % 2 == 0 && b.x2 % 2 == 1 && b.y2 % 2 == 1);
        std::vector<std::uint16_t> strip(static_cast<std::size_t>(b.x2 - b.x1 + 1) * (b.y2 - b.y1 + 1));
        rotate_area<true, F, Deg>(frame.data(), strip.data(), b);
        for (int y = b.y1; y <= b.y2; ++y)
            for (int x = b.x1; x <= b.x2; ++x) partial[y * N + x] = strip[static_cast<std::size_t>(y - b.y1) * (b.x2 - b.x1 + 1) + (x - b.x1)];
        rotate_area<true, F, Deg>(frame.data(), full.data(), all);
        int bad = 0;
        for (int i = 0; i < N * N; ++i)
            if (partial[i] != full[i]) ++bad;
        CHECK(bad == 0);
        if (bad) return;
    }
}

// The board's loop (rotate_area) gives exactly the output of the plain per-pixel one (rotate_area_reference): whole panel and
// random areas, both filters, both byte orders, random noise and blocky frames (flat regions take the equal-neighbours copy).
template <bool Swap, Filter F, int Deg> void fast_equals_reference() {
    std::vector<std::uint16_t> noise = random_frame(), blocks(N * N);
    std::uint16_t colour[64];
    for (auto &c : colour) c = static_cast<std::uint16_t>(rnd());
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) blocks[y * N + x] = colour[((y / 13) * 7 + (x / 11)) % 64];
    for (int y = 100; y < 160; ++y) // some text-like fine detail inside the flat blocks
        for (int x = 150; x < 330; ++x) blocks[y * N + x] = static_cast<std::uint16_t>(rnd());
    for (const std::vector<std::uint16_t> *frame : {&noise, &blocks}) {
        std::vector<Rect> areas = {Rect{0, 0, N - 1, N - 1}};
        for (int t = 0; t < 25; ++t) {
            int x1 = static_cast<int>(rnd() % N), x2 = static_cast<int>(rnd() % N), y1 = static_cast<int>(rnd() % N), y2 = static_cast<int>(rnd() % N);
            if (x1 > x2) std::swap(x1, x2);
            if (y1 > y2) std::swap(y1, y2);
            areas.push_back(Rect{x1, y1, x2, y2}); // arbitrary (odd) edges, not only even-aligned ones
        }
        for (const Rect &a : areas) {
            std::vector<std::uint16_t> want(static_cast<std::size_t>(a.x2 - a.x1 + 1) * (a.y2 - a.y1 + 1)), got(want.size(), 0xABCD);
            const std::size_t n1 = rotate_area_reference<Swap, F, Deg>(frame->data(), want.data(), a);
            const std::size_t n2 = rotate_area<Swap, F, Deg>(frame->data(), got.data(), a);
            CHECK(n1 == n2);
            CHECK(want == got);
            if (want != got) return;
        }
    }
}

// Dirty tiles: after a change in a logical area, rotating only the tiles the footprint test marks dirty (the board's flush) gives the
// same panel image as rotating the whole frame, pixel for pixel; and the tile geometry is what the panel needs.
template <Filter F, int Deg> void tiles_equal_full() {
    for (int ty = 0; ty < tiles_y; ++ty)
        for (int tx = 0; tx < tiles_x; ++tx) {
            const Rect r = tile_rect(tx, ty);
            CHECK(r.x1 % 2 == 0 && r.y1 % 2 == 0 && r.x2 % 2 == 1 && r.y2 % 2 == 1);
            CHECK(r.y2 - r.y1 + 1 <= tile_h && r.x2 - r.x1 + 1 <= tile_w);
        }
    std::vector<std::uint16_t> frame = random_frame(), full(N * N), shown(N * N);
    const Rect all{0, 0, N - 1, N - 1};
    rotate_area<true, F, Deg>(frame.data(), full.data(), all);
    shown = full;
    int tiles_sent = 0, tiles_total = 0;
    for (int trial = 0; trial < 60; ++trial) {
        const int kind = trial % 3; // small, thin strip, wide
        int x1 = static_cast<int>(rnd() % N), y1 = static_cast<int>(rnd() % N);
        int w = kind == 0 ? 8 + static_cast<int>(rnd() % 40) : (kind == 1 ? 2 + static_cast<int>(rnd() % 6) : 100 + static_cast<int>(rnd() % 300));
        int h = kind == 0 ? 8 + static_cast<int>(rnd() % 40) : (kind == 1 ? 100 + static_cast<int>(rnd() % 300) : 2 + static_cast<int>(rnd() % 20));
        const Rect lr{x1 & ~1, y1 & ~1, std::min((x1 + w) | 1, N - 1), std::min((y1 + h) | 1, N - 1)};
        for (int y = lr.y1; y <= lr.y2; ++y)
            for (int x = lr.x1; x <= lr.x2; ++x) frame[y * N + x] = static_cast<std::uint16_t>(rnd());
        rotate_area<true, F, Deg>(frame.data(), full.data(), all);
        for (int ty = 0; ty < tiles_y; ++ty)
            for (int tx = 0; tx < tiles_x; ++tx) {
                ++tiles_total;
                if (!tile_visible(tx, ty)) continue;
                if (!intersects(tile_footprint<Deg>(tx, ty), lr)) continue;
                ++tiles_sent;
                const Rect t = tile_rect(tx, ty);
                std::vector<std::uint16_t> buf(static_cast<std::size_t>(t.x2 - t.x1 + 1) * (t.y2 - t.y1 + 1));
                rotate_area<true, F, Deg>(frame.data(), buf.data(), t);
                for (int y = t.y1; y <= t.y2; ++y)
                    for (int x = t.x1; x <= t.x2; ++x) shown[y * N + x] = buf[static_cast<std::size_t>(y - t.y1) * (t.x2 - t.x1 + 1) + (x - t.x1)];
            }
        int bad = 0;
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if (inside_circle(x, y) && shown[y * N + x] != full[y * N + x]) ++bad;
        CHECK(bad == 0);
        if (bad) return;
    }
    CHECK(tiles_sent < tiles_total / 2); // it does save work: well under half of the tile checks led to a send
}

void colour_exact() {
    // A flat colour stays that colour through bilinear at 60 degrees, in both byte orders (no tint, no darkening).
    for (std::uint16_t c : {std::uint16_t(0x0000), std::uint16_t(0xFFFF), std::uint16_t(0xF800), std::uint16_t(0x07E0), std::uint16_t(0x001F), std::uint16_t(0xFF9A)}) {
        std::vector<std::uint16_t> flat(N * N, c), flat_swapped(N * N, bswap(c)), out(N * N);
        rotate_area<false, Filter::Bilinear, 60>(flat.data(), out.data(), Rect{0, 0, N - 1, N - 1});
        int bad = 0;
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if (inside_circle(x, y) && out[y * N + x] != c) ++bad;
        CHECK(bad == 0);
        rotate_area<true, Filter::Bilinear, 60>(flat_swapped.data(), out.data(), Rect{0, 0, N - 1, N - 1});
        bad = 0;
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
                if (inside_circle(x, y) && out[y * N + x] != bswap(c)) ++bad;
        CHECK(bad == 0);
    }
    // Swapped input gives the swapped result of the plain computation.
    const std::vector<std::uint16_t> frame = random_frame();
    std::vector<std::uint16_t> swapped = frame, a(N * N), b(N * N);
    for (auto &v : swapped) v = bswap(v);
    rotate_area<false, Filter::Bilinear, 60>(frame.data(), a.data(), Rect{0, 0, N - 1, N - 1});
    rotate_area<true, Filter::Bilinear, 60>(swapped.data(), b.data(), Rect{0, 0, N - 1, N - 1});
    int bad = 0;
    for (int i = 0; i < N * N; ++i)
        if (bswap(a[i]) != b[i]) ++bad;
    CHECK(bad == 0);
}

void outside_circle_is_black() {
    std::vector<std::uint16_t> frame(N * N, 0xFFFF), out(N * N, 0x1234);
    const std::size_t sampled = rotate_area<false, Filter::Bilinear, 60>(frame.data(), out.data(), Rect{0, 0, N - 1, N - 1});
    CHECK(out[0] == 0 && out[N * N - 1] == 0);
    CHECK(sampled > 160000 && sampled < 175000); // pi * 233^2 = 170,550
}
} // namespace

int main() {
    identity_at_zero<0>();
    sign_at_sixty();
    circle_maps_onto_itself();
    round_trip();
    touch_at_sixty();
    partial_equals_full<Filter::Bilinear, 60>();
    partial_equals_full<Filter::Nearest, 60>();
    partial_equals_full<Filter::Bilinear, 0>();
    fast_equals_reference<true, Filter::Bilinear, 60>();
    fast_equals_reference<false, Filter::Bilinear, 60>();
    fast_equals_reference<true, Filter::Nearest, 60>();
    fast_equals_reference<true, Filter::Bilinear, 0>();
    fast_equals_reference<true, Filter::Bilinear, 45>();
    fast_equals_reference<true, Filter::Bilinear, 30>();
    fast_equals_reference<false, Filter::Nearest, 0>();
    tiles_equal_full<Filter::Bilinear, 60>();
    tiles_equal_full<Filter::Nearest, 60>();
    tiles_equal_full<Filter::Bilinear, 0>();
    colour_exact();
    outside_circle_is_black();
    static_assert(rotation_deg >= 0 && rotation_deg < 360, "the configured angle is in range");
    if (failures) {
        std::printf("display_rotation_test: %d FAILED\n", failures);
        return 1;
    }
    std::printf("display_rotation_test: ok (configured angle %d)\n", rotation_deg);
    return 0;
}
