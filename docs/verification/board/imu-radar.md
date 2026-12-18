# IMU radar (friction circle): host verification

Recorded 2026-12-13 (Pacific) for the owner-approved radar mode. **Host tests, host renders and firmware builds only: the board was not flashed, connected to or opened, and nothing here is a measurement of the sensor or of a bike.** Every ride log that exists was recorded with the board in a jacket pocket, not mounted. Design: [ADR-023](../../adr/README.md#adr-023--imu-radar-lean-from-sensor-fusion-the-axis-chain-and-a-tilt-calibration) and the [gen3 record](../../research/mfd-hmi-gen3.md#imu-radar-owner-decisions-2026-12-13). Renders: [`research/mfd-hmi-gen3/imu-radar-2026-12-13/`](../../research/mfd-hmi-gen3/imu-radar-2026-12-13/README.md).

## Owner decisions and where they are implemented

| Decision (2026-12-13) | Implementation |
|---|---|
| 1. One screen, a friction circle: lean horizontal, acceleration up and braking down, no speed or GPS | `gen3_face.cpp` (radar scene); `mfd/radar_state.hpp` (`Config`: ranges, rings, threshold) |
| 2. Lean from sensor fusion; longitudinal g with pitch's gravity removed | `mfd/radar_fusion.hpp` (`Fusion`) |
| 3. Rings, live dot, 2 to 3 s trail, peak envelope, four peak numbers at the axis ends, no axis labels or centre readout, clock on top (hidden on this screen from 2026-12-14), alert colour past a threshold, night and day palettes, Liberation fonts | `gen3_face.cpp`: static rings, two overlay objects (envelope; trail and dot), four labels at 28 px; `Radar` keeps 25 trail points (2.5 s) and 36 envelope bins |
| 4. A mode next to Speed and RPM; route switch treats it like Telemetry and Speed and RPM | `gen3_navigator.hpp` (`Mode::Radar`, `mode_count` 6): **the sideways page of Speed and RPM** (Left or Right toggles; the vertical cycle skips it and a vertical swipe from Radar goes where one from Speed and RPM would), the owner's correction of 2026-12-13 to the first version, which put it in the vertical cycle; `gen3_route.hpp` comment; tests below |
| 5. Peaks reset per ride (engine off 45 s, link speed's constant); per boot with no RPM | `RideTracker`; `link::engine_off_hold_ms` now shared by `link::Config` and the radar |
| 6. Axis chain, tilt calibration as a function and a stored value, console command by default | `mfd/radar_axes.hpp`; NVS blob `radar/tilt`; `tilt` console command (`imu_task.cpp`, `cts_bench.c`) |
| 7. Read-only; sampling rate, `.IMU` log and I2C path unchanged | the sampler feeds the radar the samples it already reads; the `EspBus` code and the log writer are untouched |

## Axis chain (sensor to bike)

| Step | Status |
|---|---|
| Sensor +Z points out of the back of the board (screen up reads az about -1.02 g) | **Measured** (six-position run, [verification/board/imu.md](imu.md)) |
| +X toward the USB port (6 o'clock in the bench pose), +Y toward 9 o'clock; right-handed with +Z out of the back | **Inferred** from the order the owner used (12, 3, 6, 9 o'clock at the top gave X-, Y-, X+, Y+); the log has no marks. Tested for consistency with that order, not against the board |
| Rotation by `MFD_DISPLAY_ROTATION_DEG` (the port at 4 o'clock is 60 degrees anticlockwise of 6 o'clock; the picture turns clockwise by the same angle) | **Derived**: sensor to housing `forward = z`, `left = -x sin t + y cos t`, `up = -x cos t - y sin t`; the same constant, `display_rotation::rotation_deg` (no second copy); tested at 0, 30, 60, 90 and 135 degrees (determinant +1, the port at 4 o'clock at 60) |
| Housing frame x forward, y left, z up | **Chosen** (right-handed, so angular rate maps like acceleration) |
| Tilt calibration | **Computed**: 8 still seconds, pitch about y then roll about x, gravity onto +z |

## Host tests (real output)

Suites per `.github/workflows/host.yml`, run in the firmware build image (g++ with `-std=c++17 -Wall -Wextra -Werror -pedantic`), plus the Python steps; all passed (`rc=0`), including the changed `gen3_test`, `gen3_independent_test`, `gen3_route_test` (the cycle and the route switch with the Radar mode) and the new `radar_test` (`radar_test ok`). The font suite (`tools/fonts`, 36 tests) passes with the regenerated `gen3_l28.c`: one glyph added (U+00B0), nothing else changed.

`radar_test` output (every stream is synthetic, from `firmware/test/radar_sim.hpp`: a rigid body with a coordinated turn, the gyro bias measured on 2026-12-06, noise sigma 0.001 g and 0.08 dps, 110.8 sets/s):

```
  steady lean +30: truth 30.1 est 30.0 worst error 0.02 deg; lateral g: raw sensor 0.002, estimated -0.501 (truth -0.501); |long| 0.001 g
  steady lean -30: truth -30.1 est -30.0 worst error 0.05 deg; lateral g: raw sensor 0.002, estimated 0.500 (truth 0.501); |long| 0.002 g
  steady lean +45: truth 45.1 est 45.1 worst error 0.03 deg; lateral g: raw sensor 0.002, estimated -0.708 (truth -0.708); |long| 0.001 g
  steady lean +15: truth 15.0 est 15.0 worst error 0.03 deg; lateral g: raw sensor 0.002, estimated -0.259 (truth -0.259); |long| 0.001 g
  no bias learned, 6 s corner at 30: worst error 1.35 deg
  braking 0.7 g with 3 deg dive: long_g -0.699 (truth -0.700), pitch truth -3.1 est -3.0, worst lean 0.01
  acceleration 0.4 g: long_g 0.400 lean -0.01
  vibration 0.15 g at 37 Hz: worst |long| 0.028 g, |lean| 0.45 deg, still=0
  chain rotation 0: lean 30.1 long 0.000 peaks R 30.1 L 0.0
  chain rotation 60: lean 30.1 long 0.000 peaks R 30.1 L 0.0
  peaks: accel 0.40 brake 0.60 left 30.1 right 30.1
  after restart: lean 0.01 long 0.000 peaks accel 0.00 brake 0.00 L 0.0 R 4.1
  RadarView is 216 bytes
radar_test ok
```

What the tests cover: the axis rotation at 0 and 60 degrees and the six-position order; the tilt calibration (function, calibrator with still and shaken stretches, storage blob round trip and rejects); steady lean left and right at 15, 30 and 45 degrees; braking with a pitch dive; acceleration; engine vibration; a gap in the samples and wild input; the whole chain from raw counts at 0 and 60 degrees, and a wrong rotation reading a wrong lean; the ride rule to the millisecond (44.999 s against 45 s) and that its number is link speed's; peaks across a ride, a parked knock that adds nothing, a new ride clearing them, the first engine start clearing pre-start motion; per-boot reset with no RPM; the trail length, the envelope bins and the published view states; the seqlock under a writer thread.

Limits shown by the numbers above: with the bias learned at rest the lean error is under 0.1 degree over a 6 to 8 s corner; with no still period (bias unknown, about 0.7 dps) it grows to 1.35 degrees over 6 s, and would keep growing in a longer corner. The accelerometer weight is near zero in corners and braking, so a long corner is the gyro's alone. The bias is learned only while the detector sees the bike still; engine vibration on a mounted board may prevent that (placeholder thresholds), so the `tilt cal` second also seeds the bias.

## Real log replay (robustness only)

`simulator/radar_replay.cpp` pushes a decoded `.IMU` log through the same code (`tools/imu/decode_imu_log.py --csv`, timed at 110.8 Hz). `LOG00061.IMU` of 2026-12-08 (61.2 min, 406,850 samples, board in a jacket pocket): no non-finite output; the lean ranged over -107.6 to +71.7 degrees and the longitudinal g over -0.298 to +0.045 g, because the pocket's orientation is arbitrary and the filter has no calibration for it. This says the code stays finite on a real stream and nothing about lean on a bike. The log stays private.

## Cost (host, indicative only)

Wall time on x86 under Docker (`-O1`), from `render-log.txt` (`RADAR_COST`): a full draw of the radar scene 0.23 to 0.46 ms, one 100 ms tick (a partial update) 0.03 to 0.15 ms, flushing 0.6 to 4.6 % of the screen (1,225 to 9,963 pixels; the envelope's own growth can touch more). These are not board times: the ESP32-S3's LVGL draw, the PSRAM frame and the rotation path ([ADR-021](../../adr/README.md#adr-021--display-rotation-for-the-tilted-mounting-one-combined-rotation-in-the-flush-path)) decide the panel's cost, and the panel's 47 ms full refresh is the floor of the SPI transfer; the tick's changed area goes through the same dirty-tile rotation. **Frame rate concern:** the face renders once a second, so the dot and trail run on a separate 100 ms LVGL timer (10 fps) that is active only while the mode shows; a 60 degree rotation turns a small area into more dirty tiles than its pixel count. Whether 10 fps looks smooth and whether the tick starves the other tasks is not measured.

## Memory and size (trimmed, owner request 2026-12-13)

Clean builds (`firmware/build.sh`, `dirty: false`, source of the last commit of the branch) against clean builds of `main` at `e5e0d55` made the same way. Slot 3 MiB = 3,145,728 B. Sections from `size -A` on the ELF.

| | `live` main | `live` now | change | `live-alerts` main | `live-alerts` now | change |
|---|---|---|---|---|---|---|
| App .bin | 2,452,496 | 2,476,096 | +23,600 | 2,523,456 | 2,539,168 | +15,712 |
| Spare in the slot | 693,232 | 669,632 | -23,600 | 622,272 | 606,560 | -15,712 |
| `.flash.text` | 1,014,248 | 1,027,520 | +13,272 | 1,032,664 | 1,046,772 | +14,108 |
| `.flash.rodata` | 1,289,020 | 1,298,540 | +9,520 | 1,337,248 | 1,338,032 | +784 |
| `.iram0.text` | 126,515 | 126,699 | +184 | 130,615 | 130,799 | +184 |
| `.dram0.data` | 21,280 | 21,904 | +624 | 21,504 | 22,128 | +624 |
| `.dram0.bss` | 42,256 | 42,296 | +40 | 44,280 | 44,312 | +32 |

Static internal RAM (data + bss + IRAM text): **+848 B in `live`, +840 B in `live-alerts`**, plus the imu task's stack raised from 4,096 to 4,608 B (+512 B). About 1.3 KB of internal RAM in all, not zero. The data is the face's `radar_scene` (about 440 B: its object pointers, the last drawn view and six strings) and `radar_view` (192 B), which sit on the LVGL task's 1 s and 100 ms path and are compared every tick, so they stay internal; the imu task's flags and two 7-byte mailboxes are in `.bss`. The 184 B of IRAM text was not investigated. The stack's real use is unmeasured: the first boot's 60 s status line prints `stack_hwm_bytes`, and if the margin is large the 512 B can be given back. **PSRAM:** one block of about 0.65 KB (`Radar`, its seqlock and the view scratch), allocated by `imu_start()`. Boot-time internal-heap figures need the board and are not available on the host. The IMU sampling rate (110.8 sets/s), the `.IMU` record and the I2C code are unchanged: no bus traffic is added.

What was trimmed (first version against now: `live` +28,704 B to +23,600 B, `live-alerts` +20,368 B to +15,712 B):
- no `acosf` and no `asinf`: the accelerometer gate uses the cosine of the angle, and pitch is not an output (nothing draws it);
- no `sinf` or `cosf`: the filter's rotation step is a series (steps of at most 0.25 rad, error under 1e-6), the mounting angle and the tilt calibration compute their sine and cosine once, in double, which the image already links, and the envelope's 36 bin directions come from a nine-value table by symmetry (the draw does no trigonometry, which was also double-precision trig per bin in the first version);
- the trail holds 25 points, not 32, and the published view is 192 B, not 216 B (a `static_assert` ties the capacity to the configured trail time);
- fonts: only the 28 px size is used, which already existed (printable ASCII, compressed); the one added glyph is U+00B0 (the lean peaks' degree sign); the status line uses the 22 px font that the maintenance screen already has; no new size and no new widget (plain objects for the rings, labels, the `line` helper for the two axes and two objects with draw callbacks; nothing outside what gen3 already uses, no theme);
- no lookup table beyond the nine-value one; no allocation in the filter, tracker or trail (fixed arrays, `float` only);
- the radar and its view are in PSRAM (the sampler's hot path touches them at 110.8 Hz, which PSRAM handles; the IMU ring buffers already live there);
- platform settings (`sdkconfig`) untouched.
The split of the remaining flash growth (the radar code and `expf`, `atan2f` and their helpers, the face scene, the sampler glue and the `tilt` command with its NVS calls) was not analysed further.

## First look on the board (2026-12-14 UTC, reported by the session that flashed it)

Recorded from a message of the session that owned the board, and a photo the owner shared; this session had no board access and did not check these figures. Image: this PR's `live-alerts` built from `34737b1` (`dirty: false`; firmware identical to the PR head at the time), app 2,539,168 B, SHA-256 `a799bc4c…29d3`, written to **ota_2 only** (write hash verified, digest matched; otadata, nvs, factory, ota_0 and ota_1 untouched). Boot log: `MAINT boot=normal slot=ota_2 crash=0`, `first_dashboard_ms=6398`, no error lines; `imu: radar tilt not stored (ESP_ERR_NVS_NOT_FOUND): uncalibrated` (so the NVS read at boot works and finds nothing); at 66 s `imu: status state=ok samples=6642 errors=0 stack_hwm_bytes=1460` (the imu task's stack: 1,460 B free of 4,608 B, so the extra 512 B is kept; about 950 B would have been left without it); health `int_free=107,023`, `int_min=56,924`.

The photo (board on a desk, day palette, unmounted) shows the radar mode drawing: rings, dot, trail, envelope, the four peak numbers in the alert colour and `UNCALIBRATED`. The lean peaks of 173 and 178 degrees and the 0.90 g and 0.61 g peaks are the board being handled, not a bike: flat on a desk the housing's up axis is out of the screen, so lean reads about 90 degrees, and flipping it wraps through 180. The long chords in the trail and envelope are the dot jumping across the ring when lean wraps. Not yet checked on the board: the direction of each axis (the inferred X and Y), the swipe from Speed and RPM, the `tilt` command, the tick's smoothness.

## Layout on the panel (2026-12-14, owner)

The `live` image built from `3b6a520` (PR #206: no clock on the radar screen, rings 170 px and centred, left and right numbers turned a quarter turn through two canvases, no `UNCALIBRATED` text) was written to **ota_2 only** from this session at the owner's request: app 2,541,264 B, SHA-256 `12ef7575…767f13`, `write-flash` "Hash of data verified", `verify-flash` "digest matched"; otadata `6bcdd11f…` before and after; nvs, factory, ota_0, ota_1 and the coredump area not written. **Owner, after looking at the panel: "looks good".** That covers the look of the enlarged layout, including the turned side numbers (so the canvas rotation draws on the panel and the two columns read acceptably). It does not cover the dot's smoothness at 100 ms, the axis directions, the calibration or lean on a bike, which stay in the list below. No boot log or console was read in this session.

## Calibrating from the maintenance page, and the calibration log (2026-12-14; built, not yet run on the board)

The console needs a laptop on the USB port, which a closed housing may not allow. The Wi-Fi maintenance page now has a **Tilt calibration** section: **Calibrate tilt** and **Forget calibration** buttons and a line saying what is stored. It is the same calibration as `tilt cal`: **8 still seconds** (888 samples; owner 2026-12-14, 5 to 10 s, so that engine off and engine on can be compared), pitch and roll stored in NVS key `radar/tilt`, done through `imu_tilt_page_calibrate()` in `imu_task.cpp`.

1. Bike **upright and still** (centre stand or held vertical, not on the side stand). Enter maintenance as usual ([HANDOFF](../../HANDOFF.md#wi-fi-maintenance-handoff-116): with the adapter linked, speed 0, throttle at or below 16.5 %, hold 3 s; or `maint` on the console). Join `MFD-MAINT` from the phone and open `http://192.168.4.1`.
2. Under **Tilt calibration** the line says `not calibrated` or `stored: pitch .. deg, roll .. deg`. Press **Calibrate tilt** and keep the bike still until the answer (about 8 to 10 s). It shows JSON: `result` (`ok`, `rejected`, `timeout` or `unavailable`), `pitch_deg`, `roll_deg`, `stored`, `logged`, `samples`, `mag_g` (about 1.0 when still), `acc_spread_g` and `gyr_spread_dps` (raw largest minus smallest, so vibration shows in it). It is rejected when the **one-second block means** move by more than 0.02 g or 2 dps (the bike moved: engine vibration averages out inside a second and does not reject), or when gravity is more than 30 degrees from upright.
3. The calibration is stored at once and is used from the next normal boot (the radar there reads it at start-up). Maintenance ends by itself after 180 s without page activity, or press **Restart into normal operation**.

**The maintenance boot runs the sampler for this alone** (`imu_start_maintenance()`: the sensor and the radar, no raw writer task and no `.IMU` file, because the card belongs to the page there). Its extra internal RAM (a 4.6 KB task stack) in a boot that already runs Wi-Fi and the HTTP server is unmeasured: read `internal_min` on the page's status table before and after.

**The calibration log.** Every calibration attempt, from the page or the console, good or not, appends one line to `LOGTILT.TXT` in `/LOGS` on the card, and prints the same line on the console (in a normal boot that puts it in the ride log too). The name fits the page's log list, so it appears under **Ride logs** and downloads like a ride log ([log-download.md](../../log-download.md)); the page's **Clear all logs** deletes it with the rest, so download it first. One line, `key=value` fields:

```
TILTCAL uptime_ms=.. app=<version> src=page|console result=ok|rejected|timeout|unavailable n=888 rot_deg=60 pitch_deg=.. roll_deg=.. stored=0|1 err=0 mag_g=..
  acc_sensor_g=x,y,z gyr_sensor_dps=x,y,z acc_housing_g=x,y,z gyr_housing_dps=x,y,z acc_spread_g=x,y,z gyr_spread_dps=x,y,z
  acc_std_g=x,y,z gyr_std_dps=x,y,z acc_block_spread_g=x,y,z gyr_block_spread_dps=x,y,z
```

**Engine off against engine on** (owner 2026-12-14): run the calibration twice, engine off and engine on, bike upright and still both times, and compare the two lines. `acc_std_g` and `gyr_std_dps` are the vibration (near constant with the engine off, larger with it on); `acc_block_spread_g` is how much the one-second means moved, which is what is judged (0.02 g and 2 dps are placeholders to set from these lines); the `acc_housing_g` of the two should agree to a fraction of a degree of pitch and roll. If the engine-on run is rejected or its angles differ by more than the vibration explains, the window or the thresholds change.

(`acc_sensor_g` and `gyr_sensor_dps` are the means in the sensor's own axes, before any rotation; the `housing` ones are after the axis rotation by `rot_deg` and before the tilt; the spreads are largest minus smallest over the stretch.) With the bike upright, `acc_housing_g` should be close to `0,0,1` plus the housing's lean, and `acc_sensor_g` shows which sensor axes carry gravity, which is the measured check on the inferred X and Y axes. The format is host-tested (`radar_test`: `test_calibration_record`). If there is no card or no `/LOGS`, the answer says `logged:false`, the line is still on the console, and the calibration is still stored. Not tested on the board.

## How to run and test the tilt calibration over the console (procedure; not yet run on the board)

The calibration reads 8 still seconds (888 samples) of the radar's own samples, rotates them into the housing frame and stores the housing's pitch and roll in NVS. It is a USB console command, so nothing on the face changes. Needs the `live` or `live-alerts` image from PR #204 or later (the image on `ota_2` since 2026-12-14 has it).

**Set-up.** The board in its housing, or held in the housing's pose (screen facing you, upright, USB port at about 4 o'clock). For the bike: **upright and still**, on the centre stand or held vertical, **not on the side stand** (the stand's lean would become the zero). The engine may be on or off. Open the console with `python tools/cts/bench.py COM3` (it does not reset the board; use the port Windows shows for the board, and close any other program holding it). Type the commands below; the board's replies start with `TILT`. They also go to the SD card log.

| Step | Type | Expect |
|---|---|---|
| 1. State | `tilt` | `TILT radar=1 in_use=0 stored=0 pitch_deg=0.00 roll_deg=0.00 nvs=ESP_ERR_NVS_NOT_FOUND` on a board that was never calibrated (`radar=0` means no PSRAM block or no sensor: stop) |
| 2. Calibrate | `tilt cal`, then **keep it still for about 10 s** | `TILT cal=ok pitch_deg=<p> roll_deg=<r> stored=ESP_OK`. The angles are how far the housing leans back (pitch) and sideways (roll); a few degrees is expected, more than 30 is refused |
| 3. Confirm | `tilt` | `in_use=1 stored=1` with the same angles |
| 4. Survives a reboot | `restart`, then read the boot log | `imu: radar tilt from nvs valid=1 pitch_deg=<p> roll_deg=<r>` (without a stored value: `radar tilt not stored (...): uncalibrated`) |
| 5. Forget | `tilt clear`, then `tilt` | `TILT clear=ESP_OK`, then `in_use=0 stored=0` |

**Refusals to check** (each must leave nothing stored): `tilt cal` while moving the board by hand returns `TILT cal=rejected (moving, or more than 30 degrees from upright)`; `tilt cal` with the board flat on a desk, or tipped more than 30 degrees, returns the same; with no IMU, `TILT cal=unavailable (no IMU)`; no answer within 5 s, `TILT cal=timeout`.

**What to look at on the radar after a calibration** (swipe left or right on Speed and RPM; the first three are the axis check, the inferred part of the chain):
1. Upright and still: the dot sits at the middle and the peaks stay near zero (a calibration that had been taken tilted would show a constant offset instead).
2. Tilt the board or lean the bike to its **right** about 10 degrees (a corner on the road, or by hand with the bike held): the dot moves **right** and the right-hand number grows. If it goes left, the Y axis is mirrored.
3. A firm push forward or a brake: forward acceleration moves the dot **up** and the top number grows; braking moves it **down**. If they are swapped, the X axis is.
4. After the checks the peaks are what the hand or ride produced; they clear when the engine next runs after a 45 s stop, or at the next boot with no RPM.
If any of 2 or 3 is mirrored or swapped, do not recalibrate: report which way each moved, and the axis map in `mfd/radar_axes.hpp` (`sensor_to_housing`) is changed once from that.

**Limits of this procedure.** Not run yet. A `tilt cal` clears the peaks, the trail and the filter and learns the gyro bias from the same second, so keep the bike still for it, and again afterwards for a second or two while the filter settles. The calibration fixes pitch and roll only; the sideways turn of the board in the housing comes from `MFD_DISPLAY_ROTATION_DEG`, not from it.

## Not tested (everything on the board)

- Mounting, the housing's tilt, and the calibration on the bike (`tilt cal`, its NVS write and the first-boot read); the effect of a side stand on the zero.
- The inferred X and Y axes: the first check on the bike is a lean to one side, then a brake; a wrong guess swaps lean and braking or mirrors left and right.
- Real lean: the filter against any reference, including the gyro bias with the engine running, stillness detection under engine vibration (placeholder thresholds), and a long corner.
- The sampler's stack with the radar: 1,460 B free at 66 s after boot (see the first look above); a longer run and the radar mode on screen are not measured. The CPU share of the imu task with the filter (a float filter at 110.8 Hz; not measured). The interrupt-watchdog resets with I2C on rides are unexplained and the I2C path is unchanged.
- The dot's frame rate and the cost of the 100 ms tick on the panel with the display rotation; the look of the rings, the trail and the numbers in sun and at night (the layout itself was judged on the panel, see above).
- A phone alert over the radar on the panel; a route start and a turn pull-back with the radar on screen (host-tested only).
- The ride rule with a real engine: the RPM source for it is `EngineState::Running` of the snapshot; the first running moment after boot clears the peaks.
- Ranges, the red threshold (0.8 of the outer radius), the trail time and all wording are placeholders.
