#pragma once
// The "Dust" picture transition of the Pictures screen (owner, 2026-12-30): the old picture breaks into square grains that lift
// off from left to right, drift right, shrink and fade, and uncover the new one. Portable and deterministic: no I/O, no clock,
// no allocation. Pixels are RGB565 in the panel's byte order (Swapped: high byte first, as LV_COLOR_16_SWAP stores them).
//
// It works in the PANEL's frame, on pictures already turned to it, so no frame of the transition has to be rotated: the first
// version composed upright and had each frame rotated on its way out, about 95 ms a frame for photographs. "Right" and "up" are
// the rider's, given to begin() as the clockwise angle of the picture in the panel's frame.
//
// Nothing is kept between frames but the grains' random numbers: step() places the grains for a progress, and compose() then
// writes any rows of that frame. compose() only reads, so two cores can compose different rows at once.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace mfd::dust {

template <int Size = 466, int Cells = 40, bool Swapped = true>
class Dust {
public:
    static constexpr int size = Size, cells = Cells;
    static constexpr int slot = (Size + Cells - 1) / Cells;  // the largest cell, pixels a side
    static constexpr std::size_t atlas_pixels = std::size_t(Cells) * Cells * slot * slot;

    // The old picture's cells one after another, so that a grain is read from one place in memory instead of from a dozen rows.
    static void make_atlas(const std::uint16_t *picture, std::uint16_t *atlas) {
        for (int cy = 0; cy < Cells; ++cy)
            for (int cx = 0; cx < Cells; ++cx)
                for (int j = 0; j < edge(cy + 1) - edge(cy); ++j)
                    std::memcpy(atlas + (std::size_t(cy * Cells + cx) * slot + j) * slot, picture + std::size_t(edge(cy) + j) * Size + edge(cx),
                                std::size_t(edge(cx + 1) - edge(cx)) * 2);
    }

    void begin(const std::uint16_t *from, const std::uint16_t *from_atlas, const std::uint16_t *to, float turn_deg, std::uint32_t seed) {
        from_ = from, atlas_ = from_atlas, to_ = to;
        const float rad = turn_deg * 3.14159265f / 180;
        cos_ = std::cos(rad), sin_ = std::sin(rad);
        std::uint32_t r = seed ? seed : 1;
        const auto next = [&r] { r ^= r << 13, r ^= r >> 17, r ^= r << 5; return float((r >> 11) & 255) / 255.0f; };
        const float m = (Size - 1) / 2.0f;
        for (int cy = 0; cy < Cells; ++cy)
            for (int cx = 0; cx < Cells; ++cx) {
                Cell &c = cell_[cy * Cells + cx];
                const float dx = float(edge(cx) + edge(cx + 1) - 1) / 2 - m, dy = float(edge(cy) + edge(cy + 1) - 1) / 2 - m;
                const float across = std::clamp((dx * cos_ + dy * sin_ + m) / float(Size - 1), 0.0f, 1.0f);  // 0 at the rider's left
                c.start = wave * across + scatter * next();
                c.reach = Size * (0.35f + 0.5f * next());
                c.rise = Size * 0.55f * (next() - 0.62f);
                c.phase = 6.28f * next();
            }
        step(0);
    }

    void step(float p) {  // place the grains at progress p (0..1, clamped)
        p = std::clamp(p, 0.0f, 1.0f);
        grain_count_ = 0;
        std::fill(bin_, bin_ + bins, std::int16_t(-1));
        for (int cy = 0; cy < Cells; ++cy)
            for (int cx = 0; cx < Cells; ++cx) {
                const int c = cy * Cells + cx;
                const float t = p >= 1 ? 1 : (p - cell_[c].start) / flight;
                lifted_[c] = t > 0;
                if (t > 0 && t < 1) place(cx, cy, c, t);
            }
    }

    // Rows y1..y2, columns x1..x2 of the frame into out (tightly packed).
    void compose(int x1, int y1, int x2, int y2, std::uint16_t *out) const {
        const int w = x2 - x1 + 1;
        for (int y = y1; y <= y2; ++y) {
            const std::uint8_t *lifted = lifted_ + cell_of(y) * Cells;
            std::uint16_t *row = out + std::size_t(y - y1) * w;
            for (int x = x1; x <= x2;) {  // runs of cells from the same picture
                int cx = cell_of(x);
                const bool up = lifted[cx];
                while (cx + 1 < Cells && bool(lifted[cx + 1]) == up) ++cx;
                const int end = std::min(edge(cx + 1), x2 + 1);
                std::memcpy(row + (x - x1), (up ? to_ : from_) + std::size_t(y) * Size + x, std::size_t(end - x) * 2);
                x = end;
            }
        }
        for (int b = std::max(0, y1 - slot + 1) / bin_rows; b <= y2 / bin_rows; ++b)
            for (int g = bin_[b]; g >= 0; g = grain_[g].next) draw(grain_[g], x1, y1, x2, y2, out);
    }

