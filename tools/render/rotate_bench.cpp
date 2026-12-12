// Host bench and self-check for firmware/include/mfd/display_rotation.hpp (Phase 1 prototype).
// Prints: (1) exact identities (0 degrees equals LVGL's 270 mapping; forward and inverse agree; touch and display use
// the same turn), (2) host time per area for Nearest and Bilinear. The times are x86 in a container: they show the
// relative cost of the two filters and how it scales with the area, NOT the ESP32-S3's time (PSRAM reads, 240 MHz,
// no big caches). Build: g++ -O2 -std=c++17 -Ifirmware/include tools/render/rotate_bench.cpp
#include "mfd/display_rotation.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <vector>

using namespace mfd::display_rotation;

static int fails;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

template <class F> static double time_us(F f, int reps) {
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < reps; ++i) f();
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / reps;
}

int main() {
    std::printf("rotation_deg=%d wiring=%d cos_q16=%d sin_q16=%d\n", rotation_deg, wiring_deg, to_logical.c, to_logical.s);

    // Identities that do not depend on the angle constant.
    constexpr Inverse zero = inverse_for(wiring_deg + 0);
    static_assert(zero.c == 0 && zero.s == one, "0 deg + wiring is exactly the quarter turn");
    // With the angle at 0 the display map is LVGL's 270: logical (lx, ly) is shown at physical (H-1-ly, lx).
    for (int py : {0, 1, 100, 232, 233, 465}) {
        for (int px : {0, 3, 200, 465}) {
            const mfd::display_rotation::Sample s = source_of(zero, px, py);
            CHECK(nearest(s.x) == py);
            CHECK(nearest(s.y) == panel_size - 1 - px);
        }
    }
    // Forward then inverse returns to within one pixel for every logical pixel inside the circle (nearest rounding twice).
    int worst = 0;
    for (int ly = 0; ly < panel_size; ++ly)
        for (int lx = 0; lx < panel_size; ++lx) {
            if (!inside_circle(lx, ly)) continue;
            const Point p = logical_to_physical(lx, ly);
            if (!in_frame(p.x) || !in_frame(p.y)) continue;
            const Mapped m = physical_to_logical(p.x, p.y);
            const int e = std::max(std::abs(m.p.x - lx), std::abs(m.p.y - ly));
            if (e > worst) worst = e;
        }
    std::printf("roundtrip worst error = %d px\n", worst);
    CHECK(worst <= 1);
    // Every pixel inside the circle samples a source pixel inside the frame, whatever the angle (the circle maps onto
    // itself), so no black wedges appear.
    int outside = 0;
    for (int py = 0; py < panel_size; ++py)
        for (int px = 0; px < panel_size; ++px)
            if (inside_circle(px, py) && !physical_to_logical(px, py).valid) ++outside;
    std::printf("circle pixels whose source is outside the frame = %d\n", outside);
    CHECK(outside == 0);
    // Touch uses the display's own turn: the logical point a touch means is the point the display draws under it.
    // Module-frame position m shows logical R(-rotation) m; the display map without the wiring quarter turn.
    {
        const Touch t = touch_to_logical(232, 100); // above the centre in the module frame
        std::printf("touch (232,100) -> logical (%d,%d)\n", t.p.x, t.p.y);
    }

    // Timing.
    std::vector<std::uint16_t> frame(panel_size * panel_size);
    for (std::size_t i = 0; i < frame.size(); ++i) frame[i] = static_cast<std::uint16_t>(i * 2654435761u >> 16);
    std::vector<std::uint16_t> out(panel_size * panel_size);
    struct Area { const char *name; Rect logical; } areas[] = {
        {"full panel", {0, 0, 465, 465}},
        {"half panel (233 rows strip)", {0, 0, 465, 232}},
        {"116-row buffer", {0, 100, 465, 215}},
        {"speed digits 200x100", {133, 183, 332, 282}},
        {"narrow 40x120", {100, 60, 139, 179}},
        {"badge 60x30", {20, 20, 79, 49}},
    };
    for (const Area &a : areas) {
        const Rect b = physical_bounds(a.logical, 2);
        const double n = time_us([&] { rotate_area<true, Filter::Nearest>(frame.data(), out.data(), b); }, 20);
        const double bl = time_us([&] { rotate_area<true, Filter::Bilinear>(frame.data(), out.data(), b); }, 20);
        const std::size_t sampled = rotate_area<true, Filter::Nearest>(frame.data(), out.data(), b);
        std::printf("%-30s logical %3dx%-3d -> physical box %3dx%-3d sampled=%6zu  nearest %8.1f us  bilinear %8.1f us\n", a.name,
                    a.logical.x2 - a.logical.x1 + 1, a.logical.y2 - a.logical.y1 + 1, b.x2 - b.x1 + 1, b.y2 - b.y1 + 1, sampled, n, bl);
    }
    std::printf(fails ? "SELF-CHECK FAILED\n" : "self-check ok\n");
    return fails ? 1 : 0;
}
