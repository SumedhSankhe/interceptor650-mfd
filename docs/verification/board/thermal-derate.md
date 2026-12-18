# Thermal brightness derate (V1)

Status: implemented, built, host-tested. Nothing has run on the board.

## Owner decisions (2026-12-16)

- **Input:** the ESP32-S3 die temperature that `board_health.cpp` already reads (`chip_temp_c`, driver range 20 to 100 C), sampled once a second and averaged over 5 s (`kAverageWindowS`). The same sensor handle is used; no second driver. A failed read empties the window.
- **Trip:** when the averaged temperature reaches 60 C, brightness drops in one step to 25 %.
- **Recovery, only while the temperature is falling:** the level earned is set by the table below. Between 42.5 and 35 C the level is held at 80 %. Below 35 C it is 100 %.

| Average at or below | Level |
|---|---|
| 57.5 C | 33 % |
| 55.0 C | 41 % |
| 52.5 C | 49 % |
| 50.0 C | 56 % |
| 47.5 C | 64 % |
| 45.0 C | 72 % |
| 42.5 C (held to 35.0 C inclusive) | 80 % |
| below 35.0 C | 100 % |

  Above 57.5 C and below 60 C the earned level is 25 %. The table is the single constant `kRecovery` (plus `kTripDecic`, `kFullBelowDecic`) in [`firmware/include/mfd/thermal_derate.hpp`](../../../firmware/include/mfd/thermal_derate.hpp).
- **Never decreases except at the trip:** if the temperature rises partway through recovery the level is held; only reaching 60 C drops it to 25 % again.
- **Boot:** start at 100 %; if the first averaged reading is at or above 60 C, trip at once. A first reading inside the recovery band leaves the level at 100 %.
- **Sensor unavailable:** keep the current level and log it once; do not blank or guess. Minimum brightness is 25 %; the panel is never blanked.
- **Scope:** `MFD_THERMAL_DERATE` (default OFF, needs `MFD_HEALTH_LOG`) is on in `live` only. It is not in `live-nav`.

## What was chosen where the decisions were silent

- Samples are taken every 1000 ms by their own task (`thermal`, priority 1) because the health line's 10 s interval is too coarse for a 5 s window. The health task and the thermal task share the sensor handle through a mutex.
- The average is of the samples held so far until the window is full (first reading at boot is one sample).
- A first valid reading is always logged once as `reason=boot`, whatever the level.
- A trip is a single register write. Recovery steps fade over 1.5 s (30 writes, 50 ms apart, linear in the register value). A new trip during a fade starts from the value actually shown.
- Percent to register is linear: 25 % is 0x40, 100 % is 0xFF (`register_for_percent`). Perceived brightness is not linear in the register; retune the table by eye.
- Only register 0x51 (write display brightness) is used. No HBM, ACL or 0x53 bits are assumed. The CO5300 variant of the panel takes the same command in its init list; this is not verified.
- Panel IO discipline: `mfd_panel_set_brightness` (`panel.c`) takes the LVGL mutex (100 ms bound, then retried on the next 50 ms tick) before `esp_lcd_panel_io_tx_param`. Every flush runs in the LVGL task under that mutex, and the rotation build waits for its last strip before it returns, so the write cannot overlap a queued colour transfer. The command word is the same QSPI form the `esp_lcd_sh8601` driver builds in its own `tx_param` (opcode 0x02, command in bits 15..8; checked against the driver source in the build tree).

## Log line

One line per level change, to the console and so to the SD ride log, in the `health` task's style:

~~~text
THERMAL level=<pct> temp_c=<C.t|-> reason=<trip|recover|boot|sensor_lost>
~~~

`temp_c` is the 5 s average of the die temperature, one decimal (`-` when there is none). `reason=boot` is written once, at the first valid reading. `reason=sensor_lost` is written once when the sensor stops reading (the level in the line is the level kept); there is no line when it returns. Example shape (invented values): `THERMAL level=41 temp_c=55.0 reason=recover`.

## Datasheet limits for reference (not measured here)

- ESP32-S3R8: recommended ambient up to 65 C, 85 C with PSRAM ECC. The die sensor reads above ambient.
- SH8601Z panel driver: -40 to +85 C operating.
- Other board parts: 85 C or better.

## Commands run and results

Host (in the pinned `espressif/idf:v5.5.6` image, g++ 13.3.0, run from the repository root):

