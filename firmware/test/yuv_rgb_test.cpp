// Host tests for the I420 to RGB565 conversion and the roads-only filter (mfd/yuv_rgb.hpp). The filter's thresholds are placeholders
// tuned on one picture; these tests pin the arithmetic and the rule order, not the look.
#include "mfd/yuv_rgb.hpp"
#include <array>
#include <cassert>
#include <iostream>
#include <vector>

using namespace mfd::yuv;

namespace {
// A 4 x 2 picture: luma values for each pixel, one chroma pair per 2x2 block (two blocks).
struct Pic {
    std::array<std::uint8_t, 8> y{};
    std::array<std::uint8_t, 2> u{128, 128}, v{128, 128};
    std::vector<std::uint8_t> bytes() const {
        std::vector<std::uint8_t> b(y.begin(), y.end());
        b.insert(b.end(), u.begin(), u.end());
        b.insert(b.end(), v.begin(), v.end());
        return b;
    }
};

std::uint16_t unswap(std::uint16_t px) { return static_cast<std::uint16_t>((px << 8) | (px >> 8)); }

void check_packing() {
    assert(unswap(pack565_swapped(255, 255, 255)) == 0xFFFF);
    assert(unswap(pack565_swapped(0, 0, 0)) == 0x0000);
    assert(unswap(pack565_swapped(255, 0, 0)) == 0xF800);
    assert(unswap(pack565_swapped(0, 255, 0)) == 0x07E0);
    assert(unswap(pack565_swapped(0, 0, 255)) == 0x001F);
    assert(pack565_swapped(255, 0, 0) == 0x00F8);  // bytes swapped for LV_COLOR_16_SWAP
    assert(clamp8(-5) == 0 && clamp8(300) == 255 && clamp8(77) == 77);
}

void check_plain_conversion() {
    Pic p;
    p.y = {16, 235, 126, 126, 16, 235, 126, 126};  // limited range: 16 is black, 235 is white, 126 mid grey
    const auto b = p.bytes();
    std::array<std::uint16_t, 8> out{};
    i420_to_rgb565<false>(b.data(), 4, 2, out.data());
    assert(unswap(out[0]) == 0x0000 && unswap(out[1]) == 0xFFFF);
    // Mid grey with neutral chroma: equal channels, so the 565 fields agree on the level.
    const unsigned px = unswap(out[2]);
    const unsigned r = px >> 11, g = (px >> 5) & 0x3F, bl = px & 0x1F;
    assert(r == bl && (g >> 1) == r);
    assert(out[2] == out[3]);
}

void check_colour_follows_chroma() {
    Pic p;
    p.y = {81, 81, 81, 81, 81, 81, 81, 81};
    p.u = {90, 240};  // block 0 toward green, block 1 toward blue
    p.v = {240, 110};
    const auto b = p.bytes();
    std::array<std::uint16_t, 8> out{};
    i420_to_rgb565<false>(b.data(), 4, 2, out.data());
    const auto red_of = [&](int i) { return (unswap(out[i]) >> 11) & 0x1F; };
    const auto blue_of = [&](int i) { return unswap(out[i]) & 0x1F; };
    assert(red_of(0) > 20 && blue_of(0) < 10);  // Cr high: red
    assert(blue_of(2) > 20 && red_of(2) < 10);  // Cb high: blue
    assert(out[0] == out[1] && out[2] == out[3]);  // a chroma sample is shared by a pair of pixels
    assert(out[0] == out[4] && out[2] == out[6]);  // and by two rows
}

void check_roads_only_rules() {
    Pic p;
    // Neutral chroma everywhere. 0: bright (a road or label): kept in its own colour. 1 and 3: dark neutral: road grey.
    // 2: mid-dark neutral, under every keep rule: blanked. 4 to 7: mid-bright neutral (above 95): kept.
    p.y = {200, 20, 70, 20, 100, 100, 120, 120};
    const auto b = p.bytes();
    std::array<std::uint16_t, 8> out{};
    i420_to_rgb565<true>(b.data(), 4, 2, out.data());
    std::array<std::uint16_t, 8> plain{};
    i420_to_rgb565<false>(b.data(), 4, 2, plain.data());
    assert(out[0] == plain[0] && out[0] != filter_background && out[0] != filter_road);
    assert(out[1] == filter_road && out[3] == filter_road);
    assert(out[2] == filter_background);
    for (int i = 4; i < 8; ++i) assert(out[i] == plain[i]);
    // A blue route: strong Cb over mid luma is kept, in its own colour.
    Pic q;
    q.y = {100, 100, 100, 100, 100, 100, 100, 100};
    q.u = {200, 128};
    q.v = {110, 128};
    const auto qb = q.bytes();
    std::array<std::uint16_t, 8> qo{}, qp{};
    i420_to_rgb565<true>(qb.data(), 4, 2, qo.data());
    i420_to_rgb565<false>(qb.data(), 4, 2, qp.data());
    assert(qo[0] == qp[0] && qo[0] != filter_background && qo[0] != filter_road);
    // Dark and blue-tinted (the sky) is blanked, not road grey.
    Pic s2;
    s2.y = {20, 20, 20, 20, 20, 20, 20, 20};
    s2.u = {150, 128};
    s2.v = {128, 128};
    const auto sb = s2.bytes();
    std::array<std::uint16_t, 8> so{};
    i420_to_rgb565<true>(sb.data(), 4, 2, so.data());
    assert(so[0] == filter_background && so[2] == filter_road);
    // A pink marker (strong red with some blue): kept. A pure red one is not (the rule needs blue above 80: tuned on one picture).
    Pic r2;
    r2.y = {81, 81, 81, 81, 81, 81, 81, 81};
    r2.u = {150, 90};
    r2.v = {240, 240};
    const auto rb = r2.bytes();
    std::array<std::uint16_t, 8> ro{}, rp{};
    i420_to_rgb565<true>(rb.data(), 4, 2, ro.data());
    i420_to_rgb565<false>(rb.data(), 4, 2, rp.data());
    assert(ro[0] == rp[0]);
    assert(ro[2] == filter_background);
}

void check_filter_constants() {
    assert(filter_background == pack565_swapped(8, 8, 10) && filter_road == pack565_swapped(84, 86, 92));
}
}  // namespace

