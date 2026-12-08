# OBD fast profile for a high-RPM highway run (`MFD_OBD_FAST_PROFILE`, #127)

Status: host measurement, 2026-12-05. The profile is built into `live` and **not tested on the bike or the board**; the owner decides when to flash it. Tracks [#127](https://github.com/SumedhSankhe/interceptor650-mfd/issues/127). Read-only, no new PIDs.

## What it does

The run aims at 4,500 to 6,000 rpm at high part-throttle, so the ECU values that matter (MAP, throttle, loop status, timing, speed, trims) are read as fast as the adapter allows.

- **Moved from every 3 s to every 1 s:** `010B` MAP, `0111` throttle, `0104` load, `010E` timing advance, `010D` speed, `0106` and `0108` (short-term trims) and `0103` (fuel system status). That is the whole medium group, so the change is one setting: `AcquisitionConfig::poll_medium_ms = 1000`, set by `obd::fast_profile()` and selected in `live` by the CMake option `MFD_OBD_FAST_PROFILE` (default off in CMake, on in `firmware/build.sh live`).
- **Unchanged:** the priority group (`010C` RPM, `015C` oil, `010F` intake air, `ATRV`) at 1 s and always served first; the long-term trims `0107`/`0109` at 10 s; the once-per-link PIDs and code reads at 60 s; Mode 09 once per boot.
- **When the adapter cannot keep up** (the profile asks for about 12 requests a second, so it needs replies of about 60 ms): `favour_key` serves MAP (`010B`), throttle (`0111`) and the loop status (`0103`) before the other medium items, and any other item that is three of its own intervals overdue is served like a key item, so none starves. The priority group is never delayed. The store's staleness follows the interval: the 3 s floor, so a medium value is `Stale` after 3 s without a read.

## Method

`firmware/test/obd_acquisition_test.cpp` (`test_fast_profile_rates`): the portable state machine, the simulated adapter of the existing bench (every request answered with the measured `idle-1` payloads, one request at a time), reply latency drawn uniformly from the range shown, 120 s measured after a 15 s start. Rate is reads per second from the `ParameterEvent` times; staleness is sampled every 100 ms from the parameter store configured as the board does (`parameter_config`). Not run: `tools/obd/vgate_sim.py` against the board (that needs the board flashed with this build), nor the bike.

The latency of the real adapter: in the 2026-12-03 ride the gap between back-to-back replies had a median of 62 ms, a 90th percentile of 123 ms and a mean of 83 ms (this includes some idle time, so it overstates the reply time).

## Results

Rates per second (max gap in ms). The priority group (RPM, oil, intake air, ATRV) read at 1.00 per second with a largest gap of at most 1,530 ms in every row below, and was never stale.

| Reply latency | `010B` MAP, `0111` throttle, `0103` loop status | `0104` load, `010E` timing, `010D` speed, `0106`/`0108` trims | Stale samples |
|---|---|---|---|
| 59 to 70 ms (all replies about 62 ms) | 1.00 (<= 1,060) | 1.00 (<= 1,800) | 0 % |
| 59 to 120 ms (mean 90 ms) | 1.00 (<= 1,250) | 0.66 (<= 3,010) | 0 % |
| 100 ms | 1.00 (1,000) | 0.55 (3,000) | 0 % |
| 150 ms | 0.33 (3,900) | 0.33 (3,900) | about 2 % |
| 60 to 250 ms (mean 155 ms) | 0.30 (5,000) | 0.26 (5,800) | about 20 % |

Before the key-item rule the same 59 to 120 ms case gave every medium PID 0.79 per second and the 100 ms case 0.71; the rule trades the others' rate for MAP, throttle and the loop status.

## Reading

- With replies of about 62 ms every metric runs at 1 Hz. With the adapter's slower replies (90 to 100 ms) MAP, throttle and loop status hold 1 Hz and load, timing, speed and the short-term trims fall to about 0.55 to 0.66 Hz with gaps up to 3 s, still inside the 3 s staleness floor.
- Above about 110 ms mean the link is saturated by the priority group alone (4 requests per second): the medium group falls to 0.3 Hz, the key rule has no room to work, and values start to read `Stale`. The 2026-12-03 ride's mean spacing (83 ms) sits between the second and third rows, so on the bike expect the key items at about 1 Hz and the rest between 0.6 and 1 Hz. That is a prediction from the host model, not a measurement.
- Slower replies than measured on the bike (the 60 to 250 ms row, the span seen at key-on) are the failure case. If the run shows many `Stale` values, the fix is to set `MFD_OBD_FAST_PROFILE` off, not to rely on this profile.
- The SD log carries about 8 more `OBD param` lines per three seconds than before (one line per read), about 1.3 KB/s more. A run with the profile on logs `OBD config tiers medium_ms=1000 ...`.

## Checks to read from the first log

- `OBD config tiers medium_ms=1000` near the start.
- Per-PID read rates for `010B`, `0111`, `0103` and the others from the `OBD param` lines (`tools/obd/map_fit.py` reports sample counts per PID).
- `timeouts`, `late` and `desyncs` in the `OBD status` lines staying zero, and no `Stale` values in the dashboard at speed.

## Reproduce

```sh
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/obd_acquisition_test.cpp -o simulator/build/obd_acquisition_test
simulator/build/obd_acquisition_test 2>&1 | grep '^fast'
```

## Ride image bench check, 2026-12-07 (`live` with the fast profile and the IMU record)

Run 2026-12-07 for the first ride with both. **Bench and simulator only: no motorcycle, and the simulator's reply latency is not the bike's.** Measured = read from the console; computed = derived from measured numbers; hypothesis = marked as such.

**Image.** `firmware/build.sh live` from commit `65e6245` (branch `fast-profile` rebased on main `ace7ade`), `dirty: false`, version `v0.1.0-32-g65e6245addc1`, app 2,864,320 B, SHA-256 `d19571608f4dcc54b16789c368ab73c7e69f5f61848152038830689adff78e30` (computed: +15,776 B over main's `live`, 2,848,544 B; 91 % of the 3 MB partition). The `live` row now carries `MFD_OBD_FAST_PROFILE`, `MFD_IMU` and `MFD_IMU_LOG`. Host tests (every C++ test in `host.yml`, the Python tool tests) passed in the pinned container on this tree.

**Method.** Image written to `ota_1` (0x800000) with a temporary `otadata` selecting it, hash-verified; `ota_1`, `otadata`, `nvs` and the partition table backed up first. Waveshare board on COM3 on the desk, `tools/obd/vgate_sim.py` on the PC, console captured without DTR/RTS toggling for 780 s (17:52:23 to 18:05:23 UTC), one boot, no reset in the run. Afterwards `ota_1` and `otadata` were restored from the backups and read back byte-identical; the factory image booted (`v0.1.0-29-g5eba8c4c38ee`, `slot=factory`). `nvs` was never written by esptool, but it differs from the backup (49 bytes): the application writes it while running (not investigated further).

**Results (measured, 780 s).**

| Item | Result |
|---|---|
| Boot internal-heap low-water | 39,828 B (`int_min`, set in the first seconds; soak figure for `live-imu` 41.4 KB, `live` 39.6 KB) |
| Steady internal free heap | 66.8 to 74.6 KB, median 71.2 KB (soak: about 66 to 72 KB); largest block 31,744 B throughout; PSRAM free 5.44 MB |
| Panics, resets | none; one boot |
| OBD status (last line, t_s 775) | `timeouts=0 desyncs=0 drops_req=0 late=0 ble_drops=0 write_fail=0 ev_dropped=0`, one connect |
| IMU | 77 `imu_digest` lines: `lost=0`, `missed=0`, `repeated=0`, `sets_per_s` 110.76 to 110.83; `imu` task `samples=79768 errors=0`; `imu_log` `blocks=3194 dropped_total=0` |
| SD | `sd_werr=0` throughout; `sd_wslow_ms` median 8, maximum 40 |
| Stack high-water (lowest seen) | obd 3,436 B; imu 988 B; imu_log 2,776 B; health 916 B |
| Chip temperature | 38.9 to 40.9 C |

**Poll rate against the 1 s target (measured from `OBD param` lines; simulator, not the bike).**

| PID | Target | Achieved per second | Median gap |
|---|---|---|---|
| RPM `010C`, oil `015C`, intake air `010F` (priority) | 1 s | 1.00 | 1.01 s (max 1.3 s) |
| MAP `010B`, throttle `0111`, `0103` (key items) | 1 s | 0.52 | 1.9 s (max 5.7 s) |
| Load `0104`, short-term trims `0106`/`0108`, speed `010D`, timing `010E` | 1 s | 0.31 | 3.1 s (max 5.7 s) |
| Long-term trims `0107`/`0109` | 10 s | 0.025 | 40 s |

**The medium group did not reach 1 Hz on this simulator.** The priority group held 1 Hz, but the median spacing between requests was 122 ms (mean 162 ms), so the link was saturated, the same regime as the 150 ms rows above (computed from request timestamps). Consequences seen in the run, all on the simulator: the status summary reported `q=stale` for 5 to 11 % of the medium PIDs' summary lines (MAP 5 %, throttle 1 %, `0103` 1 %, load 11 %, trims 6 to 7 %, speed 7 %, timing 6 %), and the slow tier ran at 40 s instead of 10 s (24 % stale). The soak of the 3 s profile on the same simulator (`live-imu`, 4,339 summary lines per PID) had 0 % stale. Hypothesis, not tested: the simulator's path (Windows BLE peripheral) adds to the 40 ms reply delay it is set to; the bike's 2026-12-03 ride had a mean spacing of 83 ms (median 62 ms), where the host model predicts 1 Hz for the key items and 0.6 to 1 Hz for the rest. This bench run therefore does not confirm the fast profile on the bike. If the first log shows `Stale` at speed, switch `MFD_OBD_FAST_PROFILE` off.

Not run: the bike, a real adapter, Wi-Fi maintenance on this image, the phone link (`phone=down` throughout).

## On the bike, 2026-12-08

Measured on the first ride with this image ([ride record](verification-ride-2026-12-08.md#obd-fast-profile-on-the-real-ecu-127-measured)): `010B`, `0111` and `0103` at 1.00 Hz in all three boots. The other medium items ran at 1.00 Hz in one boot and 0.78 Hz in two (max gap 3.6 s). No `OBD sum` line was stale. Timeouts, desyncs and late stayed 0 until key-off.
