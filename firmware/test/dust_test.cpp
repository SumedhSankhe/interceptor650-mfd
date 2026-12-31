// Tests for mfd/dust.hpp: the first frame is the old picture and the last the new one, a frame does not depend on how it is cut into
// strips, and the picture is uncovered from the rider's left.
#undef NDEBUG
#include "mfd/dust.hpp"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

using D = mfd::dust::Dust<>;
constexpr int S = D::size;
using Frame = std::vector<std::uint16_t>;

static Frame whole(const D &d) {
    Frame f(S * S);
    d.compose(0, 0, S - 1, S - 1, f.data());
    return f;
}

int main() {
    Frame from(S * S), to(S * S), atlas(D::atlas_pixels);
    for (int i = 0; i < S * S; ++i) from[i] = std::uint16_t(i * 7 | 1), to[i] = std::uint16_t(i * 13 & ~1);
    D::make_atlas(from.data(), atlas.data());
    auto dust = std::make_unique<D>();
    int most = 0;
    for (float turn : {0.0f, 150.0f, 270.0f}) {
        dust->begin(from.data(), atlas.data(), to.data(), turn, 1234);
        assert(whole(*dust) == from && dust->grains() == 0);
        dust->step(-1);
        assert(whole(*dust) == from);
        for (int k = 1; k < 40; ++k) {
            dust->step(float(k) / 40);
            most = std::max(most, dust->grains());
            const Frame f = whole(*dust);
            for (int y = 0; y < S; y += 6) {  // strips as the board cuts them, with a side cut off
                const int x1 = 2 * (k % 20), x2 = S - 1 - x1, y2 = std::min(y + 5, S - 1), w = x2 - x1 + 1;
                Frame strip(std::size_t(w) * 6);
                dust->compose(x1, y, x2, y2, strip.data());
                for (int r = y; r <= y2; ++r)
                    for (int x = x1; x <= x2; ++x) assert(strip[std::size_t(r - y) * w + (x - x1)] == f[std::size_t(r) * S + x]);
            }
        }
        dust->step(1);
        assert(whole(*dust) == to && dust->grains() == 0);
        dust->step(9);
        assert(whole(*dust) == to);
    }
    std::printf("  at most %d grains in flight\n", most);
    // Early on, only the rider's left has lifted: x small at 0 degrees, x large at 180.
    for (float turn : {0.0f, 180.0f}) {
        dust->begin(from.data(), atlas.data(), to.data(), turn, 7);
        dust->step(0.2f);
        const Frame f = whole(*dust);
        const int far = turn == 0.0f ? S - 20 : 20;
        for (int y = 0; y < S; ++y) assert(f[std::size_t(y) * S + far] == from[std::size_t(y) * S + far]);
        assert(f != from);
    }
    std::puts("dust tests passed");
}
