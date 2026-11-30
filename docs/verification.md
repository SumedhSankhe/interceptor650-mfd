# Verification and validation plan

The table defines the planned verification gates. Host evidence is recorded in the [V02 desktop browser record](verification-v02-browser.md), the [Phase 1B V02/V05 record](verification-phase-1b.md), the [Phase 1C V02/V09 record](verification-phase-1c.md), and the [Phase 1D V02/V05/V09 record](verification-phase-1d.md). Preserve empirical results in [diagnostic log](diagnostics.md) or dated test records. A failed gate blocks dependent installation/road use. Host test success is not hardware qualification. Do not invent voltage, current or temperature thresholds; establish them from verified specifications and measurements.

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

Partial functional evidence: original Tripper booted, clock and RE-app navigation displayed on nominal 12 V bench supply, independent of ECU. No fuse/verified current limit, Tripper current or internal rails measured; unloaded vehicle-side diagnosis recorded (0 V at yellow socket, ground reference present); loaded qualification and repair pending (#14). V01 is partially evidenced; owner closed #1 for functional diagnosis and deferred protected characterization unless later reuse requires it. No full V01 pass claimed. See [dated diagnostic observations](diagnostics.md#powered-bench-observations-2026-11-28-pacific-time). OEM navigation is not V06 or V07 validation of the custom MFD.

## Phase 2 staged gates — 2026-11-28

- V03: verify delivered board/revision and vendor demo via USB; no vehicle supply needed.
- V02 physical extension: render portable snapshots with actual LVGL stack, simulated normal/stale/missing telemetry, physical display captures and measured resource usage (#3/#4).
- V04: diagnostic connector physically identified with very high confidence, cable and BLE dongle ordered; confirm delivered revision, cable and socket pinout before mating. Discover read-only responses using phone/adapter, then test BLE provider (#15) with independently USB-powered display on stationary bike (#6). No road use. Record actual protocol, PID support, source/units, update rate, errors and reconnect behavior. No live telemetry result yet.
- V10/#14: trace positive feed and confirm actual switching, polarity and protected load capacity before selecting permanent supply. USB prototype does not pass V10 or V11.
- V06: explicitly exercise ECU BLE central and phone navigation link concurrently. Existing host tests do not prove radio coexistence.

## Current Waveshare capability matrix

Updated 2026-11-30. One row per board function for the delivered ESP32-S3-Touch-AMOLED-1.43 (standard-model layout, schematic V1.2; printed PCB revision unconfirmed). *Documented* means vendor schematic, documentation or example source; *verified* means physically observed on this board. Replace a row when new evidence is reviewed; keep raw results in the linked records.

| Function | Documented | Physically verified | Open | Evidence |
|---|---|---|---|---|
| ESP32-S3, 16 MiB flash, 8 MiB octal PSRAM | Yes | ROM identification, full flash read, PSRAM test | — | [USB bench](verification-waveshare-usb.md) |
| AMOLED 466 × 466 with LVGL | Yes | Three-face dashboard, ten-minute endurance | Optical quality, sunlight | [Physical MFD](verification-physical-mfd.md) |
| Capacitive touch (FT3168, I²C 0x38) | Yes | Factory swipe; dashboard gestures, including at the 400 kHz shared bus (2026-11-30) | Edge coverage, gloves, latency | [USB bench](verification-waveshare-usb.md), [physical MFD](verification-physical-mfd.md), [RTC record](verification-rtc.md) |
| IMU (QMI8658, I²C 0x6a) | Yes | ID read; axes respond | Scale, bias | [USB bench](verification-waveshare-usb.md) |
| RTC (PCF85063ATL, I²C 0x51, INT GPIO15) | Yes | Read/set at 400 kHz, software-restart retention, invalid-state decoding; about 45–54 ppm slow over one bench hour; time lost on USB interruption ≤2.06 s without a cell | Backup hardware decision; long-term and temperature drift; INT and offset unused (#23) | [RTC record](verification-rtc.md) |
| RTC backup connector (J2, SH1.0, vendor range 1.5–3.3 V) | Yes | No (nothing fitted) | Needed for any retention across power-off; compatible part and charge path behavior; owner approval before connecting | [RTC record](verification-rtc.md) |
| Wi-Fi station and AP | Yes | Association, DHCP, recovery, 655 verified exchanges | Concurrent radios, WPA3, on-bike RF | [Wi-Fi report](verification-wifi.md) |
| Bluetooth LE | Yes | Central and peripheral roles, each in its own bench image against a Windows peer (PR #26) | Vgate adapter, iPhone beyond CTS time (CTS tested 2026-11-30: one-time scanner-app pairing, then trusted time, #28), concurrent roles, concurrent BLE and Wi-Fi | [BLE report](verification-ble.md), [phone time](verification-cts.md) |
| microSD slot | Yes | No (no card; factory mount timeout expected) | Card, mount, endurance | [USB bench](verification-waveshare-usb.md) |
| Li-ion connector and ETA6098 charger | Yes | No | Not in the approved power architecture | [hardware](../hardware/README.md) |
| External GPIO/UART/I²C header, key | Yes | No (factory GPIO test failed; fixture unknown) | Stimulus and pass criteria | [USB bench](verification-waveshare-usb.md) |

## Test record format

Date, test ID, revision/commit, device and firmware versions, test setup, instruments/calibration, inputs/conditions, expected behavior, raw observations, result (pass/fail/blocked), deviations and follow-up issue. Record quantitative distributions for radio age/latency, update rate, reconnect time, dropped samples, memory and power; initial timing goals in [requirements](requirements.md) are provisional. Keep sensitive identifiers and routes out of public records.

## Build and CI strategy

The host workflow compiles C++17 with warnings as errors and runs telemetry, navigation, recording/settings, runtime, Python renderer and diagnostics, and Chromium browser tests. It records runner tool versions and uploads browser diagnostics on failure. Deterministic negative tests exercise the navigation parser, and desktop browser tests check circular clipping. Hardware testing remains a separate gate after vendor-example validation.

## Release gates

Phase 1: reproducible vendor demo + protected diagnostic result + mock UI. Phase 2: verified telemetry source and transport, safe stationary mechanical/electrical qualification. Phase 3: provider permissions, locked-phone reliability and coexistence; navigation failure cannot interrupt telemetry. Phase 4: verified storage/recovery and privacy handling. Do not market as safety-critical or road-ready based solely on prototype test results.
