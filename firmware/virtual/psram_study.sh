#!/usr/bin/env bash
# Draw-buffer study (#34): build each candidate endurance image with flush tracing and run it in
# esp-emu. Results go to docs/evidence/2026-11-30-psram-study/<name>.txt. Virtual only: allocation
# and driver behaviour are meaningful, timing is not (docs/verification/build/virtual.md).
#
#   WAVESHARE_VENDOR_HOST=... ESP_EMU_DIR=... [MFD_CCACHE_DIR=...] firmware/virtual/psram_study.sh [seconds] [names...]
set -euo pipefail  # bash 4+ (associative array)
repo=$(cd "$(dirname "$0")/../.." && pwd)
seconds=${1:-150}; shift || true
out=docs/evidence/2026-11-30-psram-study
mkdir -p "$repo/$out"
declare -A cfg=(
  [A-internal58x2]="-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_DOUBLE_DRAW_BUFFER=ON"
  [B-internal116x2]=""
  [C-psram58x2-staged]="-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_DOUBLE_DRAW_BUFFER=ON -DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=staged"
  [C-psram58x2-direct]="-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_DOUBLE_DRAW_BUFFER=ON -DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct"
  [D-psram116x2-staged]="-DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=staged"
  [D-psram116x2-direct]="-DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct"
  [E-psram58x2-bounce]="-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_DOUBLE_DRAW_BUFFER=ON -DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=bounce"
  [E-psram116x2-bounce]="-DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=bounce"
  [F-internal58x1]="-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_SINGLE_DRAW_BUFFER=ON"
  [F-internal116x1]="-DMFD_SINGLE_DRAW_BUFFER=ON"
  [F-psram116x1-direct]="-DMFD_SINGLE_DRAW_BUFFER=ON -DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct"
)
names=("$@"); [[ ${#names[@]} -gt 0 ]] || names=($(printf '%s\n' "${!cfg[@]}" | sort))
for n in "${names[@]}"; do
  b=build-study-$n
  # shellcheck disable=SC2086
  "$repo/firmware/virtual/idf.sh" firmware/waveshare -B "$b" -DSDKCONFIG="$b/sdkconfig" -DMFD_ENDURANCE=ON \
    -DMFD_FLUSH_TRACE=ON ${cfg[$n]} "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.flush-trace.defaults" build \
    > "$repo/firmware/waveshare/$b.log" 2>&1 || { echo "$n build FAILED"; continue; }
  "$repo/firmware/virtual/espemu_run.sh" "firmware/waveshare/$b" "$seconds" "$out/$n.txt" > /dev/null 2>&1 \
    || echo "$n: emulator runner exited with status $?"
  echo "$n: $(grep -a -c 'bench: tick' "$repo/$out/$n.txt") ticks"
done
