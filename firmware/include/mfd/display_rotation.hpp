// Display rotation (ADR-021): the face is drawn upright into a 466 x 466 "logical" frame and turned on its way to the
// panel, so that it sits level when the housing holds the board at an angle (owner, 2026-12-11: USB port at about 4
// o'clock; the picture was upright with the port at 6 o'clock).
//
// ANGLES. The panel's native orientation (no rotation at all) is upright with the USB port at 9 o'clock. The code that
// shipped until now turned the picture a quarter turn so that it was upright with the port at 6 o'clock (LVGL's
// LV_DISP_ROT_270, inherited from the vendor example): that fixed quarter turn is wiring_deg = 90. On top of it,
// MFD_DISPLAY_ROTATION_DEG is the user-facing angle: the clockwise turn of the picture as the rider sees it, facing the
// screen, measured from that old upright. 0 is today's image and touch mapping, exactly (host-tested). 60 is the bike:
// the port at 4 o'clock is 60 degrees anticlockwise of 6 o'clock, so the picture is turned 60 degrees clockwise to
// cancel it. The one rotation applied is wiring_deg + MFD_DISPLAY_ROTATION_DEG = 150 degrees clockwise from native.
//
// FRAMES. Logical: what LVGL draws, upright, origin top-left, x right, y down. Physical: the panel's own memory frame
// (what esp_lcd_panel_draw_bitmap addresses). Without rotation the existing mapping is physical (H-1-ly, lx) for
// logical (lx, ly): a quarter turn that is part of how the panel is wired. The extra angle is added on top of it.
//
// Every function below is a template on the user-facing angle, defaulting to MFD_DISPLAY_ROTATION_DEG, so a test can
// instantiate 0 and 60 in one build.
//
// Portable and allocation-free: no ESP-IDF or LVGL headers, fixed-point only, so the host tests and the renderer use
// the same code as the board. Pixels are RGB565; set Swap when the frame holds LVGL's CONFIG_LV_COLOR_16_SWAP byte
// order (the board's does) so that the blend works on real channel values.
#pragma once

#include <cstddef>
#include <cstdint>

#ifndef MFD_DISPLAY_ROTATION_DEG
#define MFD_DISPLAY_ROTATION_DEG 60 // clockwise, rider's view; one constant for v1 and v2
#endif