~~~text
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/thermal_derate_test.cpp -o /tmp/t && /tmp/t
  -> thermal_derate_test: ok   (exit 0)
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/health_log_test.cpp -o /tmp/h && /tmp/h
  -> health_log_test: all passed   (exit 0)
~~~

The test covers: boot below, inside the band and above 60 C; steady climb to 60; trip then recovery through every step; a rise partway holds; re-trip; the exact boundaries 60.0, 57.5, 42.5, 35.0 (and 34.9, 57.6); the averaging window (drop-off, rounding, a lone spike); sensor loss (logged once, resume, never available at boot); level never below 25 or above 100; register mapping; fade endpoints; the log line.

Builds (`firmware/build.sh`, same container):

| Image | App size | Result |
|---|---|---|
| `live`, this branch | 2,556,032 B (0x270080), 81.3 % of the 3 MiB slot, 0x8FF80 B free | built |
| `live`, the commit before this change | 2,554,720 B | built |
| `live-nav`, this branch | 2,541,008 B | built (no `MFD_THERMAL_DERATE`; no earlier size taken) |

Delta for `live`: +1,312 B. The `board_health.cpp` sensor lock is compiled into every image that has `MFD_HEALTH_LOG`, including `live-nav`.

Other variants were not built.

## Stage 1 test plan