    int grains() const { return grain_count_; }

private:
    struct Cell { float start, reach, rise, phase; };
    struct Grain { std::int16_t x, y, cell, next; std::uint8_t w, alpha, sw, sh; };
    static constexpr float flight = 0.4f;                 // the share of the transition one grain is in the air
    static constexpr float wave = 0.42f, scatter = 0.18f;  // flight + wave + scatter = 1: the last grain is gone at p = 1
    static constexpr int bin_rows = 6, bins = (Size + bin_rows - 1) / bin_rows;  // grains by the row they start in

    static constexpr int edge(int c) { return c * Size / Cells; }
    static int cell_of(int v) {
        const int c = v * Cells / Size;
        return c + 1 < Cells && v >= edge(c + 1) ? c + 1 : c;
    }

    void place(int cx, int cy, int c, float t) {
        const int sw = edge(cx + 1) - edge(cx), sh = edge(cy + 1) - edge(cy);
        const int w = std::max(2, int(float(sw) * (1 - 0.75f * t) + 0.5f));
        const float e = t * t;
        const int alpha = int((1 - e) * 32 + 0.5f);
        if (!alpha) return;
        const float right = e * cell_[c].reach, down = e * cell_[c].rise + std::sin(5 * t + cell_[c].phase) * float(sw) * 0.6f * t;
        const int x = int(std::floor(float(edge(cx)) + right * cos_ - down * sin_)), y = int(std::floor(float(edge(cy)) + right * sin_ + down * cos_));
        const float m = Size / 2.0f, dx = float(x) + float(w) / 2 - m, dy = float(y) + float(w) / 2 - m;
        if (dx * dx + dy * dy > (m + float(w)) * (m + float(w)) || y <= -w || y >= Size) return;  // gone off the panel
        std::int16_t &bin = bin_[std::max(y, 0) / bin_rows];
        grain_[grain_count_] = {std::int16_t(x), std::int16_t(y), std::int16_t(c), bin, std::uint8_t(w), std::uint8_t(alpha), std::uint8_t(sw), std::uint8_t(sh)};
        bin = std::int16_t(grain_count_++);
    }

    void draw(const Grain &g, int x1, int y1, int x2, int y2, std::uint16_t *out) const {
        const int from_y = std::max<int>(g.y, y1), to_y = std::min(g.y + g.w - 1, y2), from_x = std::max<int>(g.x, x1), to_x = std::min(g.x + g.w - 1, x2);
        if (from_y > to_y || from_x > to_x) return;
        const std::uint16_t *texels = atlas_ + std::size_t(g.cell) * slot * slot;
        const int step = (g.sw << 8) / g.w;
        for (int y = from_y; y <= to_y; ++y) {
            const std::uint16_t *src = texels + (y - g.y) * g.sh / g.w * slot;
            std::uint16_t *dst = out + std::size_t(y - y1) * (x2 - x1 + 1) + (from_x - x1);
            for (int x = from_x, u = (from_x - g.x) * step; x <= to_x; ++x, u += step, ++dst)
                *dst = g.alpha >= 32 ? src[u >> 8] : mix(src[u >> 8], *dst, g.alpha);
        }
    }

    static std::uint16_t swap(std::uint16_t v) { return Swapped ? std::uint16_t(v << 8 | v >> 8) : v; }
    static std::uint16_t mix(std::uint16_t over, std::uint16_t under, unsigned alpha) {  // alpha 0..32
        const auto spread = [](std::uint32_t v) { return (v | v << 16) & 0x07E0F81Fu; };
        const std::uint32_t o = spread(swap(over)), u = spread(swap(under));
        const std::uint32_t r = ((o * alpha + u * (32 - alpha)) >> 5) & 0x07E0F81Fu;
        return swap(std::uint16_t(r | r >> 16));
    }

    const std::uint16_t *from_ = nullptr, *atlas_ = nullptr, *to_ = nullptr;
    float cos_ = 1, sin_ = 0;
    int grain_count_ = 0;
    std::int16_t bin_[bins]{};
    std::uint8_t lifted_[Cells * Cells]{};
    Cell cell_[Cells * Cells]{};
    Grain grain_[Cells * Cells]{};
};

}  // namespace mfd::dust
