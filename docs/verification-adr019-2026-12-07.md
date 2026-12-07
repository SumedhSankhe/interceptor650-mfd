# Verification: ADR-019 log convention (2026-12-07)

**Scope:** implementation of ADR-019 option (a) plus (d1) ([record](adr/README.md#adr-019--one-log-convention-two-formats-text-console-log-plus-binary-sidecars-for-high-rate-sensors)): boot id on the #151 reset line (`live` change), `boot_id=` and `text_log=` in the IMU header, a 10 s `imu_digest` line (IMU builds only), in-block timestamp jumps in the decoder, `fetch.py` by stem, `summarize.py` IMU section. Bench board, `tools/obd/vgate_sim.py` as the adapter, no phone, no motorcycle.

Evidence classes: **measured** (host test, build, console capture, board), **computed**, **hypothesis** (says what would settle it). Raw captures and backups stay outside the repository (`~/mfd-private/adr019-2026-12-07/`).

## Host tests (measured, 2026-12-07)

| Command | Result |
|---|---|
| `g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include` on every file in `firmware/test` (31 files, in the pinned `espressif/idf:v5.5.6` container), each run | 31 of 31 pass, including the new `imu_digest_test` and the changed `health_log_test` and `imu_log_test` |
| `python -I -m unittest discover -s tools/<dir> -p "test_*.py"` for `ble` (85), `bike` (41, includes the new `test_fetch.py`), `scanner` (13), `maint` (8), `imu` (32), `fonts` (41) | all OK |
| `tools/obd/test_vgate_sim.py` (34), `firmware/test_*.py` (35) | OK |
| `tools/obd/test_replay.py` | **7 failures, also on unmodified `main` 4fc44b2**: it needs the `obd_replay` binary from the C++ build step, which was not built here. Not caused by this change. |
| `simulator/test_render.py` | not run (needs the browser dependencies of the CI job) |

`host.yml` now builds and runs `imu_digest_test`. The digest line, from the host test: typical 177 B (171 to 176 on the board), widest possible 290 B (formatter bound 320), 210 B in the log with prefixes, 75.6 KB per hour at 10 s (computed). The study estimated 54 KB/h at 150 B.

## Builds (measured)

Built with `firmware/build.sh live-imu live` from commit `bc2c39e` (clean tree), version `v0.1.0-29-gbc2c39e34c45`.

| Image | Size | SHA-256 |
|---|---|---|
| `live` before (main `4fc44b2`, `v0.1.0-28-g4fc44b2f8598`) | 2,847,536 B | `38f914045249948671622688ccf5f71c51d7fcc924475c542c1d9ccd988290bb` |
| `live` after | 2,848,464 B (+928 B) | `89b3cccd66ec4cc7dca18ca0692bd2e69ec0980da9135c051a4d39eea2851116` |
| `live-imu` after | 2,863,584 B | `2746da9e58532199d8300576009f0b195df8dbf790833505ec350616975248c2` |

The `live` source diff is only `health_log.hpp` (the `boot_id` field and an 8-digit hex helper), `board_health.cpp` (`board_boot_id()`, one `esp_random()` per boot, passed to the reset line) and `board_health.h` (its declaration). The hash differs for two reasons: the code, and the version string, which carries the commit. `MFD_IMU` and `MFD_IMU_LOG` stay off in `live`; no `sdkconfig` file changed.

## Board run, `live-imu` (measured, 2026-12-07, 17:00:07Z to 17:12:07Z, 720 s)

Backups first, then only `ota_1` and a temporary `otadata` (sequence 2, selects `ota_1`) were written, both hash-verified. The partition table was as stated (factory 0x10000/3 MiB, ota_0 0x320000/3 MiB, ota_1 0x800000/4 MiB, ota_2 0xc00000/4 MiB), `otadata` was blank. `nvs`, factory, `ota_0`, `ota_2` and the table were never written. `vgate_sim.py` ran from 16:59:46Z; the console was captured without toggling DTR/RTS (the board was reset with esptool 20 s after the simulator started).

- **Boot id:** `health reset_reason=11 reset_name=USB boot_id=4d6b9042` at boot; every digest repeated `boot_id=4d6b9042`. The card file `LOG00053.IMU` was named in all digests.
- **Digest:** 71 lines, first at uptime 16.3 s, last at 719.8 s. Interval min 10.037, median 10.049, max 10.081 s (the writer checks every 100 ms, so it is "10 s plus a little", not exactly 10.000). Block ranges contiguous from 0-43 to 3118-3161. Sums: 79,074 samples, `lost` 0, `missed` 0, `repeated` 0. `sets_per_s` min 110.77, median 110.81, max 110.85. |a| 0.997 to 1.042 g, gyro max 1.3 dps, sensor 33.2 to 34.2 °C (still bench board, so these say nothing about riding).
- **Stability:** no `Guru`, `abort`, backtrace, stack-overflow or `rst:` line; one boot. 71 health lines at 10.00 s (9.99 to 10.01). OBD: link up at 2.7 s, never down, 143 status lines all `link=1`, `connects=1`, `ble_drops`, `timeouts`, `desyncs`, `failed_links`, `stuck`, `write_fail` all 0. `sd_werr` 0, slowest card write 35 ms. Internal heap low-water 41,184 B; `imu_log` stack 2,836 B left at the last status line (2,912 B in the 6-hour soak before the digest, so the digest cost about 76 B of stack; the line buffer is static); `health` stack 864 B left.
- **Not read back from the card:** the `.IMU` header (`text_log=LOG00053.TXT`, `boot_id=`) and the digest lines inside `LOG00053.TXT`: see the fetch failure below. The header keys are covered by the host tests only; on the board the id and file name were seen in the console.

## `live` from this branch, same slot (measured, 17:12Z)

`live-adr019.bin` written to `ota_1`, verify-flash matched. Console: `health reset_reason=11 reset_name=USB boot_id=85549673`, `SD log=on file=LOG00054.TXT`, `MAINT boot=normal slot=ota_1`, `MAINT healthy=1` at 30 s. No `imu` line. The id differs from the previous boot's, as it should. 45 s capture; nothing else compared line by line.

## Card fetch over USB: one failure, stopped as instructed

Checked first: no python, esptool or serial process running. A single process (a small script calling `tools/bike/fetch.py`'s `Board` and `fetch_stem` for stem `LOG00053`) opened COM3 while `live` ran.

- The card listing showed 54 stems; the newest were `LOG00053` (`.IMU` 1,029,229 B, `.TXT` 1,833,465 B) and `LOG00054.TXT` (`live`'s own current log, 64,264 B).
- `LOG00053.IMU` transferred and passed its size and CRC check (1,005 KB in 12.2 s).
- `LOG00053.TXT` **failed** the check: 1,831,929 of 1,833,465 bytes received, CRC mismatch. The script stopped on the exception before saving anything, so no card file was kept, and I did not retry. `summarize.py` and `fetch.py --latest` were therefore not run against real card files.
- **Hypothesis (not tested):** the 1,536 missing bytes are 3 chunks of 512 B; the running `live` prints console lines during the transfer, and a console line interleaved with a transfer line would be dropped by the parser. The earlier failures in the 6-hour record were attributed to other causes; this one happened with one reader on the port and with a closed file, so it is a new observation. Settling it: repeat the fetch with the board at a quiet console (a build with fewer log lines, or `fetch.py` ignoring non-`SDB` lines and retrying a short file), and capture the raw serial bytes of a failing transfer.
- **`--latest` on this card:** every boot creates a new stem, so after any image has booted since the run, the newest stem is that image's own text log (`LOG00054`), not the run's. `--latest` taking both files is covered by host tests (`test_fetch.py`) only.
- The owner can download `LOG00053.*` over Wi-Fi maintenance (I did not use it, and I did not hard-reset the board).

## Restore (measured, 17:15Z)

`ota_1` (4 MiB) and `otadata` written from the pre-run backups, verify-flash matched, and a full read-back of `ota_1`, `otadata` and the partition table is byte-identical to the backups. The board boots `slot=factory` (older `live`, no `boot_id` on its reset line). `nvs` was not written by me; it was not compared after the run.

## Validation commands

```
firmware/build.sh live-imu live
docker run ... g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/<t>.cpp   # every test
python -I -m unittest discover -s tools/bike -p "test_*.py"     # also ble, scanner, maint, imu, fonts, obd(test_vgate_sim), firmware
python tools/imu/decode_imu_log.py LOG00049.IMU                  # the 6-hour soak file: reports block 38,974, 110 sets (0.99 s) missed; block 31,918, one set repeated
esptool ... write-flash 0x800000 <app> 0x310000 otadata-ota1.bin ; verify-flash ; restore from backups
```

## Not covered

The `.IMU` header and digest lines as written to the card; `fetch.py` and `summarize.py` on real card files; `--latest` on the board; the #147 power cut with both files open (ADR-019 item 3 iii); the `odr_hz` header question.
