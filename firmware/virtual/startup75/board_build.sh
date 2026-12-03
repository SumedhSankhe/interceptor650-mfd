#!/usr/bin/env bash
# Build the live image with the startup-animation experiment patched into a disposable copy.
# Inside the project build image: /src is the repository (read-only), /out a writable artifact
# directory, /scratch a writable directory kept between runs for incremental builds.
#
#   board_build.sh <baseline|lookahead> <original|xor> [perf]
#
# perf adds board_perf.inc and FreeRTOS run-time statistics (sdkconfig.resource-monitor.defaults).
# Writes /out/board-<player>-<level>[-perf].bin (the application only; flash it at 0x10000 and keep nvs).
set -euo pipefail
player=${1:-lookahead}
level=${2:-original}
perf=${3:-}
experiment=/src/firmware/virtual/startup75
original=/src/firmware/waveshare
project=/scratch/project
build=/scratch/build
mkdir -p "$project/firmware"
# Copy the sources each time (they are small); leave out host build directories.
tar -C /src --exclude='firmware/waveshare/build*' --exclude='firmware/waveshare/sdkconfig' \
    -cf - firmware simulator | tar -C "$project" -xf -
source "$IDF_PATH/export.sh" >/dev/null 2>&1
cd "$project/firmware/waveshare"
python "$experiment/install_board.py" "$experiment" "$original" "$player" $perf
if [[ "$level" == original ]]; then cp "$experiment/approved.bin" main/
elif [[ "$level" == xor ]]; then
    python "$experiment/pack.py" "$experiment/approved.bin" --level 9 --xor --output main/approved.bin
    echo 'target_compile_definitions(${COMPONENT_LIB} PRIVATE STARTUP_XOR=1)' >> main/CMakeLists.txt
else echo "board_build.sh: level must be original or xor" >&2; exit 2; fi
# The live variant's options and layers, as in firmware/build.sh.
layers='sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults'
name="board-$player-$level${perf:+-perf}"
if [[ -n "$perf" ]]; then layers+=";sdkconfig.resource-monitor.defaults"; fi
# An existing sdkconfig ignores changed layers, so regenerate it every time.
rm -f "$build/sdkconfig"
idf.py -B "$build" -DSDKCONFIG="$build/sdkconfig" -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON \
    "-DSDKCONFIG_DEFAULTS=$layers" build >"/out/$name.build.log" 2>&1
cp "$build/interceptor650_mfd.bin" "/out/$name.bin"
cp "$build/interceptor650_mfd.elf" "/out/$name.elf"
wc -c <"/out/$name.bin" >"/out/$name.size"
sha256sum "/out/$name.bin" | cut -d' ' -f1 >>"/out/$name.size"
cat "/out/$name.size"
