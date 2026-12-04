#!/bin/bash
# One-command on-bike session for the `live` image (macOS). Run from anywhere:
#
#   bash tools/bike/session.sh
#
# It needs no port name or ID: it finds the board's USB serial port itself, creates a private
# log under ~/mfd-private/live/ (outside the repository), keeps the Mac awake, and captures every
# board line without resetting the board (tools/cts/bench.py). The first run creates a Python
# environment in ~/.venvs/mfd-ble and installs pyserial 3.5 (needs internet once).
#
# While it runs, type at the prompt:
#   note TEXT     write a timestamped note into the log (meter readings, key on, engine start ...)
#   pod status    ask the board for its Tripper pod status
#   status        ask the board for its phone-link status
#   quit          end the capture
# Afterwards: python3 tools/bike/summarize.py <the log path printed at the start>
set -euo pipefail

repo="$(cd "$(dirname "$0")/../.." && pwd)"
venv="$HOME/.venvs/mfd-ble"
logdir="$HOME/mfd-private/live"

if [ "$(uname)" != "Darwin" ]; then
    echo "This script is for macOS. On Windows run tools/cts/bench.py with the COM port." >&2
    exit 1
fi

if [ ! -x "$venv/bin/python3" ]; then
    echo "Creating the Python environment in $venv ..."
    python3 -m venv "$venv"
fi
if ! "$venv/bin/python3" -c "import serial" 2>/dev/null; then
    echo "Installing pyserial 3.5 ..."
    "$venv/bin/pip" install --quiet pyserial==3.5
fi

ports=$(ls /dev/cu.usbmodem* 2>/dev/null || true)
count=$(printf '%s\n' "$ports" | grep -c . || true)
if [ "$count" -eq 0 ]; then
    echo "No board found (no /dev/cu.usbmodem* port). Plug the board into the Mac and run this again." >&2
    exit 1
fi
if [ "$count" -gt 1 ]; then
    echo "More than one USB serial device is connected:" >&2
    printf '  %s\n' $ports >&2
    echo "Unplug everything except the board and run this again." >&2
    exit 1
fi

mkdir -p "$logdir"
log="$logdir/$(date -u +%Y%m%dT%H%M%SZ)-bike.log"

cat <<EOF

  Board port : $ports
  Private log: $log

  Checklist (type each as a note, for example: note key on)
   1. note key on            -- turn the ignition on (engine off)
   2. note battery <meter volts> V  -- meter across the battery terminals, key on, engine off
   3. note engine start      -- start the engine, let it idle about 2 minutes
   4. note battery <meter volts> V  -- meter at the battery again, engine idling
   5. Open the Royal Enfield app; start a short navigation; note what the board shows
   6. Swipe through the board's screens (Telemetry, Hybrid, Navigation, Codes)
   7. note engine stop  /  note key off
   8. type: quit

  Keep the Mac on power with the lid open. Unplugging the board is fine: logging resumes.

EOF

cd "$repo"
exec caffeinate -dims "$venv/bin/python3" tools/cts/bench.py "/dev/cu.usbmodem*" "$log" \
    --show "OBD status" --show "OBD link" --show "OBD dtc" --show "POD state" --show "POD status" --show "CTS link" --show "SD log"
