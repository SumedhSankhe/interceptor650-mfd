# Firmware

Firmware for the ESP32-S3 round AMOLED display that sits in the original Tripper housing. It reads engine data through a Bluetooth OBD-II adapter and takes navigation and the time from the official Royal Enfield app. The original analogue instruments are unchanged. Telemetry needs no phone.

## Layout

| Path | Contents |
|---|---|
| [`include/mfd`](include/mfd) | Portable C++17 domain logic, header-only, with no ESP-IDF, LVGL or RTOS dependency |
| [`test`](test) | Host tests for those headers, run by [`.github/workflows/host.yml`](../.github/workflows/host.yml) |
| [`host`](host) | File and in-memory storage adapters for the host tests and the simulator |
| [`waveshare`](waveshare) | The ESP-IDF project for the board: panel, touch, Bluetooth links, LVGL faces and bench images ([target README](waveshare/README.md)) |
| [`docker`](docker), `build.sh` | The pinned build container and the single build entry point ([builds and manifests](docker/README.md)) |
| [`virtual`](virtual) | Emulator studies in QEMU and esp-emu ([emulator README](virtual/README.md)) |

## Stack

ESP-IDF v5.5.6 in a container pinned by digest, the vendor board support fetched at a pinned commit, LVGL 8 and the NimBLE Bluetooth host. There is no PlatformIO configuration. Every board image is built with `firmware/build.sh <variant>`; `live` is the image the board runs on the motorcycle.

Telemetry acquisition, navigation decoding, application state, rendering and logging are separate. The portable headers hold the logic and take time as an explicit argument, so the same code runs in the host tests, the [simulator](../simulator/README.md) and the board image. A value that is missing, stale or unsupported is shown as such; simulated data is never shown as live.

## Data sources

