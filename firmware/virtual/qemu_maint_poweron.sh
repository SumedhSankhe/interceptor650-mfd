#!/usr/bin/env bash
# Power-on counter check in Espressif QEMU (issue #116): the factory stand-in is started N times on one flash file that
# survives the launches; each launch is a power-on reset (rst:0x1) killed after <seconds>, well inside the 30 s healthy
# window. Shows the real maint_boot_early counting power-on boots and entering maintenance at the owner's limit.
#
#   firmware/virtual/qemu_maint_poweron.sh <factory-build-dir> <launches> <seconds> <uart-log>
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
build=$1; n=$2; seconds=$3; out=$4
MSYS_NO_PATHCONV=1 docker run --rm --cpus=2 --memory=2g --network=none -v "$repo:/repo" -w "/repo/$build" \
  espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84 bash -c "
set -e
. \$IDF_PATH/export.sh >/dev/null 2>&1
python -m esptool --chip esp32s3 merge_bin --output /tmp/flash.bin --fill-flash-size 16MB @flash_args >/dev/null
python -c \"import binascii;open('/tmp/efuse.bin','wb').write(binascii.unhexlify('00'*38+'0c00'+'00'*(1024-40)))\"
: > /repo/$out
for i in \$(seq 1 $n); do
  echo \"=== launch \$i (power-on)\" >> /repo/$out
  timeout --signal=KILL $seconds qemu-system-xtensa -M esp32s3 -m 8M -nographic -nic none \
    -drive file=/tmp/flash.bin,if=mtd,format=raw -drive file=/tmp/efuse.bin,if=none,format=raw,id=efuse \
    -global driver=nvram.esp32s3.efuse,property=drive,value=efuse -global driver=timer.esp32s3.timg,property=wdt_disable,value=true \
    -serial file:/tmp/u.txt -monitor none || true
  cat /tmp/u.txt >> /repo/$out; rm -f /tmp/u.txt
done
echo qemu-done
"
