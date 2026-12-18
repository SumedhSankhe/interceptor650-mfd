#!/usr/bin/env bash
# Boot an ESP-IDF build directory in Espressif esp-emulator (esp-emu) inside the pinned
# espressif/idf:v5.5.6 image, with no network, no host devices and bounded CPU.
#
#   ESP_EMU_DIR=<dir containing esp-emu> firmware/virtual/espemu_run.sh <build-dir> <seconds> <out> [extra esp-emu args...]
#       Console (stdout and emulator log) goes to <out>. Extra arguments may contain spaces.
#   MFD_HARNESS=<transcript>
#       UART0 is bridged to a loopback socket and firmware/virtual/serial_harness.py drives it;
#       the harness report goes to <out>, the UART transcript to <transcript>, the console to
#       <transcript>.console.
#   MFD_ECHO_PORT=<port>
#       Also start a loopback TCP echo server; the firmware reaches it at the emulator's gateway
#       address (the gateway is container loopback).
#   MFD_BLE_PEER=<host path of a Bumble script> BUMBLE_VENV=<host venv with bumble>
#       Run the script as a virtual BLE controller and peer on loopback TCP 9544 and add
#       --ble-hci tcp:127.0.0.1:9544. The script's output goes to <out>.peer.
#
# ESP_EMU_DIR must hold the verified v1.3.0 x86_64 Linux release (docs/verification/build/virtual.md).
# Flash size follows the 16 MiB merged image; PSRAM is 8 MiB. Paths are relative to the
# repository root. The container has no network, so the emulator's built-in access point and
# user-mode NAT reach nothing outside the container.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
build=$1; seconds=$2; out=$3; shift 3
cpus=${MFD_VIRTUAL_CPUS:-2}
: "${ESP_EMU_DIR:?set ESP_EMU_DIR to the extracted esp-emu release directory}"
elf=$(basename "$(ls "$repo/$build"/*.elf | head -1)")

# Arguments travel through a file, one per line, so nothing is re-split by a shell.
args_file="$repo/$build/espemu.args"
{
  printf '%s\n' --chip esp32s3 --firmware /tmp/flash.bin --elf "/repo/$build/$elf" \
    --psram-size 8M --timeout "${seconds}s" --log-color never
  if [[ -n "${MFD_BLE_PEER:-}" ]]; then printf '%s\n' --ble-hci tcp:127.0.0.1:9544; fi
  if [[ -n "${MFD_HARNESS:-}" ]]; then printf '%s\n' --uart-tcp 127.0.0.1:5555; fi
  for a in "$@"; do printf '%s\n' "$a"; done
} > "$args_file"

mounts=(-v "$repo:/repo" -v "$ESP_EMU_DIR:/emu:ro")
if [[ -n "${MFD_BLE_PEER:-}" ]]; then
  : "${BUMBLE_VENV:?set BUMBLE_VENV with MFD_BLE_PEER}"
  mounts+=(-v "$BUMBLE_VENV:/bumble:ro" -v "$(dirname "$MFD_BLE_PEER"):/peer:ro")
fi

cat > "$repo/$build/espemu.run.sh" <<EOF
set -e
. \$IDF_PATH/export.sh >/dev/null 2>&1
cd /repo/$build
python -m esptool --chip esp32s3 merge_bin --output /tmp/flash.bin --fill-flash-size 16MB @flash_args >/dev/null
mapfile -t A < /repo/$build/espemu.args
if [[ -n "${MFD_ECHO_PORT:-}" ]]; then
  python -c '
import socket
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", ${MFD_ECHO_PORT:-0})); s.listen()
while True:
    c, _ = s.accept(); c.sendall(c.recv(256)); c.close()' &
fi
if [[ -n "${MFD_BLE_PEER:-}" ]]; then
  /bumble/bin/python -u /peer/$(basename "${MFD_BLE_PEER:-none}") > /repo/$out.peer 2>&1 &
  sleep 3
fi
if [[ -n "${MFD_HARNESS:-}" ]]; then
  nice -n 10 /emu/esp-emu "\${A[@]}" > /repo/${MFD_HARNESS:-x}.console 2>&1 &
  qpid=\$!
  sleep 2
  rc=0
  python /repo/firmware/virtual/serial_harness.py --ready ping socket://127.0.0.1:5555 /repo/${MFD_HARNESS:-x} > /repo/$out 2>&1 || rc=\$?
  echo harness-exit=\$rc >> /repo/$out
  kill \$qpid 2>/dev/null || true
else
  nice -n 10 /emu/esp-emu "\${A[@]}" > /repo/$out 2>&1 < /dev/null || true
fi
echo espemu-done
EOF
MSYS_NO_PATHCONV=1 docker run --rm --cpus="$cpus" --memory=3g --network=none \
  "${mounts[@]}" espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84 bash "/repo/$build/espemu.run.sh"
