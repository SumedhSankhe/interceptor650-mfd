# LVGL object memory in PSRAM (#3, #57)

Status: Phase A (implementation and emulator stage) done 2026-12-04. **Criteria LP0 to LP7 accepted by the owner on 2026-12-04** (relayed by the coordinating session with the owner's words, "Accept LP0–LP7"), before any board run. The board comparison had not run when this was committed.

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
| `live-lvpsram` | `firmware/build.sh live-lvpsram` | `fcba998aa6a453cb166385432843fe5419e0b29776b15458347343f8c4679ce5` (2,313,632 B) | `41db4e0a861b266bd3c842b72554b48bfe30b115d1a987b457188252b1d5d951` |
| `live-lvpsram-base` | not built yet (board stage) | | |
| emulator, option ON | see below | `2e2054933a40bcc44b3f1688966d3e0d3bc233541e28819bb55463ad088c3c4f` | not recorded (no manifest: built by hand, below) |
| emulator, option OFF | see below | `aa65973dd3b74dd9f1f7bab222135dd368f42b439cc0bbb081f8a83651f3bfdc` | not recorded |

The linker map of `live-lvpsram` places `mfd_lvgl_malloc` and `mfd_lvgl_realloc` in `libmain.a(lvgl_psram.c.obj)`. The `live-lvpsram` build did not boot on any device in Phase A.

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

- No board measurement, no real-link measurement, no visual check. Phase B waits for the owner's acceptance of the criteria and for the Vgate simulator.
- `live-lvpsram-base` has not been built.
- The emulator image is the endurance image, not `live`; Telemetry:Tuning was not exercised in the 330 s runs.
- Emulator timing is not meaningful for refresh time.
- Host tests were not run; no portable code was touched (`firmware/include`, `simulator/`).
