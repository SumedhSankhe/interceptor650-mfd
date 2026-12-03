#!/usr/bin/env bash
# Inside the project build image. /src is read-only, /out is a writable artifact directory.
set -euo pipefail
variant=${1:-standard}
level=${2:-original}
experiment=/src/firmware/virtual/startup75
original=/src/firmware/waveshare
project=${SCRATCH_PROJECT:-/tmp/startup75}
build=${SCRATCH_BUILD:-/tmp/startup75-build}
mkdir -p "$project"
if [[ ! -d "$project/firmware" ]]; then cp -r /src/firmware /src/simulator "$project/"; fi
source "$IDF_PATH/export.sh" >/dev/null 2>&1
cd "$project/firmware/waveshare"
python "$experiment/install.py" "$experiment" "$original" "$variant"
if [[ "$level" == original ]]; then cp "$experiment/approved.bin" main/
elif [[ "$level" == xor ]]; then
    python "$experiment/pack.py" "$experiment/approved.bin" --level 9 --xor --output main/approved.bin
    echo 'target_compile_definitions(${COMPONENT_LIB} PRIVATE STARTUP_XOR=1)' >> main/CMakeLists.txt
else python "$experiment/pack.py" "$experiment/approved.bin" --level "$level" --output main/approved.bin; fi
defaults='sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults'
reduced=OFF
if [[ "$variant" == radio || "$variant" == host ]]; then
    defaults+=';sdkconfig.ble.defaults;sdkconfig.ble-central.defaults'
    reduced=ON
fi
if [[ "$variant" == host ]]; then defaults+=";$experiment/host.defaults"; fi
name="$variant-$level"
config="$project/config-$variant"
idf.py -B "$build" -DSDKCONFIG="$config" -DSDKCONFIG_DEFAULTS="$defaults" -DMFD_REDUCED_DRAW_BUFFERS="$reduced" reconfigure build >"/out/$name.build.log" 2>&1
cd "$build"
python -m esptool --chip esp32s3 merge_bin --output "/out/$name.bin" --fill-flash-size 16MB @flash_args >/dev/null
cp interceptor650_mfd.elf "/out/$name.elf"
wc -c interceptor650_mfd.bin >"/out/$name.size"
