# Verification: commute ride with the ride image (2026-12-08)

**Scope:** the first ride with `live` carrying the OBD fast profile (#127) and the IMU record (#150). The record covers board health (#151), the fast profile on the real ECU, the 16.5 % closed-throttle limit (#116), the IMU on the bike, link stability (#6) and the USB fetch (#161). The owner rode, then connected the board to a Mac over USB. The logs were read from the card with `sd ls` and `sd get`. The board was not flashed, reset or reconfigured.

Evidence classes: **measured** (counted or computed from the card files), **hypothesis** (not established; says what would settle it). The card files, the analysis scripts, their full output and the plots stay outside the repository (`~/mfd-private/card/`, `~/mfd-private/reports/obd-2026-12-08/`, `~/mfd-private/reports/imu-2026-12-08/`). This record holds values only: no location, VIN, calibration ID or device address. Times are board uptimes.

## Set-up

| Item | Value |
|---|---|
| Image | `elf=c60df628`, app `v0.1.0-31-g336f5e176228` (from the IMU header and the log start line): `live` from `main` `336f5e1`, with `MFD_OBD_FAST_PROFILE`, `MFD_IMU` and `MFD_IMU_LOG`. The owner flashed it after the 2026-12-07 checkpoint, which still named `5eba8c4`. |
| Mounting | On the motorcycle. Location and enclosure not recorded. |
| Links | Real Vgate adapter on the ECU; owner's phone with the RE app, navigation active. |
| Config line | `OBD config tiers medium_ms=1000 slow_ms=10000 ...` at the start of every boot. |

| Stem | Reset reason at boot | Length | Ended by |
|---|---|---|---|
| `LOG00062` | `POWERON` | 842.4 s | interrupt watchdog reset |
| `LOG00063` | `INT_WDT` | 565.7 s | interrupt watchdog reset |
| `LOG00064` | `INT_WDT` | 1,484.4 s | key-off |
| `LOG00065` | `POWERON` | 578.4 s | parked, unit off its mount (IMU gravity on Z) |

## Interrupt watchdog resets (measured)

- Two `INT_WDT` resets in 47 min of riding. The timeout is 800 ms ([watchdog audit](verification-health-log.md)).
- `LOG00062` ended at 76 to 80 km/h and 4,149 rpm. `LOG00063` ended at 87 km/h and 3,665 rpm.
- No `W` or `E` line in any of the three logs. No warning before either reset.
- Last health lines before each reset: internal heap lifetime minimum 39,864 and 41,884 B, chip 32 to 33 °C, `sd_werr=0`, OBD and phone links up, `obd_disc=0`.
- IMU before each reset: no gap, spike, stopped sample or temperature change. `lost=0`, `missed=0`, `repeated=0` in the last digests.
- The last 0 to 2 s before each reset is not on the card: both files sync every 2 s.
- The backtrace goes only to the USB console, and the partition table has no core-dump partition. The cause cannot be read back from the board.

**Context (measured).**
- The same image ran `LOG00059` (7,172 s, started by a USB reset) and `LOG00060` (1,066 s ride, no navigation frames) with no reset.
- Navigation frames were active in all three ride boots: 745, 562 and 1,482 `POD nav` frames.
- Both logs end about 0.5 s after the throttle closes at highway speed (33 to 38 % → 16.1 %) and `0103` changes from `0200` to `4400`. A close from 25 % or more to 16.5 % or less at 60 km/h or more occurred 99 times in 2,861 s of polling. 97 did not end a log.
- No display code reads `0103`; it is only logged.
- Screen mode in the last `mfd step` line was 1 in `LOG00062` and 0 in `LOG00063`.

**What the interrupt watchdog checks.** It watches the FreeRTOS tick interrupt on each core (`CONFIG_ESP_INT_WDT_CHECK_CPU1=y`). It fires when the tick cannot run for the timeout. The timeout is 800 ms, from the built `sdkconfig` as recorded in the [watchdog audit](verification-health-log.md); the ESP-IDF default is 800 ms with PSRAM and 300 ms without. The sdkconfig was not read again for this record. The panic handler prints the backtrace to the console and reboots; the next boot reports `INT_WDT`. Three kinds of event can starve the tick:

1. Interrupts disabled for too long: a long `portENTER_CRITICAL` section or a spinlock held too long.
2. An interrupt handler that runs for too long.
3. A core stalled: for example a flash write, during which the other core waits with interrupts disabled.

**Candidate sources in `live` (from the code, not measured).**
- Critical sections in files built into `live`: `sd_log.c` (log ring), `vgate_bench.c` (OBD link layer), `pod_listen.c` (RE app time), `cts_clock.cpp` (phone time).
- Flash writes at run time: NVS writes by `maint_boot.c` (the healthy-boot counters, once, 30 s after boot) and by `cts_bench.c` (phone identity and bond). The resets occurred at 842 s and 566 s of uptime, long after the 30 s write. When `cts_bench.c` writes is not established for this ride.
- The BLE controller and its interrupts: both links were up at each reset.
- Precedent: an `INT_WDT` "in ISR context" on core 0 occurred with the IMU task stacks in PSRAM ([IMU record](verification-imu.md)). That variant was not adopted; the ride image keeps the stacks internal.

**Hypotheses (not established).** Candidates are the phone and navigation path, an electrical or mechanical event on overrun, or chance (n = 2). Only the backtrace can tell the candidates apart. It names the core and the code that was running.

**Ways to get a backtrace (owner decision; each needs a new image).**
1. **Core dump to flash (preferred).** The partition table leaves 0x620000 to 0x7FFFFF free (`ota_0` ends at 0x620000, `ota_1` starts at 0x800000). A core-dump partition fits there without moving `nvs`, `factory` or the OTA slots. It still needs a new partition table and image written over USB. The table is meant to be fixed once the unit is sealed, so the time to add it is before sealing. The start-up fault test image reads a raw flash word at 0x700000 (`partitions.csv` comment), so the new partition must avoid that address or that test must change. Reading the dump back needs `esptool` (it resets the board into download mode) or a new console command that sends it over USB.
2. A ride with a laptop logging the USB console.
3. A panic handler that writes the backtrace to the card. Writing to the card inside a panic is not safe; not recommended.

## OBD fast profile on the real ECU (#127, measured)

Rate = reads / polled seconds. Gaps from the `t=` field of `OBD param`. All reads `q=valid`.

| Group | PIDs | LOG00062 | LOG00063 | LOG00064 |
|---|---|---|---|---|
| Priority | `010C` `015C` `010F` ATRV | 1.00 Hz, max gap 1.16 s | 1.00 Hz, max gap 1.30 s | 1.00 Hz, max gap 1.26 s |
| Medium, key | `010B` `0111` `0103` | 1.00 Hz, max gap 1.22 s | 1.00 Hz, max gap 1.97 s | 1.00 Hz, max gap 1.48 s |
| Medium, other | `0104` `010E` `010D` `0106` `0108` | 1.00 Hz, max gap 2.8 s | 0.78 Hz, p95 1.87 s, max 3.6 s | 0.78 Hz, p95 1.85 s, max 3.4 s |
| Slow | `0107` `0109` | 0.10 Hz | 0.09 Hz | 0.09 Hz |
| All reads | | 12.24 /s | 11.13 /s | 11.12 /s |
| `OBD sum` lines with `q=stale` | | 0 of 2,180 | 0 of 1,455 | 0 of 3,807 |
| timeouts, desyncs, late, write_fail | | 0 | 0 | 0 until key-off |

- The simulator gave 0.31 to 0.52 Hz and 1 to 11 % stale ([fast-profile record](verification-fast-profile.md)). The bike matches the host-model prediction: key items at 1 Hz, the rest between 0.6 and 1 Hz.
- Hypothesis: `LOG00062` took the full demand with BLE connection interval `itvl=40`; `LOG00063` and `LOG00064` saturated at about 11.1 reads/s with `itvl=24`. One boot against two.
- Key-off in `LOG00064`: RPM 0 at 1,448.6 s, last valid read at 1,467.5 s, `VGATE link event=disconnect reason=0x208` at 1,470.6 s, no reconnect before the log ends. The adapter voltage fell from 13.0 to 11.3 V when the engine stopped.

## Closed-throttle limit against the real ECU (#116, measured)

Raw `0x28` = 15.7 %, `0x29` = 16.1 %, `0x2A` = 16.5 % (the limit).

| Cut | Oil | n | `28` | `29` | `2A` | ≥ `2B` |
|---|---|---|---|---|---|---|
| speed 0, engine running | < 40 °C | 155 | 60 | 91 | 0 | 4 |
| speed 0, engine running | 40 to 70 °C | 31 | 6 | 23 | 0 | 2 |
| speed 0, engine running | ≥ 90 °C | 49 | 4 | 41 | 0 | 4 |

- A replay of the entry gate (speed a fresh zero, throttle raw ≤ `2A`, RPM valid, every value younger than 3 s, held 3 s) admits entry at **6 of 6 stops** of 3 s or more with the engine running. `LOG00063` has no stop.
- The 10 reads above the limit at a stop are single reads or pairs: blips or moving off.
- Hypothesis: a warm closed throttle sits one raw step below the limit. One step of drift still passes.

## Map-fit coverage (#127, measured)

| RPM band | s | Share of running time |
|---|---|---|
| 4,000 to 4,500 | 820 | 28.8 % |
| 4,500 to 5,000 | 923 | 32.4 % |
| 5,000 to 5,500 | 126 | 4.4 % |
| 5,500 to 6,000 | 3 | 0.1 % |

- 4,500 to 6,000 rpm: 1,052 s, 37 % of 2,846 s running. Maximum 5,676 rpm, maximum throttle 70.2 %.
- Short-term trim at 80 to 100 kPa: +0.8 to +3.9 % at 3,500 to 4,500 rpm; −2.5 to −4.8 % at 4,500 to 5,500 rpm.
- Long-term trim: +0.78 % (bank 1) and −2.34 % (bank 2) in every read, as on 2026-12-03 and 2026-12-05.
- `0103` = `4400` in 17.5 % of reads: 54 % of reads at a closed throttle, 98 % of reads at 55 % throttle or more.
- Hypothesis: `0x44` is open loop (bit `0x04`) on overrun and on high load, with enrichment from about 45 to 55 % throttle. This updates interpretation 5 of [ecu-map-fit](research/ecu-map-fit.md), which had 4 samples.
- `tools/obd/map_fit.py` counts 3 s per MAP sample. With the fast profile its coverage seconds are about 3 times too high. The table above is time-weighted from RPM reads instead.

## Map-fit coverage, evening ride LOG00076 (#127, measured)

`tools/obd/map_fit.py` on `LOG00076` (59.0 min, 3,405 s running), with seconds time-weighted from RPM reads (median interval 996 ms) instead of the tool's 3 s per MAP sample. The coverage table in the tool's own output is about 3 times too high.

| RPM band | s | Share of running time |
|---|---|---|
| 4,000 to 4,500 | 948 | 27.8 % |
| 4,500 to 5,000 | 567 | 16.6 % |
| 5,000 to 5,500 | 54 | 1.6 % |
| 5,500 to 6,000 | 9 | 0.3 % |

- 4,500 to 6,000 rpm: 630 s. Maximum 5,735 rpm, maximum throttle 82.7 % (6 throttle reads at 70 % or more, 54 at 55 % or more).
- `0103` (3,451 reads): `0200` 77.8 %, `4400` 21.0 %, `2100` 1.1 % (key-on and cold start), `0400` 3 reads, `2000` 1 read.
- `0103` by aligned throttle: closed (below 17 %) 50 % `4400`, 46 % `0200`; 17 to 55 % 7 % `4400`; 55 % or more 100 % `4400` (54 of 54). Same pattern as the morning ride.
- Short-term trim, bank 1, at 80 kPa or more: +3.3 % at 3,500 to 4,000 rpm (291 reads), +1.4 % at 4,000 to 4,500 (515), −1.0 % at 4,500 to 5,000 (377), −1.0 % at 5,000 to 5,500 (42). The sign change near 4,500 rpm matches the morning ride; the magnitude is smaller.
- Long-term trims: +0.8 % (bank 1) and −2.3 % (bank 2) in every read (309 and 308 reads).
- Not run on this ride: the 16.5 % closed-throttle gate check. Raw tables are in the private analysis folder, not the repository.

## IMU on the bike (#150, measured)

| Stem | Samples | Rate | Lost, damaged, block gaps, timestamp jumps |
|---|---|---|---|
| `LOG00062` | 92,825 | 110.82 sets/s | 0, 0, 0, 0 |
| `LOG00063` | 61,925 | 110.82 sets/s | 0, 0, 0, 0 |
| `LOG00064` | 163,875 | 110.82 sets/s | 0, 0, 0, 0 |

- Boot ids and `text_log` names in the headers match the text logs. Block intervals 223 to 229 ms; the 0.99 s outage of the soak did not occur.
- Log size per hour: `.IMU` 5.03 to 5.07 MB, `.TXT` 12.1 to 12.7 MB.
- Ranges ±8 g and ±1024 dps. Ride peak 3.17 g. The gyro reached full scale only during two hand movements with the engine idling or off; riding maximum 191 dps.
- Vibration, accelerometer vector RMS 3 to 55 Hz, median over 2.3 s windows: idle 0.030 g, 3,000 to 4,000 rpm 0.112 g, 4,000 to 5,000 rpm 0.141 g, 5,000 to 6,000 rpm 0.157 g. Still floor 0.001 g.
- A line follows road speed at 0.51 cycles per indicated metre (about 16 Hz at 113 km/h). Hypothesis: wheel rotation; tyre size not checked.
- No peak at aliased engine orders 1 and 2. 110.8 sets/s gives the vibration level and road-speed content. It cannot resolve engine order 1 above about 3,300 rpm or order 2 above about 1,700 rpm.
- Mounting: sensor −Y points up within 3°. Forward axis about (+0.61, −0.03, +0.79) in sensor axes.
- **The unit rotated about 16° about sensor Z in its mount during the ride** (−15.5° in the first third of `LOG00062`, +0.6° in the last third of `LOG00064`), after a hand adjustment early in `LOG00062`.
- Lean signal (not validated, no reference on the bike): the roll rate in corners is 2 to 4 times its straight-road level after a 2 Hz low-pass. Filtered roll estimates stay bounded and read about 1° on straights. Pure integration drifts −368° in 24 min.

## Board health (#151, measured)

| Item | LOG00062 | LOG00063 | LOG00064 |
|---|---|---|---|
| Health lines | 83 | 56 | 147 |
| Internal heap lifetime minimum | 39,864 B | 41,884 B | 39,828 B |
| Chip temperature | 26.9 to 35.9 °C | 30.9 to 32.9 °C | 29.9 to 31.9 °C |
| Slowest card write per interval | max 20 ms | max 29 ms | max 71 ms |
| `sd_werr` | 0 | 0 | 0 |
| OBD RSSI | −102 to −36 dBm | −114 to −45 dBm | −107 to −35 dBm |
| Phone RSSI | −68 to −15 dBm | −31 to −20 dBm | −79 to −17 dBm |
| Phone connections, radio-lost drops | 1, 0 | 1, 0 | 1, 0 |

## USB fetch (#161, measured)

- Several large files arrived exactly 1,536 B (one `SDB` line) short. In each failed transfer seen, the line `MAINT healthy=1 uptime_ms=30000 counts=0` stood in place of one `SDB` line, near line 1,290 to 1,313 of the transfer.
- That text comes from `maint_boot.c` (`printf` from a one-shot timer at 30 s after boot). It is not in the card files (0 matches in `LOG00064.TXT` and `LOG00065.TXT`). Why it appears inside transfers made later in the boot is not established.
- One transfer did not finish: `Board.lines()` keeps waiting while any bytes arrive.
- A retry gave a matching size and CRC for every file of this ride.

## Not verified

- The cause of the two resets (see above).
- The cruise hand-over and its thresholds (#136): the display state is not logged.
- The mounting location and whether the unit was in its enclosure.
- The battery check against a meter (ADR-016): no `note battery` line.
- Coverage above 5,500 rpm (9 s on the evening ride, 3 s on the morning ride) and above 70 % throttle (6 reads on the evening ride).

## Reproduce

```sh
python3 tools/bike/summarize.py ~/mfd-private/card/LOG00064.TXT      # also reads LOG00064.IMU
python3 tools/imu/decode_imu_log.py ~/mfd-private/card/LOG00064.IMU
python3 tools/obd/map_fit.py ~/mfd-private/card/LOG00064.TXT
```

The per-PID rates, the gate replay, the time-weighted tables and the IMU spectra come from scripts kept with the private reports.
