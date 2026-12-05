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
