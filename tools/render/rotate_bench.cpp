// Host timing of mfd/display_rotation.hpp: the plain per-pixel loop (rotate_area_reference) against the board's loop
// (rotate_area), on a raw 466 x 466 RGB565 frame (little endian, as tools/render writes it) or, without an argument, on
// noise. The times are x86 in a container: they show the ratio between the loops, NOT the ESP32-S3's time (PSRAM reads,
// 240 MHz, small caches). Build: g++ -O2 -std=c++17 -Ifirmware/include tools/render/rotate_bench.cpp
#include "mfd/display_rotation.hpp"
#include <chrono>
#include <cstdio>
#include <vector>

using namespace mfd::display_rotation;

template <class F> static double time_us(F f, int reps) {
    f();
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < reps; ++i) f();
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / reps;
}

int main(int argc, char **argv) {
    std::vector<std::uint16_t> frame(panel_size * panel_size);
    if (argc > 1) {
        std::FILE *f = std::fopen(argv[1], "rb");
        if (!f || std::fread(frame.data(), 2, frame.size(), f) != frame.size()) return 2;
        std::fclose(f);
    } else {
        for (std::size_t i = 0; i < frame.size(); ++i) frame[i] = static_cast<std::uint16_t>(i * 2654435761u >> 16);
    }
    std::vector<std::uint16_t> out(panel_size * panel_size);
    const Rect all{0, 0, panel_size - 1, panel_size - 1};
    const double rb = time_us([&] { rotate_area_reference<true, Filter::Bilinear>(frame.data(), out.data(), all); }, 20);
    const double fb = time_us([&] { rotate_area<true, Filter::Bilinear>(frame.data(), out.data(), all); }, 20);
    const double rn = time_us([&] { rotate_area_reference<true, Filter::Nearest>(frame.data(), out.data(), all); }, 20);
    const double fn = time_us([&] { rotate_area<true, Filter::Nearest>(frame.data(), out.data(), all); }, 20);
    int flat = 0;
    for (int y = 0; y + 1 < panel_size; ++y)
        for (int x = 0; x + 1 < panel_size; ++x) {
            const std::uint16_t a = frame[y * panel_size + x];
            if (a == frame[y * panel_size + x + 1] && a == frame[(y + 1) * panel_size + x] && a == frame[(y + 1) * panel_size + x + 1]) ++flat;
        }
    std::printf("%s: flat 2x2 neighbourhoods %.1f %%\n  bilinear: reference %.0f us, board loop %.0f us (x%.2f)\n  nearest:  reference %.0f us, board loop %.0f us (x%.2f)\n",
                argc > 1 ? argv[1] : "noise", 100.0 * flat / ((panel_size - 1) * (panel_size - 1)), rb, fb, rb / fb, rn, fn, rn / fn);
    return 0;
}
