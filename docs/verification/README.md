# Verification and validation plan

The table defines the planned verification gates. Host evidence is recorded in the [V02 desktop browser record](display/v02-browser.md), the [Phase 1B V02/V05 record](phases/phase-1b.md), the [Phase 1C V02/V09 record](phases/phase-1c.md), and the [Phase 1D V02/V05/V09 record](phases/phase-1d.md). Preserve empirical results in [diagnostic log](../diagnostics.md) or dated test records. A failed gate blocks dependent installation/road use. Host test success is not hardware qualification. Emulated target execution (esp-emu and QEMU) is recorded in the [virtual verification record](build/virtual.md); it supplements host tests and is not hardware qualification either. Do not invent voltage, current or temperature thresholds; establish them from verified specifications and measurements.

## Records

Every dated test record, by area. Each record keeps its own raw readings and dates.

**Rides and soaks** (`rides/`)
- [Verification: ADR-019 log convention (2026-12-07)](rides/adr019-2026-12-07.md)
- [Night-ride build: distance units, roundabout icon, `0103` wording (2026-12-12)](rides/night-ride-build-2026-12-12.md)
- [Verification: commute ride with the ride image (2026-12-08)](rides/ride-2026-12-08.md)
- [Night ride, 2026-12-12](rides/ride-2026-12-12.md)
- [City ride with Google Maps over ANCS, 2026-12-19](rides/ride-2026-12-19.md)
- [Route switch and call banner: verification (2026-12-13)](rides/route-switch-2026-12-13.md)
- [Verification: 6-hour bench soak of `live-imu` (2026-12-07)](rides/soak-2026-12-07.md)

