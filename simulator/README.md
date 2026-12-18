# Host MFD simulator

A 466 × 466 circular SVG display, driven by the same portable C++17 telemetry, navigation and runtime headers the board firmware uses. Its renderer is the Phase 1 baseline face, not the display the board draws today: the current third-generation face is drawn by the firmware, and its browser renders and ride replays are in the [gen3 design record](../docs/research/mfd-hmi-gen3.md) and on the [project site](https://sumedhsankhe.github.io/interceptor650-mfd/). The Python standard library and compiled fixture run entirely on loopback. Synthetic v1 packets and explicit link events exercise the same decoder and freshness checks covered by the host tests.

## Preview

| Telemetry | Hybrid | Degraded |
|---|---|---|
| ![Telemetry fixture](screenshots/telemetry.svg) | ![Hybrid fixture](screenshots/hybrid.svg) | ![Stale and disconnected fixture](screenshots/degraded.svg) |

These are actual renderer outputs, not artist mockups or physical display photographs. They are checked against generated SVG in the test suite.

## Build and run

From the repository root on Linux, or Windows using WSL with a C++17 compiler and Python 3 installed (WSL/macOS not tested here):

```sh
mkdir -p simulator/build
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/telemetry_test.cpp -o simulator/build/telemetry_test
./simulator/build/telemetry_test
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/navigation_test.cpp -o simulator/build/navigation_test
./simulator/build/navigation_test
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/recording_test.cpp -o simulator/build/recording_test
./simulator/build/recording_test
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/application_test.cpp -o simulator/build/application_test
./simulator/build/application_test
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include simulator/fixture.cpp -o simulator/build/fixture
python3 simulator/test_render.py
python3 simulator/server.py
```

Open http://127.0.0.1:8765 in a desktop browser. Select a display mode and independent telemetry and navigation fixtures. Choose a maneuver, distance in meters and optional roundabout exit. Distance and temperature display units are independent. Set elapsed time to 3000 ms to expire active guidance. The navigation session control replays either a reconnect awaiting a packet or a reconnect with a fresh packet. The desktop ride diagnostics panel replays ignition, engine, storage and recovery scenarios against the C++ recorder. Select Integrated ride timeline and choose a replay step or use Next replay step. The display and diagnostics consume the same runtime snapshot. Fixture controls remain available for individual regressions. Each request deterministically replays synthetic data in memory. The server is loopback-only. Stop with Ctrl-C.

## Browser tests

Build the fixture using the commands above, or use the native Windows build
in the [Phase 1D verification record](../docs/verification/phases/phase-1d.md). From the
repository root with Node.js and npm installed:

```sh
cd simulator
npm ci
npx playwright install chromium
npm test
```

The test launcher starts the loopback simulator on an available port, passes it
to Playwright and stops the server when the browser suite exits. Chromium
uses the same controls as a desktop user. Set `SIMULATOR_PYTHON` to a Python executable
if needed, or `SIMULATOR_TEST_PORT` to use another port. To test an already
running local instance, set `SIMULATOR_USE_RUNNING_SERVER=1` and match its
`server.py --port` value with `SIMULATOR_TEST_PORT` (default 18765 for an external server).

Set `SIMULATOR_SCREENSHOTS` to a directory to regenerate the PNG evidence. See the [Phase 1D captures](screenshots/phase-1d/) for integrated replay, backpressure and recovery.
The [Phase 1B captures](screenshots/phase-1b/) and the [verification record](../docs/verification/phases/phase-1b.md)
show the tested states and visual observations. The original [V02 capture set](screenshots/browser/) is retained as historical evidence. The browser
dependencies are only required to develop or run this test suite.

## Rider clock study

`fixture.cpp` accepts four optional trailing values that inject a simulated RTC
reading through the same snapshot path as the firmware: UTC seconds or `none`,
quality (0 unknown, 1 unverified, 2 trusted), hour format (0 24-hour, 1 12-hour)
and a zone preset index (`render.CLOCK_ZONES`). The snapshot JSON then carries a
`rider_clock` projection. In the design gallery, `designs.json?clock=production`
or `clock=diagnostic` adds the candidate top-center clock; `time`, `quality`,
`hour` and `zone` select the reading. Without `clock` the faces are unchanged.

```sh
cd simulator
node design_gallery/clock_study.js
```

The study checks circular clipping and overlaps for three faces, three modes, both
variants and five time states. Set `CLOCK_SCREENSHOTS` to a directory to write
contact sheets; the [current set](design_gallery/screenshots/clock/) is a
candidate for owner review. See the [RTC record](../docs/verification/board/rtc.md).

## Architecture

- `firmware/include/mfd/telemetry.hpp`: portable data model, source/quality validation, monotonic freshness and unit conversion.
- `firmware/test/telemetry_test.cpp`: deterministic assertion checks.
- `firmware/include/mfd/navigation.hpp`: v1 packet validation, session ordering and monotonic freshness.
- `firmware/test/navigation_test.cpp`: protocol vectors, lifecycle assertions and seeded malformed inputs.
- `firmware/include/mfd/engine.hpp`, `recording.hpp`, `record_format.hpp` and `settings.hpp`: portable state, lifecycle, format and settings.
- `firmware/host/`: filesystem and deterministic in-memory adapters.
- `firmware/include/mfd/application.hpp`: single-owner reducer, snapshot mailbox and recording FIFO.
- `firmware/include/mfd/clock.hpp` and `firmware/test/clock_test.cpp`: UTC civil time, zone rules, rider clock text and PCF85063A decoding.
- `firmware/include/mfd/cts.hpp` and `firmware/test/cts_test.cpp`: Bluetooth Current Time Service decoding, local-to-UTC conversion and the trust decision for phone time.
- `fixture.cpp` and `runtime_fixture.hpp`: deterministic runtime replay and snapshot projection.
- `gen2_fixture.hpp`: fixture OBD parameters and trouble codes, fed through the real `Application` ingest; the board's mock images use it too.
- `obd_replay.cpp`: replays an adapter capture through the portable OBD parser and runtime; see "OBD replay" in the [firmware README](../firmware/README.md#obd-replay).
- `design_gallery/`: the comparative face study (Cool minimalist, Warm minimalist, Instrument-inspired) and the rider clock study.
- `render.py`: SVG viewport; navigation fixture and telemetry are independently selectable.
- `server.py` and `index.html`: desktop-only HTTP bridge and controls.
- `test_render.py`: 168 mode/fixture/unit combinations, invalid selectors and snapshot consistency.
- `screenshots/`: reproducible 466 × 466 SVG outputs.

## Earlier Linux validation

Local Linux: GCC 14.2.0, Python 3.13.5. Strict C++17 compilation and assertion executable passed; Python renderer suite passed all three test methods, including 96 combinations; local HTTP responses checked against renderer for all 96 combinations, Fahrenheit display and invalid-selector HTTP 400. Three SVG snapshots captured and rasterized to PNG for inspection. The browser environment blocked navigation, so interactive browser controls were not end-to-end tested; verify locally. No embedded build, real sensors, Bluetooth, GPS, or environmental tests run. No temperature or voltage alarm thresholds defined. V02 is partially addressed, not a hardware validation pass.

## Relation to the board firmware

The LVGL port this simulator prepared for exists: see the [board target README](../firmware/waveshare/README.md). The simulator remains the place to exercise the portable runtime, recording and navigation logic without hardware. The OBD, pod-navigation and gen3 display logic have host tests but no simulator view; the [firmware README](../firmware/README.md) lists them. A desktop viewport is not proof of readability on the 1.43-inch panel.
