# LVGL object memory in PSRAM (#3, #57)

Status: Phase A (implementation and emulator stage) done 2026-12-04. **Criteria LP0 to LP7 accepted by the owner on 2026-12-04** (relayed by the coordinating session with the owner's words, "Accept LP0–LP7"), before any board run. The board comparison ran the same day (2026-12-04, Pacific afternoon); results are in [Board stage](#board-stage-2026-12-04).

## Question

The `live` image's lowest free internal heap fell from 77,548 B (gen2, first ride) to 55,400 B (gen3 face, bench), and the SD logger costs about 9 KB more. `CONFIG_LV_MEM_CUSTOM=y` makes LVGL use plain `malloc`, and `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384` sends every request of 16,384 B or less to internal RAM first, so every LVGL object, style and label lives there. Hypothesis (not measured): this is most of the gen3 increase. Can LVGL's object allocations move to the board's 8 MiB PSRAM without hurting refresh time or stability? The draw buffer is out of scope and stays internal (every PSRAM draw-buffer configuration failed in [#34](verification-draw-buffers.md)).

## What was built

| Item | Value |
|---|---|
| `MFD_LVGL_PSRAM` (CMake, default OFF) | LVGL's `LV_MEM_CUSTOM_ALLOC/REALLOC/FREE` become `mfd_lvgl_malloc/realloc/free` (`firmware/waveshare/main/lvgl_psram.c`): `heap_caps_malloc(.., MALLOC_CAP_SPIRAM \| MALLOC_CAP_8BIT)`, falling back to `MALLOC_CAP_INTERNAL \| MALLOC_CAP_8BIT` if that fails. Set project-wide in `firmware/waveshare/CMakeLists.txt`; LVGL 8.3.11's `lv_conf_internal.h` guards these macros with `#ifndef`, so no sdkconfig value changes. |
| `MFD_HEAP_REFRESH_LOG` (CMake, default OFF, independent of the allocator) | `lvp=refresh` line per LVGL refresh (mode, page, pixels, µs from `render_start_cb` to `monitor_cb`), and a 1 Hz `lvp=heap` line (internal 8-bit free/min/largest, internal DMA free/min/largest, PSRAM free/min/largest, allocator counters). |
| Unchanged | `sdkconfig.defaults` and every sdkconfig layer (including ALWAYSINTERNAL and RESERVE_INTERNAL); the draw-buffer code; the `live` variant row. |
| Variants (local only, not in `all` or CI) | `live-lvpsram-base` = `live` flags + `-DMFD_HEAP_REFRESH_LOG=ON`; `live-lvpsram` = the same + `-DMFD_LVGL_PSRAM=ON`. Both keep `-DMFD_SD_CARD=ON -DMFD_SD_LOG=ON`. |

`lvp` refresh lines use the same clock as the existing `refresh_us` (`esp_timer`), so they are comparable with [#34](verification-draw-buffers.md) numbers.

## Builds

Pinned container `espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84`, source commit `4036875313863a671d573037df8e4e11c6d60530` (dirty: false).

| Image | Command | App SHA-256 | `sha256_excluding_build_time` |
|---|---|---|---|
| `live-lvpsram` (first build, emulator-stage commit `4036875`; **superseded, never flashed**) | `firmware/build.sh live-lvpsram` | `fcba998aa6a453cb166385432843fe5419e0b29776b15458347343f8c4679ce5` (2,313,632 B) | `41db4e0a861b266bd3c842b72554b48bfe30b115d1a987b457188252b1d5d951` |
| `live-lvpsram-base` (flashed; commit `d649b99`, dirty false) | `firmware/build.sh live-lvpsram-base live-lvpsram` | `05717df383db91751c097e01a0280d8ed19c015b8a7add826ab9ab7b6e7cb9c9` (2,313,376 B) | `5e41a11ecb640496cf67a61da85c3998d2c1ed6949ebb4ac6934bd8d2743db21` |
| `live-lvpsram` (flashed; commit `d649b99`, dirty false) | same command | `18b7a1f5df039c7b49a58aeeb602eb5d657f7e21a53efc53b82e637384cbdf07` (2,313,632 B) | `5b49179e2b58260ef60c2dd33f45020a710dd528133eb62fd005244939a0127d` |
| emulator, option ON | see below | `2e2054933a40bcc44b3f1688966d3e0d3bc233541e28819bb55463ad088c3c4f` | not recorded (no manifest: built by hand, below) |
| emulator, option OFF | see below | `aa65973dd3b74dd9f1f7bab222135dd368f42b439cc0bbb081f8a83651f3bfdc` | not recorded |

The linker map of `live-lvpsram` places `mfd_lvgl_malloc` and `mfd_lvgl_realloc` in `libmain.a(lvgl_psram.c.obj)`. The emulator images were built from `4036875`, before the stack fix below. Both flashed board images carry app version `v0.0.0-gd649b99eb05c`.

Emulator images (in the `ctx-a6b159735be447f3` build image, from `firmware/waveshare`), one per setting, both with `-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_HEAP_REFRESH_LOG=ON`; the ON image adds `-DMFD_LVGL_PSRAM=ON`; `SDKCONFIG_DEFAULTS=sdkconfig.defaults;../virtual/sdkconfig.qemu.defaults`:

~~~sh
idf.py -B builds/emu-lvpsram-{on,off} -DSDKCONFIG=builds/emu-lvpsram-{on,off}/sdkconfig <options above> build
~~~

## Emulator stage (2026-12-04): measurements

Espressif QEMU `esp_develop_9.2.2_20260417`, run by `firmware/virtual/qemu_run.sh <build> 330 <log> 8` (8 MiB octal PSRAM), both runs in parallel at 2 CPUs each. Raw logs: [`docs/evidence/2026-12-04-lvgl-psram/`](evidence/2026-12-04-lvgl-psram/) (`qemu-on-uart.txt`, `qemu-off-uart.txt`, `summary.csv`). Summary by `python -I tools/lvgl_psram_summary.py <logs> --csv summary.csv`.

**The emulator provides PSRAM:** the boot logs report an octal PSRAM (vendor 0x0d, 64 Mbit); free PSRAM was 7,469,848 B (ON, first sample) and 7,475,792 B (OFF).

**This is not the `live` image.** It is the endurance image (two 116-row draw buffers, no BLE, no phone or OBD, no SD, a flush stub instead of the panel). Its endurance script steps every gen3 mode (Telemetry with its three pages, Speed and RPM, Hybrid, Navigation, Codes) with synthetic swipes. The absolute numbers do not transfer to the board; only the difference between ON and OFF is informative.

Per group, lowest values over the 1 Hz heap lines assigned to the mode/page of the latest refresh line. Internal = 8-bit capable internal heap. "Lifetime min" is the firmware's lifetime minimum, which never rises, so it carries the boot transient.

| Group (ON / OFF) | Internal free, lowest sample | Internal free, highest sample | Internal lifetime min | Largest internal block, lowest | DMA lifetime min |
|---|---|---|---|---|---|
| Telemetry:Health | 99,487 / 83,315 | 99,587 / 95,731 | 44,264 / 41,648 | 31,744 / 31,744 | 36,476 / 33,860 |
| Telemetry:Riding | 99,487 / 83,643 | 99,555 / 94,551 | 44,264 / 41,648 | 31,744 / 31,744 | 36,476 / 33,860 |
| SpeedRpm | 99,487 / 78,987 | 99,555 / 92,099 | 44,264 / 41,648 | 31,744 / 31,744 | 36,476 / 33,860 |
| Hybrid | 99,487 / 78,987 | 99,555 / 93,315 | 44,264 / 41,648 | 31,744 / 31,744 | 36,476 / 33,860 |
| Navigation | 99,487 / 80,131 | 99,555 / 93,719 | 44,264 / 41,648 | 31,744 / 31,744 | 36,476 / 33,860 |
| Codes | 99,555 / 83,447 | 99,555 / 94,619 | 44,264 / 41,648 | 31,744 / 31,744 | 36,476 / 33,860 |

Telemetry:Tuning never appears: the endurance script's 5 s page rotation and the left swipe reached Health and Riding in this 330 s run (no refresh line carried page 2). That page was therefore not exercised on the emulator.

Allocator counters at the last sample (ON): `ps_alloc=39942 fb_alloc=0 ps_realloc=78605 fb_realloc=0` (no request fell back to internal RAM); OFF: all zero. PSRAM lifetime minimum: 7,447,904 B (ON) against 7,475,792 B (OFF), so LVGL used at most about 28 KB of PSRAM here. No `abort`, `panic`, `assert` or `Guru` line in either log; both ran the full 330 s; one dashboard boot each.

Refresh times (µs, render_start_cb to monitor_cb, all refreshes reported 217,156 pixels), emulator, informational only: ON medians 2,401 to 32,423 and OFF medians 11,372 to 31,256 depending on the group (full per-group figures in `summary.csv`). QEMU has no cache or PSRAM timing model and its Telemetry/Codes medians differ by about 8 times between the two images for reasons not investigated; these are not performance evidence.

## Emulator stage: observations (separate from the measurements)

- With the option ON, the steady internal free heap is flat (99.5 KB, ±100 B) in every mode; with it OFF it moves between about 79 and 96 KB with the screen contents. That is 16 to 20 KB more free internal heap on the emulator, in the worst mode.
- The internal **lifetime minimum improved by only 2,616 B** (44,264 against 41,648), because that minimum is set in the first seconds after boot (OFF: 41,648 already at the first `lvp=heap` line, 3.2 s), before the face's steady state. If the board's 55,400 B minimum is also a boot transient rather than a mode-dependent peak, moving LVGL objects will recover much less than the steady-state free figure suggests. This is the main thing the board measurement must show, and the reason the criteria below use both the steady free figure and the lifetime minimum.
- Largest internal block was 31,744 B in both images; LVGL allocations do not set it.
- No visual check is possible here (virtual panel stub). Drawing correctness from PSRAM-resident objects is unverified; the board stage depends on the owner's eyes.

## Board comparison method (proposed, not yet run)

Both images are built from the same commit by `firmware/build.sh live-lvpsram-base` and `firmware/build.sh live-lvpsram` (local only). The currently flashed `live` cannot serve as the baseline: it does not log refresh time.

1. **Conditions, identical for both captures:** the same microSD card fitted and the SD logger on (both variants keep `MFD_SD_CARD` and `MFD_SD_LOG`, so the logger's cost is included); no USB log download while measuring; the real Vgate unpowered; the Vgate simulator (`tools/obd/vgate_sim.py`, [PR #113](https://github.com/SumedhSankhe/interceptor650-mfd/pull/113), fetched from its branch and not merged) linked to the board with the same `--seed` for both runs, exactly one instance; the RE app linked as well, only if the owner is present, and then for both runs.
2. **Flashing:** app image only at `0x10000`; NVS kept (phone bond). The bootloader and partition table are untouched.
3. **Sequence, same for both:** capture the serial console with `tools/cts/bench.py` (no reset after flashing; wait for the boot), then hold each mode and Telemetry page in turn for the same dwell, in the same order, for a fixed total (proposed: 10 min per image, at least 60 s on each of Health, Riding, Tuning, Speed and RPM, Hybrid, Navigation, Codes, while the simulator is polling). Record mode changes with timestamps.
4. **Order:** baseline first, then candidate, back to back in one session (same ambient conditions), then restore `live` and confirm it boots to the dashboard.
5. **Reported per image and per mode/page:** internal 8-bit free (lowest sample and median), lifetime minimum, largest block, DMA-capable free and lifetime minimum, PSRAM free and lifetime minimum, allocator counters, refresh time median, p95 and max for full-panel refreshes, and anything the owner sees on the glass (flicker, tearing, wrong glyphs, a late first frame).
6. **Analysis:** `tools/lvgl_psram_summary.py` over the two raw captures; raw logs and manifests in a new directory under `docs/evidence/`.

## Pass/fail criteria (accepted by the owner, 2026-12-04, before any board run)

The reference is `live-lvpsram-base`, measured in the same session ([#34](verification-draw-buffers.md) used ±10 % against a same-session baseline; this proposal reuses that tolerance for refresh and adds absolute rules for memory).

| ID | Criterion | Rule |
|---|---|---|
| LP0 | Path exercised (precondition) | In the candidate, `ps_alloc` is non-zero and rises while LVGL runs, and `fb_alloc + fb_realloc` is at most 1 % of `ps_alloc + ps_realloc`. In the base, all counters are 0 (or absent). |
| LP1 | No faults | No reset, assert, abort, watchdog, `DMA TX underflow detected`, allocation failure or `ESP_ERROR_CHECK failed` in either capture; exactly one boot per capture; the OBD and phone links behave as in the base (the same connect/poll lines). |
| LP2 | Refresh timing | Full-panel refresh median at most 10 % above the base, p95 at most 10 % above the base, measured per mode/page and over all; no refresh above 2 times the base's maximum. (QEMU gives no information about this; PSRAM reads are the expected cost.) |
| LP3 | Memory benefit | Steady internal free heap (median of the 1 Hz samples after the first 60 s) at least 10 KB above the base, in every mode and page; internal lifetime minimum no lower than the base's, and reported as the number the owner cares about (the emulator suggests it may rise by only a few KB, which would be a result, not a failure). |
| LP4 | Largest block and DMA | Largest internal block and DMA-capable lifetime minimum no lower than the base's. |
| LP5 | Visual check by the owner | No difference in the drawn face in any mode or page, and no flicker or tearing, over the whole sequence (owner's eyes; the emulator cannot check this). |
| LP6 | SD logger | The log file for each run is written with no gap or error lines (SD logger on, card present). |
| LP7 | Restore | After the candidate, `live` is flashed back at `0x10000` with NVS kept, boots to the dashboard, and the phone bond still works. |

Overall: the change is worth adopting only if LP0 to LP7 all pass. Because LP3's lifetime minimum may not improve much (see the emulator observation), the owner may decide the steady-state gain alone is or is not worth the cost; that decision is the owner's and is not part of this record.

## Not done / limits

- Board results are in the next section; their limits are listed there.
- The emulator image is the endurance image, not `live`; Telemetry:Tuning was not exercised in the 330 s runs.
- Emulator timing is not meaningful for refresh time.
- Host tests were not run; no portable code was touched (`firmware/include`, `simulator/`).

## Board stage (2026-12-04)

Everything below is measured on the Waveshare board over COM3. Raw serial captures contain device data (addresses, phone time) and stay outside the repository, in `C:\Users\Sumedh\mfd-private\lvgl-psram-2026-12-04\`; derived summaries are in [`docs/evidence/2026-12-04-lvgl-psram/`](evidence/2026-12-04-lvgl-psram/) (`board-compare-*.txt`, `board-*-summary.csv`). Tools: `tools/lvgl_psram_summary.py`, `tools/lvgl_psram_compare.py`.

### Setup

- Images: `live-lvpsram-base` and `live-lvpsram`, commit `d649b99`, built in the pinned container (table above). Flashed with esptool 5.7.0 (`write-flash`, app only, `0x10000`, `--flash-mode keep --flash-freq keep --flash-size keep`; "Hash of data verified" each time).
- Before the first flash the app (`0x10000`, 3 MiB) and NVS/PHY (`0x9000`, 28 KiB) were read back to private files. The board then ran app `v0.0.0-gcafe06030110`; SHA-256 of the 3 MiB read `edf3f9125a12e62ce01f3db379e30105e22a76977e869ab3d6d0b1482264a8cd`; compile time Dec 4 2026 01:32:09.
- SD logger on, card fitted (`SD card name=USD00 size_mb=60350`), no USB log download during any capture. Real Vgate unpowered. Simulator `tools/obd/vgate_sim.py` from branch `claude/vgate-sim-8723ea` (commit `59e1122`, not merged), one instance, `--seed 42` in every run. RE-app runs: the owner connected the phone and RE app and started a navigation (`POD rx` frames arrived: 370 and 367 in the two RE-app captures).
- Capture: `tools/cts/bench.py COM3 <log> --verbose` (no reset), about 600 s each, with a timed schedule, a beep and a prompt to the owner: 0 to 150 s Telemetry rotating on its own (about 50 s on each page, **not** the 60 s per page the method named, because manual paging pauses rotation for only 30 s), then one swipe up every 90 s: Speed and RPM, Hybrid, Navigation, one more (Codes if shown), back to Telemetry. Codes never appeared (the simulator reports no trouble codes), so the Codes group has no data.
- Order: base without RE app; candidate without RE app; candidate with RE app; base with RE app. The RE-app pair was added at the owner's request ("both ways, once with, once without").

### Attempts that did not count

| Attempt | What happened | Cause |
|---|---|---|
| base, no RE app, first image (commit `4036875`) | Panic reboot at about 180 s: `A stack overflow in task lvp_heap has been detected`. | My diagnostic code: the `lvp_heap` task had a 3,072 B stack. Raised to 8,192 B in `d649b99`; both images rebuilt; the capture repeated. The emulator images carried the 3 KiB stack and ran 330 s without a fault. |
| candidate, no RE app, twice | The board connected to the simulator and dropped within seconds, repeatedly (`write_fail status=270`, disconnect reason `0x216`); no OBD data. | Not established. The same candidate image linked normally in a run minutes later, and the base image linked normally in a run between them. Not attributed to the candidate. |
| base, RE app, first try | The phone reconnected within 5 s of the board restart; the board then failed every connection to the simulator (37 failures, `rc=519`). | Order of links. The repeat kept the phone's Bluetooth off until the adapter link was up (as in the RE-app candidate run) and linked normally. |

The raw logs of these attempts are kept in the private folder (`aborted-*`).

### Raw numbers

Full-panel refresh in µs (render_start_cb to monitor_cb, 217,156 pixels), per group; "steady free" is the median internal 8-bit free heap of the 1 Hz samples after the first 60 s; lifetime minima are the firmware's. Base / candidate. Largest internal block: 31,744 B in every group of both images.

No RE app (`board-compare-noapp.txt`):

| Group | Steady free B | Lifetime min B | DMA lifetime min B | Refresh median µs | p95 µs | max µs |
|---|---|---|---|---|---|---|
| Telemetry:Health | 91,471 / 95,651 (+4,180) | 42,640 / 49,748 | 34,852 / 41,960 | 45,717 / 47,675 (+4.3 %) | 47,683 / 48,953 (+2.7 %) | 51,587 / 53,148 |
| Telemetry:Riding | 91,823 / 95,651 (+3,828) | same | same | 44,741 / 46,694 (+4.4 %) | 47,067 / 47,787 (+1.5 %) | 49,629 / 48,324 |
| Telemetry:Tuning | 91,807 / 95,651 (+3,844) | same | same | 45,506 / 47,474 (+4.3 %) | 47,577 / 48,809 (+2.6 %) | 49,892 / 49,302 |
| SpeedRpm | 84,183 / 95,651 (+11,468) | same | same | 79,420 / 82,446 (+3.8 %) | 83,493 / 84,172 (+0.8 %) | 86,198 / 85,261 |
| Hybrid | 90,635 / 95,651 (+5,016) | same | same | 57,109 / 59,272 (+3.8 %) | 60,473 / 60,332 (-0.2 %) | 64,740 / 61,499 |
| Navigation | 91,879 / 95,651 (+3,772) | same | same | 53,556 / 55,305 (+3.3 %) | 56,458 / 56,686 (+0.4 %) | 60,462 / 57,028 |
| All | | | | 47,654 / 48,640 (+2.1 %) | 80,085 / 82,980 (+3.6 %) | 86,198 / 85,261 |

RE app linked (`board-compare-app.txt`):

| Group | Steady free B | Lifetime min B | DMA lifetime min B | Refresh median µs | p95 µs | max µs |
|---|---|---|---|---|---|---|
| Telemetry:Health | 91,455 / 95,651 (+4,196) | 43,176 / 48,764 | 35,388 / 40,976 | 46,378 / 47,953 (+3.4 %) | 47,758 / 49,161 (+2.9 %) | 49,975 / 53,142 |
| Telemetry:Riding | 91,811 / 95,651 (+3,840) | same | same | 45,348 / 46,853 (+3.3 %) | 46,744 / 48,037 (+2.8 %) | 47,309 / 48,658 |
| Telemetry:Tuning | 91,811 / 95,651 (+3,840) | same | same | 46,192 / 47,634 (+3.1 %) | 47,474 / 48,935 (+3.1 %) | 48,076 / 50,078 |
| SpeedRpm | 84,199 / 95,635 (+11,436) | 43,176 / 48,868 | 35,388 / 41,080 | 80,864 / 83,050 (+2.7 %) | 82,666 / 84,970 (+2.8 %) | 83,861 / 87,759 |
| Hybrid | 90,003 / 95,631 (+5,628) | 43,176 / 48,764 | 35,388 / 40,976 | 65,876 / 67,305 (+2.2 %) | 67,158 / 68,777 (+2.4 %) | 68,004 / 69,041 |
| Navigation | 91,247 / 95,651 (+4,404) | 43,176 / 48,764 | 35,388 / 40,976 | 63,404 / 65,064 (+2.6 %) | 65,023 / 66,345 (+2.0 %) | 65,335 / 66,829 |
| All | | | | 47,323 / 48,594 (+2.7 %) | 81,538 / 83,703 (+2.7 %) | 83,861 / 87,759 |

Allocator counters at the end of the candidate captures: no RE app `ps_alloc=120186 ps_realloc=209594 fb_alloc=0 fb_realloc=0`; RE app `ps_alloc=122817 ps_realloc=209288 fb_alloc=0 fb_realloc=0`. Base images: all zero. PSRAM free lifetime minimum: 5,497,592 B (candidate) against 5,498,580 B (base); both are dominated by the startup animation's PSRAM use, so LVGL's own PSRAM use is not separable here.

Faults: no `Backtrace`, `Guru Meditation`, `abort()`, `rst:0x`, stack-overflow, `DMA TX underflow`, `ESP_ERROR_CHECK` or watchdog line in any of the four counted captures. Each shows one boot, the OBD link steady (`timeouts=0 desyncs=0 ble_drops=0 conn_fail=0` at the last status line) and, with the RE app, the pod link receiving frames until the end.

SD log (LP6), matched to the captures by content: LOG00024 base, LOG00028 candidate, LOG00029 candidate with RE app, LOG00031 base with RE app, fetched over USB after all captures (CRC-checked by the tool; three large files needed one retry). Each is the console text from boot, with the same lines as the serial capture plus the seconds before the capture attached. Spans 639.1, 645.3, 645.4 and 626.7 s; the largest gap between consecutive lines 0.52 s in all four, none above 2 s.

### Results per criterion (accepted thresholds, against the same-session base)

| ID | Result | Evidence |
|---|---|---|
| LP0 | PASS | Candidate `ps_alloc` and `ps_realloc` rose throughout (120,186 and 209,594 at the end); `fb_alloc + fb_realloc` = 0, under 1 %. Base counters zero. |
| LP1 | PASS for the four counted captures; the aborted attempts above are listed, not hidden | No fault lines; one boot each; the OBD and pod links behaved as in the base. The counted captures are not the first attempts. |
| LP2 | PASS | Per group the median is at most +4.4 % and p95 at most +3.1 % above the base (range -0.2 to +3.1 % for p95); all-refresh median +2.1 % (no RE app) and +2.7 % (RE app); no refresh above twice the base maximum (largest candidate/base maximum ratio 1.05). |
| LP3 | **FAIL** | The steady free heap is above the base by +3.8 to +5.6 KB in Telemetry (all three pages), Hybrid and Navigation; only Speed and RPM exceeds +10 KB (+11.5 KB). The rule asks for at least +10 KB in every mode. The lifetime minimum rises (+7,108 B, 42,640 to 49,748, no RE app; +5,588 B, 43,176 to 48,764, RE app) and is not lower. |
| LP4 | PASS | Largest internal block 31,744 B in both; DMA-capable lifetime minimum higher (34,852 to 41,960 B; 35,388 to 40,976 B). |
| LP5 | PASS (owner) | After each capture the owner reported nothing wrong on the glass (no flicker, tearing or wrong glyphs; numbers and navigation data showed) in all four counted captures. The three aborted attempts had no data and were not judged. |
| LP6 | PASS | See above. |
| LP7 | PASS | The original app was written back at `0x10000` ("Hash of data verified", `verify-flash` digest matched). NVS/PHY (`0x9000`) read back after the whole session is byte-identical to the read before it (SHA-256 `66a4874815aeb2d63b343bd29c7aaca905ac2141f840bc0c3375e5ec5c3e4384`). A 25 s boot capture shows the dashboard stepping (`first_dashboard_ms=4966`, no `lvp` lines). The owner confirmed afterwards that the phone connects to the restored board (2026-12-04). |

**By the accepted rule the candidate does not pass: LP3 fails.** The other criteria pass. LP3 stays FAIL; see the owner decision below.

### Observations (interpretation, separate from the measurements)

- The candidate's steady internal free heap is flat at 95.6 KB in every mode, while the base moves with the screen (84 to 92 KB). LVGL's object memory therefore costs about 4 KB (simple screens) to 11 KB (Speed and RPM) of internal heap on the board. The hypothesis that LVGL's objects are most of the gen3 increase (22,148 B between the gen2 and gen3 lifetime minima) is **not** supported: the board's steady gain is 4 to 11 KB.
- The lifetime minimum is a boot-time figure again: it rose by 5.6 to 7.1 KB. In this session both images sit at 42 to 49 KB because they run the adapter link with the simulator, the SD logger and the 1 Hz instrumentation. The original `live` shows 55,400 B 30 s after boot with no link or phone (the restore capture's `mfd: step=` lines), the same figure as the bench measurement in the brief. The two are not comparable; comparing `live` with a candidate would need the same links.
- The refresh cost is 2 to 4 % here, far below the 12 to 22 % of PSRAM draw buffers in #34, plausibly because LVGL's objects are read through the cache rather than written as pixels (not tested).
- Speed and RPM is where the benefit is largest (+11.4 KB) and where the base's free heap is lowest (84 KB).
- Whether 4 to 11 KB of steady internal heap, a 5.6 to 7.1 KB higher lifetime minimum and a 2 to 4 % slower refresh are worth adopting is the owner's decision; the pre-registered rule says no.

### Limits

- Codes mode never appeared. Telemetry pages were shown by rotation, not held manually.
- The simulator is not the real adapter; both images ran the same seed.
- Four counted captures of about 600 s: one per image per condition. No repeats, so no run-to-run variance is available.
- The three aborted attempts and two short link checks (base and candidate, 60 to 80 s each) are in the private folder; the link checks are not in the numbers above.
- The phone's reconnection after the restore rests on the owner's report, not on a log.

### Owner decision (2026-12-04): adopted into `live` despite the LP3 fail

The owner decided to adopt the change in the `live` image although LP3 failed against the pre-registered rule (relayed by the coordinating session; the owner's voice message, transcribed: "for other places, I think that much of a difference is not going to make any difference visually. So maybe this test is not a fail, but uh, we can pass this and incorporate these changes into the live image."). The reasons: the 2 to 3 ms refresh cost is not visible, and the 4 to 11 KB steady and 5.6 to 7.1 KB lifetime-minimum gains are worth having. The LP3 verdict above is **not** changed.

Consequences, recorded here:

- `firmware/build.sh`: the `live` row now carries `-DMFD_LVGL_PSRAM=ON`. It does **not** carry `-DMFD_HEAP_REFRESH_LOG=ON`, so the `lvp` diagnostic task and log lines stay out of the ordinary image. `live-lvpsram-base` and `live-lvpsram` stay as local-only variants.
- The image has not been flashed with this change: the board is back on its original image, and the owner decides when to flash. See the build record below.
- Open risks: the two candidate runs that did not link to the simulator are unexplained (not shown to be caused by the change); Codes mode was never exercised on the board with the option on; one run per condition. The first rides on the new `live` should watch the OBD link (`OBD status` lines: `link`, `timeouts`, `ble_drops`, `conn_fail`).

### `live` with the option, built and flashed (2026-12-04)

The first `live` build with `-DMFD_LVGL_PSRAM=ON` (from `3732063`) **failed to link**: `undefined reference to mfd_lvgl_malloc`. Cause: with `MFD_HEAP_REFRESH_LOG` off, nothing in the `main` component references `lvgl_psram.c`, so the linker did not extract its object from `libmain.a`, and the LVGL archive that needs it is linked after. `live-lvpsram` had only linked because the diagnostics reference that file. Fixed in `5d7deee` (`-u mfd_lvgl_malloc` in `firmware/waveshare/main/CMakeLists.txt`, plus an unused-variable warning).

Builds from the clean, pushed commit `5d7deee05489` (`firmware/build.sh live live-lvpsram`, pinned container, dirty false, app version `v0.0.0-g5d7deee05489`):

| Image | App SHA-256 | `sha256_excluding_build_time` | Notes |
|---|---|---|---|
| `live` | `8ad3621dd847f8de3e498e77f435a4c616fd36b39ceb9ea1b60d963330879b30` (2,312,704 B) | `08c8bf4033d923e096b1554c15fb293e8a91ec79a7c8d0cb050c528dc9bcc697` | options: the `live` flags + `-DMFD_LVGL_PSRAM=ON`; `mfd_lvgl_malloc` is in the map (`.text.mfd_lvgl_malloc`); no `mfd_lvp_` symbol; manifest and `THIRD_PARTY_NOTICES.txt` (194,252 B) generated |
| `live-lvpsram` | `a31dc8a581a26e27efc4d5b0d86fb2ad772e0f6083c01b8a3b24eb96595cf489` (2,313,632 B) | `737768030db8842ed5305aa54b88bd6b22819f8f8e88dad3fc33e8972e69c2ac` | build check only; not left on the board |

The board comparison above ran on `d649b99` images; `5d7deee` adds only the link flag and a warning fix to the candidate.

**Flashed:** `live` (commit `5d7deee05489`, app SHA-256 `8ad3621dd847f8de3e498e77f435a4c616fd36b39ceb9ea1b60d963330879b30`), app only at `0x10000` ("Hash of data verified"); bootloader, partition table and NVS untouched. Authorized by the owner via the coordinating session ("once the live and test images have been correctly verified, you can flash them to the board").

**Check on the board** (`tools/cts/bench.py COM3 --verbose`, no reset, the Vgate simulator (one instance, seed 42), phone Bluetooth off until the end; SD logger on, card fitted; about 240 s):
- One boot (one `app_init: App version v0.0.0-g5d7deee05489`), first dashboard refresh 4.3 s after boot, `OBD link up` at 6.5 s, no fault line (no `Backtrace`, `Guru Meditation`, `abort()`, `rst:0x`, stack overflow or watchdog), no `lvp=` line (diagnostics are out).
- Last `OBD status`: `acq=polling link=1 ecu=1 timeouts=0 desyncs=0 ble_drops=0 conn_fail=0 failed_links=0`.
- Free internal heap (the `mfd:` line, `MALLOC_CAP_INTERNAL`, 362 samples after 60 s): 100,475 to 104,591 B, median 104,591; lifetime minimum 57,704 B. These are not comparable with the `lvp` figures above, which use the 8-bit capability and include the diagnostics task and its logging.
- PSRAM: `psram_free=6026556 psram_min=5497592`, as in the candidate captures.
- The owner switched the phone's Bluetooth on afterwards and confirmed the phone/RE app reconnects and the screen looks right.