Read-only discovery on the target motorcycle reached the ECU on ISO 15765-4 CAN, 11-bit identifiers at 500 kbit/s, with one responder, `7E8` ([on-bike results](../docs/verification-vgate-bench.md#on-bike-pid-discovery-results-2026-12-02-utc)).

| Metric | Request | Result on the target motorcycle |
|---|---|---|
| Engine RPM | `010C` | Supported |
| Oil temperature | `015C` | Supported |
| Intake air temperature | `010F` | Supported |
| Battery voltage | `ATRV` | The adapter's own supply reading, shown with a labelled +1.0 V correction ([ADR-016](../docs/adr/README.md)); the raw value is kept for logs |
| ECU module voltage | `0142` | Not supported by this ECU |
| Coolant temperature | `0105` | Not supported by this ECU |
| Other Mode 01 PIDs | per the ECU's bitmaps | Every advertised PID the firmware can decode is polled ([ADR-017](../docs/adr/README.md)); see [OBD acquisition](#obd-acquisition) |

The adapter is a Vgate iCar Pro BLE 4.0, reached as a Bluetooth LE central. All requests are read-only: no ECU writes, no actuator commands and no clearing of trouble codes. How the readings compare with independent references is recorded in the [verification records](../docs/verification.md), not here.

## Portable modules

| Header in `include/mfd` | Role |
|---|---|
| `telemetry.hpp`, `engine.hpp`, `display_format.hpp` | Readings with source, quality and freshness; the running, stopped or unknown engine state; value formatting |
| `navigation.hpp` | The provider-independent v1 navigation frame: validation, session ordering and freshness ([protocol](../docs/protocol/navigation-ble.md)) |
| `pod_navigation.hpp` | Translates the Royal Enfield app's Tripper pod frames into v1 navigation frames ([pod record](../docs/verification-tripper-pod.md), ADR-018) |
| `application.hpp` | The single-owner reducer: owns telemetry, navigation and the OBD stores, publishes value snapshots and schedules recording work ([runtime contract](../docs/runtime.md)) |
| `recording.hpp`, `record_format.hpp`, `settings.hpp` | Ride sessions, the versioned record format and persisted settings ([recording contract](../docs/protocol/ride-recording.md)), exercised on the host through the `host` storage adapters |
| `obd*.hpp` | The OBD parser, acquisition state machine and stores ([OBD acquisition](#obd-acquisition)) |
| `hmi.hpp`, `hmi_navigator.hpp`, `obd_view.hpp`, `gen2_*.hpp` | Second-generation display logic ([Gen2 display logic](#gen2-display-logic)) |
| `gen3*.hpp` | Third-generation display logic ([Gen3 display logic](#gen3-display-logic)) |
| `clock.hpp`, `cts.hpp` | UTC civil time, zone rules and rider clock text; Bluetooth Current Time Service decoding and the trust rule for phone time |
| `health_log.hpp` | The board health log lines (reset reason; heap, chip temperature, card and link figures every 10 s): field order, units and missing-value handling ([target README](waveshare/README.md#board-health-log-151-logging-only)) |
| `ble_adv_gate.h` | When the phone-side advertiser may run beside the adapter link on the one Bluetooth host ([record](../docs/verification-adv-gate.md)) |
| `uds_scan.hpp`, `uds_session.hpp` | The read-only identifier scanner used by the separate `scanner` image ([design note](../docs/research/did-scanner.md)) |
| `imu.hpp`, `imu_log.hpp` | QMI8658 motion sensor, first slice (#150): register driver over an abstract bus, raw decoding, unit conversion, missing/stale monitor, mock provider; the compact raw record format, its encoder and the sample ring. Built into an image only with `MFD_IMU` / `MFD_IMU_LOG`, never in `live` ([record](../docs/verification-imu.md)); decoder: `tools/imu/decode_imu_log.py` |

See also the [system architecture](../docs/architecture.md), [requirements](../docs/requirements.md) and [verification plan](../docs/verification.md).

## Host tests

The host workflow compiles every test in [`test`](test) with `g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include` and runs it, together with the Python tool tests; [`host.yml`](../.github/workflows/host.yml) is the complete list. The [simulator README](../simulator/README.md) has the commands for the simulator's own tests, and the sections below give the commands for the OBD and display tests.

## OBD acquisition

`include/mfd/obd_acquisition.hpp` is the portable, read-only acquisition state machine for the Vgate adapter: init, capability discovery, serialized polling, deadlines, liveness and reconnect. It has no BLE, RTOS or storage dependency; the header comment defines the integration boundary for a transport adapter. `include/mfd/obd_decision.hpp` holds the support, conflict-selection and reply-grading logic shared with the replay tool. The `wire_requests` table in `obd.hpp` is the only source of outgoing bytes and must match the Python allowlist in `tools/ble/obd_discovery.py` (checked by `tools/ble/test_obd_allowlist.py`, which also asserts that Modes 02 and 04, `0902` (the VIN), every Mode 09 PID except `0900`, `0904` and `0906`, `ATZ`, `ATSP`, `ATWS`, `ATCV` and `ATPP` stay refused; `firmware/test/obd_mode09_test.cpp` asserts the same for the C++ table).

All-PID acquisition adds two portable stores next to the four-slot `Telemetry`, which is unchanged. Recording is unchanged too; the extra values live in memory and the serial log only.

- `include/mfd/obd_parameters.hpp`: every Mode 01 PID the firmware can request and decode (`param_defs`), one store entry per PID with raw bytes, decoded fields with units, quality, link and acquisition time, the per-tier staleness rule (3 x the poll interval, 3 s floor) and the compact log text. A PID is polled only when a bitmap read on the current link advertises it. Bitfield and enumerated PIDs (`0101`, `0103`, `0112`, `011C`) keep raw bytes and expose reserved values as unknown.
- `include/mfd/obd_dtc.hpp`: the read-only trouble-code services 03 (stored), 07 (pending) and 0A (permanent): J2012 code decoding, ISO-TP reassembly of multi-frame replies per responder with sequence and length checks, a bounded per-mode store (32 codes, overflow counted) and the status set `ok`, `none`, `no_data`, `error`, `timeout`, `not_read`. Mode 04 (clear), Mode 02 and `0902` are never requested.
- `include/mfd/obd_mode09.hpp` (#127): the read-only Mode 09 reads `0900` (supported), `0904` (calibration ID) and `0906` (CVN), once per boot after the Mode 01 discovery and only if `0900` advertises them. ISO-TP reassembly as for the trouble codes; the raw bytes of every reply are kept and logged (`OBD mode09 ...`) because the ECU's Mode 09 format had not been captured. `0902` (VIN) and every other Mode 09 PID are never requested.
- Poll schedule in `obd_acquisition.hpp`: priority group (`010C`, `015C`, `010F`, `ATRV`) every 1 s and always served first; medium PIDs every 3 s (owner, 2026-12-02), which since #127 include the short-term trims `0106` and `0108` and the fuel system status `0103`; slow PIDs (long-term trims `0107` and `0109`) every 10 s; once-per-link PIDs and code reads then every 60 s. Every interval is a field of `AcquisitionConfig`. `live` sets the fast profile (`obd::fast_profile`, option `MFD_OBD_FAST_PROFILE`, #127): the medium group every 1 s, with MAP, throttle and `0103` served first when the adapter is saturated; measured rates in [docs/verification-fast-profile.md](../docs/verification-fast-profile.md).

From the repository root, on a machine with g++:

```sh
mkdir -p simulator/build
for t in obd_test obd_decision_test obd_acquisition_test obd_dtc_test obd_parameters_test obd_mode09_test obd_view_test obd_end_to_end_test hmi_test hmi_navigator_test gen2_test; do
  g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/$t.cpp -o simulator/build/$t && simulator/build/$t
done
python3 -m unittest discover -s tools/ble -p "test_*.py"
python3 -m unittest discover -s tools/fonts -p "test_*.py"
```

## Gen2 display logic

Portable logic for the second-generation display ([design record](../docs/research/mfd-hmi-gen2.md)). The board's `live` image now draws the third generation; of the gen2 face only the Codes screen is still drawn, but gen3 reuses the value classes, the ECU-stale rule and the theme schedule in `hmi.hpp`. No LVGL, fonts or palette rendering in the first two headers: they return enums and flags, never label text.

- `include/mfd/obd_view.hpp`: `ObdView`, the compact value-owned reduction of the OBD stores that `Application::publish()` puts in `ApplicationSnapshot::obd`: six parameter slots (load `0104`, throttle `0111`, manifold pressure `010B`, ignition advance `010E`, short- and long-term trim `0106` and `0107`) with value, unit, quality and acquisition time, and a trouble-code summary (status unknown, none or present; total; the first three entries tagged stored, pending or permanent; de-duplicated, ordered stored, pending, permanent).
- `Application` owns the parameter and trouble-code stores on the heap (about 14 KB, allocated by `enable_obd()` or by the first accepted OBD event) and accepts `ingest(const obd::ParameterEvent&, now)` and `ingest(const obd::DtcRead&, now)` under the same ECU link-generation rules as telemetry. `set_ecu()` starts and ends the stores' link. The snapshot never embeds the stores.
- `include/mfd/hmi.hpp`: battery colour class (owner limits 12.5 V to 15.0 V on the corrected reading, engine running only), oil colour class (provisional 60 C and 120 C edges, configurable, not validated limits), the ECU-stale definition, exception-slot precedence, codes display flags (`codes_known`, `pill_visible`) and the clock-driven theme (day 07:00 to 17:00 local, night otherwise and whenever the clock would show `--:--`).
- `include/mfd/hmi_navigator.hpp`: the mode cycle (Telemetry, Hybrid, Navigation, Codes while codes exist) on vertical swipes, the 10 s telemetry page rotation (Oil, Engine, Fuel and ignition) and its hold on Oil. The header comment states every rule.
- `include/mfd/gen2_text.hpp` and `include/mfd/gen2_format.hpp`: the face's placeholder wording in one table (with the characters of formatted values, from which `tools/fonts/gen2_fonts.py` derives each embedded font's glyph set), value formatting with the dash for an unavailable reading and no tilde on the battery, the code-row rule (three rows, or two and "AND N MORE") and the layout arithmetic that turns the record's line boxes into LVGL positions. The LVGL face that draws them is `waveshare/main/gen2_face.cpp` ([Gen2 face](waveshare/README.md#gen2-face)). `simulator/gen2_fixture.hpp` feeds the fixture images' second and third telemetry pages and the Codes mode through the real `Application` ingest; its values are fixture data, not readings.
- Tests: `test/obd_view_test.cpp`, `test/hmi_test.cpp`, `test/hmi_navigator_test.cpp`, `test/gen2_test.cpp` (formatting, glyph coverage of formatted text, layout arithmetic and the fixture) and `tools/fonts/test_gen2_fonts.py` (the checked-in fonts carry exactly the glyph sets of the label table). The C++ tests are built and run with the other host tests in `.github/workflows/host.yml`; the LVGL drawing itself has no host test.

## Gen3 display logic

Portable logic for the third-generation display ([design record](../docs/research/mfd-hmi-gen3.md)), which `live` draws for Telemetry, Speed and RPM, Navigation and Hybrid. The LVGL face is `waveshare/main/gen3_face.cpp` ([Gen3 face](waveshare/README.md#gen3-face)).

- `include/mfd/gen3_navigator.hpp`: the mode cycle on vertical swipes (Telemetry, Speed and RPM, Hybrid, Navigation, and Codes while codes exist), the 5 s telemetry page rotation with no holds, and horizontal paging with its pause. The header comment states every rule.
- `include/mfd/gen3.hpp`: the single "no engine data" state, ride time, the RPM arc segments and the charge needle driven by averaged battery voltage; `GuidanceHold`, the greyed grace that keeps the last instruction through a short phone drop; and `CruiseGate`, which decides when the road-ahead cruise view gives way to the turn arrow. Values the record marks as placeholders are configuration fields.
- `include/mfd/gen3_text.hpp`: every string the gen3 screens can draw, from which `tools/fonts/gen3_fonts.py` generates the fonts with exactly the glyphs needed. After editing a string, rerun that script and `tools/fonts/test_gen3_fonts.py`.
- `include/mfd/gen3_retained.hpp` and `include/mfd/gen3_speed_update.hpp`: the retained-scene bookkeeping that lets the face change objects in place and invalidate only what differs ([record](../docs/verification-speedrpm-redraw.md)).
- Tests: `test/gen3_test.cpp`, `test/gen3_retained_test.cpp`, `test/gen3_speed_update_test.cpp` and three independently written black-box suites (`test/gen3_independent_test.cpp`, `test/gen3_face_independent_test.cpp`, `test/gen3_nav_independent_test.cpp`), all run by the host workflow. The LVGL drawing itself has no host test.

## OBD replay

From the repository root, build the portable decoder and run the synthetic discovery capture.

```sh
mkdir -p simulator/build
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include simulator/obd_replay.cpp -o simulator/build/obd_replay
python3 tools/obd/replay.py tools/obd/synthetic.jsonl
python3 tools/obd/test_replay.py
```

Supply a private `vgate_probe.py pids` JSONL path in place of the fixture to replay a single-shot discovery capture locally.
The output includes per-responder Mode 01 values, metric quality, source and acquisition time in milliseconds
since the first record. The summary comparison covers Mode 01 support, priority outcomes and values.
A difference exits with status 1. A missing summary exits with status 2. Keep real logs outside Git.

The prompt notification timestamps each reading. The recorded transaction timeout invalidates late replies.
An unread bitmap range leaves support unknown. If advertising responders give conflicting valid values,
the replay reports each value and publishes an error for that metric. ATRV is kept in its own adapter slot, separate
from ECU voltage (0142), and is displayed as raw ATRV plus 1.0 V with source `AdapterCorrected` (ADR-016); the raw
value stays in `ApplicationSnapshot::adapter_voltage_raw`. A failed poll never erases a fresh valid value. See the [ECU research](../docs/research/phase-2-ecu.md) for the SAE J1979 definitions.

The host regression suite also reconstructs the key-on and two idle runs from the [published
motorcycle measurements in PR #64](https://github.com/SumedhSankhe/interceptor650-mfd/pull/64).
`tools/obd/reconstructed-64.tsv` contains the published bitmap and PID payloads and the initial
and final adapter voltage for each run. The tests generate CAN framing for the value replies,
notification boundaries, transaction events and timestamps. They compare the C++ replay to Python
discovery on those reconstructed inputs. The PR reviewer also ran replay at commit `79c76ec` on the five original private captures (three on-bike and two bench runs). All five Mode 01 summary comparisons matched. Replay labels the snapshot at summary time and, when present, the subsequent disconnected state.
