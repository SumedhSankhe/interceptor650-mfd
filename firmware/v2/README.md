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

- `main/main.cpp`: start order, access point, K1G handshake (RSA-1024), heartbeat replies, navigation records, RTP receiver (reopens its
  socket after an error), health and per-core CPU lines.
- `main/video.cpp`: RTP depacketising (single NAL, STAP-A, FU-A), Espressif software H.264 decoder, I420 to RGB565 and the filter.
- `main/display.cpp`: 466x466 round AMOLED, LVGL 8, touch swipe, the two screens, the arrows, the startup animation call.
- `main/ble_scan.cpp`: the OBD transport described above, and the OBD lines of the ride log. `main/lvgl_psram.c`: LVGL's memory in PSRAM, as v1.
- `main/maint_v2.c`, `main/maint_screen_v2.c`: maintenance mode (below). `main/console_v2.c`: USB console. `main/board_log_v2.cpp`: board lines.
- Shared with v1 and compiled unchanged: `../waveshare/main/maint_server.c` and `maint_page.html` (the maintenance server and page),
  `sd_card.c` and `sd_log.c` (the card and the ride logger), `startup_animation.c` (with `../virtual/startup75/approved.bin`),
  `task_psram.h` (tasks with stacks in PSRAM; plain `xTaskCreate` in v1).
- `../include/mfd/k1g.hpp` and `../test/k1g_test.cpp`: portable packet framing and navigation-record decoding, with a host test.

## Maintenance mode and switching between v1 and v2

v2 has v1's maintenance mode: the access point `MFD-MAINT`, the page at `http://192.168.4.1`, upload of an update into the slot that is
not running, rollback to the other slot, exit, a 180 s idle exit and a 90 s deadline to confirm a freshly installed image. The
project name is `interceptor650_mfd` in both images, so each accepts the other's upload. The slots: `factory` and `ota_1` hold v1, `ota_2`
holds v2 (or any mix: whatever was uploaded last is in the slot the page chose). **Rollback on the page is the switch**: it boots the other
update slot. Ways in: a 4 s press on the telemetry screen with the engine not running (as v1's hold, without v1's throttle gate), or `maint`
on the USB console. The screen is v1's amber one with a QR code that joins the access point; the password is v1's stored one (`maint pass`
on the console) or a random one shown on the screen. In maintenance nothing else runs: no Wi-Fi navigation, no Bluetooth, no ride log.

Tested on the board, 2026-12-09: upload of v1 and v2 through the page, both confirming themselves, rollback v2 to v1 and back, exit, and
entry from the console. Not tested: the long press on the bike, a phone scanning the QR code, an update that crashes before confirming.
The board's bootloader leaves a new image in the NEW state rather than pending-verify, so only the 90 s timer protects against an image that hangs.

## Ride log

v1's logger runs unchanged: the console is also written to `/sdcard/LOGS/LOGnnnnn.TXT` (one file per boot, each line stamped with the
uptime), synced every 2 s. v2 writes the lines v1's tools read: the reset reason with a boot id, a board line every 10 s (memory, chip
temperature, card state, adapter link and RSSI), and `OBD ev`, `OBD param`, `OBD mode09`, `OBD dtc`, `OBD sum` and `OBD status` lines in v1's
format. `python tools/bike/fetch.py --latest` downloads over USB and `tools/bike/summarize.py` reads the result as it reads a v1 log;
the maintenance page lists and downloads the same files over Wi-Fi. Stop the Vgate simulator before downloading.

Checked against the simulator on the board (a 7-minute run, `LOG00107`): the log held exactly the replies the simulator served (424 rpm,
423 oil, 423 intake, 423 voltage; the same minimum, maximum and last values), `summarize.py` read 83 status and 42 board lines and the
three trouble-code reads, 0 card write errors, the slowest card write 18 ms. Not logged: any phone-link lines of v1's Bluetooth pod path
(v2 has none).

## IMU record

v1's QMI8658 sampler and raw writer run unchanged (`MFD_IMU`, `MFD_IMU_LOG`): the sensor at 0x6b, 125 Hz output, written as
`LOGnnnnn.IMU` next to the boot's text log with a `imu_digest` line every 10 s in the text log, as in v1. They start after the animation.
Measured on the board, 2026-12-09 (8 minutes, the phone streaming, 10 screen switches): 110.7 samples/s, 0 lost, 0 missed, the sampler at
4% of one core and the writer at 0.6%, internal RAM free 26 KB, no reset. The file itself was not read back from the card.

Three settings are v2-specific and each has a reason:
- The sampler's stack is in **internal RAM**, not PSRAM. With it in PSRAM core 0 took interrupt-watchdog panics inside the IDF I2C interrupt
  handler (3 in 3 runs of 4 to 7 minutes), the same failure v1 saw on 2026-12-07. The writer's stack is in PSRAM.