namespace mfd::display_rotation {

constexpr int panel_size = 466;     // both axes, pixels
constexpr int rotation_deg = MFD_DISPLAY_ROTATION_DEG;
constexpr int wiring_deg = 90;      // the fixed quarter turn between the logical and the physical frame
constexpr std::int32_t one = 1 << 16; // Q16

struct Point {
    int x;
    int y;
};
struct Rect { // inclusive corners, as lv_area_t
    int x1;
    int y1;
    int x2;
    int y2;
};

namespace detail {
// constexpr sine and cosine of an angle in degrees (Taylor series after reduction to [-180, 180]); no libm, so the
// table is built at compile time on every target.
constexpr double reduce(double deg) {
    while (deg > 180.0) deg -= 360.0;
    while (deg < -180.0) deg += 360.0;
    return deg;
}
constexpr double sin_deg(double deg) {
    const double pi = 3.14159265358979323846;
    const double x = reduce(deg) * pi / 180.0;
    double term = x, sum = x;
    for (int n = 1; n < 20; ++n) {
        term *= -x * x / ((2.0 * n) * (2.0 * n + 1.0));
        sum += term;
    }
    return sum;
}
constexpr double cos_deg(double deg) { return sin_deg(deg + 90.0); }
constexpr std::int32_t q16(double v) { return static_cast<std::int32_t>(v * 65536.0 + (v < 0 ? -0.5 : 0.5)); }
} // namespace detail

// Per-pixel step of the inverse map for one total angle: source = centre + R(-theta) (p - centre).
struct Inverse {
    std::int32_t c; // cos(theta), Q16
    std::int32_t s; // sin(theta), Q16
};
constexpr Inverse inverse_for(int theta_deg) {
    return {detail::q16(detail::cos_deg(theta_deg)), detail::q16(detail::sin_deg(theta_deg))};
}
template <int Deg = rotation_deg> constexpr Inverse to_logical() { return inverse_for(wiring_deg + Deg); } // physical -> logical

// Q16 coordinate of the middle of the panel in pixel-centre units: (466 - 1) / 2 = 232.5, exact.
constexpr std::int64_t centre_q16 = static_cast<std::int64_t>(panel_size - 1) * (one / 2);
constexpr int circle_r2x4 = panel_size * panel_size; // (2r)^2 with r = 233 (the panel is a circle in its square)

// Is the physical pixel inside the round panel? Pixel centres against radius 233 about the middle.
constexpr bool inside_circle(int px, int py) {
    const long dx = 2L * px - (panel_size - 1), dy = 2L * py - (panel_size - 1);
    return dx * dx + dy * dy <= static_cast<long>(circle_r2x4);
}

// Source position, Q16 pixel-centre units, for the physical pixel (px, py): the start of a row and the per-pixel step
// along it. x advances the source by (c, -s) per pixel and y by (s, c).
struct Sample {
    std::int64_t x;
    std::int64_t y;
};
constexpr Sample source_of(Inverse inv, int px, int py) {
    const std::int64_t dx2 = 2LL * px - (panel_size - 1), dy2 = 2LL * py - (panel_size - 1); // half-pixel units
    return {centre_q16 + (static_cast<std::int64_t>(inv.c) * dx2 + static_cast<std::int64_t>(inv.s) * dy2) / 2,
            centre_q16 + (-static_cast<std::int64_t>(inv.s) * dx2 + static_cast<std::int64_t>(inv.c) * dy2) / 2};
}
constexpr int nearest(std::int64_t q16v) { return static_cast<int>((q16v + (one / 2)) >> 16); }
constexpr bool in_frame(int v) { return v >= 0 && v < panel_size; }

// Which logical pixel does the physical pixel show (nearest)? Valid is false when it falls outside the frame.
struct Mapped {
    Point p;
    bool valid;
};
template <int Deg = rotation_deg> constexpr Mapped physical_to_logical(int px, int py) {
    const Sample s = source_of(to_logical<Deg>(), px, py);
    const Point p{nearest(s.x), nearest(s.y)};
    return {p, in_frame(p.x) && in_frame(p.y)};
}

// The forward map, for the dirty-area box and for tests: where does the logical pixel go (nearest)?
template <int Deg = rotation_deg> constexpr Point logical_to_physical(int lx, int ly) {
    constexpr Inverse to_logical = display_rotation::to_logical<Deg>();
    // physical = centre + R(theta) (logical - centre), theta = wiring + rotation.
    const std::int64_t dx2 = 2LL * lx - (panel_size - 1), dy2 = 2LL * ly - (panel_size - 1);
    const std::int64_t px = centre_q16 + (static_cast<std::int64_t>(to_logical.c) * dx2 - static_cast<std::int64_t>(to_logical.s) * dy2) / 2;
    const std::int64_t py = centre_q16 + (static_cast<std::int64_t>(to_logical.s) * dx2 + static_cast<std::int64_t>(to_logical.c) * dy2) / 2;
    return {nearest(px), nearest(py)};
}

// Touch. The controller reports in the panel's own frame, the frame the pixels are sent in. LVGL's 270-degree software
// rotation, which this replaces, turned those raw points into logical ones (lv_indev.c: a half turn, then the quarter
// turn swap), i.e. (x, y) -> (y, H-1-x). A touch is therefore mapped with the display's own inverse, wiring quarter turn
// included: with rotation_deg at 0 it is exactly LVGL's formula, and with the angle it is the point the display draws
// under the finger. The point is clamped into the frame (rounding at the rim of the circle can land one pixel outside
// it); valid is false when the raw touch is outside the round panel.
struct Touch {
    Point p;
    bool valid;
};
template <int Deg = rotation_deg> constexpr Touch touch_to_logical(int tx, int ty) {
    const Sample s = source_of(to_logical<Deg>(), tx, ty);
    Point p{nearest(s.x), nearest(s.y)};
    if (p.x < 0) p.x = 0;
    if (p.x > panel_size - 1) p.x = panel_size - 1;
    if (p.y < 0) p.y = 0;
    if (p.y > panel_size - 1) p.y = panel_size - 1;
    return {p, inside_circle(tx, ty)};
}

// The physical box (inclusive, clipped to the panel) that covers a logical dirty area after rotation, grown by
// margin pixels for the filter's reach and the nearest-pixel rounding. Even-aligned like the panel's rounder_cb
// (the SH8601 takes even start and odd end coordinates).
template <int Deg = rotation_deg> constexpr Rect physical_bounds(Rect r, int margin) {
    const Point corners[4] = {logical_to_physical<Deg>(r.x1, r.y1), logical_to_physical<Deg>(r.x2, r.y1),
                              logical_to_physical<Deg>(r.x1, r.y2), logical_to_physical<Deg>(r.x2, r.y2)};
    Rect b{corners[0].x, corners[0].y, corners[0].x, corners[0].y};
    for (int i = 1; i < 4; ++i) {
        if (corners[i].x < b.x1) b.x1 = corners[i].x;
        if (corners[i].y < b.y1) b.y1 = corners[i].y;
        if (corners[i].x > b.x2) b.x2 = corners[i].x;
        if (corners[i].y > b.y2) b.y2 = corners[i].y;
    }
    b.x1 -= margin;
    b.y1 -= margin;
    b.x2 += margin;
    b.y2 += margin;
    if (b.x1 < 0) b.x1 = 0;
    if (b.y1 < 0) b.y1 = 0;
    if (b.x2 > panel_size - 1) b.x2 = panel_size - 1;
    if (b.y2 > panel_size - 1) b.y2 = panel_size - 1;
    b.x1 &= ~1;
    b.y1 &= ~1;
    b.x2 |= 1;
    b.y2 |= 1;
    return b;
}

namespace detail {
template <bool Swap> inline std::uint16_t load(std::uint16_t v) { return Swap ? static_cast<std::uint16_t>((v >> 8) | (v << 8)) : v; }
// 5-bit alpha blend of two RGB565 pixels, channel-parallel: a = weight of p, 0..32.
inline std::uint16_t mix(std::uint16_t p, std::uint16_t q, std::uint32_t a) {
    const std::uint32_t mask = 0x07E0F81Fu;
    const std::uint32_t pp = (p | (static_cast<std::uint32_t>(p) << 16)) & mask;
    const std::uint32_t qq = (q | (static_cast<std::uint32_t>(q) << 16)) & mask;
    const std::uint32_t m = (qq + (((pp - qq) * a) >> 5)) & mask;
    return static_cast<std::uint16_t>(m | (m >> 16));
}
} // namespace detail

enum class Filter { Nearest, Bilinear };

// Fill the physical rows y1..y2 and columns x1..x2 of area into out (row-major, width x2-x1+1, out[0] = (x1, y1)) from
// the logical frame (row-major, panel_size per row). Pixels outside the round panel are written 0 without sampling
// (nothing shows there). The caller sizes out for the area. Returns the number of pixels sampled (inside the circle).
template <bool Swap, Filter F, int Deg = rotation_deg>
std::size_t rotate_area(const std::uint16_t *logical, std::uint16_t *out, Rect area) {
    constexpr Inverse to_logical = display_rotation::to_logical<Deg>();
    const int w = area.x2 - area.x1 + 1;
    std::size_t sampled = 0;
    for (int py = area.y1; py <= area.y2; ++py) {
        Sample s = source_of(to_logical, area.x1, py);
        std::uint16_t *dst = out + static_cast<std::size_t>(py - area.y1) * w;
        for (int i = 0; i < w; ++i, s.x += to_logical.c, s.y -= to_logical.s) {
            const int px = area.x1 + i;
            if (!inside_circle(px, py)) {
                dst[i] = 0;
                continue;
            }
            ++sampled;
            if (F == Filter::Nearest) {
                int lx = nearest(s.x), ly = nearest(s.y);
                lx = lx < 0 ? 0 : (lx > panel_size - 1 ? panel_size - 1 : lx);
                ly = ly < 0 ? 0 : (ly > panel_size - 1 ? panel_size - 1 : ly);
                dst[i] = logical[static_cast<std::size_t>(ly) * panel_size + lx];
            } else {
                // Source coordinate of the pixel's centre: floor + fraction. Pixel (x, y) covers [x-.5, x+.5], and the
                // indices are centre positions, so the four neighbours are floor() and floor()+1 directly.
                std::int64_t fx = s.x, fy = s.y;
                int x0 = static_cast<int>(fx >> 16), y0 = static_cast<int>(fy >> 16);
                const std::uint32_t ax = static_cast<std::uint32_t>((fx & 0xFFFF) >> 11); // 0..31
                const std::uint32_t ay = static_cast<std::uint32_t>((fy & 0xFFFF) >> 11);
                int x1 = x0 + 1, y1 = y0 + 1;
                x0 = x0 < 0 ? 0 : (x0 > panel_size - 1 ? panel_size - 1 : x0);
                x1 = x1 < 0 ? 0 : (x1 > panel_size - 1 ? panel_size - 1 : x1);
                y0 = y0 < 0 ? 0 : (y0 > panel_size - 1 ? panel_size - 1 : y0);
                y1 = y1 < 0 ? 0 : (y1 > panel_size - 1 ? panel_size - 1 : y1);
                const std::uint16_t *r0 = logical + static_cast<std::size_t>(y0) * panel_size;
                const std::uint16_t *r1 = logical + static_cast<std::size_t>(y1) * panel_size;
                const std::uint16_t top = detail::mix(detail::load<Swap>(r0[x1]), detail::load<Swap>(r0[x0]), ax);
                const std::uint16_t bot = detail::mix(detail::load<Swap>(r1[x1]), detail::load<Swap>(r1[x0]), ax);
                const std::uint16_t v = detail::mix(bot, top, ay);
                dst[i] = detail::load<Swap>(v);
            }
        }
    }
    return sampled;
}

// Copy a flushed logical area (LVGL's draw buffer, tightly packed, width x2-x1+1) into the logical frame.
inline void store_area(std::uint16_t *logical, const std::uint16_t *px, Rect a) {
    const int w = a.x2 - a.x1 + 1;
    for (int y = a.y1; y <= a.y2; ++y)
        for (int x = 0; x < w; ++x) logical[static_cast<std::size_t>(y) * panel_size + a.x1 + x] = px[static_cast<std::size_t>(y - a.y1) * w + x];
}

} // namespace mfd::display_rotation
