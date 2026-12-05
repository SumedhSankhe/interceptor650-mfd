# Firmware architecture

## Target

Standalone ESP32-S3 round AMOLED display in original Tripper housing. No phone or Raspberry Pi required during operation. Original analogue instruments remain unchanged.

## Proposed stack

PlatformIO, C++, LVGL, FreeRTOS where appropriate. Begin with the exact vendor board example and confirmed pin map. No board configuration or embedded firmware executable is committed until the hardware revision is verified.

Separate telemetry providers, display rendering, connection state and logging. Mock provider first; real diagnostic transport only after validation. Mark stale or missing data explicitly; never show simulated data as live. Favor legible large numerals and conservative display refresh rates.

## Data sources (candidates, not verified)

| Metric | Candidate request | Caveat |
|---|---|---|
| Oil temperature | 015C | Availability unverified |
| Intake air temperature | 010F | Availability unverified |
| ECU module voltage | 0142 | Availability unverified |
| Adapter voltage | ATRV | Measures adapter supply, not necessarily battery terminals |
| Internal engine RPM | 010C | Candidate; compatibility with the target ECU is unverified |
| MAP | 010B | Optional |
| Engine load | 0104 | Optional |

[RoyalEnfieldObd](https://github.com/moca-owner-dev/RoyalEnfieldObd) is an older Interceptor example; compatibility with 2023 US-spec motorcycle is not established. Identify ECU manufacturer/part number, connector, wiring, protocol and actual supported requests first. Prior discussion noted conflicting CAN/K-line descriptions and possible Bosch/Continental variants. Avoid generic adapter purchase until verified. ESP32-S3 supports Wi-Fi and BLE, not Bluetooth Classic. Consider a verified wired interface or documented Wi-Fi/BLE transport. Use read-only diagnostic requests, no ECU writes or actuator commands.

## Validation

Compare reported voltage against a multimeter at the battery; distinguish adapter and ECU supply. Verify temperature units and plausibility. Log timestamps only with confirmed clock/storage support. Handle power loss safely and ensure no parasitic drain when parked. Validate direct sunlight readability before riding. Auxiliary display is not safety-critical.

## Phase 0 implementation boundaries

[System architecture](../docs/architecture.md), [requirements](../docs/requirements.md), [BLE proposal](../docs/protocol/navigation-ble.md), [verification](../docs/verification.md).

The phone is optional for telemetry; navigation requires a phone in the initial design. Candidate portable modules: domain samples and quality, telemetry provider, navigation decoder/state, state reducer, display adapter, bounded session logger and board HAL. The portable models are in `include/mfd/telemetry.hpp` and `include/mfd/navigation.hpp`. Host tests use deterministic fixtures and explicitly supplied monotonic time. GitHub Actions runs host validation. The Waveshare board image variants build with `firmware/build.sh <variant>` in a pinned container, each with a build manifest; see [firmware builds and manifests](docker/README.md).

Navigation provider remains undecided; see [research](../docs/research/navigation.md). The BLE state contract is provider-independent. Do not log proprietary map content or require a network connection for engine monitoring.

## Host implementation

See [simulator](../simulator/README.md) for strict C++17 compilation, portable telemetry tests, the desktop fixture and actual rendered snapshots. The simulator exercises the v1 navigation decoder with synthetic frames. The portable recorder uses RPM, an explicit ECU connectivity signal and a monotonic clock. Host file and memory storage adapters exercise recording and settings independently of navigation. See the [recording contract](../docs/protocol/ride-recording.md). The portable application reducer in `include/mfd/application.hpp` owns both live domains, publishes copies and schedules recording work. See the [runtime contract](../docs/runtime.md) and [Phase 1D evidence](../docs/verification-phase-1d.md). Physical BLE and hardware verification remain open.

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
for t in obd_test obd_decision_test obd_acquisition_test obd_dtc_test obd_parameters_test obd_mode09_test obd_view_test hmi_test hmi_navigator_test gen2_test; do
  g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/$t.cpp -o simulator/build/$t && simulator/build/$t
done
python3 -m unittest discover -s tools/ble -p "test_*.py"
python3 -m unittest discover -s tools/fonts -p "test_*.py"
```

## Gen2 display logic

Portable logic for the second-generation display (design record `docs/research/mfd-hmi-gen2.md`, not yet on main). No LVGL, fonts or palette rendering in the first two headers: they return enums and flags, never label text.

- `include/mfd/obd_view.hpp`: `ObdView`, the compact value-owned reduction of the OBD stores that `Application::publish()` puts in `ApplicationSnapshot::obd`: six parameter slots (load `0104`, throttle `0111`, manifold pressure `010B`, ignition advance `010E`, short- and long-term trim `0106` and `0107`) with value, unit, quality and acquisition time, and a trouble-code summary (status unknown, none or present; total; the first three entries tagged stored, pending or permanent; de-duplicated, ordered stored, pending, permanent).
- `Application` owns the parameter and trouble-code stores on the heap (about 14 KB, allocated by `enable_obd()` or by the first accepted OBD event) and accepts `ingest(const obd::ParameterEvent&, now)` and `ingest(const obd::DtcRead&, now)` under the same ECU link-generation rules as telemetry. `set_ecu()` starts and ends the stores' link. The snapshot never embeds the stores.
- `include/mfd/hmi.hpp`: battery colour class (owner limits 12.5 V to 15.0 V on the corrected reading, engine running only), oil colour class (provisional 60 C and 120 C edges, configurable, not validated limits), the ECU-stale definition, exception-slot precedence, codes display flags (`codes_known`, `pill_visible`) and the clock-driven theme (day 07:00 to 17:00 local, night otherwise and whenever the clock would show `--:--`).
- `include/mfd/hmi_navigator.hpp`: the mode cycle (Telemetry, Hybrid, Navigation, Codes while codes exist) on vertical swipes, the 10 s telemetry page rotation (Oil, Engine, Fuel and ignition) and its hold on Oil. The header comment states every rule.
- `include/mfd/gen2_text.hpp` and `include/mfd/gen2_format.hpp`: the face's placeholder wording in one table (with the characters of formatted values, from which `tools/fonts/gen2_fonts.py` derives each embedded font's glyph set), value formatting with the dash for an unavailable reading and no tilde on the battery, the code-row rule (three rows, or two and "AND N MORE") and the layout arithmetic that turns the record's line boxes into LVGL positions. The LVGL face that draws them is `waveshare/main/gen2_face.cpp` ([Gen2 face](waveshare/README.md#gen2-face)). `simulator/gen2_fixture.hpp` feeds the fixture images' second and third telemetry pages and the Codes mode through the real `Application` ingest; its values are fixture data, not readings.
- Tests: `test/obd_view_test.cpp`, `test/hmi_test.cpp`, `test/hmi_navigator_test.cpp`, `test/gen2_test.cpp` (formatting, glyph coverage of formatted text, layout arithmetic and the fixture) and `tools/fonts/test_gen2_fonts.py` (the checked-in fonts carry exactly the glyph sets of the label table). The C++ tests are built and run with the other host tests in `.github/workflows/host.yml`; the LVGL drawing itself has no host test.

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
