# v2 navigation and OBD firmware (local branch `v2/wifi-nav`, never merged to main, never pushed)

A separate ESP-IDF project for the Waveshare board. Two jobs, over two radios:

- **Navigation over Wi-Fi.** The board acts as the Royal Enfield Tripper Dash toward the TripperDash++ iOS app (Wi-Fi access point
  `RE_V2NV_000001` at 192.168.1.1, K1G control plane on UDP 2000, RTP H.264 on UDP 5000). It decodes the phone's map video and shows
  it as a roads-only map with the turn arrow, distance and ETA.
- **OBD over Bluetooth.** The board is a BLE central for the Vgate iCar Pro adapter, as in v1, and shows the readings on a telemetry
  screen.

Version 1 rules (for example "no Wi-Fi while moving") do not apply here (owner, 2026-12-08). Scope is navigation and OBD only.
Joystick, call, message and music records are never read, shown or logged. Zoom is the phone app's own speed-dependent autozoom
(owner: no manual zoom, no touch or button input for it); the map runs at the app's fixed 4 fps (owner: leave it).

## Screens

Both screens are built when shown and deleted when left, and the map is decoded and drawn only while the navigation screen is up.
An upward swipe goes to telemetry and a downward swipe back to navigation (v1's convention).

- **Navigation.** Phone-drawn map in the middle band, with a board-side roads-only colour filter (tuned on one dark-theme picture;
  not verified on the light theme). The turn arrow sits in the top band beside the distance, the ETA and time left below. Arrows
  are our own simplified line art for the dash's glyph codes (straight, turns, sharp and slight, U-turns, forks, merges, branches,
  exits, roundabouts with their exit number, arrival pins); a code with no shape (ferry, rail crossing, no signal, recalculating)
  shows its name as text. Without video it falls back to a text layout.
- **Telemetry.** v1's Health, Riding and Tuning pages, four tiles each, with v1's gen3 fonts and icons (built from
  `firmware/waveshare/main`), night palette, value formatting and colour rules (oil blue/green/red at 60 and 120 C, battery judged
  only with the engine running, trims with U+2212, ride time from the first running moment, an ECU chip when engine data is lost).
  A horizontal swipe pages (left next, right previous, wrapping); the page also rotates every 5 s, paused 30 s by a swipe.

## OBD link

`main/ble_scan.cpp` is the BLE side of v1's portable, read-only acquisition state machine
(`../include/mfd/obd_acquisition.hpp`, fast profile #127). The transport finds the adapter by its 0x18F0 service, exchanges the
MTU, discovers the service, enables notifications on 0x2AF0 and writes only what the state machine asks for to 0x2AF1. Every
command comes from v1's allowlist table (`wire_requests` in `obd.hpp`); nothing here resets or stores adapter settings and no
command comes from a caller string. Bytes go to `Acquisition::notify`, decoded values to v1's `ParameterStore`, and the ATRV
voltage from its telemetry events.

- The state machine and parameter store live in PSRAM (about 11 KB and 7.6 KB); BLE calls are never made with the lock held.
- NimBLE needs its GATT server option on (`CONFIG_BT_NIMBLE_GATT_SERVER=y`) for notifications to be delivered, even though the
  board only acts as a client.
- A value that is missing, stale or unsupported is shown as a dash, never a number.

## Files

- `main/main.cpp`: access point, K1G handshake (RSA-1024), heartbeat replies, navigation records, RTP receiver, health log.
- `main/video.cpp`: RTP depacketising (single NAL, STAP-A, FU-A), Espressif software H.264 decoder, I420 to RGB565 and the filter.
- `main/display.cpp`: 466x466 round AMOLED, LVGL 8, touch swipe, the two screens, the arrows.
- `main/ble_scan.cpp`: the OBD transport described above. `main/lvgl_psram.c`: LVGL's memory in PSRAM, as v1.
- `../include/mfd/k1g.hpp` and `../test/k1g_test.cpp`: portable packet framing and navigation-record decoding, with a host test.

## Build and flash

`bash firmware/v2/build.sh` (needs Docker). Flash the app only, at 0x10000, which leaves the bootloader, the partition table and
v1's NVS alone: `python -m esptool --chip esp32s3 -p COM3 -b 460800 write-flash --flash-mode keep --flash-freq keep
--flash-size keep 0x10000 firmware/v2/build/mfd_v2_nav.bin`. Restore v1 by building and flashing `live` from `main`.

## Memory

Internal RAM is the tight resource: about 14 KB free (largest block 7.7 KB, lowest seen 10.6 KB) with Wi-Fi, Bluetooth, the decoder
and the display all running. Large objects are in PSRAM, a DMA bounce buffer is reserved at start-up for display flushes, and
NVS is deliberately not opened (it cost about 24 KB; Wi-Fi calibration storage is turned off instead, so the radio calibrates in
full each boot). A `health` log line every 10 s gives free and minimum internal and PSRAM memory and the least stack left per
task (the network task had about 1 KB left of 6 KB in the soak run). Any feature added here has to account for this budget.

## Status (2026-12-08 to 12-09, bench, one iPhone and the TripperDash++ App Store build)

Verified on the board:

- Handshake, heartbeats, navigation records, the decoded roads-only map, the arrows (checked with a gallery mode, since removed to
  a compile-time flag) and the telemetry pages (photos, console counters).
- A 35-minute run with the phone streaming and the Vgate simulator on BLE: no reboot, 0 of 63,874 video packets lost, 4.4 pictures
  per second, decoder 0 failures and 30% of a core on average, BLE link stable with no drops or timeouts.

Not verified:

- **Any OBD value from the real adapter or the motorcycle.** The values seen so far come from `tools/obd/vgate_sim.py`, which is
  synthetic. The simulator and the real adapter advertise the same service: keep the real adapter out of range while the simulator
  runs.
- Protocol layouts are read from the TripperDash++ code and not otherwise verified against a real dash.
- Heavy screen switching (the soak included only a few swipes), power-loss behaviour, and any on-bike test.
- The roads-only filter on the app's light theme or in another city.

Console logs hold route data (the destination text) and stay in a private folder, never in the repository.
