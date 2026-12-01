#!/usr/bin/env bash
# Scratch runner used for the Phase 2 runs; host paths replaced by REPO and SCRATCH.
# Phase 2 association experiment runner (scratch).
# usage: run.sh <label> <elfmode: mount|tmp> <seconds> [extra esp-emu args] [RUST_LOG] [build-dir rel to repo] [cpus]
set -u
label=$1; mode=$2; secs=$3; extra=${4:-}; rlog=${5:-info}
bdir=${6:-firmware/virtual/qemu_probe/build-qemu-ble}; cpus=${7:-2}
R=${REPO:?set REPO to the repository root}
P=${SCRATCH:?set SCRATCH to a scratch directory holding espemu/, peer/ and phase2/}
cat > "$P/phase2/inner-$label.sh" <<'IN'
set -e
. $IDF_PATH/export.sh >/dev/null 2>&1
cd /repo/$BDIR
python -m esptool --chip esp32s3 merge_bin --output /tmp/flash.bin --fill-flash-size 16MB @flash_args >/dev/null
elf=$(ls /repo/$BDIR/*.elf | head -1)
if [ "$MODE" = tmp ]; then cp "$elf" /tmp/app.elf; elf=/tmp/app.elf; fi
sha256sum "$elf"
/bumble/bin/python -u /peer/bumble_test.py > /out/$LABEL.peer 2>&1 &
for i in $(seq 1 120); do grep -q "Waiting for esp-emu" /out/$LABEL.peer 2>/dev/null && break; sleep 0.5; done
date -u +%FT%T.%NZ
RUST_LOG=$RLOG nice -n 10 /emu/esp-emu --chip esp32s3 --firmware /tmp/flash.bin --elf "$elf" --psram-size 8M \
  --timeout ${SECS}s --log-color never --ble-hci tcp:127.0.0.1:9544 $EXTRA > /out/$LABEL.txt 2>&1 < /dev/null || true
IN
MSYS_NO_PATHCONV=1 docker run --rm --cpus="$cpus" --memory=3g --network=none \
  -e LABEL="$label" -e MODE="$mode" -e SECS="$secs" -e EXTRA="$extra" -e RLOG="$rlog" -e BDIR="$bdir" \
  -v "$R:/repo" -v "$P/espemu/x/esp-emu-1.3.0-x86_64-unknown-linux-gnu:/emu:ro" \
  -v "$P/espemu/venv-bumble:/bumble:ro" -v "$P/peer:/peer:ro" -v "$P/phase2:/out" \
  espressif/idf:v5.5.6 bash "/out/inner-$label.sh" 2>&1 | grep -v -E '^(Checking|Python 3|"python3"|Activating|Setting|\*|Done|Go to|  idf.py|$)'
