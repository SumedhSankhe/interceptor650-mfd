// Rotates raw 466 x 466 RGB565 logical frames (little endian) into the panel's physical frame with the three loops of
// mfd/display_rotation.hpp, for the image-quality check (tools/render/rotation_quality.py): "<name>.nearest", "<name>.ref"
// (the plain bilinear loop) and "<name>.fast" (the board's loop), all at MFD_DISPLAY_ROTATION_DEG.
// Usage: rotate_frames OUT_DIR frame.rgb565...   (the file name stem names the outputs)
#include "mfd/display_rotation.hpp"
#include <cstdio>
#include <string>
#include <vector>

using namespace mfd::display_rotation;

static void write(const std::string &path, const std::vector<std::uint16_t> &v) {
    std::FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(v.data(), 2, v.size(), f);
    std::fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    const std::string out = argv[1];
    for (int a = 2; a < argc; ++a) {
        std::vector<std::uint16_t> frame(panel_size * panel_size), n(frame.size()), r(frame.size()), f(frame.size());
        std::FILE *in = std::fopen(argv[a], "rb");
        if (!in || std::fread(frame.data(), 2, frame.size(), in) != frame.size()) return 3;
        std::fclose(in);
        std::string stem = argv[a];
        stem = stem.substr(stem.find_last_of("/\\") + 1);
        stem = stem.substr(0, stem.find('.'));
        const Rect all{0, 0, panel_size - 1, panel_size - 1};
        rotate_area<false, Filter::Nearest>(frame.data(), n.data(), all);
        rotate_area_reference<false, Filter::Bilinear>(frame.data(), r.data(), all);
        rotate_area<false, Filter::Bilinear>(frame.data(), f.data(), all);
        write(out + "/" + stem + ".nearest", n);
        write(out + "/" + stem + ".ref", r);
        write(out + "/" + stem + ".fast", f);
    }
    return 0;
}