- The sampler is pinned to core 1 at priority 6 (`MFD_IMU_CORE`, `MFD_IMU_PRIORITY`), above the decoder's 5. Unpinned at priority 3 it missed
  about 0.4% of the samples whenever video was running.
- The I2C transfer timeout is 100 ms, not 20 ms (`MFD_IMU_I2C_TIMEOUT_MS`): a timed-out transfer makes the driver reset the controller
  while its interrupt handler runs.

Touch and the sampler share the bus through `i2c_bus.h`'s lock; the bus is set to 400 kHz as in v1.

## Startup

v1's startup animation and ribbon hand-off play at power-on. The panel lights at about 1.35 s, the access point is up at 1.5 s, the radios and
tasks finish starting at about 4.3 s while the animation runs on core 0, and the hand-off ends at about 7 s. The animation slips more than in v1
(about 1.4 s against 0.5 to 0.6 s over 150 frames, 106 frames late): the radios share the cores with it, and it flushes through the bounce buffer.
Bluetooth is started first on purpose: its controller needs one 30 KB block of internal RAM, which the animation fragments within milliseconds.

## Build and install

`bash firmware/v2/build.sh` (needs Docker) writes `firmware/v2/build/interceptor650_mfd.bin` (about 2.8 MB, with the animation). Install it
through v1's maintenance page (`python tools/maint/maint_client.py update <bin> --sha256 <hex>`), or write it over USB into a slot with
esptool (offsets: factory 0x10000, ota_1 0x800000, ota_2 0xC00000; never erase the nvs partition, it holds v1's phone bond).

## Memory, CPU and cores

Internal RAM was the tight resource: about 14 KB free with 10 to 13 KB the lowest seen before this round. Now, in normal running, about 62 KB
are free and the lowest seen is 26 KB, with Wi-Fi, Bluetooth, the decoder, the display, the card and the logger all running. What changed:

- The display's draw buffers (two of 58 rows, as v1's live image) are in PSRAM, not internal RAM: about 31 KB.
- Tasks without real-time needs have their stacks in PSRAM (`MFD_TASK_CREATE`): k1g, rtp, obd, obdscr, health, console, the card writer.
  **A stack overflow of such a task damages the neighbouring PSRAM block.** A 3 KB stack for the health task did that: it destroyed the
  video task's thread-local data, whose socket then failed with ENOMEM and ENOTCONN a few seconds after every boot, and the retry loop
  starved the idle task (watchdog) and, after a close, asserted in lwip. Stacks are now generous (6 to 8 KB; the least left in any task
  is 2.5 KB over a 7-minute run). A task with a PSRAM stack must never run during a flash write; v2 does none in normal running.
- The boot-time PSRAM memory test (285 ms) is off.
- NVS is still not opened (about 24 KB).
- The health task also prints per-core load: with the simulator on Bluetooth, the card logging and no phone, core 0 is at 5% and core 1 at 1%.
  Not measured: the load with the phone streaming video (earlier runs put the decoder at 30% of a core), so the core assignment is unchanged:
  Wi-Fi and Bluetooth on core 0 (the defaults), the decoder pinned to core 1, the other tasks free.

## Decoder warm-up

The software decoder takes its working memory (15.4 KB of internal RAM and about 0.5 MB of PSRAM) when it first sees the stream's
parameter sets. Left to the phone's first keyframe, that happened under traffic: with the phone already streaming at boot, free internal
RAM fell to 4,996 B (board, 2026-12-13). `video_start()` now decodes one built-in access unit (`main/video_warmup.h`, written by
`gen_warmup.py`: the phone's SPS and PPS, Baseline level 2.1, 528x304, CAVLC, and one flat intra picture) after Bluetooth and Wi-Fi have
started and before the other tasks, and returns when it is done.

- Order matters: with the warm-up before the radios it took 41 KB of internal RAM and `esp_wifi_init` failed (`ESP_ERR_NO_MEM`, 2 of 10
  static receive buffers); after the radios it takes 15.4 KB. The Wi-Fi static receive buffers are internal RAM.
- Measured on the board, 2026-12-13 (one iPhone, TripperDash++ App Store build): the phone's first keyframe after the warm-up changed free
  internal RAM by 0 B (26,727 B before and after) and PSRAM by 1.7 KB; 96 pictures, 0 decode failures, 0 packets lost, decoder 57 to 68% busy,
  lowest internal RAM since boot 9,092 B. Without the warm-up the same boot sequence lowest was 12,168 B with no phone and 4,996 B with the
  phone streaming at boot.
- If the phone's parameter sets change (another app version or encoder setting), the decoder reallocates at the first keyframe, as before.
  Dump them with a temporary log of NAL types 7 and 8 and regenerate the header.
- Not changed: the interrupt-watchdog panics in the I2C interrupt handler (3 in about 3.5 minutes on this board with the Bluetooth
  controller running); the lowest free internal RAM is still far under 24,576 B.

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