// The visible-only conversion equals the full one on every pixel whose centre is inside the round panel, leaves every pixel it
// skips untouched, and skips no pixel inside the glass. The live-nav picture: 528 x 304 centred on the 466 px panel.
void check_visible_matches_full() {
    constexpr int w = 528, h = 304, panel = 466;
    std::vector<std::uint8_t> yuv(w * h * 3 / 2);
    for (std::size_t i = 0; i < yuv.size(); ++i) yuv[i] = static_cast<std::uint8_t>((i * 7919u) >> 3);
    std::vector<std::uint16_t> full(w * h), part(w * h, 0xBEEF);
    i420_to_rgb565<false>(yuv.data(), w, h, full.data());
    const long n = i420_to_rgb565_visible<false>(yuv.data(), w, h, panel, part.data());
    long inside = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int px2 = 2 * (x - (w - panel) / 2) + 1 - panel, py2 = 2 * (y + (panel - h) / 2) + 1 - panel;
            const bool in = px2 * px2 + py2 * py2 <= panel * panel;
            const std::uint16_t got = part[static_cast<std::size_t>(y * w + x)];
            if (in) {
                ++inside;
                assert(got == full[static_cast<std::size_t>(y * w + x)]);
            } else {
                assert(got == 0xBEEF || got == full[static_cast<std::size_t>(y * w + x)]);  // the even-pair rounding may convert one more
            }
        }
    }
    assert(n >= inside && n <= inside + 4 * h);
    assert(n < static_cast<long>(w) * h * 85 / 100);  // the round glass hides more than 15 % of the band
    // Rows outside the glass, and the panel's own size in both directions.
    assert(visible_span(0, panel, panel, panel).x1 - visible_span(0, panel, panel, panel).x0 > 0);
    const Span mid = visible_span(h / 2, w, h, panel);
    assert(mid.x0 >= (w - panel) / 2 - 1 && mid.x0 <= (w - panel) / 2 && mid.x1 >= w - (w - panel) / 2 && mid.x1 <= w - (w - panel) / 2 + 1);
    const Span off = visible_span(0, w, 600, panel);  // a row above the glass
    assert(off.x0 == off.x1);
    std::cout << "visible pixels " << n << " of " << w * h << "\n";
}

// Cover: every pixel inside the glass is the plain conversion of its nearest source pixel in the centred content square; the
// pixels outside the glass are untouched; a flat picture stays flat.
void check_cover() {
    constexpr int w = 528, h = 304, cw = 526, ch = 300, panel = 466;
    std::vector<std::uint8_t> yuv(w * h * 3 / 2);
    for (std::size_t i = 0; i < yuv.size(); ++i) yuv[i] = static_cast<std::uint8_t>((i * 2654435761u) >> 24);
    std::vector<std::uint16_t> full(w * h), out(panel * panel, 0xBEEF);
    i420_to_rgb565<false>(yuv.data(), w, h, full.data());
    static CoverMap map;
    assert(make_cover_map(map, w, h, cw, ch, panel));
    assert(!make_cover_map(map, w, h, cw, ch, cover_max_panel + 2));
    assert(make_cover_map(map, w, h, cw, ch, panel));
    const long n = i420_to_rgb565_cover<false>(yuv.data(), map, out.data());
    long inside = 0;
    for (int oy = 0; oy < panel; ++oy) {
        for (int ox = 0; ox < panel; ++ox) {
            const int px2 = 2 * ox + 1 - panel, py2 = 2 * oy + 1 - panel;
            const std::uint16_t got = out[static_cast<std::size_t>(oy * panel + ox)];
            const Span s = visible_span(oy, panel, panel, panel);
            const bool written = ox >= s.x0 && ox < s.x1;
            if (px2 * px2 + py2 * py2 <= panel * panel) {
                ++inside;
                assert(written);
            }
            if (!written) {
                assert(got == 0xBEEF);
                continue;
            }
            const int sx = (cw - ch) / 2 + ((2 * ox + 1) * ch) / (2 * panel), sy = ((2 * oy + 1) * ch) / (2 * panel);
            assert(sx >= (cw - ch) / 2 && sx < (cw + ch) / 2 && sy >= 0 && sy < ch);  // never the padding, never outside the square
            assert(got == full[static_cast<std::size_t>(sy * w + sx)]);
        }
    }
    assert(n >= inside && n <= inside + 2 * panel);
    std::cout << "cover pixels " << n << " of " << panel * panel << "\n";
}

int main() {
    check_packing();
    check_plain_conversion();
    check_colour_follows_chroma();
    check_roads_only_rules();
    check_filter_constants();
    check_visible_matches_full();
    check_cover();
    std::cout << "yuv_rgb tests passed\n";
}
