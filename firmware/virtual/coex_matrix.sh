#!/usr/bin/env bash
# Combined-radio experiment matrix (docs/verification/radio/virtual-coex.md). Runs named experiments
# sequentially through coex_run.sh, one fresh emulator boot and one new evidence directory each.
#
#   ESP_EMU_DIR=... BUMBLE_VENV=... firmware/virtual/coex_matrix.sh <build-dir> <evidence-root> <tag> [names...]
#
# Evidence goes to <evidence-root>/<tag>-<name>. Existing directories are never overwritten: rerun
# with a new tag. Without names every experiment runs. Mode bits: 1 Wi-Fi, 2 central, 4 peripheral.
# --credit-model is a synthetic assumption (coex_peers.py), not a model of the ESP32-S3 controller.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
build=$1; root=$2; tag=$3; shift 3
# name | seconds | NVS | peers (or none) | hotspot (or none)
matrix=(
  "c1-wifi|150|mode:u8:1|none|"
  "c2-central|150|mode:u8:2|--no-phone|none"
  "c3-peripheral|150|mode:u8:4|--no-obd|none"
  "c4-ble-both|150|mode:u8:6||none"
  "c5-wifi-central|150|mode:u8:3|--no-phone|"
  "c6-wifi-peripheral|150|mode:u8:5|--no-obd|"
  "c7-all|150|mode:u8:7||"
  "f1-wifi-cycle|180|mode:u8:7,f_wcyc:u16:40||"
  "f2-peer-disappear|180|mode:u8:7|--obd-drop-at 30 --obd-away 20 --phone-drop-at 70 --phone-away 15|"
  "f3-delay-malformed|180|mode:u8:7|--delay-every 7 --delay-s 8 --malformed-every 11 --phone-malformed-every 13|--delay-every 17 --delay-s 8 --corrupt-every 23 --close-every 41"
  "f4-bursts|180|mode:u8:7,f_wburst:u16:60|--burst 200 --obd-burst-at 30 --phone-burst-at 45|"
  "f5-order-wifi-last|180|mode:u8:7,d_wifi:u16:40||"
  "f6-order-ble-last|180|mode:u8:7,wifi_first:u8:1,d_ph:u16:30,d_obd:u16:50||"
  "f7-restart|200|mode:u8:7,f_rst:u16:60||"
  "f8-exhaust|180|mode:u8:7,f_exh:u16:40||"
  "f8b-exhaust-credit-model|180|mode:u8:7,f_exh:u16:40|--credit-model 4,30,12|"
  "f8c-exhaust-credit-model-wifi-off|180|mode:u8:6,f_exh:u16:40|--credit-model 4,30,12|none"
  "f9-obd-absent|150|mode:u8:7|--no-obd|"
  "f10-hotspot-down|150|mode:u8:7||none"
  "f11-wrong-password|150|mode:u8:7,pass:string:not-the-ap-pass||"
  "f12-peers-late|180|mode:u8:7|--start-delay 60|"
)
want=("$@")
for row in "${matrix[@]}"; do
  IFS='|' read -r name secs nvs peers hotspot <<< "$row"
  if [[ ${#want[@]} -gt 0 ]] && [[ ! " ${want[*]} " =~ " $name " ]]; then continue; fi
  out="$root/$tag-$name"
  echo "$(date -u +%T) $out"
  MFD_COEX_NVS="$nvs" MFD_COEX_PEERS="$peers" MFD_COEX_HOTSPOT="$hotspot" \
    "$here/coex_run.sh" "$build" "$secs" "$out" > /dev/null 2>&1 || echo "  runner exit=$?"
done