The plan below was prepared on the host. Its first run on the board is recorded in [Stage 1 first run](#stage-1-first-run-2026-12-16).

**Image.** `firmware/build.sh live-thermal-test` is `live` plus `-DMFD_THERMAL_TEST=ON` (needs `MFD_THERMAL_DERATE`). It is local only: not in `all`, not built by CI, never distributed. `live` and `live-nav` do not contain the hook. Slot: the owner decides when to flash. Per the board-slot rules it is an app-only flash to `ota_1`, never `ota_2` (reserved for rides).

**USB console commands** (only in that image; same console as `maint`, `tilt`, `pair`):

| Command | Effect |
|---|---|
| `thermal sim <C>` | Inject a simulated averaged die temperature, 0 to 120 with at most one decimal. It replaces the sensor input of the state machine and skips the 5 s average, so each step is deterministic. It takes effect at the next 1 s sample tick. Anything else is refused. |
| `thermal sim off` | Back to the real sensor, with a fresh averaging window. |
| `thermal status` | One line: `THERMAL status source=sim\|sensor temp_c=<C.t\|-> level=<pct> reg=0x<hex> fade=idle\|fading`. `reg` is the value the firmware last wrote to 0x51, not a readback. |

While simulating, each level-change line carries a trailing `src=sim`; the line in `live` is unchanged. A simulation expires after 10 minutes (`kSimExpiryS`) and logs `THERMAL sim=expired src=sensor`, so a forgotten simulation cannot leave the panel dim. `thermal sim <C>` and `thermal sim off` each log one line (`THERMAL sim=<C.t> expires_s=600`, `THERMAL sim=off src=sensor`).

**The sweep.** `tools/bench/thermal_sweep.py` (one process on the port, DTR and RTS low so the board is not reset; the port is found by the Espressif USB vendor ID, or `--port`) sends, with 3 s for the sample tick and fade to settle and then `thermal status`:

1. 30.0 (100 %), 59.9 (no change), 60.0 (trip to 25 %), 58.0 (still 25 %);
2. recovery 57.5 (33 %), 55.0 (41 %), 52.5 (49 %), 50.0 (56 %), 47.5 (64 %), 45.0 (72 %), 42.5 (80 %);
3. 40.0 and 35.0 hold 80 %; 34.9 gives 100 %;
4. 60.0 trips again; 50.0 recovers to 56 %; 59.9 holds 56 % (a rise does not lower it); 60.0 re-trips to 25 %;
5. `thermal sim off`.

For each step it prints PASS or FAIL and at the end a table. A step passes when the expected `THERMAL level=<pct> temp_c=<C.t> reason=<trip|recover> src=sim` line appears (or no level line for a hold) and `thermal status` shows `source=sim`, the level, `reg` equal to the linear mapping (25 % 0x40 ... 100 % 0xFF) and `fade=idle`. `--dry-run` runs the same expectations against a built-in simulated board without a port; `tools/bench/test_thermal_sweep.py` runs on the host and also checks that a board which lowers the level on a rise fails the sweep. The script assumes the board starts cool and the real sensor has not tripped; a real reading near 60 C during the sweep is not distinguished from the simulation except through `src=sim`.

**What the owner watches.** The panel brightness is checked by eye or by phone camera (fixed exposure, same framing, so steps can be compared). The firmware has no brightness readback and none is assumed; no register other than 0x51 is used. Watch for: one visible drop at 60.0 with no flicker or blanking; recovery steps that fade over about 1.5 s; the panel never going dark at 25 %; the steps being visibly ordered (the linear register mapping may make some steps hard to tell apart, which is what the retune is for); the face still redrawing normally during fades (no tearing or stalls); the log lines above in the ride log or the console.

**What to read in the log.** The `THERMAL` lines listed above, in order, each with `src=sim`; `thermal status` agreeing with the last line; no `sensor_lost` line; and, after the sweep, `thermal sim off` followed by normal `health` lines.

## Stage 1 first run (2026-12-16)

Run by an agent at the owner's request, on the owner's bench board over USB, with the owner watching the panel.

- **Image.** `live-thermal-test` built from `300c134` (`v0.2.0-13-g300c1342e77c`), 2,557,424 B, app SHA-256 `3d57c86d79f63efede789953390f2aa329223f7a7fb3864b6081728c157b6122`. Flashed app-only to `ota_1` at `0x800000` over USB; esptool verified the hash. `ota_1` held the earlier v2/`live-nav` image; it was read back first and is kept privately. `ota_2` and `nvs` were not written.
- **Boot selection.** The `live` console command does nothing in an image running from `ota_1`, so an `otadata` record (seq 8, state valid, sector at `0x311000`) selecting `ota_1` was written with esptool. The checksum rule used (`crc32` of the sequence number, initial value `0xFFFFFFFF`) was first checked against the two records already in the board's `otadata`. The board booted `ota_1` and printed `THERMAL level=100 temp_c=43.9 reason=boot` (die sensor, bench, open air).
- **Sweep.** `tools/bench/thermal_sweep.py --port COM3` ran once: 18 of 18 steps PASS against the `THERMAL` lines and the `thermal status` replies (trip at 60.0 C to 25 %; 57.5 C 33 %; 55.0 C 41 %; 52.5 C 49 %; 50.0 C 56 %; 47.5 C 64 %; 45.0 C 72 %; 42.5 C 80 %; 40.0 and 35.0 C hold 80 %; 34.9 C 100 %; re-trip; a rise to 59.9 C holding 56 %; 60.0 C 25 %).
- **Panel.** The owner watched the panel during the sweep and reports that it dimmed and then brightened again (owner observation; not measured, and no judgement of each step, of the fade, or of the percent-to-brightness mapping was given).
- **Board returned.** The original `otadata` was written back; a read-back matched the saved copy byte for byte; the board booted `ota_2` with no `THERMAL` lines, the phone bonded and encrypted, and the first 1 MiB of `ota_2` hashed the same before and after. The whole of `ota_2` was not hashed.
- **Not exercised in this run.** The 10 minute expiry of a simulation, the real sensor's behaviour while a simulation is active, and the step when a simulation ends. Private copies of the logs, backups and the sweep output are outside the repository.

## Commands for the stage 1 hook

~~~text
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/thermal_derate_test.cpp (IDF container)
  -> thermal_derate_test: ok   (includes parse_sim_temp)
python3 -m unittest discover -s tools/bench -p "test_*.py"
  -> Ran 6 tests ... OK
~~~

`firmware/build.sh live-thermal-test`, `live` and `live-nav`, all built (same container), at the head of the stage 1 commits:

| Image | App size | Note |
|---|---|---|
| `live-thermal-test` | 2,557,424 B | +1,392 B over `live` |
| `live` | 2,556,032 B | the same size as before the hook (2,556,032 B): the hook is compiled out |
| `live-nav` | 2,541,008 B | the same size as before the hook |

`python3 -m unittest discover -s firmware -p "test_*.py"` (build and release tool tests): 45 tests OK. Equal sizes do not prove identical binaries (the images carry a commit-dependent version string); the hook code sits behind `MFD_THERMAL_TEST`.

## Stage 2 test plan

Nothing in this section has been run on a board.

**Builds (all built, same container).** `live-thermal-stage2` 2,558,288 B (+864 B over `live-thermal-test`); `live-thermal-test` 2,557,424 B, `live` 2,556,032 B and `live-nav` 2,541,008 B, each the same size as before stage 2. Equal sizes do not prove identical binaries (the images carry a commit-dependent version string); the stage 2 code sits behind `MFD_THERMAL_TEST_STAGE2`, and the table-as-data change compiles to the same production behaviour (tested).

**What it shows.** The derate on a real, rising and then falling die temperature: the sensor, the 5 s averaging, the trip, the recovery steps and the hold, with the real fade, none of it injected. It does this without reaching 60 C by using a compressed, test-only table.

**Image.** `firmware/build.sh live-thermal-stage2` is `live-thermal-test` plus `-DMFD_THERMAL_TEST_STAGE2=ON` (needs `MFD_THERMAL_TEST`). Local only: not in `all`, not built by CI, never distributed. Slot: app-only to `ota_1`, never `ota_2` (reserved for rides). `live`, `live-nav` and `live-thermal-test` do not contain it.

**The compressed table (test only; the production table is unchanged and the state machine takes the table as data, `kStage2` against `kProduction`).** Trip at 48.0 C to 25 %. Falling: 47.0 C 33 %, 46.0 C 41 %, 45.0 C 49 %, 44.0 C 56 %, 43.0 C 64 %, 42.0 C 72 %, 41.0 C 80 %; hold 80 % down to 38.0 C inclusive; below 38.0 C 100 %. The rules are the production ones: only a return to 48.0 drops the level, a rise holds it, 5 s averaging, 1 s sampling. Host tests cover this table (boundaries 48.0, 47.0, 41.0, 38.0 and 37.9).

**Sensor accuracy.** The ESP-IDF documentation gives the die temperature sensor about +-2 C in the configured 20 to 100 C range. The 1 C steps are finer than that, so this test shows the behaviour against the sensor's own reading, not the true temperature, and two boards or two runs can step at different true temperatures.

**Console commands (this image only), added to the stage 1 commands:**

| Command | Effect |
|---|---|
| `thermal stress on [minutes]` | Starts one busy-loop task per core (CPU only; no radio load, no GPIO, no heater). Default 10 minutes, 1 to 20 accepted. Refused if already running. |
| `thermal stress off` | Stops it. |
| `thermal status` | As in stage 1, plus ` table=stage2 stress=on\|off`. |

The tasks run at priority 1 (above idle, equal to the other housekeeping tasks) and each spins 100 ms and then sleeps one tick, so each core's idle task runs at least every 100 ms and the task watchdog stays fed; LVGL (priority 2), the Bluetooth host and the console preempt them. The stress stops itself when the averaged die temperature reaches 58.0 C or at its time limit, with one line `THERMAL stress stopped reason=limit|temp|off` (also logged `THERMAL stress started minutes=<n> stop_temp_c=58.0`).

**The run.** `tools/bench/thermal_warmup.py` (single process on the port, DTR and RTS low, never resets the board; sends only `thermal stress on N`, `thermal stress off` and `thermal status`; anything else is refused before it reaches the port). It writes a CSV row every 5 s (elapsed s, die C, level, register, stress), starts the stress, and keeps it until the level has tripped and 20 s have passed, or the die reaches 58.0 C, or the stress limit; then stops it and keeps recording until the die is at or below 38.0 C, or has settled back within 0.5 C of its first reading for 2 minutes, or the total limit (default 40 minutes). It always ends with `thermal stress off`, also on Ctrl-C or an error. It prints a summary (idle start temperature, time to the first level change, trip time and temperature, each recovery step with temperature and time, maximum and lowest die temperature) and PASS or FAIL for: a trip at about 48.0 (the averaged value logged at the trip is at least 48.0 and the previous sample is below it); the level never rising while the temperature rose (0.3 C tolerance between samples); recovery steps in order on a falling temperature; recovery to at least 80 %. `--dry-run` runs the same checks against a built-in thermal model board; it is not run against a port here.

**Expect, and what the owner watches.**
- The recovery to 80 % needs the die at or below 41.0 C, and 100 % needs below 38.0 C. The bench idle die temperature was about 41 to 44 C (bench logs: mean 41.6 C), so the 80 % step and the 100 % step may never be reached on this bench; the run then ends when the die has settled at idle, and the "recovered to at least 80 %" check reports FAIL with the highest level reached. That is a result about the compressed table and the room, not necessarily a firmware fault; a cooler start (a few minutes with the board unpowered, then boot) may reach it.
- Whether 48.0 C is reached under the two-core load is unknown (bench logs: maximum 53.9 C with heavy load). If the die never reaches 48.0 C the trip check fails as inconclusive.
- By eye or phone camera: one drop at the trip, the steps brightening on the way down in the order above, no blanking, and the face still redrawing during the load. The firmware has no brightness readback; `reg` is the value last written to 0x51.
- The log (the console or the ride log): `THERMAL level=<pct> temp_c=<C.t> reason=trip|recover` lines without `src=sim`, and `THERMAL stress ...` lines.

## Stage 2 first run (2026-12-16)

Run by an agent at the owner's request, on the owner's bench board (open air, on USB, no housing), over USB.

- **Image.** `live-thermal-stage2` from `049da23` (`v0.2.0-16-g049da23de63b`), 2,558,288 B, app SHA-256 `b085b9c5638c2d6a757f46bf419e2f5739eff46049c252718e8629ca9de161f3`, flashed app-only to `ota_1` at `0x800000` (hash verified) and selected with the same `otadata` record as stage 1. The previous `ota_1` content (the stage 1 image) was read back first and kept privately.
- **Run.** `tools/bench/thermal_warmup.py --port COM3 --stress-minutes 15 --limit 40`, one run: idle start 43.9 C; stress on at t=10 s; first level change 210 s after stress on; trip at t=220 s with an averaged 48.1 C (previous sample 47.9 C) to 25 %; stress off at t=242 s (trip plus the 20 s hold); maximum die 48.5 C. Recovery on the falling die, by averaged temperature: 46.9 C 33 %, 45.9 C 41 %, 44.7 C 49 %, 43.9 C 56 %, 42.9 C 64 %, 41.9 C 72 %, 40.9 C 80 % (t=394 s). The die then sat at its idle 41.1 C, so 80 % held and the 100 % step (below 38.0 C) was not reached; the run ended on the settled-at-idle rule. Lowest die 40.9 C. The script's four checks all PASS (trip at 48.0 or above with the previous sample below; level never rose while temperature rose; seven recovery steps in order; recovered to at least 80 %).
- **What it shows.** On a real rising and falling die temperature the compressed table behaved as specified: one drop to 25 % at the trip, climbing back only while the temperature fell. Two cores of busy-loop load raised the die about 4.6 C in 242 s on this bench (43.9 C to 48.5 C), against the production trip at 60 C.
- **Panel.** Brightness was not read back (no readback exists). No owner observation of this run is recorded here.
- **Board returned.** The original `otadata` was written back (read-back byte-identical to the saved copy); the board booted `ota_2` with no `THERMAL` lines and the phone bonded and encrypted; the first 1 MiB of `ota_2` hashed the same as before stage 1. The whole of `ota_2` was not hashed. Logs, CSV and backups are outside the repository.
- **Not exercised.** The 100 % step of the stage 2 table, a rise partway through a real recovery, the 58.0 C stress stop, the 20 minute stress limit, any effect of the load on rendering, the Bluetooth links or the SD log, and the production table on a real temperature (60 C was not reached).

## Not verified

- Only the stage 1 injected sweep has run on a board (see [Stage 1 first run](#stage-1-first-run-2026-12-16)); the real derate on a rising real temperature has not.
- No on-bike data: the die temperature in a ride, and how often 60 C is reached, are unknown.
- The offset between die temperature and housing air is unknown.
- The percent-to-brightness mapping has not been judged step by step by eye; the owner saw only that the panel dimmed and brightened.
- Sunlight readability at 25 % is not checked.
- The 0x51 write while LVGL flushes was reasoned from the driver and `panel.c` code, not exercised; the effect of a lock wait on rendering is not measured.
- That the temperature sensor driver call is safe from two tasks without the added mutex was not checked; the mutex makes it moot.
- The CO5300 init path was not examined beyond reading `panel.c`.
- Stage 1 specifically: the 10 minute expiry was not run on the board. The console commands and the sweep script ran once against a real port (18 of 18 PASS).
- Brightness is not read back by any tool here: it is judged by eye or phone camera. `reg` in `thermal status` is what the firmware wrote.
- How the real sensor behaves while a simulation is active (it is not read) and the step when a simulation ends are unexercised.
- Stage 2 specifically: it ran once on the bench (see [Stage 2 first run](#stage-2-first-run-2026-12-16)). Still unknown: whether the load disturbs rendering, the Bluetooth links or the SD log; the watchdog margin of the stress tasks (reasoned, not measured); whether the die cools below 38.0 C in this room (it settled at 41.1 C); the production table on a real temperature.
- Die sensor accuracy is about +-2 C (IDF documentation); the stage 2 steps are 1 C.
