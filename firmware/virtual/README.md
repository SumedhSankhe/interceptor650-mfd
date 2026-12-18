# Virtual ESP32-S3 targets

Emulator tooling for [#33](https://github.com/SumedhSankhe/interceptor650-mfd/issues/33). Results and
fidelity limits are in [docs/verification/build/virtual.md](../../docs/verification/build/virtual.md). Virtual results
are never physical qualification. Never flash a probe image or an `MFD_VIRTUAL_PANEL` image to the board.

Everything runs in the `espressif/idf` v5.5.6 container, pinned by digest
(`sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84`), with no host devices. Emulator runs
also have no network. Scripts are bash; on Windows run them from Git Bash with Docker Desktop.

## Prerequisites

- Docker with that `espressif/idf` image (QEMU `esp_develop_9.2.2_20260417` is inside it).
- For board images: the Waveshare checkout at 39154b69667ae35597c326768c9811de727f7e3f, exported
  as `WAVESHARE_VENDOR_HOST` (mounted read-only). The probe does not need it. `firmware/build.sh qemu-endurance`
  builds the QEMU endurance image without a local checkout ([firmware builds](../docker/README.md)).
- For esp-emu: the v1.3.0 Linux release, verified and extracted into an empty directory outside
  the repository:

~~~sh
curl -fsSLO https://github.com/espressif/esp-emulator/releases/download/v1.3.0/esp-emu-1.3.0-x86_64-unknown-linux-gnu.tar.gz
echo "b4b7a4b5b02aae918514518d9163852ec54b4b4fcf40ded7e9d51e04801feac2  esp-emu-1.3.0-x86_64-unknown-linux-gnu.tar.gz" | sha256sum -c
mkdir x && tar -C x -xzf esp-emu-1.3.0-x86_64-unknown-linux-gnu.tar.gz   # run inside a Linux container on Windows
export ESP_EMU_DIR=$PWD/x/esp-emu-1.3.0-x86_64-unknown-linux-gnu
~~~

- For BLE: a virtual environment with `bumble>=0.0.220,<0.1` (0.0.236 tested), created with the
  container's `/usr/bin/python3`, and `tools/bumble_test.py` from esp-emulator v1.3.0. Export
  `BUMBLE_VENV` and `MFD_BLE_PEER` with their host paths.

`MFD_VIRTUAL_CPUS` caps container CPUs (defaults: 4 for builds, 2 for runs).

## Build

~~~sh
# Probe (base, Wi-Fi or BLE variant)
firmware/virtual/idf.sh firmware/virtual/qemu_probe -B build-qemu -DSDKCONFIG=build-qemu/sdkconfig build
firmware/virtual/idf.sh firmware/virtual/qemu_probe -B build-qemu-wifi -DSDKCONFIG=build-qemu-wifi/sdkconfig -DPROBE_RADIO=wifi build
firmware/virtual/idf.sh firmware/virtual/qemu_probe -B build-qemu-ble -DSDKCONFIG=build-qemu-ble/sdkconfig -DPROBE_RADIO=ble build

# Unmodified board images for esp-emu
firmware/virtual/idf.sh firmware/waveshare -B build-virtual-board -DSDKCONFIG=build-virtual-board/sdkconfig build
firmware/virtual/idf.sh firmware/waveshare -B build-virtual-endurance -DSDKCONFIG=build-virtual-endurance/sdkconfig -DMFD_ENDURANCE=ON build

# QEMU-only endurance image (UART console, emulator flush stub)
firmware/virtual/idf.sh firmware/waveshare -B build-qemu-endurance -DSDKCONFIG=build-qemu-endurance/sdkconfig \
  -DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults" build
~~~

## Run

~~~sh
E=docs/evidence/2026-11-30-virtual
# esp-emu: probe console, serial harness, virtual RTC/touch registers, Wi-Fi, BLE
firmware/virtual/espemu_run.sh firmware/virtual/qemu_probe/build-qemu 40 $E/espemu-probe-console.txt
MFD_HARNESS=$E/espemu-probe-uart.txt firmware/virtual/espemu_run.sh firmware/virtual/qemu_probe/build-qemu 90 $E/espemu-probe-harness.txt
firmware/virtual/espemu_run.sh firmware/virtual/qemu_probe/build-qemu 40 $E/espemu-probe-i2cdev-console.txt \
  --i2c-dev 0:0x51,fill=0,reg=0x04=0x30 --i2c-dev 0:0x38,fill=0
MFD_ECHO_PORT=7777 firmware/virtual/espemu_run.sh firmware/virtual/qemu_probe/build-qemu-wifi 120 $E/espemu-probe-wifi-console.txt \
  --net user,net=10.0.2.0/24 --wifi-fw-ap-password probe-ap-pass
firmware/virtual/espemu_run.sh firmware/virtual/qemu_probe/build-qemu-ble 150 $E/espemu-probe-ble-console.txt   # with BUMBLE_VENV, MFD_BLE_PEER

# esp-emu: unmodified dashboard and endurance, then the existing verifier
firmware/virtual/espemu_run.sh firmware/waveshare/build-virtual-endurance 1500 $E/espemu-endurance-console.txt
python tools/verify_endurance.py $E/espemu-endurance-console.txt $E/espemu-endurance.csv

# QEMU: probe with serial harness, endurance with the flush stub
MFD_HARNESS=$E/qemu-probe-uart.txt firmware/virtual/qemu_run.sh firmware/virtual/qemu_probe/build-qemu 120 $E/qemu-probe-harness.txt 8
firmware/virtual/qemu_run.sh firmware/waveshare/build-qemu-endurance 680 $E/qemu-endurance-680s-uart.txt 8
~~~

Probe result lines have the form `PROBE <id> <PASS|FAIL|TIMEOUT|INFO> key=value...`. The harness
prints `PING`, `FRAME` and `FAULTS` lines and ends with `harness-exit=0` on success.

Durations are wall-clock seconds. On the 2026-11-30 host, esp-emu ran near real time at 2 CPUs
(1,385 emulated seconds in about 23 minutes), and QEMU ran at about real time.

## Combined BLE and Wi-Fi experiments

Tooling for the [combined-radio record](../../docs/verification/radio/virtual-coex.md). It uses the same
pinned container, esp-emu 1.3.0 and Bumble 0.0.236 environment as above. Every run gets its own new
evidence directory, and a run never overwrites one.

- `coex_peers.py` runs the Bumble controller that esp-emu connects to, plus two further Bumble
  devices on the same in-process link. They are an adapter stand-in (`VOBD-SIM`) and a phone stand-in
  (`VPHONE`), each with its own static random address. Faults are command-line options.
- `coex_hotspot.py` runs an echo service behind esp-emu's built-in WPA2 access point, reached at the
  gateway address. Faults are command-line options.
- `coex_run.sh <build> <seconds> <evidence-dir>` writes the NVS settings (`MFD_COEX_NVS`), starts the
  peers (`MFD_COEX_PEERS`) and the hotspot service (`MFD_COEX_HOTSPOT`), then boots the image.
- `coex_matrix.sh <build> <evidence-root> <tag> [names...]` runs the named coexistence and fault
  experiments, one fresh boot each.
- `coex_summary.py <evidence-dir>... [--csv out.csv]` summarises runs.

Images for BLE runs need `sdkconfig.virtual-ble.defaults`. With `CONFIG_SPIRAM_FETCH_INSTRUCTIONS`
on, esp-emu 1.3.0 did not associate these images with their ELF, so BLE interception stayed off. That
overlay turns the option off; never use such an image for physical measurements. esp-emu replaces
the BLE controller, so the controller's own internal memory is absent from every virtual BLE figure.

~~~sh
export ESP_EMU_DIR=... BUMBLE_VENV=... WAVESHARE_VENDOR_HOST=...
firmware/virtual/idf.sh firmware/waveshare -B build-coex-A -DSDKCONFIG=build-coex-A/sdkconfig \
  -DMFD_ENDURANCE=ON -DMFD_COEX_BENCH=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_DOUBLE_DRAW_BUFFER=ON \
  "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.coex.defaults;../virtual/sdkconfig.virtual-ble.defaults" build
firmware/virtual/coex_matrix.sh firmware/waveshare/build-coex-A docs/evidence/2026-11-30-coex-virtual/A A
python firmware/virtual/coex_summary.py docs/evidence/2026-11-30-coex-virtual/A/*
~~~
