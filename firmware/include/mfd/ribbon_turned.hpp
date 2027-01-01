// The ribbon hand-off (docs/verification/display/ribbon-transition.md) composed in the panel's own frame: the last animation frame, cut into
// horizontal strips (level as the rider sees them) that slide off sideways, over the dashboard. Both pictures are already turned, so a
// frame is copying: a strip moved by x logical pixels is the turned picture moved by x along the turned axis. Portable; host-tested.
#pragma once
#include "mfd/display_rotation.hpp"
#include <cstdint>

namespace mfd {
template <int Deg = display_rotation::rotation_deg> class RibbonTurned {
    static constexpr int side = display_rotation::panel_size;
    static constexpr auto inv = display_rotation::to_logical<Deg>();

  public:
    static constexpr int strips = 10;
    static constexpr int first_row(int strip) { return strip * side / strips; }

    void begin(const std::uint16_t *cover, const std::uint16_t *under) {
        cover_ = cover;
        under_ = under;
        for (int i = 0; i < strips; ++i) {
            move(i, 0);
            for (int y = first_row(i); y < first_row(i + 1); ++y) strip_of_[y] = static_cast<std::uint8_t>(i);
        }
        for (int ty = 0; ty < display_rotation::tiles_y; ++ty)
            for (int tx = 0; tx < display_rotation::tiles_x; ++tx) {
                tile_strips_[ty][tx] = 0;
                if (!display_rotation::tile_visible(tx, ty)) continue;
                const auto f = display_rotation::tile_footprint<Deg>(tx, ty);
                for (int i = strip_of_[f.y1]; i <= strip_of_[f.y2]; ++i) tile_strips_[ty][tx] |= static_cast<std::uint16_t>(1u << i);
            }
    }
    // Strip `i` stands x logical pixels to the right (negative: left) of its place. |x| >= side: gone.
    void move(int i, int x) {
        x_[i] = x;
        const auto r = [](std::int64_t v) { return static_cast<int>((v + 32768) >> 16); };
        dx_[i] = r(static_cast<std::int64_t>(inv.c) * x);
        dy_[i] = r(static_cast<std::int64_t>(inv.s) * x);
    }
    int at(int i) const { return x_[i]; }
    // The tiles of row `ty` that show any of the strips in `moved` (a bit per strip), a bit per tile.
    std::uint16_t tiles(int ty, unsigned moved) const {
        unsigned bits = 0;
        for (int tx = 0; tx < display_rotation::tiles_x; ++tx)
            if (tile_strips_[ty][tx] & moved) bits |= 1u << tx;
        return static_cast<std::uint16_t>(bits);
    }
    void compose(int x1, int y1, int x2, int y2, std::uint16_t *out) const {
        for (int y = y1; y <= y2; ++y) {
            const auto s = display_rotation::source_of(inv, x1, y);
            std::int32_t fx = static_cast<std::int32_t>(s.x) + 32768, fy = static_cast<std::int32_t>(s.y) + 32768;
            const std::uint16_t *under = under_ + static_cast<std::size_t>(y) * side;
            for (int x = x1; x <= x2; ++x, fx += inv.c, fy -= inv.s, ++out) {
                const int lx = fx >> 16;
                int ly = fy >> 16;
                ly = ly < 0 ? 0 : ly >= side ? side - 1 : ly;
                const int i = strip_of_[ly], from = lx - x_[i];
                const bool gone = x_[i] >= side || x_[i] <= -side;
                if (gone || (x_[i] > 0 && from < 0) || (x_[i] < 0 && from >= side)) {
                    *out = under[x];
                    continue;
                }
                const int sx = x - dx_[i], sy = y - dy_[i];
                *out = sx >= 0 && sx < side && sy >= 0 && sy < side ? cover_[static_cast<std::size_t>(sy) * side + sx] : std::uint16_t{0};
            }
        }
    }

  private:
    const std::uint16_t *cover_ = nullptr, *under_ = nullptr;
    int x_[strips]{}, dx_[strips]{}, dy_[strips]{};
    std::uint8_t strip_of_[side]{};
    std::uint16_t tile_strips_[display_rotation::tiles_y][display_rotation::tiles_x]{};
};
} // namespace mfd
