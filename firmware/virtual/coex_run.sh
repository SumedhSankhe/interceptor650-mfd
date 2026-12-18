#!/usr/bin/env bash
# Run one combined-radio experiment (docs/verification/radio/virtual-coex.md) in esp-emu inside the pinned
# espressif/idf:v5.5.6 image, with no network, no host devices and bounded CPU and memory.
#
#   ESP_EMU_DIR=... BUMBLE_VENV=... firmware/virtual/coex_run.sh <build-dir> <seconds> <evidence-dir>
#
#   <evidence-dir> must not exist; every run gets its own directory, kept whether it passes or fails.
#   MFD_COEX_NVS      comma-separated key:type:value for NVS namespace "coex" (type u8, u16, u32 or
#                     string), e.g. "mode:u8:7,d_obd:u16:20". Empty: firmware defaults.
#   MFD_COEX_PEERS    arguments for coex_peers.py, or "none" to run without a BLE controller.
#   MFD_COEX_HOTSPOT  arguments for coex_hotspot.py, or "none".
#   MFD_VIRTUAL_CPUS  container CPUs (default 2). Memory is capped at 3 GiB.
#
# Writes console.txt, peers.txt, hotspot.txt, nvs.csv and run.txt (provenance) to <evidence-dir>.
# The emulator's access point uses its documented defaults (SSID myssid, WPA2-PSK), which are
# emulator test values, not real credentials.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
build=$1; seconds=$2; out=$3
cpus=${MFD_VIRTUAL_CPUS:-2}
: "${ESP_EMU_DIR:?set ESP_EMU_DIR to the extracted esp-emu 1.3.0 release directory}"
peers=${MFD_COEX_PEERS-}
hotspot=${MFD_COEX_HOTSPOT-}
if [[ "$peers" != none ]]; then : "${BUMBLE_VENV:?set BUMBLE_VENV (bumble 0.0.236)}"; fi
if [[ -e "$repo/$out" ]]; then echo "evidence directory exists: $out" >&2; exit 2; fi
mkdir -p "$repo/$out"
elf=$(basename "$(ls "$repo/$build"/*.elf | head -1)")

{
  echo "key,type,encoding,value"
  echo "coex,namespace,,"
  IFS=',' read -r -a kv <<< "${MFD_COEX_NVS-}"
  for item in "${kv[@]}"; do
    [[ -z "$item" ]] && continue
    IFS=':' read -r k t v <<< "$item"
    if [[ "$t" == string ]]; then echo "$k,data,string,$v"; else echo "$k,data,$t,$v"; fi
  done
} > "$repo/$out/nvs.csv"

{
  echo "date_utc=$(date -u +%FT%TZ)"
  # HEAD when the run starts; the image itself is identified by elf_sha256 below.
  echo "commit=$(git -C "$repo" rev-parse HEAD)$(git -C "$repo" diff --quiet HEAD -- firmware tools || echo '+uncommitted')"
  echo "build=$build"
  echo "seconds=$seconds cpus=$cpus memory=3g network=none"
  echo "nvs=${MFD_COEX_NVS-}"
  echo "peers=${peers}"
  echo "hotspot=${hotspot}"
  echo "esp_emu=$(basename "$ESP_EMU_DIR")"
} > "$repo/$out/run.txt"

mounts=(-v "$repo:/repo" -v "$ESP_EMU_DIR:/emu:ro")
if [[ "$peers" != none ]]; then mounts+=(-v "$BUMBLE_VENV:/bumble:ro"); fi

MSYS_NO_PATHCONV=1 docker run --rm --cpus="$cpus" --memory=3g --network=none "${mounts[@]}" \
  -e BUILD="$build" -e ELF="$elf" -e OUT="$out" -e SECONDS_RUN="$seconds" -e PEERS="$peers" -e HOTSPOT="$hotspot" \
  espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84 bash -c '
set -e
. $IDF_PATH/export.sh >/dev/null 2>&1
cd /repo/$BUILD
python $IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py generate \
  /repo/$OUT/nvs.csv /tmp/nvs.bin 0x6000 >/dev/null
python -m esptool --chip esp32s3 merge_bin --output /tmp/flash.bin --fill-flash-size 16MB @flash_args 0x9000 /tmp/nvs.bin >/dev/null
{
  echo "app_bin_bytes=$(stat -c %s /repo/$BUILD/*.bin | head -1)"
  echo "app_bin_sha256=$(sha256sum /repo/$BUILD/interceptor650_mfd.bin 2>/dev/null | cut -c1-64)"
  echo "elf_sha256=$(sha256sum /repo/$BUILD/$ELF | cut -c1-64)"
  echo "esp_emu_version=$(/emu/esp-emu --version 2>/dev/null | tail -1)"
} >> /repo/$OUT/run.txt
args=(--chip esp32s3 --firmware /tmp/flash.bin --elf /repo/$BUILD/$ELF --psram-size 8M --timeout ${SECONDS_RUN}s
      --log-color never --net user,net=10.0.2.0/24 --wifi-auth wpa2-psk)
if [[ "$HOTSPOT" != none ]]; then
  python -u /repo/firmware/virtual/coex_hotspot.py $HOTSPOT > /repo/$OUT/hotspot.txt 2>&1 &
  hot_pid=$!
fi
if [[ "$PEERS" != none ]]; then
  /bumble/bin/python -u /repo/firmware/virtual/coex_peers.py $PEERS > /repo/$OUT/peers.txt 2>&1 &
  peer_pid=$!
  for i in $(seq 1 120); do grep -q "Waiting for esp-emu" /repo/$OUT/peers.txt 2>/dev/null && break; sleep 0.5; done
  args+=(--ble-hci tcp:127.0.0.1:9544)
fi
nice -n 10 /emu/esp-emu "${args[@]}" > /repo/$OUT/console.txt 2>&1 < /dev/null || echo "esp-emu exit=$?" >> /repo/$OUT/run.txt
# Stop the peers so they print a final summary covering the whole run.
for p in ${peer_pid:-} ${hot_pid:-}; do kill -TERM $p 2>/dev/null || true; done
sleep 2
echo "finished_utc=$(date -u +%FT%TZ)" >> /repo/$OUT/run.txt
'
