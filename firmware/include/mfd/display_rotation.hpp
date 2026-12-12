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
#include <cstring>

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

// The hot loops are forced inline so that one attribute on rotate_area (MFD_ROTATE_ATTR, for example IRAM_ATTR on the
// board) covers all of their code.
#if defined(__GNUC__)
#define MFD_ROT_INLINE inline __attribute__((always_inline))
#else
#define MFD_ROT_INLINE inline
#endif
// GCC at -O2 turns the equal-neighbours test into a select and computes the three blends for every pixel first (measured on the
// board: about 74 cycles per pixel, no faster than never testing). The empty asm with a memory clobber at the start of the blend
// branch keeps the blends from being hoisted above the test, so the flat pixels really skip them.
#if defined(__GNUC__)
#define MFD_ROT_BLEND_BARRIER() __asm__ volatile("" ::: "memory")
#define MFD_ROT_LIKELY(c) __builtin_expect(!!(c), 1)
#else
#define MFD_ROT_BLEND_BARRIER() ((void)0)
#define MFD_ROT_LIKELY(c) (c)
#endif
#ifndef MFD_ROTATE_ATTR
#define MFD_ROTATE_ATTR
#endif

namespace detail {
template <bool Swap> MFD_ROT_INLINE std::uint16_t load(std::uint16_t v) { return Swap ? static_cast<std::uint16_t>((v >> 8) | (v << 8)) : v; }
// 5-bit alpha blend of two RGB565 pixels, channel-parallel: a = weight of p, 0..32.
MFD_ROT_INLINE std::uint16_t mix(std::uint16_t p, std::uint16_t q, std::uint32_t a) {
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
//
// rotate_area_reference is the plain per-pixel implementation (64-bit coordinates, a circle test and clamps per pixel). It
// is kept as the specification: rotate_area below must give exactly its output (tests).
template <bool Swap, Filter F, int Deg = rotation_deg>
std::size_t rotate_area_reference(const std::uint16_t *logical, std::uint16_t *out, Rect area) {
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


// Dirty tracking in the panel's frame. The physical frame is cut into tiles of tile_w x tile_h pixels (the last column and
// row are narrower); a logical area that changed makes dirty exactly the tiles whose source footprint touches it, and only
// those are rotated and sent. A tile's footprint is the logical box its pixels read (corners through the inverse map, grown
// by 2 for the nearest-pixel rounding and the bilinear neighbours), so no changed pixel is ever missed; the box of a tile
// 60 degrees off is a little larger than the tile, which is the price of the rotation.
constexpr int tile_w = 32;
constexpr int tile_h = 12; // the strip height of the board's flush (an even number)
constexpr int tiles_x = (panel_size + tile_w - 1) / tile_w;
constexpr int tiles_y = (panel_size + tile_h - 1) / tile_h;
constexpr Rect tile_rect(int tx, int ty) {
    Rect r{tx * tile_w, ty * tile_h, tx * tile_w + tile_w - 1, ty * tile_h + tile_h - 1};
    if (r.x2 > panel_size - 1) r.x2 = panel_size - 1;
    if (r.y2 > panel_size - 1) r.y2 = panel_size - 1;
    return r;
}
constexpr bool intersects(const Rect &a, const Rect &b) { return a.x1 <= b.x2 && b.x1 <= a.x2 && a.y1 <= b.y2 && b.y1 <= a.y2; }
// Does any pixel of the tile lie inside the round panel? (A tile entirely in a corner is never sent.)
constexpr bool tile_visible(int tx, int ty) {
    const Rect r = tile_rect(tx, ty);
    // the point of the box nearest the middle, in doubled coordinates: pixel centres at 2 p - (N-1)
    const long cx = panel_size - 1;
    long nx = 2L * r.x1 - cx, mx = 2L * r.x2 - cx, ny = 2L * r.y1 - cx, my = 2L * r.y2 - cx;
    const long dx = (nx <= 0 && mx >= 0) ? 0 : (nx > 0 ? nx : -mx);
    const long dy = (ny <= 0 && my >= 0) ? 0 : (ny > 0 ? ny : -my);
    return dx * dx + dy * dy <= static_cast<long>(circle_r2x4);
}
template <int Deg = rotation_deg> constexpr Rect tile_footprint(int tx, int ty) {
    const Rect r = tile_rect(tx, ty);
    const Point c[4] = {physical_to_logical<Deg>(r.x1, r.y1).p, physical_to_logical<Deg>(r.x2, r.y1).p,
                        physical_to_logical<Deg>(r.x1, r.y2).p, physical_to_logical<Deg>(r.x2, r.y2).p};
    Rect b{c[0].x, c[0].y, c[0].x, c[0].y};
    for (int i = 1; i < 4; ++i) {
        if (c[i].x < b.x1) b.x1 = c[i].x;
        if (c[i].y < b.y1) b.y1 = c[i].y;
        if (c[i].x > b.x2) b.x2 = c[i].x;
        if (c[i].y > b.y2) b.y2 = c[i].y;
    }
    b.x1 -= 2; b.y1 -= 2; b.x2 += 2; b.y2 += 2;
    if (b.x1 < 0) b.x1 = 0;
    if (b.y1 < 0) b.y1 = 0;
    if (b.x2 > panel_size - 1) b.x2 = panel_size - 1;
    if (b.y2 > panel_size - 1) b.y2 = panel_size - 1;
    return b;
}

namespace detail {
// floor(sqrt(v)) for v >= 0.
inline std::uint32_t isqrt(std::uint32_t v) {
    std::uint32_t r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}
inline std::int32_t floor_div(std::int32_t a, std::int32_t b) { // b > 0
    return a / b - ((a % b != 0) && (a < 0));
}
// The i in [0, count) with 0 <= f0 + d * i < limit, as a range [lo, hi]; empty when lo > hi.
inline void safe_range(std::int32_t f0, std::int32_t d, std::int32_t limit, int count, int &lo, int &hi) {
    lo = 0;
    hi = count - 1;
    if (d == 0) {
        if (f0 < 0 || f0 >= limit) hi = -1;
        return;
    }
    std::int32_t a, b; // i must satisfy a <= i <= b
    if (d > 0) {
        a = -floor_div(f0, d);                      // ceil(-f0 / d)
        b = floor_div(limit - 1 - f0, d);
    } else {
        a = -floor_div(limit - 1 - f0, -d);          // from f0 + d i <= limit - 1
        b = floor_div(f0, -d);                       // from f0 + d i >= 0
    }
    if (a > lo) lo = static_cast<int>(a);
    if (b < hi) hi = static_cast<int>(b);
}
// One output pixel from a source position in Q16, every index clamped into the frame (the rim of the circle).
template <bool Swap, Filter F>
MFD_ROT_INLINE std::uint16_t sample_clamped(const std::uint16_t *logical, std::int32_t fx, std::int32_t fy) {
    constexpr int last = panel_size - 1;
    if (F == Filter::Nearest) {
        int lx = (fx + (one / 2)) >> 16, ly = (fy + (one / 2)) >> 16;
        lx = lx < 0 ? 0 : (lx > last ? last : lx);
        ly = ly < 0 ? 0 : (ly > last ? last : ly);
        return logical[static_cast<std::size_t>(ly) * panel_size + lx];
    }
    int x0 = fx >> 16, y0 = fy >> 16;
    const std::uint32_t ax = static_cast<std::uint32_t>((fx & 0xFFFF) >> 11), ay = static_cast<std::uint32_t>((fy & 0xFFFF) >> 11);
    int x1 = x0 + 1, y1 = y0 + 1;
    x0 = x0 < 0 ? 0 : (x0 > last ? last : x0);
    x1 = x1 < 0 ? 0 : (x1 > last ? last : x1);
    y0 = y0 < 0 ? 0 : (y0 > last ? last : y0);
    y1 = y1 < 0 ? 0 : (y1 > last ? last : y1);
    const std::uint16_t *r0 = logical + static_cast<std::size_t>(y0) * panel_size;
    const std::uint16_t *r1 = logical + static_cast<std::size_t>(y1) * panel_size;
    const std::uint16_t top = mix(load<Swap>(r0[x1]), load<Swap>(r0[x0]), ax);
    const std::uint16_t bot = mix(load<Swap>(r1[x1]), load<Swap>(r1[x0]), ax);
    return load<Swap>(mix(bot, top, ay));
}
} // namespace detail

// The same result as rotate_area_reference, made for the board:
//  - 32-bit Q16 source coordinates (they fit: every source is within a few hundred pixels of the frame);
//  - the round panel's span of each row computed once (nothing outside it is sampled);
//  - no index clamps where the four neighbours are known to be inside the frame (only the few pixels at the rim take the
//    clamped path);
//  - for the bilinear filter, a pixel whose four neighbours are equal is copied (a blend of equal pixels is that pixel,
//    exactly), which covers the flat backgrounds and fills of the face;
//  - tiles: the area is walked in blocks of up to rotate_tile_w columns by up to 8 rows. Rotated by 60 degrees, one output
//    row reads a source line that crosses hundreds of source rows, far more cache lines than the board's 32 KB data cache
//    holds, so walking whole rows reads the PSRAM frame again and again; a block's source is a few dozen rows by a few
//    dozen pixels and stays in the cache.
constexpr int rotate_tile_w = 32;
constexpr int rotate_tile_rows = 8;

template <bool Swap, Filter F, int Deg = rotation_deg>
MFD_ROTATE_ATTR std::size_t rotate_area(const std::uint16_t *logical, std::uint16_t *out, Rect area) {
    constexpr Inverse inv = display_rotation::to_logical<Deg>();
    constexpr std::int32_t limit = static_cast<std::int32_t>(panel_size - 1) << 16;
    const int w = area.x2 - area.x1 + 1;
    std::size_t sampled = 0;
    for (int ry = area.y1; ry <= area.y2; ry += rotate_tile_rows) {
        const int rows = (area.y2 - ry + 1) < rotate_tile_rows ? (area.y2 - ry + 1) : rotate_tile_rows;
        int lo[rotate_tile_rows], hi[rotate_tile_rows], sa[rotate_tile_rows], sb[rotate_tile_rows];
        std::int32_t fx0[rotate_tile_rows], fy0[rotate_tile_rows];
        // Per row: the circle span, the safe (clamp-free) span inside it, and the source position at the span's first pixel.
        for (int r = 0; r < rows; ++r) {
            const int py = ry + r;
            std::uint16_t *dst = out + static_cast<std::size_t>(py - area.y1) * w;
            const std::int32_t dy2 = 2 * py - (panel_size - 1);
            const std::int32_t rem = static_cast<std::int32_t>(panel_size) * panel_size - dy2 * dy2;
            lo[r] = area.x2 + 1;
            hi[r] = area.x2;
            sa[r] = 1;
            sb[r] = 0;
            fx0[r] = fy0[r] = 0;
            if (rem >= 0) {
                const int dxmax = static_cast<int>(detail::isqrt(static_cast<std::uint32_t>(rem)));
                int l = (panel_size - dxmax) >> 1, h = (panel_size - 1 + dxmax) >> 1;
                if (l < area.x1) l = area.x1;
                if (h > area.x2) h = area.x2;
                lo[r] = l;
                hi[r] = h;
            }
            if (lo[r] > hi[r]) {
                for (int i = 0; i < w; ++i) dst[i] = 0;
                continue;
            }
            for (int px = area.x1; px < lo[r]; ++px) dst[px - area.x1] = 0;
            for (int px = hi[r] + 1; px <= area.x2; ++px) dst[px - area.x1] = 0;
            const int count = hi[r] - lo[r] + 1;
            sampled += static_cast<std::size_t>(count);
            const Sample s0 = source_of(inv, lo[r], py); // 64-bit once per row
            fx0[r] = static_cast<std::int32_t>(s0.x);
            fy0[r] = static_cast<std::int32_t>(s0.y);
            int lx, hx, ly, hy;
            detail::safe_range(fx0[r], inv.c, limit, count, lx, hx);
            detail::safe_range(fy0[r], -inv.s, limit, count, ly, hy);
            int slo = lx > ly ? lx : ly, shi = hx < hy ? hx : hy;
            if (slo <= shi) {
                sa[r] = lo[r] + slo;
                sb[r] = lo[r] + shi;
            }
        }
        for (int tx = area.x1; tx <= area.x2; tx += rotate_tile_w) {
            const int tx2 = (tx + rotate_tile_w - 1) < area.x2 ? tx + rotate_tile_w - 1 : area.x2;
            for (int r = 0; r < rows; ++r) {
                int a = tx > lo[r] ? tx : lo[r];
                const int b = tx2 < hi[r] ? tx2 : hi[r];
                if (a > b) continue;
                std::uint16_t *d = out + static_cast<std::size_t>(ry + r - area.y1) * w + (a - area.x1);
                std::int32_t fx = fx0[r] + inv.c * (a - lo[r]), fy = fy0[r] - inv.s * (a - lo[r]);
                const std::int32_t dfx = inv.c, dfy = -inv.s;
                // Pixels a..b in three runs: clamped before the safe span, the fast loop, clamped after it.
                int run_end = sa[r] <= sb[r] ? (sa[r] - 1 < b ? sa[r] - 1 : b) : b;
                int i = 0;
                for (; a + i <= run_end; ++i, fx += dfx, fy += dfy) d[i] = detail::sample_clamped<Swap, F>(logical, fx, fy);
                if (sa[r] <= sb[r]) {
                    const int fast_end = sb[r] < b ? sb[r] : b;
                    for (; a + i <= fast_end; ++i, fx += dfx, fy += dfy) {
                        if (F == Filter::Nearest) {
                            d[i] = logical[static_cast<std::size_t>((fy + (one / 2)) >> 16) * panel_size + ((fx + (one / 2)) >> 16)];
                        } else {
                            const std::uint16_t *p = logical + static_cast<std::size_t>(fy >> 16) * panel_size + (fx >> 16);
                            const std::uint16_t pa = p[0], pb = p[1], pc = p[panel_size], pd = p[panel_size + 1];
                            if (MFD_ROT_LIKELY(pa == pb && pb == pc && pc == pd)) {
                                d[i] = pa;
                            } else {
                                MFD_ROT_BLEND_BARRIER();
                                const std::uint32_t ax = static_cast<std::uint32_t>((fx >> 11) & 31), ay = static_cast<std::uint32_t>((fy >> 11) & 31);
                                const std::uint16_t top = detail::mix(detail::load<Swap>(pb), detail::load<Swap>(pa), ax);
                                const std::uint16_t bot = detail::mix(detail::load<Swap>(pd), detail::load<Swap>(pc), ax);
                                d[i] = detail::load<Swap>(detail::mix(bot, top, ay));
                            }
                        }
                    }
                }
                for (; a + i <= b; ++i, fx += dfx, fy += dfy) d[i] = detail::sample_clamped<Swap, F>(logical, fx, fy);
            }
        }
    }
    return sampled;
}

// Copy a flushed logical area (LVGL's draw buffer, tightly packed, width x2-x1+1) into the logical frame.
inline void store_area(std::uint16_t *logical, const std::uint16_t *px, Rect a) {
    const int w = a.x2 - a.x1 + 1;
    for (int y = a.y1; y <= a.y2; ++y)
        std::memcpy(logical + static_cast<std::size_t>(y) * panel_size + a.x1, px + static_cast<std::size_t>(y - a.y1) * w, static_cast<std::size_t>(w) * sizeof(std::uint16_t));
}

} // namespace mfd::display_rotation
