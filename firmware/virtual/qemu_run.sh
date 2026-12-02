#!/usr/bin/env bash
# Boot an ESP-IDF build directory in Espressif QEMU inside the pinned image, with no
# network, no host devices and bounded CPU.
#
#   firmware/virtual/qemu_run.sh <build-dir> <seconds> <uart-log> [psram-MiB]
#       Capture UART0 to <uart-log> for <seconds> of wall time.
#   MFD_HARNESS=<transcript> firmware/virtual/qemu_run.sh <build-dir> <seconds> <harness-output> [psram-MiB]
#       Expose UART0 on a loopback TCP socket inside the container and run
#       firmware/virtual/serial_harness.py against it; its report goes to <harness-output>.
#
# Paths are relative to the repository root. QEMU comes from espressif/idf:v5.5.6
# (esp_develop_9.2.2_20260417). The eFuse image is the esp32s3 default from
# $IDF_PATH/tools/idf_py_actions/qemu_ext.py (chip revision 0.3: byte 38 = 0x0c, 1,024 bytes).
# The runner disables the timer-group watchdog as `idf.py qemu` does, so the endurance
# verifier's watchdog check is weaker under QEMU than on hardware.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
build=$1; seconds=$2; out=$3; psram=${4:-8}
cpus=${MFD_VIRTUAL_CPUS:-2}
harness=${MFD_HARNESS:-}
if [[ -n "$harness" ]]; then
  serial="-serial tcp:127.0.0.1:5555,server=on,wait=on"
  after="rc=0; python /repo/firmware/virtual/serial_harness.py socket://127.0.0.1:5555 /repo/$harness > /repo/$out 2>&1 || rc=\$?; echo harness-exit=\$rc >> /repo/$out; kill \$qpid || true"
else
  serial="-serial file:/repo/$out"
  after="wait \$qpid || true"
fi
MSYS_NO_PATHCONV=1 docker run --rm --cpus="$cpus" --memory=2g --network=none \
  -v "$repo:/repo" -w "/repo/$build" espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84 bash -c "
set -e
. \$IDF_PATH/export.sh >/dev/null 2>&1
python -m esptool --chip esp32s3 merge_bin --output /tmp/flash.bin --fill-flash-size 16MB @flash_args >/dev/null
python -c \"import binascii;open('/tmp/efuse.bin','wb').write(binascii.unhexlify('00'*38+'0c00'+'00'*(1024-40)))\"
octal=''
grep -q '^CONFIG_SPIRAM_MODE_OCT=y' sdkconfig && octal='-global driver=ssi_psram,property=is_octal,value=true'
nice -n 10 timeout --signal=KILL ${seconds} qemu-system-xtensa -M esp32s3 -m ${psram}M -nographic -nic none \
  -drive file=/tmp/flash.bin,if=mtd,format=raw \
  -drive file=/tmp/efuse.bin,if=none,format=raw,id=efuse \
  -global driver=nvram.esp32s3.efuse,property=drive,value=efuse \
  -global driver=timer.esp32s3.timg,property=wdt_disable,value=true \
  \$octal ${serial} -monitor none &
qpid=\$!
sleep 1
${after}
echo qemu-done
"
