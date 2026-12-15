# Waveshare board target

The ESP-IDF project for the Waveshare ESP32-S3 1.43-inch touch AMOLED: the panel and touch drivers, the two
Bluetooth links, the LVGL faces and the bench images. The portable logic it draws from is in
[`firmware/include/mfd`](../include/mfd) ([firmware README](../README.md)).

The flashed face is the third-generation design ([design record](../../docs/research/mfd-hmi-gen3.md)): Telemetry
(Health, Riding and Tuning pages), Speed and RPM, Hybrid and Navigation, in a Night and a Day (paper ground)
palette; see [Gen3 face](#gen3-face). The Codes screen is still drawn by the second-generation face
([Gen2 face](#gen2-face)). The earlier Cool minimalist, Warm minimalist and Instrument-inspired faces stay in the
tree as source only (see [Earlier faces](#earlier-faces-source-only)).

Build every image with `firmware/build.sh <variant>` from the repository root
(`firmware/build.sh --list` for the variants); see [firmware builds and manifests](../docker/README.md).
It builds in a project container `FROM espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84`
(ESP-IDF v5.5.6) that fetches the official board source at
39154b69667ae35597c326768c9811de727f7e3f, and writes a manifest for each build.
The board initialization in main/panel.c derives from its ESP-IDF 07_LVGL_Test.
Its display bus uses GPIO9 CS, GPIO10 clock, GPIO11–14 data and GPIO21 reset.
The rear photograph matches the round 1.43 board layout. The published schematic
is V1.2; the photograph does not establish a printed PCB revision.

~~~sh
firmware/build.sh dashboard
~~~

The `idf.py` commands in the sections below are each variant's options, as encoded in
`firmware/build.sh`; they also run by hand inside that container from `firmware/waveshare`, where
`WAVESHARE_VENDOR=/vendor` is already set.

## Live image and capturing its log

`firmware/build.sh live` is the base image (owner, 2026-12-02). It runs the Vgate OBD acquisition, the Tripper pod stand-in for the official Royal Enfield app (navigation and the rider clock, folded in on 2026-12-03, ADR-018; see [Tripper pod](#tripper-pod-in-live)), and the gen3 face with touch. The Current Time Service client is still built, but the board no longer starts Bluetooth pairing on the phone link, so CTS time only arrives from an already bonded, encrypted link. It plays the startup animation once at power-on, about 4.4 s with the ribbon, and the radios (NimBLE, the Vgate link and the phone/pod link) start during it, from 2026-12-05 (`-DMFD_STARTUP_PARALLEL_LINKS=ON`, [record](../../docs/verification-parallel-links.md); the animation itself: [record](../../docs/verification-startup-animation.md)); `-DMFD_STARTUP_ANIMATION=ON` is the build option and only `live` sets it. Flash the app only, at 0x10000, and keep the board's `nvs`, which holds its static identity address (what the Royal Enfield app remembers) and any phone bond.

The board's diagnostic record is the text it prints on its console. `live` also writes that text to a microSD card when one is fitted ([SD card ride log](#sd-card-ride-log-development)); without a card it exists only on the USB serial port. The console prints:
- `OBD status` every 5 s (link state, timeouts, reconnects, heap, `stack_hwm`);
- `OBD ev`, `OBD param` and `OBD dtc` as values and trouble-code reads arrive, plus an `OBD sum` summary;
- `CTS` lines for phone time reads and clock sets.

Without a card, whatever powers the board over USB must also capture that log. Use `tools/cts/bench.py`:
- It opens the port with DTR and RTS deasserted, so the board does not reset and the phone stays connected.
- It stamps every line with the host's UTC time.
- It reopens the port after a board power cycle.
- It never writes a pairing key to the log.

Keep logs outside the repository, in a private folder.

**macOS, one command (on-bike sessions):** `bash tools/bike/session.sh` from the repository. It finds the board's `/dev/cu.usbmodem*` port itself, creates `~/.venvs/mfd-ble` with pyserial 3.5 on first use, writes a new private log under `~/mfd-private/live/`, keeps the Mac awake, and prints a checklist. Type `note TEXT` for meter readings and events (`note battery 12.6 V`, `note engine start`); notes go into the log with the host UTC time and are never sent to the board. Afterwards, `python3 tools/bike/summarize.py <log>` prints the session report: boots and errors, the OBD link and counters, telemetry by metric, trouble-code reads, the ADR-016 battery check against the noted meter readings, and the Royal Enfield app link with navigation frames and the clock.

**macOS, manual** (2026-12-02: pyserial installed and the port found; a full capture is not yet confirmed):

~~~sh
# once
source ~/.venvs/mfd-ble/bin/activate
pip install pyserial==3.5
mkdir -p ~/mfd-private/live

# each session, from the repository root with the venv active
ls /dev/cu.usbmodem*        # the board, for example /dev/cu.usbmodem1101
caffeinate -dims python3 tools/cts/bench.py /dev/cu.usbmodem1101 ~/mfd-private/live/$(date -u +%Y%m%dT%H%M%SZ)-live.log --verbose
~~~

- Use the port name `ls` prints. Check it again after replugging the board.
- `caffeinate` keeps the Mac awake. A sleeping Mac can cut USB power to the board and end the capture, so keep it on mains with the lid open.
- Type `quit` to end the capture. `note TEXT` logs a timestamped note without sending it; the port may be given as a glob such as `"/dev/cu.usbmodem*"`, resolved again after a replug.
- If the port cannot be opened, the tool has already created an empty log file. Delete it; the next run gets a new name.

**Windows:** run the same tool with the COM port, for example `python tools/cts/bench.py COM3 <private log> --verbose`, using the isolated esptool and pyserial environment.

**Notes to keep beside each log** (UTC where possible):
- key on, engine start, engine stop and key off;
- for the [ADR-016](../../docs/adr/README.md) ±0.2 V gate, a meter reading across the battery terminals and its time, to compare with the nearest logged `ATRV`;
- the observed theme switch at 17:00 or 07:00;
- the ambient temperature;
- anything unusual on the screen.

## Bench OBD simulator (Vgate stand-in)

`tools/obd/vgate_sim.py` replaces the Vgate iCar Pro on a Windows PC, so the board's `live` image can run OBD acquisition at the desk. It advertises service `0x18F0`, takes commands on `0x2AF1` and answers on `0x2AF0`, like the adapter in the [bench record](../../docs/verification-vgate-bench.md). It answers only the commands the firmware sends, with ELM327-style replies. Values are not measurements: each polled PID is a normal sample around the mean and standard deviation of the 2026-12-03 ride log, smoothed so tiles do not flicker. It is not an ECU and models no faults.

- **Unpowered real adapter.** Both advertise `0x18F0`, and the board connects to the first it finds. Keep the real Vgate unpowered (ignition off, or out of range) while the simulator runs.
- **Windows.** Bluetooth on, and the winrt packages that `tools/ble/coex_adapter.py` uses (`winrt-runtime`, `winrt-Windows.Devices.Bluetooth`, `winrt-Windows.Devices.Bluetooth.GenericAttributeProfile`, `winrt-Windows.Storage.Streams`). Windows cannot set the advertised name, so the board matches the service UUID.

~~~powershell
# run until Ctrl+C; the log file must be new and kept outside the repository
python tools/obd/vgate_sim.py --log C:\mfd-private\sim\sim-20261204.log

# parameter table, and its derivation from the ride log (both print and exit)
python tools/obd/vgate_sim.py --stats
python tools/obd/vgate_sim.py --derive docs/evidence/2026-12-03-ride/20261203T203131Z-bike.log.gz

# tests (no Bluetooth needed)
python -m unittest discover -s tools/obd -p "test_vgate_sim.py" -v
~~~

Capture the board's log with `tools/cts/bench.py` as in "Live image and capturing its log" above. `--seed N` fixes the random sequence; the seed is printed at start. Stop with Ctrl+C. A restart begins from the adapter's power-on reply state (echo on, no headers) with a new random seed unless `--seed` is given. Within one run the state persists across board reconnects, as the bench adapter did; the board sends its setup commands again on each connection.

## ANCS capture (bench)

A local-only bench variant for the [native Google Maps validation plan](../../docs/research/native-google-maps-ios/validation-plan.md), stages B to D. `firmware/build.sh ancs` is exactly `live` plus `-DMFD_ANCS_CAPTURE=ON` (`ancs_capture.c`); it is not in `all` or CI. Without the flag, `live` is unchanged. Flash the app only at 0x10000 and keep the board's `nvs`. To return to the ordinary image, rebuild `live` and flash it the same way ([restore record](../../docs/verification-cts.md)).

The board, still the peripheral, discovers ANCS after the link is encrypted (never assumed present), subscribes Data Source and then Notification Source, and rediscovers on Service Changed; ANCS disappearing logs `unavailable` (phone-link loss for navigation). It writes only the two CCCDs and Get Notification Attributes commands: no Perform Notification Action, no Get App Attributes.

Console commands (USB Serial/JTAG, as for the `CTS` commands):
- `ancs on`, `ancs off`: capture is off at every boot (session only, not stored).
- `ancs status`: state, counters and the allowlist (`ANCS status`, `ANCS config`).
- `ancs allow <bundle-id>`: add to the session allowlist (default `com.google.Maps`; four more entries).
- `ancs clear`: remove the added entries.
- `solicit ancs`: advertise the ANCS solicitation (existing command).

Privacy: every Added or Modified event fetches the AppIdentifier only. Title (256), Subtitle (128), Message (512), MessageSize and Date are fetched only for allowlisted apps. Removed events are not fetched. Raw logs contain notification text: keep them in the private folder outside the repository, and commit only sanitized, hand-written fixtures. No peer address, device name, passkey or key is printed.

Log lines (space-separated `key=value`, one event per line, `t_us` = `esp_timer_get_time()`):

~~~text
ANCS state t_us=<n> what=<discovered|subscribed|unavailable|denied|service-changed|disabled|enabled|error> detail=<token>
ANCS ns t_us=<n> ev=<added|modified|removed> flags=0x<hh> cat=<0-11> count=<n> uid=<u32>
ANCS app t_us=<n> uid=<u32> app=<bundle-id> allowed=<0|1>
ANCS attr t_us=<n> uid=<u32> id=<title|subtitle|message|msgsize|date> len=<n> hex=<lowercase hex of the UTF-8 bytes>
ANCS drop t_us=<n> what=<queue|timeout|overflow|malformed> uid=<u32 or -> count=<cumulative>
ANCS mem t_us=<n> phase=<token> free_int=<B> largest_int=<B> min_int=<B> free_psram=<B>
~~~

`mem` is logged after discovery, after subscription, every 30 s while capturing and on a burst (queue above half full). Extra kinds, which a parser may ignore: `ANCS status`, `ANCS config` and `ANCS rx` (per completed response: stage, fragment count, bytes, latency from the Control Point write). Requests are serialised through a 16-entry drop-oldest queue; an incomplete response times out after 3 s. The reassembly state and log buffer (about 9 KB) are allocated in PSRAM at the first `ancs on`, and a separate task prints, so the NimBLE host task never formats or writes a log line.

## Display rotation (`MFD_DISPLAY_ROTATION`, `live-alerts`)

`-DMFD_DISPLAY_ROTATION=ON -DMFD_DISPLAY_ROTATION_DEG=60` turns the picture on its way to the panel for the tilted mounting (USB port at about 4 o'clock): LVGL's `sw_rotate` is off, LVGL draws upright, each flush is copied into a PSRAM frame, and the last flush of a refresh sends the rotated strips. The angle is clockwise as the rider sees the screen, measured from the old upright (port at 6 o'clock); 0 is the old picture exactly. It is on in `live-alerts` and off in `live`. `live-alerts-rot-nn` is the same with the nearest-pixel filter, for timing comparison only. Decision: [ADR-021](../../docs/adr/README.md#adr-021--display-rotation-for-the-tilted-mounting-one-combined-rotation-in-the-flush-path); record and unmeasured items: [verification-display-rotation.md](../../docs/verification-display-rotation.md).

## Phone alerts (`live-alerts`, stage 1)

`firmware/build.sh live-alerts` is `live` plus `-DMFD_PHONE_ALERTS=ON`: the production ANCS client (`ancs_alerts.c`) and the gen3 face's message alerts for WhatsApp, iMessage and Teams ([design record](../../docs/research/phone-alerts.md)). It replaces the bench capture on the phone link, so the two options are not combined. The client starts by itself once the phone link is secured; there is no console command. Log lines start with `ALERTS` and never contain a sender name. The variant is local only (not in `all` or CI), and the option and the alert drawing are off in `live`. Flash the app only and keep `nvs` (the phone bond).

## Phone link speed (`MFD_LINK_SPEED`, `live-alerts`)

`-DMFD_LINK_SPEED=ON` (`link_speed.cpp`) asks the iPhone for slower connection parameters when the engine is not running or the RE app is not navigating, in three states within Apple's accessory rules, and logs every request and result as `LINK src=phone ev=speed_req|speed_res`. The decision logic is `firmware/include/mfd/link_speed.hpp` (host-tested). On in `live-alerts`, off in `live`; not run on the board. Record: [verification-link-speed.md](../../docs/verification-link-speed.md), [ADR-022](../../docs/adr/README.md).

## Phone battery logging (`MFD_PHONE_BATTERY`, `live-alerts`)

`-DMFD_PHONE_BATTERY=ON` (`phone_battery.c`) logs the iPhone's battery percentage while the phone link is up: on every secured connection it finds Battery Level (0x2A19) in the phone's Battery Service, reads it once and subscribes to its notifications. Each reading is one line, `PHONEBATT level t_us=… pct=… src=read|notify raw=…`; setup steps are `PHONEBATT state …`. The phone offers no charging state (measured 2026-12-12). Nothing is shown on the display. It is on in `live-alerts` and off in `live`. Record: [verification-phone-battery.md](../../docs/verification-phone-battery.md).

## TripperDash++ navigation (`MFD_MAPNAV`, `live-nav`, #210, ADR-024)

`bash firmware/build.sh live-nav` (Git Bash from the repository root, Docker) builds `live` plus `-DMFD_MAPNAV=ON` with the layer `sdkconfig.mapnav.defaults` and without the Tripper-pod stand-in (`MFD_POD_LISTEN` is refused beside it). It is local only, not in `all` or CI. Flash the app only, to the `ota_1` slot (owner, 2026-12-13: `live-nav` builds go to `ota_1`, retiring the stand-alone v2 build there; `live` dev and bench builds stay in `ota_2`; the factory slot takes release-tagged `live` only). `live` is unchanged: every addition is behind `MFD_MAPNAV`.

What the image adds ([research](../../docs/research/v1-v2-integration/), [ADR-024](../../docs/adr/README.md)):

- **Navigation Wi-Fi in the normal boot** (`nav_wifi.cpp`): a WPA2 access point `RE_V2NV_000001` at 192.168.1.1 (the SSID the TripperDash++ app already has; the passphrase is the app's public constant), K1G on UDP 2000 (the phone receives on 2002) and RTP on UDP 5000. There is no HTTP server and no log or SD access over it. The maintenance server never runs in the normal boot; maintenance mode and its entry gates are unchanged, and entering it restarts the board, which ends this access point.
- **Nav and Hybrid from K1G records**: `K1gProvider` (`mfd/k1g_nav.hpp`) behind one lock, adapted to the snapshot and extras the v1 face already consumed (`Application::set_navigation_source`, `nav_feed.cpp`). Route start switch, per-turn pull-back and the call banner are the v1 logic and still target Nav only. The rider clock takes the phone's time from the K1G connect burst (06/06) when there is no trusted time (CTS, RTC); the day/night theme follows it.
- **Nav++**, a new screen after Nav in the vertical cycle (Telemetry, Speed, Hybrid, Nav, Nav++, Codes; Radar stays sideways off Speed): the phone's map video. States: no phone, connecting, link lost, live map, stalled (last picture held, dimmed and marked "OLD MAP"), arrow and distance in text when there is no picture, no route (`mfd/map_view.hpp`). Swipe only: no zoom (the app zooms by itself), no taps.
- **Video** (`nav_video.cpp`): RTP depacketiser (`mfd/rtp_h264.hpp`), `espressif/esp_h264` software decoder, I420 to RGB565 with the roads-only filter (`mfd/yuv_rgb.hpp`, placeholder thresholds) into three PSRAM picture buffers (the decoder never writes the one the canvas was given) shown on an LVGL canvas. Decoding runs only while Nav++ is on screen; the packets are received and counted on every screen. On return the last picture shows as stale until the next keyframe (the phone sends one a second; there is no way to ask for one).
- **Start-up order** (revised after the first boot on the board, below): Bluetooth in the `links` task during the startup animation (`app_main` waits at most 5 s for it and logs an error if it is not done); then, after the animation (its 25 KB of internal RAM is free again), `app_main` starts the navigation in its own task (`navstart`, `nav_feed.cpp`: core 1, priority 1, 8 KB stack): the decoder task is created parked (its 7 KB stack is reserved first), then the access point with the RSA key and the K1G listener, then the decoder is released to warm up (a built-in access unit, `video_warmup.h`, made by `tools/mapnav/gen_warmup.py`), then the RTP receiver. `app_main` does not wait (memory pass Build B, 2026-12-15): it logs `NAV start step=handoff app_main_returns=1 timeout_ms=15000` and returns, so its 12 KB main-task stack is freed while the Wi-Fi starts. When the sequence ends, the start task logs `NAV start step=wait_done`, creates a short-lived `navlate` task (core 1, priority 1, 4 KB) and deletes itself; `navlate` waits until `navstart` and `main` are gone (FreeRTOS lists a deleted task until the idle task has freed its stack, so gone means freed), logs `NAV start late_start by=nav navstart_gone= main_gone= waited_ms= int_free= int_largest= dma_free= dma_largest=`, starts the IMU, resource and health tasks, logs `NAV start late_done stack_hwm=` and deletes itself. If the sequence has not ended 15 s after the handoff, a one-shot timer starts `navlate` instead (`NAV start step=wait_timeout wait_ms=15000 pending=<step>`, then `late_start by=timeout`) and the sequence goes on in its task; an atomic exchange makes exactly one of the two paths run `late_start`. If `navstart` cannot be created, `app_main` starts the tasks itself; if the timer cannot be started, `app_main` waits as before. Until Build B, `app_main` waited for the sequence and the start task ran the IMU, resource and health starts on its own 8 KB stack: that order took the boot's internal-RAM low from 8 to 15 KB to about 26.5 KB, and the 8 KB still held while the IMU, IMU-log and health stacks were taken was the remaining low, 29,580 B (docs/verification-live-nav-memory-2026-12-14.md). Bench variant `live-nav-slowstart` delays the sequence by 17 s to run the timeout path. Measured 2026-12-15 (docs/verification-live-nav-memory-pass-2026-12-15.md): free internal RAM during the Wi-Fi start is about 13 KB higher, but the lifetime low stayed 34,704 B (as with Build A); it is now set by a dip in the 100 ms after the late tasks start, cause not identified. Core 1 keeps the key generation (CPU work of unmeasured length: `rsa_before`, `rsa_key` and the `rsa-1024 key ready in ... ms` line time it) off core 0, where the Bluetooth and Wi-Fi tasks run. Priority 1 puts it ahead of the idle task; the task watchdog watches both idle tasks (5 s) but only warns here (`CONFIG_ESP_TASK_WDT_PANIC` is not set). Reasoning, not measured. If the access point does not start, the parked decoder is ended.
- **IMU sampler** (this image only): core 1, priority 6, 20 ms I2C timeout, stack in internal RAM, with the shared I2C interrupt installed on core 1 (below); above the rotation workers (5) and the decoder (4), so pictures are shed before samples. The decoder (7 KB), K1G (6 KB) and RTP (5 KB) task stacks are in internal RAM, as are the start task's and the links task's. Policy: a PSRAM stack is avoided for any task that can be running when the flash cache is off, because an interrupt handler in IRAM runs on the stack of the task it interrupts. `docs/verification-imu.md` records an interrupt-watchdog panic with core 0 in interrupt context on an image with PSRAM stacks (backtrace not decoded, cause not established), which did not show PSRAM stacks safe; it does not prove them unsafe. The stack sizes are set from the marks of the 2026-12-14 bench sessions (handshakes with the RSA decrypt, real streams with loss, decode errors, reconnects): least left of 9,216 / 8,192 / 6,144 B was 5,240 (decoder), 4,380 (K1G) and 3,396 B (RTP), so 3,976, 3,812 and 2,748 B used; the stacks are now 7, 6 and 5 KB, about 2.3 to 3.2 KB above those marks. The `NAV stack` line (every 60 s) keeps showing the margins. The K1G log line buffer (640 B) and the RTP receive buffer (1,600 B) are in PSRAM.
- **Ride log** (no USB console after sealing, so every later measurement is in the SD log; `python tools/bike/nav_summary.py LOGnnnnn.TXT` reads it). The next-stop, destination and road text is never logged.

~~~
NAV start step=<nav_begin|decoder_task|wifi_before|netif_ready|wifi_init_before|wifi_init_after|wifi_ap|rsa_before|rsa_key|k1g_listener|decoder_warmup|rtp_receiver|video_failed|decoder_late|nav_done> t_ms=<n> int_free=<B> int_min=<B> int_largest=<B> dma_free=<B> dma_min=<B> dma_largest=<B> stack_hwm=<B>
NAV wifi ev=station_join|station_leave stations=<n>   (logged by the K1G task within 250 ms of the event; the event handler only counts)
NAV link ev=up|down session=<n> [reason=<silent|station_left|new_handshake>]
NAV state state=<name> session=<n> seq=<n> glyph=0xNN dist=<n> unit=0xNN then=0xNN total=<n> total_unit=0xNN age_ms=<ms>   (on a change, at most 1/s, a keep-alive every 10 s; absent fields "-")
NAV stat t_s=<s> stations= sessions= handshakes= auth_fail= pkts= hb= records= incomplete= unsupported= rtp_pkts= rtp_frames= rtp_lost= rtp_dropped= rtp_waiting= decoded= decode_fail= decode_ms= convert_ms= shown= au_max= frame_age_ms= map=   (every 10 s)
NAV stack k1g=<B left> rtp=<B left> h264=<B left> sys_evt=<B left> wifi=<B left>   (every 60 s; sys_evt runs the Wi-Fi event handler, wifi is the driver task)
NAV decoder alloc psram=<n>/<B> internal=<n>/<B> psram_first=<0|1>   (every 60 s: the decoder task's allocations by pool)
NAV decoder mem int_delta= dma_delta= psram_delta= int_free= dma_free= dma_largest= psram_free= allocs_psram= allocs_internal= psram_first=   (once, after the warm-up; delta = free after minus free before, so negative is memory the decoder holds)
LOAD t_s=<s> core0=<%> core1=<%> int_free= int_min= int_largest= psram_free= psram_min= | task:core:%   (in the health interval, 10 s)
~~~

Build sizes (clean builds of the decoder-memory branch at review round 2, 2026-12-13, `idf_size`): the `live-nav` app image is 2,654,368 B and `live` is 2,546,592 B (both fit the 4 MiB `ota_1` slot and the 3 MiB factory slot); static internal RAM (DIRAM) 189,551 B for `live-nav` against 181,859 B for `live`; IRAM 16,384 B (full) in both. `live` is unchanged by this branch: its app size and DIRAM equal the figures of the branch head before the decoder-memory commits (2,546,592 B, 181,859 B). The IRAM wrappers of the decoder allocation redirect are 1,001 B of code in the `live-nav` map (the two wrappers and their two helpers).

**Memory pass after the first boot (2026-12-13, `aeaf466`).** Measured on the board: 100.5 KB free after Bluetooth, 40.2 KB after `esp_wifi_init` and the access point (60 KB), 15.1 KB after the RSA key and the K1G task, the decoder task not created (largest block 7.7 KB), 39.4 KB after the startup animation, steady 35.0 KB, lowest 12.8 KB, largest DMA block 12.8 KB, lowest DMA free 5.0 KB, with no video running. Changes and their expected effect on internal RAM (not measured; read the `NAV start` lines of the next boot):
- Wi-Fi static TX buffers 16 to 6 (about 1.6 KB each, internal DMA RAM): about 16 KB; static RX buffers 6 to 4: about 3 KB; management RX buffers dynamic: about 2 to 3 KB. IDF's dynamic TX buffers cannot be selected beside `SPIRAM_TRY_ALLOCATE_WIFI_LWIP`. These also apply to the maintenance boot of this image (check its transfer speed against docs/verification-wifi-maintenance.md). In the navigation boot the checks for the TX and RX buffer cut are `rtp_lost` and `rtp_waiting` in the `NAV stat` line with the phone streaming video (a smaller static RX pool and block-ack window could show as lost or waiting packets), and `pkts` and `hb` for the K1G side.
- Start-up order as above: the decoder stack is reserved before the Wi-Fi, and the Wi-Fi, the RSA key and the warm-up run after the animation, so they no longer compete with its 25 KB (the first boot of `aeaf466`, with the RSA key running during the animation, logged `startup animation: complete=1 frames=150/150 late=52 dropped=63 slip_us=1000000`, and `1d15f8d` logged `late=56 dropped=59`: board logs of 2026-12-13, kept privately, not in a committed record).
- K1G stack 8 to 6 KB with its log buffer in PSRAM (2 KB), RTP stack 6 to 4 KB with its receive buffer in PSRAM (2 KB); links task back to 6 KB (it only starts Bluetooth now). (The K1G and RTP stack cuts were reverted in review round 1, 2026-12-13: 8 KB and 6 KB again, buffers still in PSRAM; see the decoder memory pass below.)
- Not changed: RSA (its working memory is a few KB and is freed; `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC` would also move BLE pairing's mbedTLS allocations to PSRAM, so it was not touched). The decoder's working memory and stack are dealt with in the decoder memory pass below.

**Decoder memory pass (2026-12-13, branch image after `1d15f8d`).** Measured on the board (`1d15f8d`, phone not connected, no video decoded): 96 KB free before the Wi-Fi, 60.3 KB after `esp_wifi_init`, 48.7 KB after the access point, RSA key and K1G listener, 15.2 KB after the decoder warm-up (largest block 7.7 KB, DMA largest 4.9 KB, so the warm-up took 33.5 KB), 10.2 KB after the RTP receiver (DMA free 2.4 KB, low 792 B), steady about 18 KB, lifetime low 3.97 KB; the `imu_log` task could not be created and the Vgate link logged two failed allocations (6,144 and 5,120 B, internal). The decoder stack mark after the warm-up was 9,276 B left of 12,288.
- **Why the decoder took 33.5 KB** (read from `libtinyh264.a`, which has no source: `nm` and `objdump` of the `esp32s3` archive; code, not measured). Every allocation goes through `heap_caps_malloc_prefer` or `heap_caps_calloc_prefer`, the only allocator functions the archive imports besides `heap_caps_free`, with the preference list internal 8-bit (0x804) first, PSRAM 8-bit (0x404) second. Whatever fits internal RAM is taken there: the decoder structures (about 5.2 KB), a 32-bytes-per-macroblock table (about 20 KB for the phone's 33 x 19 macroblocks), a 4-bytes-per-macroblock table (about 2.5 KB) and the parameter sets and picture lists (about 1 KB) are about 29 KB by the sizes in the code (estimate); the rest of the measured 33.5 KB is not itemised. The 216-bytes-per-macroblock tables, the picture buffers and the like (over 100 KB each) do not fit and already sat in PSRAM. The decoder also copies every NAL unit into a buffer of its own size (the input is read-only), internal first: a per-picture 16 KB or more transient that the warm-up picture did not show (code; not measured). The component's only memory option, `ESP_H264_DECODER_IRAM`, concerns code, not working memory; the component's own wrappers (`esp_h264_calloc_prefer` and the like) are used only for its handle, already PSRAM first.
- **Change: working memory in PSRAM** (`nav_video.cpp`, `-Wl,--wrap=heap_caps_malloc_prefer` and `...calloc_prefer` in `main/CMakeLists.txt`, MFD_MAPNAV only). For the decoder task only, the wrapper puts the PSRAM entry of the preference list first and keeps the internal one as the fallback; every other caller (Wi-Fi adapter, lwIP, fatfs) is forwarded unchanged. Safe because the decoder is software only, runs in an ordinary task and has no DMA or interrupt use; ESP-IDF suspends the scheduler and the non-IRAM interrupts on both cores before it turns the cache off (`components/spi_flash/cache_utils.c`: "None of these CPUs will touch external RAM or flash this way"), so no task touches PSRAM then. The wrappers are in IRAM (about 1 KB of static DIRAM) because the real functions are; they contain no jump table, log call or flash constant (checked in the linked ELF with `objdump`: no `jx` in them), and a wrapped call with more than 6 preference entries is clipped and counted (`prefs_clipped` in `NAV decoder alloc`). `decoder_work_in_psram` in `nav_video.cpp` switches the policy back. The cost is speed: the small tables are read through the data cache instead of from internal RAM (the large tables were already in PSRAM). Not measured: compare `decode_ms` and `core1` in the NAV stat and LOAD lines with the previous image; if the decoder falls behind, keep the structures and the 4-bytes-per-macroblock table internal (about 8 KB) and send the rest.
- **Change: decoder stack 12 KB to 9 KB** (not lower until a real-stream mark exists). The mark after the warm-up (an intra picture through the decode path) was 3,012 B used; a stream also runs P pictures, several slices and inter prediction, which the warm-up did not. 9,216 B leaves 6,204 B beyond the warm-up's use and frees 3,072 B of internal RAM at task creation. The 60 s `NAV stack h264=` line shows the mark with a real stream.
- **Change: stack sizes of the previous memory pass undone for K1G and RTP.** K1G 6 KB back to 8 KB and RTP 4 KB back to 6 KB (4 KB of internal RAM given back); their PSRAM buffers stay in PSRAM. Pending a real-session mark (reasons in the IMU sampler bullet above).
- **Change: the navigation start runs in its own bounded task** (`nav_feed.cpp`, `panel.c`): see the start-up order above. The 8 KB task stack is held until the sequence ends. The video module frees its objects after a failed start only when the K1G task, whose stat line reads them, cannot be running; otherwise it leaves the RTP assembly objects allocated. The decoder handle is closed and deleted on the open and picture-buffer failure paths. `i2c_core1_install` (`panel.c`) now checks `i2c_param_config`, retries the install once with no interrupt flags when the IRAM-safe install fails (the old driver is already deleted), and logs an error for any failure and which flags succeeded. The video module's `cancel()` waits for the decoder task's exit signal and leaks rather than frees if it never comes.
- **Not changed.** `CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL` (32 KB, "Reserving pool of 32K of internal memory" in the boot log): the pool is carved from internal RAM at start and is counted in the free sizes; ESP-IDF serves a request from it only after every other internal block is exhausted (`Kconfig.spiram.common`, `esp_psram_extram_reserve_dma_pool`), so lowering it frees nothing, it only changes which requests reach it last. The K1G and RTP stacks (no mark from a real session yet), the Wi-Fi and lwIP buffers (already PSRAM, except the static TX and RX buffers set above), the RTP assembly buffer, picture buffers and receive buffer (already PSRAM).
- **Expected on the next boot (estimates, not measured), against the measured `1d15f8d` numbers:** steady free internal RAM about 18 KB + 33.5 KB (decoder working memory) + 3.1 KB (decoder stack) - 2 KB (K1G) - 2 KB (RTP) - 1.0 KB (wrappers) = about 50 KB; at the end of the start-up about 34 KB (the 8 KB start task is still held and the sequence ran with it); lifetime low at least about 30 KB. The targets are 40 KB steady, 24,576 B lowest, DMA largest 16 KB, DMA low 8 KB, the `imu_log` task created and no Vgate allocation failure; the DMA block figures depend on fragmentation and are not estimated. Read the `NAV start` lines (`decoder_warmup` and after), the `NAV decoder mem` line (its deltas are differences of system-wide free sizes, so other tasks' allocations during the warm-up are in them; the `allocs_*` counters are the exact part: expect `allocs_internal=0/0B`), `NAV decoder alloc` every 60 s (`internal` should stay 0/0B) and the `NAV stack` marks (`h264`, `k1g`, `rtp`).

**I2C interrupt crash, measured 2026-12-13** ([record](../../docs/verification-live-nav-i2c-2026-12-13.md)). Early `live-nav` builds took interrupt-watchdog resets within minutes: the Bluetooth controller task interrupted by `i2c_isr_handler_default`, the signature of #165, and then the automatic maintenance entry after three crashes. A bisect on the board (phone Bluetooth off, a swipe routine through every screen) pointed at the IMU sampler pinned to core 1 at priority 6 while the shared I2C interrupt stayed on core 0 beside the Bluetooth controller; the 100 ms timeout was not the cause, and moving the driver object to internal RAM did not help. Installing the shared I2C driver from a task pinned to core 1 (`panel.c`, IRAM-safe interrupt, `CONFIG_I2C_ISR_IRAM_SAFE=y`) ran 11.8 minutes clean with the core-1, priority-6 sampler and the 20 ms timeout. `live` still installs its I2C interrupt on core 0; whether the same change fixes #165 there is untested.

Not measured yet (bench pause): internal RAM low-water over cold boots with the phone streaming, coexistence with a real Vgate and iPhone, core 1 load on Nav++, the cost of the 60 degree rotation of the map band, a logged TripperDash++ session. `CONFIG_ESP_H264_DECODER_IRAM` is off: two clean builds of this image differ by 21,396 B of static internal RAM (DIRAM 188,195 B off, 209,591 B on; flash code 17,352 B smaller with it on; the app image grows by 352 B), about 40 % of the 45 to 55 KB the research expects free in steady running, so it stays off until a logged ride shows the decoder needs the speed (`decode_ms`, `core1`).

## SD card ride log (development)

`live` logs everything it prints on its console to the microSD card too (`-DMFD_SD_CARD=ON -DMFD_SD_LOG=ON`; `sd_card.c`, `sd_log.c`), so a ride needs no laptop. Owner decision 2026-12-03: a card for development logging only; the sealed unit still has none.

- **Slot:** SPI mode on SPI3, CS 38, MOSI 39, MISO 40, SCLK 41, as in Waveshare's example. The card must be FAT32; ESP-IDF's FatFs has exFAT disabled. Windows cannot format FAT32 above 32 GB, so `sd format` on the board does it.
- **Logging:**
  - Starts at power-on, about 0.2 s into the app. Console output is teed into a 128 KB PSRAM ring from the first line of `app_main`, so early boot lines are kept.
  - One new file per boot: `/LOGS/LOGnnnnn.TXT`. Each line is prefixed with `+<uptime s>.<ms>`.
  - Written every 0.5 s and fsynced every 2 s; a power cut loses at most about 2 s (bench: 4 power cuts, every file ended on a complete line).
  - With no card, or an unreadable one, logging switches off. **The board never formats a card on its own.**
- **Getting logs off without a card reader:** plug the board into the Mac or PC and run `python3 tools/bike/fetch.py`. It finds the board by its USB vendor ID, lists the logs (`sd ls`), and downloads the new ones (`sd get`) into `~/mfd-private/card/`, checking each against the board's size and CRC-32 (about 75 KB/s). Then run `python3 tools/bike/summarize.py ~/mfd-private/card/LOGnnnnn.TXT` (an adjacent `LOGnnnnn.IMU` adds an IMU section); it maps uptime to the Royal Enfield app's clock when the file contains a time set.
- **Console:**
  - `sd status`: logger state, file, KB written, dropped bytes.
  - `sd ls` and `sd get <name>`: used by `fetch.py`.
  - `sd probe`, and `sd format`, which **erases** the card. Both are refused while the logger has the card.
- **Cost:** about 70 KB of flash for FAT; the internal-heap minimum falls from about 77.5 KB to about 68 KB, and to about 60.6 KB during a download.

## Board health log (#151, logging only)

`-DMFD_HEALTH_LOG=ON` (default OFF; set by `live`; needs `MFD_OBD_PHONE` and `MFD_SD_LOG`) adds `board_health.cpp`. It writes two kinds of line to the console, and so to the ride log. Nothing is shown on the display and nothing acts on a value.

- **Once per boot**, right after the logger starts: `health reset_reason=<esp_reset_reason value> reset_name=<name> boot_id=<8 hex digits>` (one `esp_random()` word per boot; the same id is in the IMU sidecar header and digest, ADR-019).
- **Every 10 s** (`mfd::health::kIntervalMs`): one `health uptime_ms=…` line with the internal heap and PSRAM (free, lifetime minimum, largest block), the on-chip temperature (the chip, not the air), the card (state, write errors, slowest write since the last line, free space) and the adapter and phone links (state, disconnects since boot, RSSI while up). A value that could not be read is `-`, never `0`. Field order and units: [`health_log.hpp`](../include/mfd/health_log.hpp), tested by `firmware/test/health_log_test.cpp`; `tools/bike/summarize.py` reads both lines.
- **Independence:** one task at priority 1; no OBD request and no packet to the adapter or phone (the RSSI is the controller's own figure). The record, watchdog list, size cost and the bench steps still to do are in [docs/verification-health-log.md](../../docs/verification-health-log.md).

## Identifier scanner (#130, local only)

`firmware/build.sh scanner` is `live` plus `-DMFD_SCANNER=ON`: the adapter link is owned by a read-only UDS service 0x22 identifier scan (`scanner.cpp`) instead of the OBD acquisition. It is not in `all` or CI. It lives in the `ota_0` slot of the OTA partition table (`partitions.csv`: `live` stays at 0x10000, `nvs` unchanged); the console commands `scanner` (in `live`) and `live` (in the scanner) switch the boot slot. Design, flash steps and log format: [docs/research/did-scanner.md](../../docs/research/did-scanner.md). The partition table needs one full USB flash to adopt. Since the 2026-12-13 image cleanup it builds with its own layer `sdkconfig.scanner.defaults` (the bar widget, which the bike images keep off) and its own 40 px font `gen3_l40` (linked only here). Owner, 2026-12-13: it stays off the board and is built only when the owner wants to scan all the codes.

## Motion sensor capture (#150, local only)

Two build options, both default OFF in CMake and **set in `live`** (owner, 2026-12-07). `firmware/build.sh live-imu` is the same without the OBD fast profile (a bench A/B variant); `qemu-imu` is the emulator endurance image plus `MFD_IMU`. Neither is in `all` or CI. Record: [docs/verification-imu.md](../../docs/verification-imu.md). First slice only: read the QMI8658 and record raw data. No lean angle, no crash detection, nothing on the display.

- `-DMFD_IMU=ON`: probes the sensor at boot (WHO_AM_I at 0x6a, then 0x6b; revision), configures ±8 g, ±1024 dps and 125 Hz, and samples it in its own task (`imu_task.cpp`, priority 3, never the LVGL lock). If the sensor does not answer the task ends after a few tries, the image runs as before and the console says `imu: state=missing`. It also adds the shared I²C bus mutex (`i2c_bus.h`) that the touch callback (`panel.c`), the RTC calls (`rtc.cpp`) and the IMU take around each transaction; without the option those are inline no-ops, so every other image is unchanged. The bus stays at 400 kHz.
- `-DMFD_IMU_LOG=ON` (needs `MFD_IMU` and `MFD_SD_LOG`): writes the raw samples to `/LOGS/LOGnnnnn.IMU`, next to the boot's `LOGnnnnn.TXT`, about 1.6 KB/s (5.7 MB per hour). No file is created when no sensor answered. Format, rate and range are in the file's own text header. Download it with `python3 tools/bike/fetch.py` (`--latest` takes the newest stem, its `.TXT` and `.IMU` together; ADR-019) and decode it with `python3 tools/imu/decode_imu_log.py <file> [--csv out.csv]`.
- The portable code is `include/mfd/imu.hpp` and `include/mfd/imu_log.hpp`; the host tests are `imu_test` and `imu_log_test`.

## Tripper pod in live

The board stands in for a Royal Enfield Tripper navigation pod, so the official app pairs with it and sends directions and the time; see the [pod record](../../docs/verification-tripper-pod.md) and ADR-018. `-DMFD_POD_LISTEN=ON` (`pod_listen.c`, `pod_nav.cpp`) is part of `live` and `ancs` since 2026-12-03; the separate `pod` bench variant is retired. Pair once from the app's Tripper Pod screen with the PIN the board shows; the iPhone must not also hold a system-level Bluetooth bond with the board (forget it in Settings > Bluetooth), or the app reports "Already connected". Keep the board's `nvs` when flashing (its static identity address is what the app remembers).

- **Advertising.** `RE_DISP` with the 128-bit service UUID `01FF0100-BA5E-F4EE-5CA1-EB1E5E4B1CE0`; CTS/ANCS solicitation and TX power move to the scan response. The board keeps advertising while linked and after a disconnect (the real pod stops after link loss). A second, different central is refused.
- **Security.** The pod link is unencrypted, as on the real pod. The board never starts Bluetooth pairing in this variant: doing so put an iOS system PIN prompt in front of the app's own PIN and the SMP timeout ended the link. No link is dropped for lack of encryption. The iPhone time service (CTS) therefore cannot be read here.
- **GATT.** The board hosts the pod service with the write-without-response characteristic `01FF0101-...`. As a GATT client it discovers the phone's mirror service and characteristic by UUID once the CTS and ANCS clients are idle, retries with backoff, and writes replies there with Write Without Response.
- **Replies**, only where the owner's real pod replied: `21 01` makes a random PIN (logged and shown as `PIN nnnnnn` in a small overlay, the only text the overlay ever shows; a correct PIN, a navigation or resume frame, or a disconnect hides it), no reply; `20` plus six digits gives `20 01` (match) or `20 00`; `03 00` gives `03 12 10 01` (captured from the real pod; without it the app drops the link about 40 s later); `30 00` gives `30` plus the 9-character id. Every other frame is logged only. Frames are 20 bytes with CRC-16/CCITT-FALSE over bytes 0-17 (`pod_frame.h`).
- **Navigation into the face.** Each CRC-valid navigation frame (`10 …`) goes through the portable translator in `firmware/include/mfd/pod_navigation.hpp` (`pod_nav.cpp`) into the live application as a v1 navigation frame. The pod link is the application's phone link, with every-state freshness: whatever the app last sent goes stale 3 s after its last frame (it resends about every 1.3 s), and a disconnect shows the phone as offline at once. Icons and units come from the community-documented table (`community_interpretation`, owner decision 2026-12-03): arrows and distances show in the Navigation and Hybrid modes, `1C` shows "Rerouting", a destination icon at 0 m shows "Arrived", and an unlisted icon or unit shows "No guidance", never a guessed arrow.
- **Clock.** The app's set-time frame `50 hh mm` (hour byte bits 7-6 `10` = PM, `01` = AM, bits 5-0 the 12-hour hour; `pod_time_hour24` in `pod_frame.h`) sets a local hours-and-minutes clock, advanced by the monotonic timer and shown on the face while no trusted time exists (owner, 2026-12-02). It has no date, seconds or zone and is never written to the RTC; it is lost at power-off until the app reconnects.

Console commands (USB serial, via `pod <command>`):

- `pod status`: link, phone characteristic found, counters, id.
- `pod id <9 chars>`: identifier returned for `30 00` (RAM only; default `000000000`).
- `pod pin`: print the current PIN.
- `pod adv`: restart advertising (only when not connected).

Log grammar, one line each, `t_us` from `esp_timer_get_time()`; a separate task prints, so the host task never formats a line:

```text
POD rx t_us=<n> op=<unk> len=<n> crc=<ok|bad> hex=<40 hex chars>
POD tx t_us=<n> hex=<40 hex chars> rc=<n>
POD state t_us=<n> what=<adv|connected|disconnected|phone-service|phone-char|no-phone-service|pin|pin-ok|pin-bad|time|stale-callback|error> detail=<token>
POD nav t_us=<n> b1=<hex> icon=<hex> dist=<n> unit=<n> b6=<hex> next=<hex> b8_9=<n> b10=<hex> b11_13=<hex> applied=<idle|active|rerouting|arrived|unavailable|rejected|none>
```

`applied` is the v1 state the application accepted from that frame; `rejected` means the application refused it and `none` that no pod link was open. `op` is always `unk`: the GATT access callback cannot tell a Write Command from a Write Request. The PIN appears in the log and on the display. Raw logs contain the app's frames and stay private (outside the repository).

## Wi-Fi maintenance mode (#116, prototype)

`live` carries a maintenance boot (`-DMFD_MAINTENANCE=ON`, `maint_boot.c`, `maint_server.c`): NimBLE is never started, Wi-Fi is a WPA2 access point (`MFD-MAINT`), and a page lists, downloads and clears ride logs and installs firmware into the update slot that is not running. Enter it with the console command `maint` (`maint pass <8-63 characters>` stores the password; otherwise a random one is shown on the screen), by the gated long press on Speed and RPM, or automatically after three unhealthy boots. Client: `python tools/maint/maint_client.py`. The slot plan needs the partition table with `ota_2` and the rollback bootloader, one USB flash of both; design, memory figures, tests and open decisions are in [verification-wifi-maintenance.md](../../docs/verification-wifi-maintenance.md). The `maint-fault-*` variants are test images that must never be distributed.

`live` also writes a core dump to flash when it panics (`sdkconfig.coredump.defaults`; `coredump` partition, 256 KiB at 0x620000). Only `live` has it. The partition exists only after the partition table is written once over USB (`write-flash "@flash_args"` writes it; an app-only flash at 0x10000 does not); on an older table the dump is skipped and the board resets as before. Reading and decoding a dump, and keeping the matching ELF: [docs/log-download.md](../../docs/log-download.md#reading-a-crash-dump-core-dump).

## Full factory recovery

On this Windows bench, use the isolated esptool 5.7.0 environment, close serial
monitors, and check the port before proceeding. Set $backup to the absolute
path of the private factory-flash.bin. Verify its 16777216-byte size and SHA-256
against the separate original checksum. The following is a restoration procedure
for use only when restoration is intended. It overwrites the target flash.

~~~powershell
python -m esptool --chip esp32s3 -p COM3 --no-stub flash-id
python -m esptool --chip esp32s3 -p COM3 -b 921600 write-flash --flash-mode keep --flash-freq keep --flash-size keep 0x0 $backup
python -m esptool --chip esp32s3 -p COM3 verify-flash 0x0 $backup
~~~

Preserve the factory bootloader header's 8 MiB setting while restoring the full
16 MiB address range. If automatic ROM entry fails, hold BOOT, tap RESET,
release BOOT and recheck the serial port. Restoration was not exercised.

## Windows bench build

Build with `firmware/build.sh dashboard` from the repository root in Git Bash, then flash from
PowerShell:

~~~powershell
cd firmware/waveshare/builds/dashboard
python -m esptool --chip esp32s3 -p COM3 -b 460800 write-flash "@flash_args"
cd ../../../..
python tools/capture_boot.py COM3 PRIVATE/boot.log --seconds 42
~~~

Use an existing private output directory and an unused log filename. A vertical
swipe changes mode (Telemetry, Speed and RPM, Hybrid, Navigation, then Codes while
codes exist). In Telemetry a horizontal swipe pages Health, Riding and Tuning, which
otherwise rotate every 5 s; a tap does nothing. The 18-second fixture loops; steps 3–7
include guidance.
All inputs are simulated and storage is in memory. The checked-in icon masks use
the desktop SVG paths. Regeneration uses generate_maneuvers.py with resvg-py
0.5.0 and Pillow 13.0.0; it also writes `main/cruise_glyph.inc`, the gen3 cruise
view's road-ahead glyph, in the same format.

## Gen3 face

Source: `main/gen3_face.cpp` draws Telemetry, Speed and RPM, Navigation and Hybrid from what the portable logic
derives (`include/mfd/gen3.hpp`, `gen3_navigator.hpp`, and the value classes and theme schedule in `hmi.hpp`). It
owns the gen3 navigator, the ride timer and the voltage average. The Codes mode draws the Codes page of the Telemetry
rotation, held as a mode of its own (no page timer; the clock, the missed-call badge and the status row stay). The
design, the owner decisions and the items still marked as placeholders are in the
[design record](../../docs/research/mfd-hmi-gen3.md).

- **Modes.** A vertical swipe cycles Telemetry, Speed and RPM, Hybrid, Navigation, and Codes while codes exist.
- **Telemetry.** Three pages of four equal tiles: Health (oil, intake air, battery, ride time), Riding (RPM, speed,
  load, throttle) and Tuning (manifold pressure, ignition advance, short-term trim for each bank). Pages rotate
  every 5 s; a horizontal swipe pages by hand and pauses the rotation. Lost engine data shows one ECU-chip icon
  and dashes; the battery tile keeps its value while only the ECU is silent, because it comes from the adapter.
- **Speed and RPM.** Speed in blocky digits, RPM digits with a rim arc, and a charge needle driven by averaged
  battery voltage.
- **Navigation and Hybrid.** The turn arrow and its distance, a rim proximity ring, the "then" hint, the
  roundabout exit number, and a bottom line with the route distance remaining and phone-state icons. While the
  next turn is far away a road-ahead glyph replaces the arrow (the cruise view). A short phone drop keeps the
  last instruction greyed. Hybrid adds oil and battery tiles under the turn. The data comes from the Royal
  Enfield app's frames ([Tripper pod](#tripper-pod-in-live)).
- **Theme.** Night and Day, switched by the rider clock as on gen2; there is no manual switch.
- **Redraw.** In `live` the scenes are retained (`-DMFD_GEN3_RETAINED_SPEED=ON`, `-DMFD_GEN3_RETAINED_SCENES=ON`):
  objects are changed in place and only what differs is invalidated
  ([record](../../docs/verification-speedrpm-redraw.md)).
- **Wording, fonts and icons.** Strings are in `include/mfd/gen3_text.hpp`. `tools/fonts/gen3_fonts.py` generates
  `main/gen3_l<size>.c` (Liberation Sans Bold) and `main/gen3_o<size>.c` (Orbitron Black, the Speed and RPM
  digits) with exactly the glyphs those strings need (the printable-ASCII sizes, 16, 22, 28 and 32 px, carry all of
  ASCII: the maintenance screen, the phone alert names and the missed-call badge). These are the only fonts in the
  image: no stock Montserrat, and the LVGL default font is `gen3_l16`. The large sizes are RLE-compressed
  (`COMPRESSED` in the script; per-font bytes in [the image cleanup record](../../docs/verification-image-cleanup.md));
  sources, hashes and licences are in `main/font-notices.txt`. `tools/icons/gen3_icons.py` generates `main/gen3_icons.c`. A label that needs a glyph
  its font lacks draws blank, so after editing wording run
  `python -m unittest discover -s tools/fonts -p "test_*.py"`.

## Fixture data and the endurance image

The gen2 face was removed on 2026-12-13 (owner decision; the Codes mode now draws the gen3 page). Its portable logic stays:
`include/mfd/gen2_text.hpp` and `gen2_format.hpp` (the wording, value formatting and layout arithmetic gen3 reuses) and
their tests.

- **Fixture data.** The ordinary and endurance images take oil, intake, battery and navigation from the mock timeline.
  The Engine and Fuel and ignition values show the recorded idle reading of 2026-12-02 UTC 17:57:11Z, and the Codes
  mode shows illustrative generic codes (two, then five) in timeline steps 8 to 12. That data is fixture data, not
  readings; it is in `simulator/gen2_fixture.hpp` and goes through the real `Application` ingest on the fixture's ECU
  link. The `obd` bench image draws live data through the same face. A live bench image carries its own label on
  every screen (`gen3_l14`).
- **Endurance.** There is no touch input, so the image steps modes with synthetic vertical swipes (up at the start of
  each 22-step block, and down from Telemetry at scene 10, inside the codes window). The serial log keeps its
  fields and the `labels=` read-back of the real LVGL labels. `tools/verify_endurance.py` still expects the earlier
  faces' design labels and the nine face and mode combinations, and needs updating before it can verify a gen3 log.

## Earlier faces (source only)

The three earlier faces (Cool minimalist, Warm minimalist, Instrument-inspired) are `main/dashboard.cpp` and the
`mfd_*.c` and `dial_*.c` fonts. They compile only with `-DMFD_LEGACY_FACES=ON`, which is off by default; no
`firmware/build.sh` variant and no CI job sets it. With it on, the mock dashboard is the earlier gallery again:
swipe up and down to select a face, left and right for the three application modes. The face geometry is shared
by the two minimalist views and the instrument view uses serif figures and dial marks. Their large numeric glyphs
were generated with lv_font_conv 1.5.3, four-bit coverage and Liberation Sans Bold / Liberation Serif Bold, and
their secondary labels use LVGL Montserrat, which the image no longer carries, so `-DMFD_LEGACY_FACES=ON` does not build.

## Rider clock and RTC bench

The dashboard reads the PCF85063A RTC once at boot on the shared I²C bus. It then
advances that reading with the monotonic timer and shows hours and minutes in the
top-center header. Unknown, unverified or unzoned time shows `--:--`. Bench builds
use US Pacific rules and 24-hour time; the endurance build alternates 12- and
24-hour blocks. The gen3 face draws no storage warning and no link footer.
The shared I²C clock is set to 400 kHz, the RTC data sheet maximum.

The RTC qualification build adds a USB Serial/JTAG console for setting and
measuring the RTC. It is a separate image:

~~~sh
idf.py -B build-rtc -DMFD_RTC_BENCH=ON build
~~~

The commands, expected states and the unresolved physical checks are in the
[RTC record](../../docs/verification-rtc.md). Restore the interactive image afterwards.

## Physical endurance build

Build with `firmware/build.sh endurance`. By hand, inside the build container from
`firmware/waveshare`:

~~~sh
idf.py -DMFD_ENDURANCE=ON reconfigure build
~~~

Flash using the board procedure above. Capture 620 seconds using
`tools/capture_boot.py PORT PRIVATE/endurance.log --seconds 620` with the bench
Python environment. The capture starts with one intentional USB reset. From the
repository root, run:

~~~sh
python tools/verify_endurance.py PRIVATE/endurance.log endurance.csv
~~~

The diagnostic build advances every second. Each 22-step block runs the 18-step
mock timeline followed by explicit stale, unsupported oil, ECU disconnect, and
navigation expiry. Modes step by synthetic swipes (see [Gen2 face](#gen2-face))
and units alternate each block. The serial capture includes actual LVGL label
text, heap samples and completed display-driver refreshes; `layout=` counts the
clock, footer label and code pill overlaps and circle violations. The fixture's
OBD stores (about 14 KB) are allocated and freed on every render, so the `min`
heap field includes that transient. The face-specific checks of the verifier
above are written for the earlier faces. Use panel observations to check glyph
visibility and clipping.

To return to the interactive timeline, run
`idf.py -DMFD_ENDURANCE=OFF reconfigure build` and flash the interactive image.
The option is cached in the build directory.

## BLE qualification builds

Bench-only images for the [BLE qualification](../../docs/verification-ble.md). They
run the deterministic endurance dashboard, keep Wi-Fi uninitialized and accept USB
commands. `MFD_BLE_BENCH` selects one role per image. The central image scans for,
and connects to, one provisioned service identifier. The peripheral image
advertises one session-scoped diagnostic service. Neither image is the ordinary
firmware. Inside the pinned container, from `firmware/waveshare`:

~~~sh
for role in central peripheral; do
  idf.py -B build-ble-$role -DSDKCONFIG=build-ble-$role/sdkconfig -DMFD_ENDURANCE=ON     -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_BLE_BENCH=$role     "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-$role.defaults" build
done
~~~

`MFD_REDUCED_DRAW_BUFFERS` selects 58-row draw buffers. Since the
[draw-buffer qualification](../../docs/verification-draw-buffers.md) it allocates one internal
buffer, not two (owner-approved 2026-12-01); add `-DMFD_DOUBLE_DRAW_BUFFER=ON` for the earlier two-buffer
layout, as the study baselines do. The Wi-Fi diagnostic keeps two 58-row buffers until its one-buffer run.
Without the option the BLE images assert at the second draw-buffer allocation.
The option also builds a radio-free 58-row endurance baseline when used with
`MFD_ENDURANCE` alone. NimBLE keeps bonds in RAM, pairing is LE Secure Connections
only, and the build rejects persistent bonds. Flash only the application at
0x10000 and restore the interactive image afterwards, as for the Wi-Fi diagnostic.

## Phone time bench (Current Time Service)

Bench-only image for the [phone time record](../../docs/verification-cts.md) (#28).
It runs the interactive dashboard, advertises as `MFD-CTS-BENCH` with a Current Time
Service solicitation, and reads the connected phone's Current Time and Local Time
Information as a GATT client after LE Secure Connections pairing. Bonds stay in RAM.
Results are logged only; the RTC is written only by the explicit `rtc` console
command. Wi-Fi is never initialized. Inside the pinned container, from
`firmware/waveshare`:

~~~sh
idf.py -B build-cts -DSDKCONFIG=build-cts/sdkconfig -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_CTS_BENCH=ON   "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults" build
~~~

NimBLE's GATT client option depends on the central-role option, so
`sdkconfig.ble-cts.defaults` compiles the central role in; the firmware never scans
or initiates a connection. The build refuses to combine this image with the RTC,
Wi-Fi or BLE qualification benches. Use `tools/cts/bench.py PORT PRIVATE/LOG` as the
console. Flash only the application at 0x10000 and restore the interactive image
afterwards.

Persistent-bond variant (owner-authorized 2026-11-30): bonds and one static random
identity address are kept in the NVS partition, so a bonded phone can recognize the
board after a restart. It is the only image allowed `CONFIG_BT_NIMBLE_NVS_PERSIST`:

~~~sh
idf.py -B build-cts-persist -DSDKCONFIG=build-cts-persist/sdkconfig -DMFD_REDUCED_DRAW_BUFFERS=ON   -DMFD_CTS_BENCH=ON -DMFD_CTS_PERSIST=ON   "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults" build
~~~

It never erases NVS by itself; `nvs-erase` does so explicitly. Keys are stored
unencrypted. See the [phone time record](../../docs/verification-cts.md).

## Concurrent BLE qualification build

Bench-only image for the [concurrent BLE record](../../docs/verification-ble-concurrent.md) (#32). One
NimBLE host carries two links at once: central and GATT client toward an adapter stand-in, and
peripheral and GATT server toward a phone stand-in, with GATT client reads of a time service over
the phone link. It runs the deterministic endurance dashboard with the 58-row draw buffers and never
initializes Wi-Fi. Inside the pinned container, from `firmware/waveshare`:

~~~sh
idf.py -B build-ble-dual -DSDKCONFIG=build-ble-dual/sdkconfig -DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON \
  -DMFD_BLE_BENCH=dual "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-dual.defaults" build
~~~

`sdkconfig.ble-dual.defaults` allows two connections and four controller activities, gives the
advertiser its own static random address through one extended-advertising instance that sends legacy
PDUs, and enables FreeRTOS run-time statistics for per-core CPU use. Bonds stay in RAM. On a full bond
store the image evicts only bonds whose peer is not connected. Drive it with
`tools/ble/dual.py PORT PRIVATE/LOG --section SECTION`; commands carry an id so both links run at once.
Flash only the application at 0x10000 and restore the interactive image afterwards.

## Draw-buffer study builds

Options for the [PSRAM display-buffer study](../../docs/research/psram-display-buffers.md) (#34). With
none of them set, the image keeps two internal DMA-capable draw buffers; every image logs one
`draw buffers:` line with the rows, count, location and internal bytes used.

- `-DMFD_SINGLE_DRAW_BUFFER=ON`: one draw buffer. 58-row images (`MFD_REDUCED_DRAW_BUFFERS`) already have one.
- `-DMFD_DOUBLE_DRAW_BUFFER=ON`: two draw buffers in a 58-row image (the pre-2026-12-01 radio layout).
- `-DMFD_DRAW_BUFFERS=psram`: draw buffers in PSRAM, with `-DMFD_PSRAM_TX=direct` (esp_lcd
  `psram_dma_direct`), `bounce` (one fixed internal bounce buffer) or `staged` (ESP-IDF's per-transfer copy).
- `-DMFD_FLUSH_TRACE=ON` with `sdkconfig.flush-trace.defaults` appended to `SDKCONFIG_DEFAULTS`: logs
  flush sources, driver staging and DMA-capable heap once per refresh, and invalidates a narrow area
  every 250 ms. Use it for counters, not for timing.
- `-DMFD_PARTIAL_STRESS=ON`: the same narrow-area invalidation in a plain build. The mock dashboard
  alone never sends from a draw buffer, so PSRAM timing runs need it.

These are study images. The [draw-buffer record](../../docs/verification-draw-buffers.md) has the physical
results: only one internal 58-row buffer was adopted, and the PSRAM options are not for use on hardware.

Physical qualification diagnostics ([draw-buffer record](../../docs/verification-draw-buffers.md)):

- `-DMFD_RESOURCE_MONITOR=ON` with `sdkconfig.resource-monitor.defaults` appended: a 1 Hz `res:` line with
  CPU busy share per core and in total, internal, DMA-capable and PSRAM heap, and task stack high-water marks.
- `-DMFD_NVS_STRESS=ON`: writes and commits a 512 B blob in NVS namespace `drawbufq` every 500 ms during
  display activity. It never erases the partition.

`tools/draw_buffers/matrix.py` defines every qualification image; inside the pinned container, from
`firmware/waveshare`, `python ../../tools/draw_buffers/matrix.py build A58x2-T` builds one into
`build-dbq/A58x2-T`. Builds share `managed_components`, so let the first one finish before starting parallel builds.

## Vgate adapter bench build

The board as BLE central and GATT client of the delivered Vgate iCar Pro BLE 4.0 adapter, which advertises
service `0x18F0` ([Vgate bench record](../../docs/verification-vgate-bench.md)).
- **Read-only.** Only `ATI` and `AT@1` once per connection, then `ATRV` once per second, are ever sent.
- **Connection.** It scans until the adapter appears and again after any loss. It cancels a connect attempt still pending
  after 8 s, and drops a silent link after three `ATRV` timeouts.
- **Display.** Each `ATRV` value reaches the dashboard's voltage tile through the application as an adapter reading, and
  goes stale 3 s after the last one. The footer label reads `VGATE BENCH`.
- **NVS.** The image neither initialises nor writes NVS.

~~~sh
idf.py -B build-vgate -DSDKCONFIG=build-vgate/sdkconfig -DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON \
  -DMFD_VGATE_BENCH=ON "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-central.defaults" build
~~~

## Vgate adapter and phone time bench build

Both links on one NimBLE host ([plan and record](../../docs/verification-vgate-cts-bench.md)): the Vgate client
above (central; only `ATI`, `AT@1` and `ATRV`) and the phone-time client of the CTS bench (peripheral; Current
Time Service reads only, trust rule and automatic RTC setting unchanged). `cts_bench.c` owns the host and its
console, and starts the Vgate client; both links share one static random identity.
- **Isolation.** Each link's events reach only its own client. The adapter link refuses any pairing; the bond
  store never evicts a connected peer's bond.
- **Display.** The Vgate bench's live dashboard with the rider clock (RTC set from trusted phone time). The footer
  label reads `VGATE+CTS BENCH`.
- **NVS.** With `MFD_CTS_PERSIST` (the owner's choice for this bench) the image stores the phone bond and the
  identity address in NVS. Back up and restore NVS around every session.

~~~sh
idf.py -B build-vgate-cts -DSDKCONFIG=build-vgate-cts/sdkconfig -DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON \
  -DMFD_VGATE_CTS_BENCH=ON -DMFD_CTS_PERSIST=ON \
  "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults" build
~~~

## Combined-radio diagnostic build

Diagnostic image for the [combined-radio record](../../docs/verification-virtual-coex.md). One NimBLE
host is central and GATT client toward an adapter stand-in advertising `VOBD-SIM` or the adapter
service UUID (on the physical bench, a Windows GATT server: `tools/ble/coex_adapter.py`), and peripheral and
GATT server (`MFD-COEX`) toward a phone stand-in, while a Wi-Fi station exchanges verified frames
with an echo service at its gateway (on the physical bench, `tools/wifi/coex_echo.py` on TCP 7777 at
the Windows hotspot address). Payloads are synthetic. The endurance dashboard keeps rendering. An
adapter connect attempt still in `connecting` after 8 s is cancelled and retried (`obd_stuck` in the
status line); the image has no liveness check on an adapter link that stops answering.
It ran in esp-emu and, from 2026-12-01, on the board
([physical record](../../docs/verification-coex-physical.md); [physical plan](../../docs/research/ble-wifi-physical-plan.md)).

~~~sh
idf.py -B build-coex -DSDKCONFIG=build-coex/sdkconfig -DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON \
  -DMFD_COEX_BENCH=ON "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.coex.defaults" build
~~~

This builds one 58-row internal draw buffer. Add `-DMFD_DOUBLE_DRAW_BUFFER=ON` for the two-buffer
record configuration A, or with it `-DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct` for C. The radios, start delays and fault schedule are read at boot from
NVS namespace `coex` (keys in `main/coex_bench.c`), so one image covers every combination. Without
NVS entries, all three radios start at once and the station joins the esp-emu default access point.
Emulator BLE runs also append `../virtual/sdkconfig.virtual-ble.defaults`; never use such an image for
physical measurements (see [firmware/virtual](../virtual/README.md)).
