#!/usr/bin/env bash
# Boot the maintenance boot-flow stand-in (firmware/virtual/qemu_maint, issue #116) in Espressif QEMU inside the pinned
# image, with no network, no host devices and bounded CPU. Not a board image.
#
#   firmware/virtual/qemu_maint_run.sh <factory-build-dir> <staged-app.bin> <seconds> <uart-log>
#
# QEMU_OTA0=<bin, relative to the repository> also writes an image into ota_0 (the scanner stand-in).
# QEMU_STAGE2=<bin> also fills the second staging partition (`stage2`, 0xF00000).
# The factory image is flashed at 0x10000 with the bootloader (rollback enabled) and partition table of its build; the
# staged image is placed in the `stage` partition at 0xE00000, from where the stand-in installs it into an OTA slot on
# its first boot. UART0 is captured to <uart-log>. Paths are relative to the repository root. The flash file lives in
# the container and survives the emulated restarts of one run.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
build=$1; staged=$2; seconds=$3; out=$4
cpus=${MFD_VIRTUAL_CPUS:-2}
MSYS_NO_PATHCONV=1 docker run --rm -e QEMU_OTA0="${QEMU_OTA0:-}" -e QEMU_STAGE2="${QEMU_STAGE2:-}" --cpus="$cpus" --memory=2g --network=none \
  -v "$repo:/repo" -w "/repo/$build" espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84 bash -c "
set -e
. \$IDF_PATH/export.sh >/dev/null 2>&1
python -m esptool --chip esp32s3 merge_bin --output /tmp/flash.bin --fill-flash-size 16MB @flash_args 0xE00000 /repo/$staged \${QEMU_OTA0:+0x320000 /repo/\$QEMU_OTA0} \${QEMU_STAGE2:+0xF00000 /repo/\$QEMU_STAGE2} >/dev/null
python -c \"import binascii;open('/tmp/efuse.bin','wb').write(binascii.unhexlify('00'*38+'0c00'+'00'*(1024-40)))\"
nice -n 10 timeout --signal=KILL ${seconds} qemu-system-xtensa -M esp32s3 -m 8M -nographic -nic none \
  -drive file=/tmp/flash.bin,if=mtd,format=raw \
  -drive file=/tmp/efuse.bin,if=none,format=raw,id=efuse \
  -global driver=nvram.esp32s3.efuse,property=drive,value=efuse \
  -global driver=timer.esp32s3.timg,property=wdt_disable,value=true \
  -serial file:/repo/$out -monitor none || true
echo qemu-done
"
