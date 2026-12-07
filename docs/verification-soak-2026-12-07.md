# Verification: 6-hour bench soak of `live-imu` (2026-12-07)

**Scope:** a 6-hour bench run of `live-imu` with the Vgate simulator connected, on the bench board, with no handling. It covers board health (#151), the OBD link, the IMU capture (#150) and the SD text log. The owner asked for it after merging #153. It is a bench run: no motorcycle, no real adapter, no phone, no vibration.

Evidence classes: **measured** (from the console capture, the card files or the build), **computed** (arithmetic on measured values), **hypothesis** (not established; says what would settle it). Raw captures and the card files stay outside the repository (`~/mfd-private/soak-2026-12-07/`).

## Set-up

| Item | Value |
|---|---|
| Image | `live-imu` built with `firmware/build.sh live-imu` from `main` `791835c` (#153 merged), clean tree: `v0.1.0-27-g791835c4d3f3`, `dirty: false`, app SHA-256 `8f7cce33…e4540`. The row includes `MFD_HEALTH_LOG`, `MFD_IMU` and `MFD_IMU_LOG`. |
| Board | Waveshare ESP32-S3 1.43" AMOLED bench board, on the desk, screen up, untouched. |
| Flash | Backups of `ota_1`, `otadata`, `nvs` and the partition table first. Only `ota_1` and a temporary `otadata` were written (hash-verified). Afterwards both were restored from the backups and read back identical, and a factory boot (`live`) was confirmed. `nvs`, factory, `ota_0`, `ota_2` and the partition table were not written. |
| OBD | `tools/obd/vgate_sim.py` on the host, started 09:27:09Z and stopped 15:29:20Z. |
| Console | USB console captured without DTR/RTS from the reset at 09:27:39Z to 15:29:20Z (uptime 0 to about 21,700 s). |
| Card files | `LOG00049.TXT` (58,970,994 B) and `LOG00049.IMU` (33,430,339 B). Both cover the whole boot, about 23,650 s, including about 33 min after the capture ended, until the board was restored. |

## Results

### Stability (measured, console)

- One boot (`reset_reason=11 USB`, the reset that started the run). There were **no** resets, panics, `Guru`, `abort` or backtrace lines in 6 h.
- The only warning line is the I²C legacy-driver notice at boot.

### OBD link (measured, console)

- **One link for the whole run:** `OBD link up` at 2.8 s, `connects=1`, `scans=1`, and `ble_drops`, `failed_links`, `timeouts`, `desyncs`, `write_fail` and `stuck` all 0 at the end.
- **21,695 readings, all `q=valid`**: RPM 719 to 720 per hour.
- There were no early link drops this time. The earlier long simulator runs had 8 or 9 in their first few minutes ([IMU record](verification-imu.md)), and their cause is still not established.
- The link went down at 21,704 s, 4 s after the simulator was stopped. That is expected.

### Board health (measured, console; 2,169 health lines in the capture)

The health line arrived every 10.0 s (median), with a maximum interval of 10.01 s and no gaps over 12 s.

| Hour | Free internal median / min (KB) | Internal low-water (KB) | Largest block min (KB) | PSRAM free median (KB) | Chip temp min / median / max (°C) | `sd_werr` | `sd_wslow_ms` median / max | SD used (MB, computed) |
|---|---|---|---|---|---|---|---|---|
| 0 | 70.3 / 65.8 | 41.4 | 31.0 | 5,313.0 | 34.9 / 34.9 / 37.9 | 0 | 8 / 32 | n/a |
| 1 | 65.8 / 63.3 | 41.4 | 31.0 | 5,313.0 | 33.9 / 34.9 / 34.9 | 0 | 8 / 70 | 13.6 |
| 2 | 72.4 / 65.8 | 41.4 | 31.0 | 5,313.0 | 33.9 / 33.9 / 34.9 | 0 | 8 / 27 | 13.9 |
| 3 | 72.4 / 65.8 | 41.4 | 31.0 | 5,313.0 | 33.9 / 33.9 / 34.9 | 0 | 8 / 72 | 14.0 |
| 4 | 68.0 / 63.8 | 41.4 | 31.0 | 5,313.0 | 33.9 / 33.9 / 34.9 | 0 | 8 / 68 | 13.8 |
| 5 | 65.8 / 65.3 | 41.4 | 31.0 | 5,313.0 | 33.9 / 33.9 / 33.9 | 0 | 8 / 70 | 14.0 |

(KB = 1,024 B. Hour 6 is 10 lines, the same values.)

- **No leak seen:** a linear fit from 10 min onwards gives −30.7 B/h internal free and −9.2 B/h PSRAM free (computed). That is far below the run-to-run spread of the median (±6 KB, [IMU record](verification-imu.md)).
- **Low-water:** the internal low-water was 42,436 B (41.4 KB), set at boot and unchanged for 6 h. The PSRAM low-water stayed at 4,913,876 B.
- **First hour against last hour** (10–70 min, then the final 60 min): free internal median 70.3 against 65.8 KB; chip temperature median 34.9 against 33.9 °C. Temperature fell about 0.22 °C/h (computed), following the room. The room temperature was not recorded.
- **SD:** `sd_werr` 0 throughout, and `sd_wslow_ms` had a median of 8 ms and a maximum of 72 ms. Card use was about 14 MB/h (computed from `sd_free_kb`), which matches the two files: about 9.0 MB/h text plus 5.09 MB/h IMU.

### Task stacks (measured, console)

| Task | Stack size (B) | Bytes left, first / final | Lowest |
|---|---|---|---|
| `imu` | 4,096 | 1,220 / 1,044 | 1,044 |
| `imu_log` | 6,144 | 3,232 / 2,912 | 2,912 |
| `obd` | (as built) | 3,620 / 3,364 | 3,364 |

The lowest values were reached early and did not move afterwards.

### IMU capture (measured, `LOG00049.IMU` decoded with `tools/imu/decode_imu_log.py` from `main`)

- The header reads: address `0x6b`, WHO_AM_I `0x05`, revision `0x7c`, `config_verified=1`, app `v0.1.0-27-g791835c4d3f3`.
- **104,796 blocks, 2,619,900 samples over 23,643 s:** no damaged regions, no block-number gaps, and 0 samples dropped by the board (`lost`). `imu_log` reported `dropped_total=0` throughout.
- **Rate:** 110.81 sets/s over the whole file (110.812 to 110.815 per hour), the same as the earlier bench runs. The header still declares 125 Hz, the configured value.
- **File size:** 5.090 MB/h, matching the 5.09 MB/h expected at 110.8 sets/s.
- **Still-board values, hours 0–5:** |a| was 1.0212 to 1.0214 g (std 0.0006 g within blocks). The gyro mean ranged x −0.168 to −0.113, y +0.864 to +0.961 and z −0.264 to −0.240 dps, with noise std about 0.065 dps per axis. The sensor temperature ran 30.9 to 33.8 °C.
- **Gyro bias against temperature:** the fitted slope is x +0.011, y +0.001 and z −0.001 dps/°C (computed, 104,795 quiet blocks). First 30 min against last 30 min: 32.3 °C, bias −0.158/+0.983/−0.249 dps; 36.1 °C, −0.067/+0.854/−0.260 dps. Temperature and time are confounded. The last 30 min fall after the capture, during the card fetch attempts, when the board ran warmer. This is not a drift characterisation.

#### Sensor outage at uptime 8,799 s (2 h 27 min)

- **Console (measured):** the sampler reported stale data from 8,799.159 s to 8,800.055 s. Its error counter rose from 5 to 49 (44 errors, about 20 ms apart), and then it recovered by itself. No other console event happened at that time, and the board was not handled.
- **File (measured):** block 38,974 (first sample at 8,798.126 s) holds 25 samples across a sensor-timestamp span of 135 sets, so **110 sets (about 0.99 s at 110.8 sets/s, computed) were never read**. The block's `lost` field is 0, because nothing overflowed the ring and the sets were simply not read. The block interval there is 1,220 ms, against a median of 224 ms.
- **Elsewhere:** block 31,918 (7,206 s) holds 25 samples across a timestamp span of 24, so one set was read twice. There are 43 identical consecutive samples in the file. They occur as single repeats spread through the run, not in a burst.
- **Cause: unknown (hypothesis).** The shared I²C bus (touch, RTC and IMU on port 0) may have been held or stalled for about 0.9 s, or the sensor may have stopped answering. The error codes on those lines, plus a repeat that captures I²C bus state or the touch and RTC activity at the moment of an error, would settle it. This is one event in 6 h on a still board.
- **Decoder gap:** the decoder summary reports "0 dropped" and "0 gaps" for this file. It counts timestamp gaps only *between* blocks and the board's `lost` field, so a jump *inside* a block is not reported. The 110 missing sets were found with a separate check (block timestamp span against count). A follow-up should make the decoder report in-block jumps.

### SD text log (measured, `LOG00049.TXT`)

- **461,216 lines, all stamped**, from +0.013 s to +23,649.387 s. The first line is the #151 reset line (`health reset_reason=11 reset_name=USB`). The `SD log=on file=LOG00049.TXT` line is at +0.119 s.
- **Health lines:** 2,364 in the card file, of which 2,169 fall within the capture window (the same count as the console). The maximum interval is 10.01 s. The largest gap between any two stamped lines is 0.62 s, so no stretch of the log is missing.
- **Size:** 8.98 MB/h over the file span (computed).

## Not covered

- The real Vgate radio, the phone or RE-app link, and the two together while logging.
- Riding, vibration, mounting, sun and temperature range.
- Frame times and touch latency (there was no touch input).
- Power cut at ignition-off (#147 procedure).
- Wi-Fi maintenance boot with this image. The sensor no longer starts in that boot, by design of the #153 delayed start.

## Card fetch over USB: failed attempts were a test-procedure fault, not evidence against USB

- **What happened (measured):** every `fetch.py` attempt to fetch `LOG00049.IMU` over the USB console failed the board's transfer check.
- **Why those attempts prove nothing about USB:**
  - **The first three** ran while `live-imu` was still writing to the file, so its size changed during each transfer.
  - **The next four** ran after the board was restored to factory `live`, but overlapped an earlier fetch loop that was still running on the same port. Its log ends after attempt 3, it never logged a result for attempt 4, and its process was still alive at 16:01Z. The second loop started at 16:03Z. Two readers on one serial port take bytes from each other's transfers. This is consistent with the short reads of 3 to 14 KB, but the byte split was not recorded.
  - **No fetch was made of a closed file with only one reader on the port.**
- **After the failed attempts:** the card listing hung, and the board was hard-reset over USB. This wrote no flash, and factory `live` rebooted.
- **What worked:** the owner downloaded both files over Wi-Fi maintenance mode (#149). Both matched the card listing sizes exactly, and the `.IMU` decoded with no damaged regions.

**Open:** fetch a large closed file over USB with only one fetch process on the port (check for stray processes first) before drawing any conclusion about the USB path.

## Validation commands

```
firmware/build.sh live-imu                       # main 791835c, clean; manifest dirty=false
python tools/imu/decode_imu_log.py LOG00049.IMU  # main; summary above
# console and per-hour analysis: private scripts beside the raw capture (not in the repository)
```

Host tests were not re-run for this record: it changes documentation only.
