#!/usr/bin/env bash
# Off-board render of the gen3 face: compiles firmware/waveshare/main/gen3_face.cpp with its fonts and icons against
# the LVGL 8.3.11 of the pinned vendor tree, inside the firmware build image (run firmware/build.sh once first, so the
# image exists), and writes one PNG per scene of tools/render/gen3_render.cpp. A mock-up, not a photograph of the
# panel. Usage, from the repository root in Git Bash or Linux:
#   tools/render/render.sh OUT_DIR
# Optional: MFD_RENDER_FILTER=1 (nearest) or 2 (bilinear), with MFD_RENDER_ROTATION=<deg> (default 60), runs each frame through
# firmware/include/mfd/display_rotation.hpp, so the PNGs show what the rider sees with the rotation applied.
set -euo pipefail
out=${1:?usage: tools/render/render.sh OUT_DIR}
repo=$(cd "$(dirname "$0")/../.." && pwd)
image=$(docker images --format '{{.Repository}}:{{.Tag}}' 'interceptor650-mfd-idf' | head -n 1)
[[ -n "$image" ]] || { echo "render.sh: no interceptor650-mfd-idf image; run firmware/build.sh live first" >&2; exit 1; }
mkdir -p "$out"
mount=$repo
command -v cygpath > /dev/null && mount=$(cygpath -w "$repo")
MSYS_NO_PATHCONV=1 docker run --rm -e MFD_RENDER_ROTATION="${MFD_RENDER_ROTATION:-}" -e MFD_RENDER_FILTER="${MFD_RENDER_FILTER:-}" -v "$mount:/repo" -w /repo "$image" bash -c '
set -e
lv=/vendor/examples/esp-idf/07_LVGL_Test/components/lvgl
work=$(mktemp -d)
mkdir -p "$work/obj" "$work/out"
flags="-O1 -DLV_CONF_INCLUDE_SIMPLE -DMFD_GEN3_RETAINED_SPEED=1 -DMFD_GEN3_RETAINED_SCENES=1 -DMFD_PHONE_ALERTS=1 -DMFD_POD_LISTEN=1 -Itools/render -Itools/render/stub -Ifirmware/test -I$lv -I$lv/src -Ifirmware/include -Ifirmware/waveshare/main${MFD_RENDER_FILTER:+ -DMFD_RENDER_FILTER=$MFD_RENDER_FILTER -DMFD_DISPLAY_ROTATION_DEG=${MFD_RENDER_ROTATION:-60}}"
n=0
for f in $(find $lv/src -name "*.c") firmware/waveshare/main/gen3_l*.c firmware/waveshare/main/gen3_o*.c \
         firmware/waveshare/main/maint_screen.c firmware/waveshare/main/gen3_icons.c; do
  gcc $flags -w -c "$f" -o "$work/obj/$n.o" & n=$((n+1)); [ $((n % 16)) -eq 0 ] && wait
done
wait
g++ -std=c++17 $flags -Wall -Wextra -c firmware/waveshare/main/gen3_face.cpp -o "$work/obj/face.o"
g++ -std=c++17 $flags -Wall -Wextra -c tools/render/gen3_render.cpp -o "$work/obj/render.o"
g++ -std=c++17 $flags -Wall -Wextra -c firmware/waveshare/main/fillup_panel.cpp -o "$work/obj/fillup.o"
g++ -std=c++17 $flags -Wall -Wextra -c tools/render/fillup_touch.cpp -o "$work/touch.o"
g++ $(ls "$work"/obj/*.o | grep -v "/render.o") "$work/touch.o" -o "$work/touch"
"$work/touch"
g++ "$work"/obj/*.o -o "$work/render"
cd "$work" && ./render
cp "$work"/out/*.rgb565 /repo/.render-tmp/ 2>/dev/null || { mkdir -p /repo/.render-tmp && cp "$work"/out/*.rgb565 /repo/.render-tmp/; }
'
python3 "$repo/tools/render/to_png.py" "$repo/.render-tmp" "$out" || python "$repo/tools/render/to_png.py" "$repo/.render-tmp" "$out"
rm -rf "$repo/.render-tmp"
