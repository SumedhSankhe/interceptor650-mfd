// Targeted-update helpers for the gen3 Speed and RPM mode (gen3_speed_update.hpp). Deterministic.
#include "mfd/gen3_speed_update.hpp"
#include <cassert>
#include <cmath>
#include <iostream>

using namespace mfd;
using namespace mfd::gen3;

namespace {
constexpr int centre = 233, r_outer = 221, width = 22, segments = 30;
constexpr double step = 270.0 / segments;
constexpr double pi = 3.14159265358979323846;

RpmArc arc_of(unsigned lit, unsigned zone_first = 24) {
    RpmArc a;
    a.lit = lit;
    a.zone_first = zone_first;
    a.available = true;
    return a;
}

PixelBox segment_box(int i) { return sector_box(centre, centre, r_outer, width, 135 + i * step + 1.2, 135 + (i + 1) * step - 1.2); }

void test_tone_and_changes() {
    assert(segment_tone(0, arc_of(1)) == SegmentTone::Lit && segment_tone(1, arc_of(1)) == SegmentTone::Unlit);
    assert(segment_tone(24, arc_of(25)) == SegmentTone::LitZone && segment_tone(25, arc_of(25)) == SegmentTone::UnlitZone);
    assert(changed_segments(arc_of(7), arc_of(7), segments).empty());  // nothing to redraw when the lit count holds
    const auto up = changed_segments(arc_of(7), arc_of(10), segments);
    assert((up == std::vector<unsigned>{7, 8, 9}));
    const auto down = changed_segments(arc_of(10), arc_of(7), segments);
    assert((down == std::vector<unsigned>{7, 8, 9}));
    // Crossing into the zone changes the lit segments' tone as well as the newly lit ones.
    assert((changed_segments(arc_of(24), arc_of(26), segments) == std::vector<unsigned>{24, 25}));
    // RPM lost: every lit segment goes dark.
    assert(changed_segments(arc_of(12), arc_of(0), segments).size() == 12);
    // A moved zone start recolours the segments between the two starts.
    assert((changed_segments(arc_of(0, 24), arc_of(0, 22), segments) == std::vector<unsigned>{22, 23}));
}

void test_box_contains_sector() {
    for (int i = 0; i < segments; ++i) {
        const auto box = segment_box(i);
        assert(!box.empty());
        const double from = std::lround(135 + i * step + 1.2), to = std::lround(135 + (i + 1) * step - 1.2);
        for (double deg = from; deg <= to; deg += 0.25)
            for (int r = r_outer - width; r <= r_outer; ++r) {
                const double x = centre + r * std::cos(deg * pi / 180.0), y = centre + r * std::sin(deg * pi / 180.0);
                assert(x >= box.x1 && x <= box.x2 + 1 && y >= box.y1 && y <= box.y2 + 1);
            }
        assert(box.area() < 60 * 60);  // one 9 degree segment, not the ring's square
    }
}

void test_box_axis_crossing() {
    // Segment 10 spans 225 to 234 degrees, 11 spans 234 to 243; segment 22 crosses 270 (the top of the ring).
    const auto top = sector_box(centre, centre, r_outer, width, 266, 274);
    assert(top.y1 <= centre - r_outer);  // the axis point at the outer radius is inside
    const auto wrap = sector_box(centre, centre, r_outer, width, 355, 365);  // wraps through 0 degrees
    assert(wrap.x2 >= centre + r_outer);
}

void test_sweep_area() {
    // A full 0 to 9000 rpm sweep in one-segment steps invalidates one segment each time.
    const long panel = 466L * 466L;
    for (unsigned lit = 0; lit < segments; ++lit) {
        PixelBox dirty;
        for (unsigned i : changed_segments(arc_of(lit), arc_of(lit + 1), segments)) dirty = box_union(dirty, segment_box(int(i)));
        assert(!dirty.empty() && dirty.area() * 20 < panel);  // under 5 % of the panel
    }
    assert(box_union(PixelBox{}, PixelBox{1, 2, 3, 4}).area() == 9);
}
} // namespace

int main() {
    test_tone_and_changes();
    test_box_contains_sector();
    test_box_axis_crossing();
    test_sweep_area();
    std::cout << "Gen3 speed update assertions passed\n";
}
