# Board health log, first slice (#151, logging only)

Status: implemented and built 2026-12-06; **bench-run once on the board on 2026-12-06 (UTC 2026-12-07), 12 minutes with the option and 12 minutes without, against the Vgate simulator, no phone** (section "Bench run" below). The phone link, a real adapter, a ride and the watchdog behaviours are not covered. The owner approved this slice on 2026-12-06 as an exception to the hardware-validation freeze. It covers logging to the SD ride log only. `BAT_ADC`, protective actions, limits and any display output are out of scope and not started.

Separation used below: *measurement* is something read from a build or a run; *design* is what the code is written to do; *not verified* is everything that needs the board.

## What was built

| Item | Value |
|---|---|
| Option | `MFD_HEALTH_LOG` (CMake, default OFF), set in the `live` row of `firmware/build.sh`. Needs `MFD_OBD_PHONE` and `MFD_SD_LOG`; configuration fails otherwise. |
| Code | `firmware/waveshare/main/board_health.cpp`; small accessors in `sd_log.c`, `vgate_bench.c` and `cts_bench.c`; two calls in `app_main` (`panel.c`). All of it is compiled out with the option off. |
| Format | `firmware/include/mfd/health_log.hpp` (portable, no printf) and `firmware/test/health_log_test.cpp`. |
| Reader | `tools/bike/summarize.py`: a "Board health" section, tested in `tools/bike/test_summarize.py`. |
| Boot count | None kept in `live` today (a search for one found only the coexistence bench's `boots=`), so none is printed and none was added. |

## Line format

One line at boot, early in the log:

~~~text
health reset_reason=<esp_reset_reason() value> reset_name=<name> boot_id=<8 hex digits>
~~~

`boot_id` was added by ADR-019 (2026-12-07): one `esp_random()` word per boot, repeated in the IMU sidecar header and digest so the files of one boot can be paired. Lines written before then end after `reset_name`.

One line every `kIntervalMs` = 10,000 ms (field order is fixed). Fields in order: `uptime_ms`, `int_free`, `int_min`, `int_big` (internal 8-bit heap: free, lifetime minimum, largest free block, bytes), `psram_free`, `psram_min`, `psram_big`, `chip_temp_c`, `sd`, `sd_werr`, `sd_wslow_ms`, `sd_free_kb`, `obd`, `obd_disc`, `obd_rssi`, `phone`, `phone_disc`, `phone_rssi`.

Illustrative shape only (invented values, from the host test, not a reading):

~~~text
health uptime_ms=123456 int_free=55400 int_min=52000 int_big=30000 psram_free=7000000 psram_min=6900000 psram_big=6500000 chip_temp_c=45.3 sd=on sd_werr=0 sd_wslow_ms=12 sd_free_kb=15000000 obd=up obd_disc=2 obd_rssi=-61 phone=down phone_disc=1 phone_rssi=-
~~~

Rules, each pinned by the host test:
- A value that could not be read is `-`, never `0`. A real zero prints as `0`.
- `chip_temp_c` is the temperature of the chip (ESP-IDF `temperature_sensor`), one decimal, not the air. The driver's measurement range is set to 20–100 °C because the driver needs one; that is a calibration choice, not a limit.
- `sd` is `on` (a log file is open), `off` (logging stopped or no card) or `-` (mount still pending). While not `on`, the other `sd_*` fields are `-`.
- `sd_werr` counts a short `fwrite` and a failed `fflush` or `fsync`, cumulative since boot. `sd_wslow_ms` is the slowest timed `fwrite` chunk or `fflush`+`fsync` since the previous line (`-` if none was timed). `sd_free_kb` is refreshed by the SD writer task about every 60 s, so it can be up to a minute old.
- `*_disc` counts disconnects of an established link since boot. `*_rssi` (dBm) is printed only while the link is `up` and the query succeeded.
- Widest possible line 342 B, typical 257 B (host test output).

## Interval

10 s. About 360 lines per ride hour. Fine enough to place a link drop or a heap step within a ride, slow enough that the sampling work (below) is negligible by inspection. It is a choice, not a measurement; the owner may change it after the bench run (one constant).

## Independence (design, not measured)

- One task, `health`, priority 1, 4,096 B stack, not pinned: the same priority as the SD writer and the existing heap monitor. Sampling is on its own clock (`vTaskDelayUntil`). It is created at the point where `mfd_lvp_start` is, after the dashboard is up; the boot line is printed from `app_main` before that.
- Per sample it does two `heap_caps_get_info` walks (each holds that heap's lock for the walk), one temperature register read, loads of counters that other modules already keep, and the SD figures. The SD figures cost the card nothing: the writer task records them while it works, and the health task only reads them.
- Link state is read from cached host state: the adapter's `conn` and `n_drops` (`vgate_link_health`), the phone's `conn` and a new disconnect counter (`cts_phone_health`). No OBD request of any kind is made, and nothing is sent to the adapter or the phone.
- **RSSI is the one call that touches the Bluetooth host.** `ble_gap_conn_rssi()` sends an HCI Read RSSI command to the *local controller*, which answers with the RSSI it already measured on received packets. No packet goes over the air, but it is one HCI command per link that is up, per 10 s, through the host's shared command path. It is only issued when the link is up. If the bench shows it affecting either link, drop the RSSI fields; the rest does not depend on it.
- The first `esp_vfs_fat_info` call (free space) can scan the FAT if the card has no valid free-cluster record. It runs in the SD writer task before the log file opens, and its duration is logged once as `health sd_free_first_ms=<n>`. It has not been measured. If it is slow, log start is delayed (the console ring buffers meanwhile); display and telemetry are not involved.

## Watchdog audit (`live`, code and sdkconfig only; nothing was triggered)

Source of the settings: the generated `sdkconfig` of the `live` build (SHA-256 `687658c4da628711286c12d5b33eaeb5ff9e25ac6e01d287faf952e4d6730e9b`, the same in both builds below). **No project sdkconfig layer sets any watchdog, panic or brown-out option** (`grep` over `sdkconfig.defaults` and the four layers `live` uses finds none), so every value below is the ESP-IDF v5.5.6 default as resolved for this configuration. ESP-IDF source references are to `/opt/esp/idf` in the pinned build image.

| Watchdog | Timeout | Watches | When it fires | Evidence |
|---|---|---|---|---|
| Bootloader RTC watchdog | 9,000 ms (`CONFIG_BOOTLOADER_WDT_ENABLE=y`, `CONFIG_BOOTLOADER_WDT_TIME_MS=9000`, sdkconfig lines 477–479) | Start-up code, from the bootloader until the app turns it off. `CONFIG_BOOTLOADER_WDT_DISABLE_IN_USER_CODE` is not set, so the IDF start-up code disables it itself (`components/esp_system/startup_funcs.c`, `init_disable_rtc_wdt`, run at the secondary init stage). | Hardware reset; the next boot reports `WDT` (7) through `esp_reset_reason()` (`reset_reason.c`, RTC WDT cases). Whether the app's own start-up ever approaches 9 s is not known; the log shows start-up time only indirectly. | sdkconfig; IDF source |
| Interrupt watchdog | 800 ms (`CONFIG_ESP_INT_WDT=y`, `CONFIG_ESP_INT_WDT_TIMEOUT_MS=800`, `CONFIG_ESP_INT_WDT_CHECK_CPU1=y`, lines 1733–1735; the Kconfig default is 800 with PSRAM, 300 without) | The FreeRTOS tick interrupt on both cores: interrupts disabled or a spin for too long. | The panic handler runs; `CONFIG_ESP_SYSTEM_PANIC_PRINT_REBOOT=y` (line 1702) with a 0 s delay (line 1705) prints the panic and reboots. The panic path sets a hint (`panic.c`, `PANIC_EXCEPTION_IWDT`), so the next boot should report `INT_WDT` (5). | sdkconfig; IDF source |
| Task watchdog | 5 s (`CONFIG_ESP_TASK_WDT_INIT=y`, `CONFIG_ESP_TASK_WDT_TIMEOUT_S=5`, lines 1737 and 1739) | The idle task on core 0 and on core 1 (`CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0=y`, `…CPU1=y`, lines 1740–1741), i.e. a task that starves idle for 5 s. No project code subscribes a task (`grep` for `esp_task_wdt` in `firmware/waveshare/main` finds nothing). | **It does not restart the board.** `CONFIG_ESP_TASK_WDT_PANIC` is not set (line 1738), so a timeout prints the starving tasks to the console and the system carries on. There is no reset and no reset reason to record. A task that starves idle for good stays starved. | sdkconfig; IDF `Kconfig` (`ESP_TASK_WDT_PANIC`, default n) |
| Panic and fault handler (not a timer) | n/a | Exceptions, `abort()`, failed asserts. | Same path as the interrupt watchdog: print and reboot, `PANIC` (4) next boot. | sdkconfig line 1702 |
| Brown-out detector (not a watchdog) | `CONFIG_ESP_BROWNOUT_DET=y`, level setting 7 (lines 1513 and 1521), interrupt mode | The chip's supply. | Reset; next boot reports `BROWNOUT` (9). The voltage at level 7 was not looked up and is not claimed here. | sdkconfig |
| Project: stuck-connect (adapter) | 8 s (`VGATE_CONNECT_STUCK_US`, `vgate_bench.c:52`); a second 8 s pass releases a still-pending attempt | A central connect that gets no connect event. | Cancels the attempt, then releases it and marks the link lost (`vgate_bench.c:588–604`); the scan restarts. At most about 16 s. No board reset. | source |
| Project: discovery timeout (adapter) | 10 s (`VGATE_DISCOVER_US`, `vgate_bench.c:53`) | GATT discovery after connect. | Drops the link (`vgate_bench.c:606–609`). No board reset. | source |
| Project: OBD request deadline | 8 s for the first `0100`, else 2 s, plus 2 s grace (`obd_acquisition.hpp:85–87`) | A silent adapter or ECU. | Three consecutive missed deadlines, or no prompt in the grace window, drop the link and reconnect (`obd_acquisition.hpp:96`, `:397`). No board reset. | source |
| Project: advertising hold | 20 s (`ADV_HOLD_MAX_MS`, `cts_bench.c:83`) | The phone-side advertiser held off during an adapter connect (#126). | Ends the hold and resumes advertising (`cts_bench.c:343–346`). No board reset. | source |
| Project: phone authentication deadline | 60 s (`AUTH_DEADLINE_MS`, `cts_bench.c:74`) | An unencrypted phone link. | With `MFD_POD_LISTEN` (in `live`) it only logs `auth-timeout=1 link-kept=1`; the link stays (the RE app's link is unencrypted by design). | source |

Findings from the audit (no change made):
- The only watchdogs that end in a restart with a recorded reason are the interrupt watchdog (through the panic path), the brown-out detector, and the bootloader RTC watchdog during start-up. A hung task is *not* restarted: the task watchdog is report-only in this configuration. Whether that is the wanted behaviour is an owner decision for the #151 protection discussion; this slice changes nothing.
- None of the above has been triggered on the board. The #151 acceptance item "each with a test that shows the restart and the recorded reason" is a later bench task, and the table's reset names are expectations from source.
- The new reset-reason line would show a restart by the bootloader watchdog, the interrupt watchdog, the brown-out detector or a panic (`WDT`, `INT_WDT`, `BROWNOUT`, `PANIC`); it shows nothing for a task-watchdog timeout, which does not reset.

## Builds

Pinned container `espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84` (ESP-IDF v5.5.6), `firmware/build.sh live`, 2026-12-06. The "with" build is the commit that carries the feature; the "without" build is the same tree with `-DMFD_HEALTH_LOG=ON` removed from the `live` row (so its manifest says `dirty: true`; nothing else differed).

| Image | Manifest commit | dirty | App size | App SHA-256 | `sha256_excluding_build_time` |
|---|---|---|---|---|---|
| `live`, `MFD_HEALTH_LOG=ON` | `427dd6493b9899eede12d3a902fda794752a8e97` | false | 2,353,776 B | `23fe1cbabc84d07d46a6302a0b7656a2778366740b2fa7692724a81b351529bf` | `9f2bdf371e96c74f70623f22c3161b42fb438ecc62ef679c85927b995c421595` |
| `live`, option removed | `427dd6493b9899eede12d3a902fda794752a8e97` | true | 2,343,248 B | `0858e192229b85cd8a005ae1125193b2218ebecba3418af0534f5c2981495d95` | `4d0f8a2c05072b556a6fa8391cc563592a237c85ca97a41d93cf6caf8908aba7` |

- **App size cost: +10,528 B (+0.45 %)**, including a 6-byte longer `-dirty` version string in the other image. The factory slot is 3 MiB (`partitions.csv`), so the app is 74.8 % of it with the option on.
- Both builds finished without errors. The build log has pre-existing warnings in other files (`gen3_face.cpp`, `startup_animation.c`); none from the files changed here.
- Not compared: a build of unmodified `main`. So "the option off changes nothing in the binary" is **not** shown; only that the option adds 10.5 KB.

## Cost in log size (computed)

A typical line is 257 B (host test); with the logger's `+SSSS.mmm ` stamp (10 B), the ESP-IDF prefix `I (ms) health: ` (about 20 B) and the newline it is about 288 B. At 10 s that is 360 lines, **about 103,680 B (101 KiB) per ride hour**, plus one reset line per boot. This is arithmetic from the format, not a measured log. The same lines go to the USB console.

## Tests run

| Command | Result |
|---|---|
| `g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/health_log_test.cpp` then run (inside the pinned build image, g++ 13.3.0, because the host had none) | `health_log_test: all passed` (widest 342 B, typical 257 B, 103,680 B per hour) |
| `python -m unittest discover -s tools/bike -p "test_*.py"` | `Ran 15 tests ... OK` (includes the two new `test_summarize.py` cases) |
| `firmware/build.sh live` (twice, above) | built; manifests above |

`.github/workflows/host.yml` now compiles and runs `health_log_test` with the other host tests. The rest of the C++ suite was not re-run: no shared header was changed.

## Bench run (2026-12-06 Pacific; logs 2026-12-07 UTC)

Setup. Board on USB (COM3), microSD fitted. Adapter: `tools/obd/vgate_sim.py` on the same PC (synthetic values; the board linked to it as to the Vgate). Phone: not exercised (no iPhone), so the phone fields read `down` throughout. Console captured with no reset (DTR and RTS low); card file fetched with `tools/bike/fetch.py`. Raw logs stay private (`~/mfd-private`); only the figures below are recorded.

Board state found. The board did **not** boot the factory slot: the partition table was newer than `main`'s (factory 0x10000/3 MiB, ota_0 0x320000/3 MiB, ota_1 0x800000/4 MiB, ota_2 0xc00000/4 MiB) and `otadata` (sequence 5, valid) selected `ota_1`, which held `v0.1.0-34-gb15448a7c3fa` (compile time 16:12:35, 2026-12-06), a `mfd:`-line image from other work. Owner decision (option A): test in `ota_1` only. Backups taken first, outside the repository: app region, `nvs`, partition table, `otadata`, and `ota_1` read twice (identical SHA-256 `61dbaf29…bdee2`). Only `ota_1` was written (`esptool write-flash 0x800000`, hash verified each time); `otadata`, the partition table, `nvs`, the factory slot, `ota_0` and `ota_2` were not written by me.

Images (same commit, same sdkconfig; the stack line was added in `2a84dbe`): with the option 2,353,888 B, `a34ac65fcf536e88d122c97f8c64df019d3ab60faeb7bd776bd1731e302e6813`; without 2,343,248 B, `6df8199097043456687ecd77ba53116ff47383c4a37c526535bd4f1e0356e4a4` (built with `-DMFD_HEALTH_LOG=ON` removed from the `live` row, so dirty).

| Reading | With option | Without option |
|---|---|---|
| Run length (console capture) | about 12 min (74 health lines in the card file) | about 12 min |
| Reset reason at boot | `reset_reason=11 reset_name=USB` (the esptool reset), first line of the card file at +0.051 s | n/a |
| `health sd_free_first_ms` | 0 (the free-space call was instant; the card has a valid free-cluster record) | n/a |
| `chip_temp_c` | 35.9 to 39.9 (chip, not ambient; bench, open air) | n/a |
| `sd_werr` / slowest write per interval | 0 / 6 to 15 ms | n/a |
| Adapter link | up on all 74 lines, 0 disconnects, RSSI -63 to -42 dBm (simulator on the same PC, so these dBm say nothing about the bike) | link up, 0 `ble_drops`, 0 timeouts |
| Phone link | down on all lines, 0 disconnects (not exercised) | not exercised |
| `OBD status` timeouts / `ble_drops` / `conn_fail` | 0 / 0 / 0 over 149 status lines | 0 / 0 / 0 |
| Errors (`E (` lines, nonzero `rc=`) | none; `summarize.py`: "error/crash lines 0" | none seen |
| Health task stack, free at its low point | **912 B of 4,096 B** (1,104 B for the first 5 min, then 912 B), once a minute | n/a |
| Internal heap, steady state after 120 s (`mfd:` line `free=`, about 1,200 samples each) | min 86,987, median 92,135, max 95,847 B | min 92,143, median 97,283, max 101,635 B |
| Internal heap lifetime minimum (`min=`) | 45,216 B | 41,596 B |
| Largest internal block | 31,744 B (both) | 31,744 B |

**Runtime memory.** The steady-state free internal heap is **about 5.1 KB lower with the option** (median 92,135 vs 97,283 = 5,148 B; minimum 86,987 vs 92,143 = 5,156 B). That is the 4,096 B stack, its control block, the line buffer and the temperature driver, as expected. The lifetime minimum does **not** show it: it was 45,216 B with the option and 41,596 B without, so it is set by a start-up transient that varies from boot to boot, not by the steady state. Other boots in these sessions: 40,912 B (the original `ota_1` image, at the first look) and 40,924 B (that image after restore). One run each cannot separate the option's effect on that start-up low point; the steady-state figure is the one to use. These start-up minima are all below the "55,400 B" bench figure quoted in HANDOFF, which was measured on another image and set-up.

**Links.** With the RSSI query running every 10 s on the adapter link: no new `rc=` errors, no extra OBD timeouts, no link drop over 12 minutes (the without run also had none). The phone-link RSSI path was not exercised, so `ble_gap_conn_rssi()` on that link is untested. A longer run, and a run with a real adapter and phone, remain.

**Not claimed:** any effect on rendering time (no refresh log was captured), or on the pod link.

Review points handled:
- The health task calls `ble_gap_conn_rssi()` from its own task rather than the host task; this run saw no sign of interference on the adapter link, as above.
- The stack high-water line `health stack_hwm_bytes=<n>` is now permanent (once a minute); 912 B free is a margin, not a large one.
- When a card write fails, the logger stops writing, so the line carrying `sd_werr` can no longer reach the card: the count then reaches the USB console only. That is acceptable (the line could not be saved anyway), and it means `sd_werr` in a card file is usually 0 by construction, except for a failed `fflush` or `fsync` while logging continues.
- The task-watchdog finding (report-only, not a reset) is information for the owner; nothing was changed.

Restore. `ota_1` was written back from the backup and checked: `esptool verify-flash` "Verification successful (digest matched)". The factory slot verifies against its backup. `otadata` is byte-identical to the backup. The board boots the original image (`mfd:` lines, `reset_reason=11`, no `health` lines). **`nvs` differs from its backup** (pages 2, 3 and 5 of 6 changed; I never wrote `nvs`): the running firmware writes to it at runtime, and which image did it, or what changed, is not established. The pre-run backup is kept. Whether a phone bond is still present was not checked (no phone).

## Overlap with draft PR #149 (Wi-Fi maintenance, #116)

This work is independent of #149: it does not use its code and `main` has none of it. Both read `esp_reset_reason()`; each prints its own. A trial `git merge-tree` of this branch against the head of #149 on 2026-12-06 auto-merged `panel.c`, `cts_bench.c`, `vgate_bench.c`, `main/CMakeLists.txt` and `waveshare/README.md`, and conflicted in two files only: `firmware/build.sh` (both edit the `live` row) and `.github/workflows/host.yml` (adjacent lines). Whichever merges second needs a trivial rebase of those two files. `sd_log.c` is not touched by #149.

## Not verified (needs the board)

First real resets recorded 2026-12-08: two `INT_WDT` resets while riding, each on the reset line of the next boot with its own `boot_id`, and health lines every 10 s through the ride ([ride record](../rides/ride-2026-12-08.md)). The cause is not known.

- (Superseded by the bench run above: the image boots and runs against the simulator.)
- That the reset line appears once per boot and is the first board line in the SD file, and the reset names for real resets (power-on, brown-out, watchdog, panic).
- That `chip_temp_c` reads at all. The sensor is untested in this project; the driver may fail to install, in which case the field is `-`. Its accuracy, and how the value relates to the housing and ambient, are unknown.
- The 10 s task's effect on rendering, OBD timing, the pod link and the phone link, including the HCI RSSI command, `heap_caps_get_info` lock time and the first `esp_vfs_fat_info` scan.
- That `sd_wslow_ms`, `sd_werr` and `sd_free_kb` behave as described on a real card, including after a card is removed or fails.
- **Runtime memory change.** Measured once, see the bench run (about 5.1 KB lower steady-state free heap with the option). Before the run it was an expectation: the task adds a 4,096 B stack plus its control block from internal RAM, a 385 B line buffer and the temperature driver's allocation, so the internal-heap minimum should fall by about 5 KB from the current bench low of about 55 KB. Treat that as a hypothesis until the run below.
- RSSI values (including whether the Vgate or the phone link reports sensible dBm), and that the link states and disconnect counts match the existing `OBD` and `CTS link=` lines.
- The watchdog table's behaviours, all of it. Nothing was triggered.
- Whether the 10 s interval is the right one.

## Owner bench steps (runtime memory and first readings)

Follow the base-image rules in [HANDOFF](../../HANDOFF.md#firmware-build-handoff-48): the board is restored to `live` afterwards, and `nvs` is kept.

1. Back up the app region and `nvs` (read them with `esptool`, as in the earlier bench procedures). Build with `firmware/build.sh live` (the row now includes the option) or take the CI artefact; the app is `firmware/waveshare/builds/live/interceptor650_mfd.bin`.
2. Flash the app only, at `0x10000` (`python -m esptool --chip esp32s3 write_flash 0x10000 firmware/waveshare/builds/live/interceptor650_mfd.bin`). Do not write `nvs`.
3. Power the board (USB or the harness) with the card fitted, the Vgate powered and the phone connected as usual. Capture the console with no reset: `python tools/cts/bench.py` (opens the port with DTR and RTS deasserted); keep the log outside the repository. Run at least 10 minutes, then fetch the card file with `python tools/bike/fetch.py`.
4. Check, in the capture and the card file: one `health reset_reason=` line near the top; a `health uptime_ms=` line every 10 s; `health sd_free_first_ms=`; `chip_temp_c` a number or `-`.
5. Compare the **internal-heap minimum** (`int_min`, and the existing `OBD status` line's heap field) against the same run of the image without the option (build `live` from the commit before this change, or with `-DMFD_HEALTH_LOG=ON` removed from the `live` row) and against the current bench low of about 55,400 B. Report the difference in bytes.
6. Run `python tools/bike/summarize.py <card file>` and read the "Board health" section.
7. Watch the dashboard and the OBD readings during the run for any change against a run without the option (visible stutter, extra `OBD` timeouts, phone or adapter drops). Compare `obd_disc` and `phone_disc` with the `OBD link` and `CTS link=0` lines.
8. Restore `live` as the normal image afterwards.

Raw captures stay private; record readings and dates in this file when the run is done.
