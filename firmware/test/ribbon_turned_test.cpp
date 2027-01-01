// The turned ribbon: at rest it is the cover, at the end the dashboard, in between each strip shows the right logical pixels; tiles() misses no change.
#include "mfd/ribbon_turned.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
namespace dr = mfd::display_rotation;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)
int main() {
    constexpr int n = dr::panel_size;
    std::vector<std::uint16_t> cover(n * n), under(n * n), a(n * n), b(n * n), up(n * n);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) up[y * n + x] = static_cast<std::uint16_t>(0x8000 | (x / 8) << 6 | y / 8);
    dr::rotate_area<false, dr::Filter::Nearest>(up.data(), cover.data(), {0, 0, n - 1, n - 1});
    for (auto &p : under) p = 0x1234;
    static mfd::RibbonTurned<> r;
    r.begin(cover.data(), under.data());
    r.compose(0, 0, n - 1, n - 1, a.data());
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (dr::inside_circle(x, y)) CHECK(a[y * n + x] == cover[y * n + x]);
    const int xs[10] = {0, -3, 40, -90, 200, -300, 111, 0, 460, -1};
    unsigned moved = 0;
    for (int i = 0; i < 10; ++i) if (xs[i]) r.move(i, xs[i]), moved |= 1u << i;
    r.compose(0, 0, n - 1, n - 1, b.data());
    long wrong = 0, total = 0;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            if (!dr::inside_circle(x, y)) continue;
            if (a[y * n + x] != b[y * n + x]) CHECK(r.tiles(y / 12, moved) >> (x / 32) & 1);
            const auto m = dr::physical_to_logical<>(x, y).p;
            if (m.x < 0 || m.y < 0 || m.x >= n || m.y >= n) continue;
            int strip = 9;
            while (mfd::RibbonTurned<>::first_row(strip) > m.y) --strip;
            const int from = m.x - xs[strip];
            const auto v = b[y * n + x];
            ++total;
            if (from < 0 || from >= n) { CHECK(v == 0x1234); continue; }
            // 8-pixel blocks of the logical picture: within one block, or black where the strip came from outside the circle
            const int bx = v >> 6 & 63, by = v & 63;
            if (v && (std::abs(bx * 8 + 4 - from) > 6 || std::abs(by * 8 + 4 - m.y) > 6)) ++wrong;
        }
    CHECK(total > 170000 && wrong == 0);
    // A part of the panel gives the same pixels as the whole.
    std::vector<std::uint16_t> part(64 * 12);
    r.compose(192, 120, 255, 131, part.data());
    for (int y = 0; y < 12; ++y) for (int x = 0; x < 64; ++x) CHECK(part[y * 64 + x] == b[(120 + y) * n + 192 + x]);
    for (int i = 0; i < 10; ++i) r.move(i, i % 2 ? -n : n);
    r.compose(0, 0, n - 1, n - 1, b.data());
    for (auto p : b) CHECK(p == 0x1234);
    std::puts("ribbon_turned: PASS");
}
