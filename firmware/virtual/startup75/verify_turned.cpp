// Upright frames on stdin, the CRC-32 of each as the board's own rotation turns it on stdout (verify_turned.py).
#include "mfd/display_rotation.hpp"
#include <cstdio>
#include <vector>
int main() {
    namespace dr = mfd::display_rotation;
    constexpr int n = dr::panel_size;
    std::vector<std::uint16_t> in(n * n), out(n * n);
    while (std::fread(in.data(), 2, in.size(), stdin) == in.size()) {
        for (int y = 0; y < n; y += 12) dr::rotate_area<true, dr::Filter::Bilinear>(in.data(), out.data() + y * n, {0, y, n - 1, y + 11 < n ? y + 11 : n - 1});
        std::uint32_t c = ~0u;
        const auto *p = reinterpret_cast<const unsigned char *>(out.data());
        for (std::size_t i = 0; i < out.size() * 2; ++i) { c ^= p[i]; for (int b = 0; b < 8; ++b) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0); }
        std::printf("%u\n", ~c);
    }
}
