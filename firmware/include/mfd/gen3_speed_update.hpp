#pragma once
// Targeted updates for the gen3 Speed and RPM mode (#115 investigation): which RPM-ring segments change colour
// between two frames, and the pixel box a segment occupies, so a face can invalidate only that box. Portable and
// host-tested (firmware/test/gen3_speed_update_test.cpp). Angles follow LVGL: 0 = 3 o'clock, clockwise, y down.
#include "mfd/gen3.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace mfd::gen3 {

struct PixelBox {
    int x1 = 0, y1 = 0, x2 = -1, y2 = -1;  // inclusive; empty when x2 < x1
    constexpr bool empty() const { return x2 < x1 || y2 < y1; }
    constexpr long area() const { return empty() ? 0 : long(x2 - x1 + 1) * long(y2 - y1 + 1); }
};

inline PixelBox box_union(const PixelBox &a, const PixelBox &b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return {std::min(a.x1, b.x1), std::min(a.y1, b.y1), std::max(a.x2, b.x2), std::max(a.y2, b.y2)};
}

enum class SegmentTone : std::uint8_t { Lit, LitZone, Unlit, UnlitZone };

// The tone of segment `i`: lit below `arc.lit`, in the zone from `arc.zone_first` (as the face has always drawn it).
inline SegmentTone segment_tone(unsigned i, const RpmArc &arc) {
    const bool lit = i < arc.lit, zone = i >= arc.zone_first;
    return lit ? (zone ? SegmentTone::LitZone : SegmentTone::Lit) : (zone ? SegmentTone::UnlitZone : SegmentTone::Unlit);
}

// Segments whose tone differs between two frames (an unavailable RPM is `lit = 0`, so it compares like any other).
inline std::vector<unsigned> changed_segments(const RpmArc &prev, const RpmArc &next, unsigned segments) {
    std::vector<unsigned> out;
    for (unsigned i = 0; i < segments; ++i)
        if (segment_tone(i, prev) != segment_tone(i, next)) out.push_back(i);
    return out;
}

// The box of an arc band centred on (cx, cy) between `r_outer - width` and `r_outer`, from `from_deg` to `to_deg`
// (rounded to whole degrees and wrapped as the face passes them to LVGL), grown by `margin` pixels for anti-aliasing.
inline PixelBox sector_box(int cx, int cy, int r_outer, int width, double from_deg, double to_deg, int margin = 2) {
    int a = int(std::lround(from_deg)) % 360, b = int(std::lround(to_deg)) % 360;
    if (a < 0) a += 360;
    if (b < 0) b += 360;
    if (b < a) b += 360;
    const double pi = 3.14159265358979323846;
    double x_min = 1e9, x_max = -1e9, y_min = 1e9, y_max = -1e9;
    auto add = [&](double deg, int r) {
        const double rad = deg * pi / 180.0;
        const double x = cx + r * std::cos(rad), y = cy + r * std::sin(rad);
        x_min = std::min(x_min, x), x_max = std::max(x_max, x), y_min = std::min(y_min, y), y_max = std::max(y_max, y);
    };
    for (int r : {r_outer, r_outer - width}) {
        add(a, r);
        add(b, r);
    }
    for (int cardinal = 0; cardinal <= 720; cardinal += 90)  // an axis crossing extends the box at the outer radius
        if (cardinal >= a && cardinal <= b) add(cardinal, r_outer);
    return {int(std::floor(x_min)) - margin, int(std::floor(y_min)) - margin, int(std::ceil(x_max)) + margin,
            int(std::ceil(y_max)) + margin};
}

} // namespace mfd::gen3