**Phone link** (`phone/`)
- [Native Google Maps over ANCS: bench result (2026-12-02)](phone/ancs.md)
- [Phone time over the Bluetooth Current Time Service](phone/cts.md)
- [Phone link speed, three states (2026-12-12)](phone/link-speed.md)
- [Phone battery logging (v1)](phone/phone-battery.md)
- [Phone pairing started at the board (#123)](phone/phone-pair.md)
- [Board as a Tripper pod for the official Royal Enfield app: bench result (2026-12-02)](phone/tripper-pod.md)
- [RE app stuck on "connecting" when opened late (2026-12-31)](phone/re-app-reopen.md)

**Bluetooth, Wi-Fi and coexistence** (`radio/`)
- [Adapter connect beside a linked phone: advertising gate (#126)](radio/adv-gate.md)
- [Independent Bluetooth LE qualification](radio/ble.md)
- [Concurrent Bluetooth LE qualification](radio/ble-concurrent.md)
- [Physical qualification of concurrent BLE and Wi-Fi (sessions 1 and 2)](radio/coex-physical.md)
- [Radios during the startup animation (`MFD_STARTUP_PARALLEL_LINKS`)](radio/parallel-links.md)
- [Virtual qualification of concurrent BLE and Wi-Fi](radio/virtual-coex.md)
- [Independent Wi-Fi qualification](radio/wifi.md)
- [Wi-Fi maintenance mode prototype (#116)](radio/wifi-maintenance.md)

**OBD and the Vgate adapter** (`obd/`)
- [Bike status on the gen3 face: verification record](obd/bike-status.md)
- [Fill-up trip counter: host verification](obd/fill-up-counter.md)
- [OBD fast profile for a high-RPM highway run (`MFD_OBD_FAST_PROFILE`, #127)](obd/fast-profile.md)
- [Vgate adapter and diagnostic cable: bench identification (off-bike)](obd/vgate-bench.md)
- [Vgate adapter and iPhone time on one board: two BLE links (bench)](obd/vgate-cts-bench.md)

**Display and rendering** (`display/`)
- [Display rotation: verification record (ADR-021)](display/display-rotation.md)
- [Draw-buffer physical qualification](display/draw-buffers.md)
- [Image cleanup (2026-12-13): measurements and checks](display/image-cleanup.md)
- [LVGL object memory in PSRAM (#3, #57)](display/lvgl-psram.md)
- [Physical MFD dashboard, November 29, 2026](display/physical-mfd.md)
- [Ribbon-away transition: build and emulator record](display/ribbon-transition.md)
- [Speed and RPM redraw investigation](display/speedrpm-redraw.md)
- [Startup animation: bounded-lookahead playback](display/startup-animation.md)
- [V02 desktop browser verification](display/v02-browser.md)
- [Waveshare USB bench session, 2026-11-29 (Pacific)](display/waveshare-usb.md)

**Board: health, thermal, IMU, RTC** (`board/`)
- [Board health log, first slice (#151, logging only)](board/health-log.md)
- [Interrupt-watchdog resets: cause and fix (#165)](board/i2c-watchdog.md)
- [QMI8658 motion sensor: raw capture, first slice (#150)](board/imu.md)
- [IMU radar (friction circle): host verification](board/imu-radar.md)
- [RTC and rider clock qualification](board/rtc.md)
- [Thermal brightness derate (V1)](board/thermal-derate.md)

**Builds, releases and emulation** (`build/`)
- [Release v0.1.0 of `live`: verification record (#57)](build/release-v0-1-0.md)
- [Reproducible firmware builds (#48)](build/reproducible-builds.md)
- [Virtual ESP32-S3 verification (#33)](build/virtual.md)

**Early host phases** (`phases/`)
- [Phase 1B host verification](phases/phase-1b.md)
- [Phase 1C host verification](phases/phase-1c.md)
- [Phase 1D host verification](phases/phase-1d.md)


| ID | Stage | Test and expected evidence | Requirements / issues |
|---|---|---|---|
| V01 | Bench | Original Tripper protected 12 V test; verified polarity, current limit, input voltage/current, 3.3 V rail, boot result. If boot succeeds inspect vehicle supply under load | NFR-005; #1 |
| V02 | Host/USB | Mock sample validity, unit conversion, stale transition, missing values, phone absent, viewport screenshots at 466 × 466; no clipped critical labels | TEL-001–004, ENG-001, UI-001/002, LOG-003/004, NFR-001/003, RT-001/002; #3/#4/#6 |
| V03 | USB | Exact board part/revision, vendor demo build/flash logs, toolchain versions, display/input/storage/RTC verification | #3 |
| V04 | Stationary bike | Confirm ECU/connector/protocol, allowlisted read-only responses, compare voltage to multimeter, validate temperature source/units and polling load | TEL-001–003, NFR-002; #2/#6 |
| V05 | Host | BLE frame exact vectors, malformed/fuzzed input, wrong version, invalid enum/flags, sequence replay, session reset, stale timeout and route state | NAV-001/002/004, NFR-003/007, RT-001; #7 |
| V06 | Bench phone | Locked iPhone, background/permission change, Bluetooth disconnect/reconnect, app termination, radio coexistence with ECU-like traffic; log latency/drop/age | NAV-003/004, NFR-001/006; #7 |
| V07 | Controlled route replay | Synthetic and recorded permitted location fixtures: turn, roundabout, reroute, arrival, GPS loss; compare with expected maneuver; no obsolete arrow | NAV-001/002/003; #7 |
| V08 | Stationary installation | Direct sun, dark adaptation, lens glare, viewing angle, gloves, vibration-induced input; confirm stock instruments unobstructed | UI-001/002, NFR-004; #5/#6 |
| V09 | Storage | Host torn writes, checksums, sessions, settings and storage faults, plus physical missing/full card, repeated abrupt power-off, bad clock and queue overflow. Verify completed sessions remain readable and errors are visible | LOG-001–004, ENG-001, NFR-005/007, RT-002; #6 |
| V10 | Electrical/mechanical | Measure clearance, retention, current draw, regulated output over approved operating range, temperature and quiescent current; verify fuse/transient protection and sealing using safe methods | NFR-005; #5/#6 |
| V11 | Road readiness | Only after V03/V04/V08/V10 and applicable V06/V09 pass; safe controlled ride, compare baseline thermal and electrical measurements, no interactions while moving | #6 |

## V01 status update — 2026-11-28

Partial functional evidence: original Tripper booted, clock and RE-app navigation displayed on nominal 12 V bench supply, independent of ECU. No fuse/verified current limit, Tripper current or internal rails measured; unloaded vehicle-side diagnosis recorded (0 V at yellow socket, ground reference present); loaded qualification and repair pending (#14). V01 is partially evidenced; owner closed #1 for functional diagnosis and deferred protected characterization unless later reuse requires it. No full V01 pass claimed. See [dated diagnostic observations](../diagnostics.md#powered-bench-observations-2026-11-28-pacific-time). OEM navigation is not V06 or V07 validation of the custom MFD.

## Phase 2 staged gates — 2026-11-28

- V03: verify delivered board/revision and vendor demo via USB; no vehicle supply needed.
- V02 physical extension: render portable snapshots with actual LVGL stack, simulated normal/stale/missing telemetry, physical display captures and measured resource usage (#3/#4).
- V04: diagnostic connector physically identified with very high confidence, cable and BLE dongle ordered; confirm delivered revision, cable and socket pinout before mating. Discover read-only responses using phone/adapter, then test BLE provider (#15) with independently USB-powered display on stationary bike (#6). No road use. Record actual protocol, PID support, source/units, update rate, errors and reconnect behavior. No live telemetry result yet.
- V10/#14: trace positive feed and confirm actual switching, polarity and protected load capacity before selecting permanent supply. USB prototype does not pass V10 or V11.
- V06: explicitly exercise ECU BLE central and phone navigation link concurrently. Existing host tests do not prove radio coexistence.

## Current Waveshare capability matrix

Audited 2026-11-30 against main at a5d5f12 (after PRs #20–#30). This is the authoritative summary of what the delivered ESP32-S3-Touch-AMOLED-1.43 can and cannot do. It summarizes and links the detailed records; raw measurements, procedures and failed attempts stay there. Replace a row when a reviewed PR merges new evidence. The pin and connector inventory is in [hardware](../../hardware/README.md#onboard-peripherals-and-exposed-connectors).

**Board identity.** Standard 1.43-inch layout, matched against the vendor example and schematic V1.2 (vendor commit 39154b6). The printed PCB revision is obscured and the case variant (plain, metal-case "-B" or "C") is not recorded, so every row that depends on the schematic assumes that V1.2 matches this unit. See [V03](#phase-2-staged-gates--2026-11-28) and [backlog item 1](#remaining-hardware-verification-backlog).

**Status definitions**

| Status | Meaning |
|---|---|
| VERIFIED | Physically demonstrated on this board. |
| CONDITIONAL | Physically demonstrated only under the stated configuration, peer or limits. Do not generalize beyond them. |
| FAILED | Attempted on this board and did not meet the test criteria. The status says whether the cause is hardware, firmware/configuration, peer or platform. |
| UNSUPPORTED | Established limitation: absent from the board or chip, or outside the manufacturer's rating. Not a test result. |
| UNTESTED | Documented or suspected capability with no physical verification. Manufacturer specifications stay here until demonstrated. |
| IN PROGRESS | Qualification underway with no merged verdict. |

Configuration names: *116-row* and *58-row* are the two LVGL draw-buffer heights (2 × 108,112 B and 2 × 54,056 B, allocated from internal RAM with `MALLOC_CAP_DMA`). *Windows peer* is the bench Windows 11 PC. Radio results come from bench-only diagnostic images, not production firmware.

### Processing and memory

| Capability | Status | Configuration | Measured result | Constraints | Evidence |
|---|---|---|---|---|---|
| CPU: ESP32-S3 (QFN56 v0.2), dual-core LX7 | VERIFIED | ROM query and factory boot | Dual core plus low-power core, 40 MHz crystal, 240 MHz app clock reported. Project images configure 240 MHz (`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240`) | Project clock configured, not separately observed | [USB bench](display/waveshare-usb.md#measurements) |
| CPU headroom: utilization, task stacks, worst-case latency | CONDITIONAL | Concurrent BLE diagnostic (#32), both links at 5 Hz | About 11 % of one core in total: LVGL rendering 7.6 %, BLE controller, host and link workers about 1.6 %. Smallest stack margin 580 B (diagnostic monitor), NimBLE host 1,508 B. Refresh 42–118 ms per full panel across all runs | Per-core split not reproducible (LVGL task not pinned). Worst-case latency and the product's own tasks unmeasured | [concurrent BLE](radio/ble-concurrent.md#cpu-use), [budget](#measured-resource-budget) |
| Internal SRAM (512 KB chip total) | VERIFIED | Each image in the [budget](#measured-resource-budget) | Lifetime low-water 48,124–56,564 B in 116-row and single-radio endurance images (130,752 B radio-free at 58 rows); largest free internal block 31,744 B in all of them | Fragmentation, not total free, limits large allocations; the largest block does not recover after a radio shuts down | [BLE memory](radio/ble.md#memory), [Wi-Fi memory](radio/wifi.md#dashboard-and-memory) |
| 116-row draw buffers, no radio | VERIFIED | Ordinary dashboard | Largest internal region at boot 287,680 B; both 108,112 B buffers allocate | — | [BLE buffers](radio/ble.md#display-buffers-and-allocation-attempts) |
| 116-row draw buffers with BLE or Wi-Fi linked | FAILED (firmware/configuration) | BLE central image; two Wi-Fi builds | `assert failed: app_main panel.c:295 (buf2)`; largest region 247,104 B with BLE. Neither BT controller in flash plus BSS in PSRAM (BLE) nor BSS in PSRAM plus Wi-Fi/PHY IRAM options off (Wi-Fi) fixed it | Not a chip limit. Radio images use 58 rows at +2 ms (Cool, Warm) and +10 ms (Instrument) median refresh. PSRAM draw buffers were tried physically and rejected (rows below); 116-row buffers with a radio were not run | [BLE buffers](radio/ble.md#display-buffers-and-allocation-attempts), [Wi-Fi memory](radio/wifi.md#board-memory-configuration), [PSRAM buffer study](../research/psram-display-buffers.md), [draw-buffer qualification](display/draw-buffers.md) |
| Single internal draw buffer | CONDITIONAL (58 rows), adopted in 58-row radio images by owner decision 2026-12-01; FAILED as pre-registered (116 rows) | Endurance images with the partial-update workload; dual, central and peripheral BLE images at 58 rows (#34) | 58 rows: +54,276 B internal and DMA-capable, refresh and CPU unchanged (≤0.35 %), owner swipe check passed and a partial (one-cycle) visual check found nothing, BLE results show only the baseline's pre-existing failures. 116 rows: refresh unchanged, but the lifetime low-water rose 92,160 B against a required 97,693 B | LVGL's software rotation already serializes drawing and sending, so the second buffer added nothing. In the dual BLE image only 5,120 B of the recovery became contiguous (largest block 36,864 B). Wi-Fi untested; visual review partial. Ordinary image unchanged; the Wi-Fi diagnostic keeps two buffers until its one-buffer run; the CTS image has not run with one, the combined-radio image only in esp-emu | [draw-buffer qualification](display/draw-buffers.md) |
| PSRAM draw buffers | FAILED (firmware/configuration) | `psram_dma_direct` and fixed bounce buffer, 58 and 116 rows (#34) | Full refresh 12–22 % slower (drawing into PSRAM). Direct DMA: `DMA TX underflow detected` and an `ESP_ERROR_CHECK` abort in every run with NVS writes (1 to 249 resets in 630 s); none without NVS writes. Bounce at 58 rows: no underflow but still slower; at 116 rows it asserts because LVGL's in-place square (128 × 128) exceeds the buffer sized for rows × rows | Never send DMA straight from PSRAM in an image that writes flash | [draw-buffer qualification](display/draw-buffers.md) |
| PSRAM, 8 MiB embedded octal | VERIFIED | 80 MHz; `SPIRAM_FETCH_INSTRUCTIONS` and `SPIRAM_RODATA` on | ROM detection and boot memory test pass; 6.70–7.38 MB free across images | Code and read-only data copied to PSRAM shrink the free pool in 64 KiB MMU pages | [USB bench](display/waveshare-usb.md#measurements), [RTC resources](board/rtc.md#physical-resources-2026-11-30) |
| Flash, 16 MiB quad (JEDEC 20 40 18; package marked XMC 25QH128DHIQ) | VERIFIED | ROM query; full 16,777,216 B read | Project table: 24 KiB NVS, 4 KiB PHY, one 3 MiB factory app at 0x10000; about 12.9 MiB unallocated (calculated) | No OTA slot, filesystem or core-dump partition defined. Project flash frequency not recorded | [USB bench](display/waveshare-usb.md#measurements), [`partitions.csv`](../../firmware/waveshare/partitions.csv) |
| NVS persistence across power loss | CONDITIONAL | CTS persistent-bond image only | Bond and identity survived restart and a 10 s USB unplug; NimBLE start fell from about 100 ms to 42–47 ms with stored RF calibration | Keys stored unencrypted; other images do not initialize NVS | [CTS persistent bonds](phone/cts.md#persistent-bond-variant-owner-authorized-2026-11-30) |
| Secure boot, flash and NVS encryption | UNTESTED | — | ROM reports secure boot and flash encryption disabled | Enabling them is an owner decision (#28 stored keys) | [USB bench](display/waveshare-usb.md#measurements) |

### Display, touch and timekeeping

| Capability | Status | Configuration | Measured result | Constraints | Evidence |
|---|---|---|---|---|---|
| AMOLED 466 × 466 over QSPI with LVGL 8.3.11 | VERIFIED | ESP-IDF 5.5.6, SH8601 driver 2.0.1, 16-bit color; the panel ID read 0xff, which `panel.c` maps to its alternate (`CO5300_ID`) initialization | Three faces; 620 consecutive full refreshes in 619.008 s; medians Cool 50, Warm 50, Instrument 76 ms (116-row) | Update cadence is 1 Hz; no fps ceiling or soak beyond about 11 minutes. QSPI clock comes from a vendor macro and is not recorded | [physical MFD](display/physical-mfd.md#review-endurance-run-on-the-physical-amoled) |
| Start to first dashboard | VERIFIED | Ordinary dashboard | Power-on reset: `first_dashboard_ms=1258`. USB-reset boots across builds: 1.22–1.39 s on the boot-log clock | Firmware clock only; not timed from the power edge or to visible light | [physical MFD](display/physical-mfd.md#design-comparison) |
| Rendering with one radio linked | CONDITIONAL | 58-row buffers | Medians 52–54 / 52–54 / 86–88 ms; worst refresh 118 ms under Wi-Fi stress | Both radios together unmeasured | [BLE dashboard](radio/ble.md#dashboard-performance), [Wi-Fi](radio/wifi.md#dashboard-and-memory) |
| Rendering with two BLE links | CONDITIONAL | 58-row buffers, concurrent BLE diagnostic (#32) | Every tick refreshed, 4,701 refreshes including 30 min at 5 Hz on both links, stress and faults; median 50 / 50 / 74 ms in telemetry mode, the same as the radio-free image from the same sources; maximum 80 ms at representative load, 106 ms once during radio cycles | Touch input by hand not exercised | [concurrent BLE](radio/ble-concurrent.md#dashboard-and-clock) |
| Brightness control | UNTESTED | Initialization writes DCS 0x51 = 0xFF (fixed maximum) | — | No dimming, night mode or automatic brightness implemented | [`panel.c`](../../firmware/waveshare/main/panel.c) |
| Sunlight readability, glare, viewing angle | UNTESTED | — | Bench lighting only | V08 | [physical MFD](display/physical-mfd.md) |
| Ambient light sensing | UNSUPPORTED | — | — | No sensor in the vendor's onboard-resource list; automatic brightness needs another input | [Waveshare guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43) |
| Capacitive touch (FT3168, I²C 0x38) | CONDITIONAL | Shared I²C at 400 kHz (vendor helper sets 600 kHz; project lowers it) | Factory swipe; dashboard swipes changed face and mode; 16 view changes in 420 s with no reset | Edge coverage, tap, multi-touch, gloves, wet glass, latency and vibration-induced input not measured | [USB bench](display/waveshare-usb.md#measurements), [RTC resources](board/rtc.md#physical-resources-2026-11-30) |
| RTC communication and set (PCF85063ATL, 0x51) | VERIFIED | RTC bench image, 400 kHz | Raw read, trusted set, software-restart retention and invalid-state decoding passed | Vendor driver deliberately not reused | [RTC results](board/rtc.md#physical-results-2026-11-30) |
| RTC accuracy | CONDITIONAL | One 3,960 s run, room temperature unrecorded | −47.84 ppm against host UTC, −54.01 ppm against the host monotonic counter (about 4–5 s/day slow) | Not a temperature, aging or long-term result; reference error not measured | [RTC results](board/rtc.md#physical-results-2026-11-30) |
| RTC retention across power loss | FAILED (board as delivered: no backup source) | No J2 source; only C5 holds VDD | USB interruption of at most 2.06 s stopped the oscillator; the OS flag detected it and the panel showed `--:--` | Ordinary key-off is expected to lose the time, but the motorcycle supply's behavior at key-off and the shortest interruption that loses the time are not established. A board-population limit, not a chip limit | [RTC results](board/rtc.md#physical-results-2026-11-30) |
| RTC backup header J2 (SH1.0, 1.5–3.3 V, charging path) | UNTESTED | Nothing fitted; owner decision (#27) | — | 3V3 charges J2 through D3 and 4.7 kΩ; by inference a primary CR cell is unsuitable as built | [hardware RTC](../../hardware/README.md#real-time-clock) |
| RTC interrupt (GPIO15) and offset register | UNTESTED | Unused | — | Offset calibration could correct the measured error; not tried | [RTC limitations](board/rtc.md#open-limitations) |
| Phone time over BLE CTS | CONDITIONAL | Bench-only CTS image; LE Secure Connections; iPhone on iOS 26.6.1 | Trusted reads 24–41 ms after the host command; link held with the phone locked; RTC set from the phone; auto-set 8.4 s after one Settings tap following power loss | Needs one scanner-app connection to pair; cannot tell manual from automatic phone time | [CTS results](phone/cts.md#physical-results-2026-11-30) |
| iOS Settings discovery and automatic reconnect | FAILED (platform behavior, iOS 26.6.1) | CTS and CTS+ANCS solicitation; RAM and persistent bonds | Board never listed in Settings; no reconnect within about 90 s after a Bluetooth toggle or restart | One tap in Settings reconnects. Companion-app behavior untested | [CTS results](phone/cts.md#physical-results-2026-11-30) |

### Radios

Radio rows are single-radio bench images (Wi-Fi with `BT_ENABLED=n`; BLE without Wi-Fi) with 58-row buffers and the Windows peer unless stated. ESP-IDF NimBLE is the BLE host ([ADR-013](../adr/README.md)).

| Capability | Status | Configuration | Measured result | Constraints | Evidence |
|---|---|---|---|---|---|
| BLE central | CONDITIONAL | `sdkconfig.ble.defaults` + `ble-central`; GATT server compiled in; one connection | Connect median 283 ms; 656.005 s endurance, 1,950 verified exchanges, no reset | A central-only host FAILED: the peer dropped the link after 30 s (configuration; cause inferred) | [BLE central](radio/ble.md#central-role-results) |
| BLE peripheral | CONDITIONAL | `ble-peripheral` (central and observer off) | Discovered in median 0.54 s; advertising restarted in under 1 ms after each disconnection; 661.097 s endurance, 1,455 exchanges. Also peripheral to an iPhone in the CTS image (paired, link held while locked) | Windows peer for the qualification; iPhone only for CTS | [BLE peripheral](radio/ble.md#peripheral-role-results), [CTS results](phone/cts.md#physical-results-2026-11-30) |
| BLE security | CONDITIONAL | LE Secure Connections only, passkey, MITM; RAM bonds (persistent only in the CTS-persist image) | Every link encrypted, authenticated and bonded; wrong passkey, forgotten bond and unauthenticated client rejected | Security level reported by both ends, not sniffed; privacy and more than one bond untested | [BLE security](radio/ble.md#security-and-pairing) |
| BLE reconnection and fault recovery | CONDITIONAL | Both roles | Re-encryption with retained bond median 392 ms; ten connect/disconnect cycles each role; autonomous central recovery 21.6 s after the peer returned; keepalive silence detected in 3.0 s | Supervision-timeout loss (range or shielding) and peer radio off UNTESTED | [BLE failure handling](radio/ble.md#failure-handling) |
| BLE PHY, MTU, data length | CONDITIONAL | ATT MTU 247; PHY chosen with the Windows peer | MTU 247 and 251-byte data length every time; 1M PHY as central, 2M as peripheral | Deliberate 2M or coded PHY selection and extended advertising UNTESTED | [BLE peers](radio/ble.md#test-peers-and-payloads), [BLE limitations](radio/ble.md#limitations-and-blockers) |
| BLE throughput | CONDITIONAL | 244-byte frames, peer-chosen interval | Central 6.8–8.8 kB/s at 50–60 ms; peripheral notify 55.1–57.6 kB/s at 15 ms | Application throughput only; no pass threshold | [BLE latency and throughput](radio/ble.md#latency-and-throughput) |
| BLE latency at 1 and 5 Hz; unacknowledged 10 Hz | CONDITIONAL | Echo, read, write and text exchanges; peer-chosen interval | Central 20–21 B round trips: medians 66–94 ms, p95 up to 135 ms. Peripheral at 60 ms: medians 93–120 ms, p95 up to 292 ms. 244 B echo at 15 ms: median 31–45 ms. Unacknowledged 10 Hz streams kept rate with no loss | One-way latency not measured | [BLE latency and throughput](radio/ble.md#latency-and-throughput) |
| BLE acknowledged 10 Hz at a 50–60 ms interval | FAILED (link parameters, not hardware) | Windows-chosen interval | 6.0–8.5 Hz achieved | A request and reply need two connection events; a shorter interval was not requested | [BLE latency and throughput](radio/ble.md#latency-and-throughput) |
| BLE with the Vgate adapter | IN PROGRESS (board as client on the bench; no ECU) | Delivered Vgate iCar Pro BLE 4.0 on a bench supply through the delivered OBD-II to 6-position cable; Windows 11 PC for identification, then the board with `MFD_VGATE_BENCH` (ELF `bef3d62d…`) (2026-12-02 UTC) | Service `0x18F0` (write `0x2AF1`, notify `0x2AF0`, `>` prompt), `ELM327 v2.3`. The board reconnects on its own in either power order (`ATI` 3.6 s after board power-on, 4.6–5.4 s after a board reset); the `ATRV` voltage reaches the dashboard tile, equal in 2,474 of 2,474 frames, and goes stale 3.15 s after the last reading | The adapter reads about 1 V below the supply (two points; scale or offset error open). Reconnect timing after adapter power return was not measured. Pairing, sleep, protocol search and every ECU read are untested; the motorcycle socket's pinout is unmeasured (#2) | [Vgate bench record](obd/vgate-bench.md), [BLE diagnostics research](../research/phase-2-ble-diagnostics.md) |
| Concurrent BLE central and peripheral | CONDITIONAL | Bench-only `MFD_BLE_BENCH=dual`: one NimBLE host, `MAX_CONNECTIONS=2`, two links to Windows stand-ins, Wi-Fi off, 58-row buffers (#32) | Both orders established. 1 and 5 Hz on both links for 1,831 s with every frame verified, 0 missed board slots, free-heap drift +316 B over 25 min. 40 of 40 reconnection cycles with the other link undisturbed; a silent but still-advertising adapter stand-in recovered autonomously in 7.7–8.1 s | Pre-registered M1, M2, M3, M5, M6, M7 and M10 FAIL (stress, cross-link buffer exhaustion, likely Windows-side coupling, 10 Hz request/response, refused cross-link reads, radio-cycle heap rule). Bench uses a separate advertising address and no identity keys. Ordinary firmware keeps `MAX_CONNECTIONS=1`. Real adapter and iPhone untested | [concurrent BLE](radio/ble-concurrent.md), [ADR-015](../adr/README.md) |
| Concurrent BLE under unpaced load | FAILED (firmware/configuration) | Same image; 244-byte floods on both links | Board sends on both links failed with `BLE_HS_ENOMEM`; acknowledged requests on the other link failed immediately; after stress, attribute requests went unanswered for 3 s and the board dropped one or both links in 3 of 4 stress blocks. No silent loss or corruption | Both links share NimBLE's mbuf pools. Needs pacing, retry or per-link buffers; a larger pool was not tried | [concurrent BLE](radio/ble-concurrent.md#stress) |
| Bluetooth Classic (BR/EDR) | UNSUPPORTED | — | — | The board and chip provide Bluetooth LE only | [Waveshare guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43), [ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf) |
| Wi-Fi station | CONDITIONAL | `sdkconfig.wifi.defaults`, `-DMFD_WIFI_BENCH=ON`; 2.4 GHz WPA2-Personal Windows hotspot | Association median 35.9 ms; DHCP median 1.013 s; ten reconnect cycles; 655.004 s endurance with 655 verified exchanges | Only WPA2 tested; the first join after repeated scans failed (reason 2) and needs a fresh scan | [Wi-Fi station](radio/wifi.md#station-qualification) |
| Wi-Fi access point | CONDITIONAL | Temporary WPA2-PSK/CCMP, one client | Link and address in 438 ms; 120 verified exchanges | One client tested; Windows discovery preflights FAILED until directed discovery was used (host behavior) | [Wi-Fi AP](radio/wifi.md#secured-esp-access-point) |
| Wi-Fi throughput and latency | CONDITIONAL | Windows peer; endurance and paced stress phases | 96 B UDP round trip median 3.5 ms (endurance); 32 KiB TCP 299.0 KiB/s each way (stress) | Includes setup and pacing | [Wi-Fi transport](radio/wifi.md#transport) |
| Wi-Fi WPA3, on-bike RF range | UNTESTED | — | — | — | [Wi-Fi limits](radio/wifi.md#navigation-implications-and-limits) |
| Wi-Fi 5 GHz | UNSUPPORTED | — | — | 2.4 GHz 802.11 b/g/n only | [Waveshare guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43), [ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf) |
| Concurrent BLE and Wi-Fi (shared radio) | IN PROGRESS (stages 1–2 passed; stage 3 FAIL as written on C8 drift and unshown edge reconciliation, PASS by owner decision; stage 4 FAILED: stuck adapter connect on the first image, adapter liveness on the second; stage 5 untested) | `MFD_COEX_BENCH` production layout with one 58-row buffer on the board over USB: ELF `4002003b…` (sessions 1 and 2), then `5aac9362…` with a stuck-connect watchdog (session 2). Windows adapter stand-in, Windows hotspot with TCP 7777 echo, iPhone (iOS 26.6.1, nRF Connect) as phone peer (2026-12-01/02). Earlier: esp-emu only (PR #41) | All radios at boot: lowest sampled free internal 79,519 B, largest block 31,744 B. 30 min with all three links: zero frame errors on 8,975 adapter frames, 1,752 Wi-Fi echoes and 3,464 phone frames; lowest free internal 68,375 B; one dashboard tick per second. On the second image: Wi-Fi cycling recovered in 1.1–1.8 s; after a restart Wi-Fi was back in 3.5 s and the adapter in 13–14 s from boot (watchdog); a wrong password gave 25 handled join failures with the other links clean | C8 drift −1,057 B against ≤ 512 B (owner: method artifact). NimBLE sometimes ends an adapter connect without its event (4 of 9 boots; watchdog bounds it). The board has no adapter liveness check: a peer that stops answering while Windows holds the link is never recovered. Flood, iPhone hotspot, real adapter and RF under load untested | [physical coexistence record](radio/coex-physical.md), [virtual coexistence record](radio/virtual-coex.md), [physical plan](../research/ble-wifi-physical-plan.md), [concurrent BLE](radio/ble-concurrent.md#assessment) |
| External antenna (IPEX) | UNTESTED | Ceramic antenna in use | — | Vendor says it needs resoldering | [Waveshare guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43) |

### Interfaces, storage, power and environment

| Capability | Status | Configuration | Measured result | Constraints | Evidence |
|---|---|---|---|---|---|
| USB-C data: USB Serial/JTAG console and flashing | VERIFIED | VID 303A / PID 1001, CDC and WinUSB interfaces | ROM commands, full flash read, repeated flashing at 0x10000 and the console in every bench | Opening the port with DTR/RTS asserted resets the chip | [USB bench](display/waveshare-usb.md#measurements), [RTC results](board/rtc.md#physical-results-2026-11-30) |
| USB OTG device or host | UNTESTED | — | — | Shares GPIO19/20 with the console | [ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf) |
| Shared I²C bus (GPIO47/48) at 400 kHz | VERIFIED | Port 0 at 400 kHz, the RTC's maximum | Touch and RTC worked at 400 kHz | The IMU answered only under the factory app, at an unknown bus rate; header I²C devices untested | [RTC hardware](board/rtc.md#hardware-findings), [RTC resources](board/rtc.md#physical-resources-2026-11-30) |
| IMU (QMI8658, 0x6a) | CONDITIONAL | Factory app only | WHO_AM_I 0x05, revision 0x7c; axes responded to motion | Not used by project firmware; scale, bias and vibration response unmeasured | [USB bench](display/waveshare-usb.md#measurements) |
| External UART header (GPIO43/44) | UNTESTED | — | — | Needs a 3.3 V receiver or loopback | [USB bench](display/waveshare-usb.md#measurements) |
| External GPIO and BOOT key | UNTESTED | — | Factory "GPIO test failed" and key "No state" with an unknown fixture | Inconclusive, not a header failure. Header silkscreen (photographed 2026-11-30) labels GPIO0–3, 5–7, 16–18, 38–41, 45 and 46; GPIO38–41 are the microSD lines; GPIO0, 3, 45 and 46 are strapping pins. No pin continuity-checked | [header labels](../../hardware/README.md#pin-headers), [USB bench](display/waveshare-usb.md#measurements) |
| SPI to an external device | UNTESTED | — | — | SPI2 drives the display; header GPIO free of onboard functions (card in use): 1, 2, 5–7, 16–18 | [header labels](../../hardware/README.md#pin-headers) |
| Audio (microphone, speaker) | UNSUPPORTED | — | — | No microphone, speaker connector, amplifier or codec on the board; any audio needs external parts on header GPIO | [hardware inventory](../../hardware/README.md#onboard-peripherals-and-exposed-connectors), [photographs](../evidence/waveshare-board/README.md) |
| ADC (BAT_ADC, GPIO4) | UNTESTED | Factory app | Factory field read 4.16 V on USB | Measurement node and accuracy unknown | [USB bench](display/waveshare-usb.md#measurements) |
| On-chip temperature sensor | UNTESTED | — | — | Not read by any project image | [ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf) |
| microSD slot | UNTESTED | — | Factory SDMMC timeout 0x107 with an empty slot (expected) | SDMMC versus SPI wiring unconfirmed; the factory demo may format a card | [USB bench](display/waveshare-usb.md#measurements), [Phase 2 Waveshare research](../research/phase-2-waveshare.md) |
| Power from a PC USB-C port | VERIFIED | Windows PC USB-C | Every bench ran from it | Supply voltage and current never measured | [USB bench](display/waveshare-usb.md) |
| Current and power consumption | UNTESTED | — | — | No Waveshare current, rail or idle measurement exists; Tripper readings do not apply | [diagnostics](../diagnostics.md) |
| Recovery from abrupt power loss | CONDITIONAL | Ordinary dashboard; CTS persistent image | Cold start shows the dashboard; invalid RTC shown as `--:--`; CTS image recovered after a 10 s unplug | Brown-out threshold and slow supply sag untested | [physical MFD](display/physical-mfd.md#design-comparison), [CTS persistent bonds](phone/cts.md#persistent-bond-variant-owner-authorized-2026-11-30) |
| Li-ion connector and charger | UNTESTED | Excluded from the approved power architecture | — | No cell is planned (ADR-008) | [hardware](../../hardware/README.md#ignition-powered-design) |
| Operating temperature | UNTESTED | — | Room temperature never recorded | Waveshare gives no board rating | [hardware enclosure](../../hardware/README.md#enclosure) |
| Operation above 65 °C ambient | UNSUPPORTED | — | — | Manufacturer rating of the ESP32-S3R8; relevant to a sealed enclosure in sun | [ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf) |
| Sealing, vibration, enclosure fit | UNTESTED | — | Photo-based enclosure estimates only | V08/V10 | [hardware enclosure](../../hardware/README.md#enclosure) |

### Measured resource budget

Heap figures are bytes of byte-addressable heap from the linked records; "low-water" is the allocator's lifetime minimum. Stress-phase values are in parentheses. The application partition is 3,145,728 B.

| Image (PR) | Buffers | App image (partition use) | Radio init, internal / PSRAM | Min sampled free internal | Internal low-water | Smallest largest internal block | Min sampled free PSRAM | Median refresh Cool / Warm / Instrument |
|---|---|---|---|---:|---:|---:|---:|---|
| Ordinary dashboard endurance (#21) | 116 | 1,113,536 B (35.4%) | — | 73,939 | 48,384 | 31,744 | 7,377,532 | 50 / 50 / 76 ms |
| Clock endurance (#25) | 116 | 1,123,536 B (35.7%) | — | 73,619 | 48,124 | 31,744 | 7,311,588 | 48 / 46 / 62 ms |
| Radio-free baseline (#26) | 58 | 1,113,536 B (35.4%) | — | 182,483 | 130,752 | 100,352 | 7,377,532 | 52 / 52 / 86 ms |
| Wi-Fi diagnostic (#22) | 58 | 1,661,408 B (52.8%) | −47,016 / −63,376 | 99,059 | 56,564 | 31,744 | 6,701,948 (low-water 6,698,804) | 54 / 54 / 88 ms |
| BLE central (#26) | 58 | 1,425,200 B (45.3%) | −37,044 / −27,816 | 94,655 (91,719) | 52,212 (49,572) | 31,744 | 7,050,032 (7,049,716) | 54 / 54 / 88 ms |
| BLE peripheral (#26) | 58 | 1,401,440 B (44.6%) | −37,044 / −27,992 | 95,455 (92,399) | 52,768 (49,908) | 31,744 | 7,051,960 (7,051,944) | 52 / 52 / 86 ms |
| Radio-free baseline, current sources (#32) | 58 | 1,123,536 B (35.7%) | — | 182,163 | 130,632 | 100,352 | 7,311,588 | 49 / 48 / 73 ms |
| BLE dual, two links (#32) | 58 | 1,458,336 B (46.4%) | about −37,900 / not separated | 66,107 (63,087) | 39,828 (39,828) | 31,744 | 7,037,288 (7,037,288) | 48 / 48 / 72 ms |
| Draw-buffer timing, 58 × 2 (#34) | 58 | 1,125,920 B (35.8%) | — | 177,667 | 129,888 | 98,304 | 7,311,004 | 48.3 / 48.3 / 72.3 ms (µs timer) |
| Draw-buffer timing, 58 × 1 (#34) | 58 × 1 | 1,125,888 B (35.8%) | — | 231,943 | 184,164 | 151,552 | 7,311,004 | 48.4 / 48.5 / 72.4 ms |
| Draw-buffer timing, 116 × 2 (#34) | 116 | 1,125,920 B (35.8%) | — | 69,283 | 43,800 | 31,744 | 7,311,004 | 46.7 / 46.8 / 62.2 ms |
| Draw-buffer timing, 116 × 1 (#34) | 116 × 1 | 1,125,888 B (35.8%) | — | 177,831 | 135,960 | 98,304 | 7,311,004 | 46.8 / 46.8 / 62.2 ms |
| BLE dual, 58 × 1 (#34) | 58 × 1 | 1,458,624 B (46.4%) | not separated | 110,851 | 78,288 | 36,864 | not compared | 50 / 50 / 76 ms |
| BLE central, 58 × 1 (#34) | 58 × 1 | 1,435,376 B (45.6%) | not separated | 149,683 | 107,256 | 73,728 | 7,049,548 | 48 / 50 / 74 ms |
| BLE peripheral, 58 × 1 (#34) | 58 × 1 | 1,411,744 B (44.9%) | not separated | 150,511 | 108,096 | 77,824 | 7,051,476 | 48 / 48 / 73 ms |
| CTS bench (#29) | 58 | 1,429,280 B (45.4%) | not measured | not measured | not measured | not measured | not measured | not measured |
| CTS persistent (#29) | 58 | 1,448,080 B (46.0%) | not measured | not measured | not measured | not measured | not measured | not measured |

After NimBLE start the CTS image had 106,063 B free internal with a 32,768 B largest block, and the persistent variant 97,907 B free; heap while connected was not measured. The ordinary interactive build is 1,111,968 B.

The radio-free baseline from #32 is a 310 s capture, not ten minutes. The BLE dual image's diagnostic tasks take 27,032 B of internal heap at boot; its DMA-capable figures are 57,851 B lowest sampled free, a 32,040 B low-water mark and a 31,744 B largest block. CPU and task stacks are measured only in that image ([CPU](radio/ble-concurrent.md#cpu-use)). Not measured in any image: current draw, heap with both radios running.

Budget rules supported by this evidence:

- Linking BLE costs about 40 KB of the largest internal region before start, and starting it a further 37,044 B; Wi-Fi start costs 47,016 B. These come from the same internal pool as the draw buffers.
- Halving the buffers returns 108,544 B of sampled free internal heap for +2 to +10 ms of median refresh.
- 31,744 B is the smallest sampled largest free internal block in every 116-row and single-radio endurance image. It is an observation, not a guaranteed allocation budget or a measurement of DMA-capable memory: allocator capabilities, alignment, fragmentation and later allocations all affect whether a given allocation succeeds.
- PSRAM is plentiful (6.7–7.4 MB free) but is not used for the draw buffers under the current allocation. Putting them there is 12–22 % slower and, with direct DMA, unsafe in any image that writes flash ([draw-buffer qualification](display/draw-buffers.md)).
- A single internal draw buffer returns its full size (54,276 B at 58 rows) at no measured refresh, CPU or BLE cost. Whether it becomes contiguous depends on what allocates afterwards: the largest internal block rose by 41,984–46,080 B in single-role BLE images but by 5,120 B in the dual-role image.
- The draw-buffer images (#34) measured CPU and stacks without radios: 9.1–9.4 % of one core summed over both cores with the partial-update workload, LVGL task stack at least 9,924 B free of 16,384 B, `esp_timer` at least 3,364 B free.
- A second BLE link adds 6,816 B of static internal RAM over the central image and about 2.3 kB while connected and loaded. It does not lower the largest free internal block below 31,744 B, but its traffic shares one NimBLE buffer pool with the first link.

### Hardware limits versus firmware and configuration limits

Established hardware or manufacturer limits:

- Bluetooth LE only (no Classic) and 2.4 GHz Wi-Fi only; Wi-Fi and BLE share one radio.
- 512 KB internal SRAM on the chip.
- ESP32-S3R8 ambient rating of 65 °C.
- No ambient light sensor on the board.
- As delivered, the RTC has no backup source: an unbacked USB interruption of at most 2.06 s stopped its oscillator. Ordinary key-off is therefore expected to lose the time, but the motorcycle supply's behavior and the shortest interruption that loses the time are not established. Fitting a J2 source changes this; it is a board-population limit, not a chip limit.

Firmware, configuration, peer or platform limits (changeable without new hardware):

- 116-row draw buffers do not fit in internal DMA-capable RAM with a radio linked under the tested options; 58 rows are used. A single internal buffer is physically verified at 58 rows; PSRAM draw buffers were rejected physically ([draw-buffer qualification](display/draw-buffers.md)).
- One BLE connection and one role per merged qualification image; dual-role qualification is in progress (#32).
- A central-only NimBLE host lost the Windows link at 30 s; the GATT server stays compiled in.
- Acknowledged 10 Hz BLE missed at the peer-chosen 50–60 ms interval.
- Fixed maximum panel brightness; RTC interrupt and offset unused; IMU unused.
- RAM-only bonds in BLE diagnostics; persistent keys unencrypted in the CTS-persist image.
- iOS 26.6.1 does not list the board in Settings and does not reconnect automatically (platform behavior).
- 3 MiB single app partition with no OTA or filesystem partition.

### Discrepancies found in the audit

None changes a status above. Radio records that the concurrent BLE qualification (#32) may update, and the dated checkpoint, are left unchanged here to avoid conflicts; correct them when those documents are next updated.

- [Wi-Fi report](radio/wifi.md#navigation-implications-and-limits) still calls a numerical BLE comparison BLOCKED; the BLE dataset and comparison merged in PR #26 ([comparison](radio/ble.md#comparison-with-the-baselines)).
- [CTS record](phone/cts.md#host-verification-2026-11-30) lists the BLE peripheral bench image as 1,411,440 B; the BLE report gives 1,401,440 B with SHA-256. The builds may differ; not reconciled.
- The [CTS record](phone/cts.md) summary says a board restart needs pairing again (RAM bonds); its persistent-bond section supersedes that for the persistent variant.
- [PROJECT_STATE](../PROJECT_STATE.md#phone-time-over-bluetooth-cts-28-bench-tested-2026-11-30) first says the RTC is written only by console command, then records owner-approved automatic setting. Its hardware status says the variable supply and probes were ordered; [hardware](../../hardware/README.md#development-and-diagnostic-equipment) says owned.
- The [RTC record](board/rtc.md#clock-placement-study) calls the clock endurance capture pending; its [physical resources](board/rtc.md#physical-resources-2026-11-30) section records it as done.
- The BLE report states the 58-row refresh cost as +2/+10 ms against the radio-free baseline and +4/+12 ms against PR #21; both are correct for their baselines.
- The clock endurance build refreshed faster than main (Instrument 62 versus 76 ms); the [RTC record](board/rtc.md#physical-resources-2026-11-30) leaves the cause undetermined.
- The delivered flash (XMC, package marked 25QH128DHIQ) differs from the flash named in the vendor schematic text; see [hardware](../../hardware/README.md#onboard-peripherals-and-exposed-connectors). The [USB bench record](display/waveshare-usb.md#measurements) attributes JEDEC 20 40 18 to the XM25QH128C; the package marking, photographed 2026-11-30, indicates the D variant.
- The vendor guide names microSD pins in SPI terms, while the factory firmware used the SDMMC driver; the actual wiring mode is unconfirmed.

### Remaining hardware verification backlog

Ordered by the [roadmap](../roadmap.md) gates: Phase 2A board and transport (V03, V04, V06), then Phase 2 power, enclosure and readability (V08, V10), then Phase 4 storage (V09). Do not start a board experiment until the concurrent BLE qualification (#32) has finished. Equipment is marked *owned* only when [hardware](../../hardware/README.md#development-and-diagnostic-equipment) lists it.

| # | Experiment | Settles | Depends on | Equipment |
|---|---|---|---|---|
| 1 | Record the printed PCB revision (obscured on the front; not visible on the component side), case variant and panel markings; reconcile with schematic V1.2. Flash, SoC, IMU and RTC markings and header labels were photographed 2026-11-30 ([hardware](../../hardware/README.md#pin-headers)) | Board identity (V03) | None | Camera and magnifier; the revision may be under the display ribbon or panel |
| 2 | Incorporate the concurrent BLE central and peripheral verdict into this matrix | Concurrent BLE roles with Windows stand-ins | The #32 PR merging | None |
| 3 | Measure CPU utilization, task stack high-water marks and a soak of an hour or more on the ordinary dashboard | CPU headroom; long-run stability | None | None beyond the bench PC |
| 4 | Vgate adapter as BLE peripheral/GATT server with the board as central/GATT client (expected roles, to confirm on the delivered adapter): GATT layout, pairing, timing | BLE with adapter (#15, V04) | Delivered adapter; #2 cable and pinout gate before any bike connection | Vgate iCar Pro and cable (ordered); USB power bank (not listed) |
| 5 | Concurrent BLE central (to the real adapter) and peripheral (to the iPhone), with heap and latency; repeat the pairing, recovery-after-disappearance, flood-coupling and held-read cases from #32 | Concurrent roles with real peers (V06) | Items 2 and 4 | Vgate adapter; iPhone (owner's) |
| 6 | Done 2026-12-01 ([draw-buffer qualification](display/draw-buffers.md)). Remaining: Wi-Fi station with a single 58-row buffer (owner prompts needed), and an allocation order that keeps the recovered block contiguous in the dual-role BLE image | Single-buffer Wi-Fi row; BLE plus Wi-Fi headroom | Owner present for UAC prompts | None |
| 7 | Board current and USB voltage: idle, dashboard, each radio, connected stress | Power consumption; charger sizing (V10) | None | Inline USB-C power meter (not listed) |
| 8 | Brightness control by DCS 0x51, then readability in direct sun and darkness | Brightness; sunlight (V08) | Enclosure fit for glare tests | Lux meter (not listed) |
| 9 | Thermal soak in the enclosure, logging the on-chip temperature sensor and enclosure air | Operating temperature (V10) | Enclosure fit; item 7 | Thermocouple or thermometer (not listed) |
| 10 | Brown-out and supply sag: slow ramp down and up, short dropouts | Power-loss recovery (V10) | A supply verified to current-limit | Adjustable supply (owned, but not established as current-limited) |
| 11 | Touch edge coverage, tap, latency, gloves and wet glass | Touch (V08) | None for latency; enclosure for gloves in place | High-frame-rate camera, riding gloves (not listed) |
| 12 | Measure 3V3 and open-circuit J2 voltage with USB connected; after owner approval, fit a backup source and repeat interruption tests over minutes to overnight | RTC retention (#27) | Owner decision on backup hardware | Multimeter (owned); approved cell or capacitor with SH1.0 lead (not chosen) |
| 13 | RTC drift over 24 h or more at a recorded temperature; offset-register correction | RTC accuracy | None; item 12 helps | Thermometer (not listed); NTP-synchronized bench PC |
| 14 | BLE supervision-timeout loss, range and on-bike RF | BLE robustness (V06) | Items 4 and 5; bike installation | Bike, adapter, iPhone |
| 15 | Flash and NVS encryption for stored bond keys | Encryption row (#28) | Owner decision | None |
| 16 | microSD with an expendable FAT card: mount, read and write, wiring mode, then repeated power cuts | microSD; V09 physical | Recording firmware for the power-cut part | Expendable microSD card (not listed) |
| 17 | External UART loopback, header I²C device, GPIO stimulus, BOOT key | Header rows | Item 1 (pin match) | 3.3 V USB-UART adapter, jumper wires (not listed); multimeter (owned) |
| 18 | IMU scale, bias and vibration in project firmware | IMU | A product requirement for it (none yet) | Level surface; bike |
| 19 | WPA3 station | Wi-Fi security | A product need for Wi-Fi | WPA3-capable access point (not listed) |
| 20 | Concurrent BLE and Wi-Fi: memory fit with 58-row buffers, latency and dashboard timing | BLE and Wi-Fi coexistence | Item 2; a product need for Wi-Fi alongside BLE (none decided) | Windows PC as peer for both radios |

### Source documents

Detailed records: [USB bench](display/waveshare-usb.md) (PR [#20](https://github.com/SumedhSankhe/interceptor650-mfd/pull/20)), [physical MFD](display/physical-mfd.md) (PR [#21](https://github.com/SumedhSankhe/interceptor650-mfd/pull/21)), [Wi-Fi](radio/wifi.md) (PR [#22](https://github.com/SumedhSankhe/interceptor650-mfd/pull/22)), [BLE](radio/ble.md) (PR [#26](https://github.com/SumedhSankhe/interceptor650-mfd/pull/26)), [RTC](board/rtc.md) (PR [#25](https://github.com/SumedhSankhe/interceptor650-mfd/pull/25)), [phone time over CTS](phone/cts.md) (PR [#29](https://github.com/SumedhSankhe/interceptor650-mfd/pull/29)), [concurrent BLE](radio/ble-concurrent.md) (#32). Board research and inventory: [hardware](../../hardware/README.md), [Phase 2 Waveshare research](../research/phase-2-waveshare.md), [embedded target](../../firmware/waveshare/README.md), [ADR-013 to ADR-015](../adr/README.md). Vendor and manufacturer: [Waveshare guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43), [Waveshare FAQ](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43/FAQ), [ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf), [ESP-IDF memory capabilities](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/api-reference/system/mem_alloc.html).

## Test record format

Date, test ID, revision/commit, device and firmware versions, test setup, instruments/calibration, inputs/conditions, expected behavior, raw observations, result (pass/fail/blocked), deviations and follow-up issue. Record quantitative distributions for radio age/latency, update rate, reconnect time, dropped samples, memory and power; initial timing goals in [requirements](../requirements.md) are provisional. Keep sensitive identifiers and routes out of public records.

## Build and CI strategy

The host workflow compiles C++17 with warnings as errors and runs telemetry, navigation, recording/settings, runtime, Python renderer and diagnostics, and Chromium browser tests. It records runner tool versions and uploads browser diagnostics on failure. Deterministic negative tests exercise the navigation parser, and desktop browser tests check circular clipping. Hardware testing remains a separate gate after vendor-example validation.

## Release gates

Phase 1: reproducible vendor demo + protected diagnostic result + mock UI. Phase 2: verified telemetry source and transport, safe stationary mechanical/electrical qualification. Phase 3: provider permissions, locked-phone reliability and coexistence; navigation failure cannot interrupt telemetry. Phase 4: verified storage/recovery and privacy handling. Do not market as safety-critical or road-ready based solely on prototype test results.
