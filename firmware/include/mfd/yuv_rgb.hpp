#pragma once
// Colour conversion for the map picture: planar I420 (what the H.264 decoder returns) to RGB565 with the two bytes of
// each pixel swapped, which is the byte order of the LVGL canvas on this board (LV_COLOR_16_SWAP). Portable: no allocation
// and no ESP-IDF include.
//
// BT.601 limited range, one chroma sample shared by two pixels across and two rows down. The picture's content is never
// kept or logged here.
//
// Roads-only filter (owner request 2026-12-08, v2 prototype): the phone draws a detailed street map; with the filter on the
// board keeps what is bright (roads, labels, highways), blue-tinted (the route) or red-tinted (the rider marker), turns
// the neutral dark pixels into a dim road grey and blanks the rest. The thresholds were tuned on one dark-theme
// picture from the TripperDash++ App Store build and are NOT verified on the light theme or another city: PLACEHOLDER.
#include <cstdint>

namespace mfd::yuv {

inline constexpr std::uint8_t clamp8(int v) { return static_cast<std::uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v)); }

inline constexpr std::uint16_t pack565_swapped(int r, int g, int b) {
    const std::uint16_t px = static_cast<std::uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    return static_cast<std::uint16_t>((px << 8) | (px >> 8));
}

inline constexpr std::uint16_t filter_background = pack565_swapped(8, 8, 10);
inline constexpr std::uint16_t filter_road = pack565_swapped(84, 86, 92);

// `yuv` holds w*h luma bytes, then (w/2)*(h/2) U bytes, then (w/2)*(h/2) V bytes. w and h must be even. `out` holds w*h
// pixels.
// One row from pixel x0 to x1 (both even, x0 < x1 <= w). yr, ur and vr point at the row's luma and chroma rows; o at its output row.
template <bool RoadsOnly>
inline void convert_row(const std::uint8_t *yr, const std::uint8_t *ur, const std::uint8_t *vr, int x0, int x1, std::uint16_t *o) {
    for (int x = x0; x < x1; x += 2) {
        const int d = ur[x / 2] - 128, e = vr[x / 2] - 128;
        const int rv = 409 * e + 128, gv = -100 * d - 208 * e + 128, bu = 516 * d + 128;
        const int ad = d < 0 ? -d : d, ae = e < 0 ? -e : e;
        const int sat = ad > ae ? ad : ae;
        for (int k = 0; k < 2; ++k) {
            const int yy = yr[x + k], c = (yy - 16) * 298;
            const int r = clamp8((c + rv) >> 8), g = clamp8((c + gv) >> 8), b = clamp8((c + bu) >> 8);
            if (RoadsOnly) {
                const bool keep = yy > 140 || (yy > 95 && sat < 22) || (b > r + 50 && b > g - 10 && yy > 60) ||
                                  (r > 140 && g < 110 && b > 80);
                if (keep) o[x + k] = pack565_swapped(r, g, b);
                else if (yy < 30 && sat < 14 && d <= 3) o[x + k] = filter_road;  // neutral dark: a road (the sky is blue-tinted)
                else o[x + k] = filter_background;
            } else {
                o[x + k] = pack565_swapped(r, g, b);
            }
        }
    }
}

template <bool RoadsOnly>
inline void i420_to_rgb565(const std::uint8_t *yuv, int w, int h, std::uint16_t *out) {
    const std::uint8_t *Y = yuv, *U = yuv + w * h, *V = U + (w / 2) * (h / 2);
    for (int y = 0; y < h; ++y)
        convert_row<RoadsOnly>(Y + y * w, U + (y / 2) * (w / 2), V + (y / 2) * (w / 2), 0, w, out + y * w);
}

inline constexpr int isqrt(int v) {  // floor of the square root, v >= 0
    int r = 0;
    while ((r + 1) * (r + 1) <= v) ++r;
    return r;
}

// The pixels of row y that a round panel of `panel` pixels across shows when the w x h picture is centred on it: [x0, x1), both
// even (a superset by at most one pixel at each end); x0 == x1 when the row is outside the glass. A rotation of the panel's
// content about its centre does not change the set. w, h and panel even.
struct Span {
    int x0, x1;
};
inline constexpr Span visible_span(int y, int w, int h, int panel) {
    const int py2 = 2 * (y + (panel - h) / 2) + 1 - panel;  // the row's centre, relative to the panel's, in half pixels
    const int rest = panel * panel - py2 * py2;
    if (rest < 0) return {0, 0};
    const int hw2 = isqrt(rest);                            // half-width in half pixels
    const int ox = (w - panel) / 2;                         // picture column of panel column 0
    int x0 = (panel - 1 - hw2 + 1) / 2 + ox;                // first panel column whose centre is inside
    int x1 = (panel - 1 + hw2) / 2 + 1 + ox;                // one past the last
    if (x0 < 0) x0 = 0;
    if (x1 > w) x1 = w;
    x0 &= ~1;
    x1 = (x1 + 1) & ~1;
    if (x1 > w) x1 = w;
    return x0 < x1 ? Span{x0, x1} : Span{0, 0};
}

// As i420_to_rgb565, but only the pixels the round panel shows (visible_span); the others in `out` are left as they were.
// Returns the number of pixels converted.
template <bool RoadsOnly>
inline long i420_to_rgb565_visible(const std::uint8_t *yuv, int w, int h, int panel, std::uint16_t *out) {
    const std::uint8_t *Y = yuv, *U = yuv + w * h, *V = U + (w / 2) * (h / 2);
    long n = 0;
    for (int y = 0; y < h; ++y) {
        const Span s = visible_span(y, w, h, panel);
        if (s.x0 >= s.x1) continue;
        convert_row<RoadsOnly>(Y + y * w, U + (y / 2) * (w / 2), V + (y / 2) * (w / 2), s.x0, s.x1, out + y * w);
        n += s.x1 - s.x0;
    }
    return n;
}

}  // namespace mfd::yuv
