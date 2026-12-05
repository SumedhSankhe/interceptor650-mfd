# Speed and RPM redraw investigation

Status: code analysis, emulator measurements and one board comparison done on 2026-12-04. The option is default-off in CMake and is enabled in the `live` variant of `firmware/build.sh` (owner decision, 2026-12-04, after the board comparison); the board was returned to its previous `live` image after the comparison and has not been flashed with the option in `live`.

Question from the owner: does the gen3 Speed and RPM mode redraw the whole 466 × 466 panel on every data update, and would updating only what changed make its refresh faster? Board refresh medians from the LVGL-in-PSRAM measurement (reported to this work by the session that owns it; not re-measured here) were about 45–47 ms on the Telemetry pages, 53–57 ms on Navigation and Hybrid and 79–81 ms on Speed and RPM, with every refresh reporting 217,156 pixels (466 × 466).

## Measurements

### Code facts (read from source at `77bd886`; LVGL 8.3.11 from the pinned vendor checkout)

- Every render goes through `gen3_face_render` (`firmware/waveshare/main/gen3_face.cpp`). For every mode except Codes it calls `lv_obj_clean(scr)`, sets the screen background style, then builds the whole mode again (`draw_speed`, `draw_telemetry`, `draw_navigation`, `draw_hybrid`) and the clock. Nothing is retained between renders.
- Speed and RPM builds 32 `lv_arc` objects (30 RPM segments and 2 meter bands, each a 442 × 442 or 298 × 298 square), 9 tick `lv_line` objects, the needle `lv_line`, and 8 labels, per render.
- `lv_obj_set_style_*` always invalidates the object (`lv_obj_set_local_style_prop` calls `lv_obj_refresh_style` with no equality check). So `lv_obj_set_style_bg_color(scr, …)` on every render invalidates the whole screen by itself, and so does deleting and creating the 442 × 442 arcs.
- The render is driven by an `lv_timer` (`mock_dashboard.cpp`): every 500 ms in the OBD images (`live` included), every 1,000 ms otherwise. It runs unconditionally. It does not check whether any value changed, and it rebuilds the screen either way.
- Rotation: `panel.c` sets `sw_rotate = 1`, `rotated = LV_DISP_ROT_270`, no `full_refresh`, no `direct_mode`. LVGL's `lv_inv_area` only widens the dirty area to the screen when `full_refresh` is set; `draw_buf_rotate` refuses to rotate in that case. With rotation and without `full_refresh`, partial areas are flushed as such: the existing partial-update workload (`MFD_PARTIAL_STRESS`, [draw-buffer record](verification-draw-buffers.md)) flushes 40 × 120 areas as in-place squares.

### Emulator (QEMU `esp_develop_9.2.2_20260417`, 330 s per image, 2026-12-04)

Images: `firmware/build.sh qemu-refresh-log` (base) and `qemu-refresh-log-retained` (prototype). Both are the endurance image with `MFD_VIRTUAL_PANEL=ON` and the new `MFD_REFRESH_LOG=ON`; they differ only in `MFD_GEN3_RETAINED_SPEED=ON`. Run with `firmware/virtual/qemu_run.sh firmware/waveshare/builds/<variant> 330 <out> 8`. The endurance fixture changes the displayed values each second and steps through all modes.

The log has one line per LVGL refresh: `pixels` (LVGL's invalidated pixel count), `flushes` (flush callback calls), `box` (bounding box of what was flushed) and `crc` (CRC-32 of a shadow copy of the whole physical frame, kept only in the emulator image). Raw lines are in [evidence/2026-12-04-speedrpm-redraw](evidence/2026-12-04-speedrpm-redraw/); `summarize_refresh.py` and `compare_frames.py` produce the tables.

Refreshes per render tick and invalidated pixels (the panel is 217,156 pixels):

| Mode | Base: refreshes / ticks | Base: pixels per refresh | Prototype: refreshes / ticks | Prototype: pixels per refresh (min / median / max) |
|---|---|---|---|---|
| Telemetry | 76 / 76 | 217,156 always | 76 / 76 | 217,156 always (unchanged code) |
| Speed and RPM | 88 / 88 | 217,156 always | 56 / 88 | 4,932 / 29,336 / 217,156 |
| Hybrid | 86 / 86 | 217,156 always | 86 / 86 | 217,156 always (unchanged code) |
| Navigation | 66 / 66 | 217,156 always | 66 / 66 | 217,156 always (unchanged code) |
| Codes | 12 / 12 | 217,156 always | 12 / 12 | 217,156 always (unchanged code) |

Prototype, Speed and RPM, in detail: 4 of the 56 refreshes are full-panel (one per entry into the mode, where the scene is built); the other 52 range from 4,932 to 31,140 pixels, median 29,336 (13.5 % of the panel), 14 flush calls against 49. 32 of 88 ticks changed nothing and caused no refresh at all.

Frame comparison (CRC of the whole frame at the end of each tick, same tick number and same label text in both images): Speed and RPM 88 of 88 ticks identical; Telemetry 75 of 75 comparable ticks identical (one tick had different inputs); Hybrid 86, Navigation 66 and Codes 12 identical.

Emulator `refresh_us` (base Speed and RPM median 16.8 ms, prototype 12.0 ms) is not a timing result: QEMU does not model the CPU, the cache or SPI, and its values are not used below.

### Board (2026-12-04, Waveshare board over COM3)

- Images, both built from commit `963a256` in the pinned container: `live-lvpsram` (base: the `live` image with LVGL object memory in PSRAM and the `lvp=refresh` log, #114) and `live-lvpsram-retained` (the same plus `MFD_GEN3_RETAINED_SPEED=ON`). App SHA-256 `e56c2396f707d5b134065c5ee15c3b143d782a3bee1bc58c4837ac26ed00706a` (2,313,632 B) and `4999b37a4bf07ff3a82716e794cfb9612bed0cf6f1c326bfdb04ea0de2348e3f` (2,320,416 B).
- Flashed with esptool 5.7.0, app only at `0x10000`, `--flash-mode keep --flash-freq keep --flash-size keep` ("Hash of data verified" each time). Capture: `tools/cts/bench.py COM3 <log> --verbose` after the flash, no reset. Vgate simulator `tools/obd/vgate_sim.py`, one instance, `--seed 42`, both runs; real Vgate unpowered; phone and RE app not connected; SD logger on as in `live`.
- Schedule, same for both: Telemetry rotating on its own for about 150 s, then the owner swiped up once (at a beep) to Speed and RPM and left it for about 185 s. Mode and page come from the `lvp=refresh` line. The first 25 s after boot are skipped. One capture per image; no repeats.

Refresh time is `us` from `render_start_cb` to `monitor_cb` on the `lvp=refresh` line. Telemetry pages are not changed by the prototype. Speed and RPM (raw lines in `evidence/2026-12-04-speedrpm-redraw/board-*-refresh-lines.txt`, summary in `board-summary.txt`):

| | Refreshes (rate) | Full-panel refreshes | Refresh time, median / p95 / max | Pixels per refresh, min / median / max | Total refresh time per second |
|---|---|---|---|---|---|
| Base, Speed and RPM | 425 (2.01 per s) | 425 | 82.1 / 83.9 / 85.6 ms | 217,156 always | 165 ms |
| Prototype, Speed and RPM | 311 (1.70 per s) | 1 (mode entry) | 11.3 / 27.6 / 41.9 ms (the 310 partial refreshes) | 2,220 / 11,408 / 61,796 | 24 ms |
| Base, Telemetry (Health / Riding / Tuning) | 64 / 66 / 70 | all | median 47.5 / 46.4 / 47.1 ms | 217,156 | - |
| Prototype, Telemetry (Health / Riding / Tuning) | 90 / 82 / 87 | all | median 47.6 / 46.4 / 47.4 ms | 217,156 | - |

Owner's visual check (2026-12-04, while the prototype ran): Speed and RPM looked good on the glass. The simulator's RPM moved too slowly to judge how the ring follows a fast change; the owner will test that on the board later.

Faults: no reset, backtrace, abort or `E (` line in either capture. Restore: the original app (read back before the first flash, SHA-256 `a473dc129c22d54fd167556ea1291a8a43c39a952854f378e70d2d8be9853b02` over 3 MiB) was written back at `0x10000` and read back identical; a 25 s capture shows the dashboard stepping (`first_dashboard_ms=5105`). The NVS/PHY region (`0x9000`, 28 KiB) was read before and after: it is **not** byte-identical (1,964 bytes differ, all in the sectors at `0xC000` and `0xD000`; before `66a4874815aeb2d63b343bd29c7aaca905ac2141f840bc0c3375e5ec5c3e4384`, after `7334942dd7dc78c0867d9eb9f27b85f9348cb0440d34e45b3e8b571d1ec3e6f3`). NVS is written by the running firmware; nothing erased or wrote it from the host. Whether the phone bond still works was not checked.

### Host test

`firmware/test/gen3_speed_update_test.cpp`, built in the pinned container with `g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include` (the flags of `.github/workflows/host.yml`): printed `Gen3 speed update assertions passed` on 2026-12-04. Other host tests were not re-run.

## Interpretation

- **Where the full redraw comes from.** It is not specific to Speed and RPM and not caused by rotation. Every mode is rebuilt from scratch on every render, and that rebuild invalidates the whole panel: the screen style set, plus deleting and creating large objects. Telemetry, Navigation and Hybrid report the same 217,156 pixels. Speed and RPM is slower only because its full-panel repaint draws more: 30 masked arcs of 442 × 442 each, the meter and the big digits.
- **Rotation.** The software rotation path does not force a full-area refresh here (no `full_refresh`). It still costs time on each flush; the base's 49 flush calls per frame come from rotating the full panel in chunks.
- **Update rate.** The render timer fires every 500 ms in `live` whether or not data changed, so the unchanged ticks also repaint the full panel in the base.
- **Prototype.** `MFD_GEN3_RETAINED_SPEED=ON` builds the Speed and RPM scene once and then: skips an unchanged value, sets label text only when it differs, redraws only the RPM ring segments whose tone changed (each invalidated by its own box) and moves the needle with two small boxes. The ring and the needle are drawn by one transparent object each, with the same `lv_draw_arc` and `lv_draw_line` calls the arc and line widgets make, so pixels match (frame CRCs above). A palette or unit change, or entering the mode, rebuilds the scene as before.
- **Gain on the board.** With the simulator driving the adapter link, the median Speed and RPM refresh fell from 82 ms to 11 ms (p95 84 to 28 ms, max 86 to 42 ms), a 7-fold drop, and the refresh time spent per second fell from about 165 ms to about 24 ms. Painted area fell from 217,156 to a median 11,408 pixels (5 %). The largest partial refresh (61,796 pixels, 42 ms) is still below the base's fastest full one. Telemetry is the same in both runs, as expected. One capture per image, so there is no run-to-run variance.
- **Why fewer refreshes per second.** The base refreshes about 2.0 times a second, the render timer's rate. The prototype refreshes only when something changed (1.7 per second here, because speed and RPM change nearly every sample with this simulator). A real ride changes more slowly.
- **What the gain does not include.** The time before the refresh (building objects) is not in `us`; the prototype also removes the per-render object rebuild, so its CPU saving is larger than the table shows. This was not measured.
- **Display design note.** The digit labels' own boxes (the 121 px speed digits are about 300 × 124) are most of each remaining update. Narrowing them is possible but outside this prototype.

## Not verified

- The day palette (the owner has not checked it).
- Following a fast RPM change on the glass: the simulator's RPM changed too slowly to test it.
- The day palette, units change and the rebuild path on the board (the two captures stayed in one palette and one unit).
- Behaviour with the RE app connected (Navigation and Hybrid are unchanged by the prototype), and with real engine data: the board captures use the simulator's smoothed values, not the bike.
- Whether the phone bond still works after the session (NVS changed, see above).
- Run-to-run variance: one capture per image.
- Whether the Telemetry, Navigation and Hybrid pages would gain from the same treatment: they were measured only for pixels (all full) and not changed.
- Flash and heap cost of the prototype on the board.

## Reproduce

~~~sh
firmware/build.sh qemu-refresh-log qemu-refresh-log-retained
for v in qemu-refresh-log qemu-refresh-log-retained; do
  firmware/virtual/qemu_run.sh firmware/waveshare/builds/$v 330 firmware/waveshare/builds/emu-$v.txt 8
done
# reduce to bench and refresh lines, then:
python docs/evidence/2026-12-04-speedrpm-redraw/summarize_refresh.py base.txt retained.txt
python docs/evidence/2026-12-04-speedrpm-redraw/compare_frames.py base.txt retained.txt
~~~

The two options are default-off CMake options in `firmware/waveshare/main/CMakeLists.txt`: `MFD_REFRESH_LOG` (one log line per refresh; the frame checksum exists only with `MFD_VIRTUAL_PANEL`) and `MFD_GEN3_RETAINED_SPEED`. `MFD_GEN3_RETAINED_SPEED` is on in the `live` variant; `MFD_REFRESH_LOG` is in no variant that runs on the bike.

## Follow-up: retained Telemetry, Navigation and Hybrid scenes (emulator only)

Requested by the owner after the Speed and RPM board comparison: the same update-only-what-changed treatment for the other three faces, with the look unchanged. Status: emulator measurement and host test done 2026-12-04; **not measured on the board and not in `live`**.

### Method

`MFD_GEN3_RETAINED_SCENES` (default-off CMake option, independent of `MFD_GEN3_RETAINED_SPEED`). Instead of a hand-written scene per face, the drawing helpers (`text`, `icon`, `arc`, `line`, `maneuver_icon`) keep the object they made for each primitive, in drawing order. On each render a face draws the same sequence as before, and `firmware/include/mfd/gen3_retained.hpp` decides per primitive: identical to last time, so nothing happens; a label whose text, colour or position differs, or an arc whose colour differs, which is changed in place; anything else, which deletes that object and every later one and rebuilds them, so the z-order stays the face's own. The screen is cleaned and the background style set only when the mode, the Telemetry page or the palette changes, or when the screen no longer holds exactly the retained objects. Codes and Speed and RPM leave the retained state invalid. Host test: `firmware/test/gen3_retained_test.cpp` (reuse, in-place change, rebuild of the tail in order, shorter and longer renders, reset); printed `Gen3 retained list assertions passed` in the pinned container with the CI flags on 2026-12-04.

### Emulator measurement

Same method as above (QEMU, 330 s, `qemu-refresh-log` against `qemu-refresh-log-scenes`; the latter has both retained options on). Raw lines: `evidence/2026-12-04-speedrpm-redraw/emu-all-*-refresh-log.txt`; `summary-all.txt`, `compare-frames-all.txt`.

| Mode | Base: refreshes / ticks, pixels | Retained: refreshes / ticks | Retained: pixels per refresh (min / median / max) | Full-panel refreshes |
|---|---|---|---|---|
| Telemetry | 76 / 76, 217,156 always | 72 / 76 | 10,224 / 36,328 / 217,156 | 16 (a page or mode change) |
| Hybrid | 86 / 86, 217,156 always | 86 / 86 | 4,524 / 12,528 / 217,156 | 4 |
| Navigation | 66 / 66, 217,156 always | 18 / 66 | 85,772 / 91,580 / 217,156 | 3 |
| Speed and RPM | 88 / 88, 217,156 always | 56 / 88 | 4,932 / 29,336 / 217,156 | 4 |
| Codes | 12 / 12 | 12 / 12 | 217,156 always (not changed) | 12 |

Frame comparison (CRC of the whole frame per tick, same tick and same label text): Speed and RPM 88 of 88, Hybrid 86 of 86, Navigation 66 of 66 and Codes 12 of 12 identical; Telemetry 69 identical and 7 ticks not comparable, because the ride-time label differs by one second between the two runs (a wall-clock effect, for example tick 88 shows `1:26` against `1:27`); none of the comparable ticks differed.

### Interpretation

- Hybrid and Telemetry fall to a median of 5.8 % and 16.7 % of the panel. The Telemetry partials are the tile values (each a 60 px line box) and the clock; the rotation every 5 s is a full redraw (16 in 330 s).
- Navigation falls only to a median 42 % of the panel in this fixture, and only 18 of 66 ticks refresh. The remainder is large objects: the 84 px distance digits, the 140 px maneuver icon and the five 442 × 442 ring arcs, whose colour change invalidates the arc's whole square. A custom ring (as built for Speed and RPM) would shrink that; it was not done here.
- The emulator `refresh_us` is not a timing result. The board figures for these faces are not measured; the Speed and RPM result (82 to 11 ms) does not transfer, since these faces started at 47–57 ms and have different content.
- The fixture changes many values at once; real data changes less per update.

### Not verified

Everything on the board for these faces; the day palette; touch paging and swipes (the endurance image has no touch); the real RE-app navigation frames; `live` with the option (not in the `live` variant); the phone-warning and reconnect screens beyond what the endurance fixture reaches.

### Board comparison of the retained scenes (2026-12-05 UTC, 2026-12-04 Pacific evening)

- Images, both from the clean branch commit pushed as `claude/retained-scenes-all` on top of main `5dc4a2b`, built with `firmware/build.sh`: `live-lvpsram-retained` (the base here: `live` with the `lvp=refresh` log, which already has the retained Speed and RPM scene) and `live-lvpsram-scenes` (the same plus `MFD_GEN3_RETAINED_SCENES=ON`). Flashed with esptool, app only at `0x10000`, `--flash-mode keep --flash-freq keep --flash-size keep` ("Hash of data verified"). Capture: `tools/cts/bench.py COM3 <log> --verbose`, no reset. One `tools/obd/vgate_sim.py` instance, `--seed 42`, both runs; real Vgate unpowered; phone and RE app not connected. The owner swiped up at beeps: Telemetry rotating for 150 s, then Speed and RPM, Hybrid and Navigation for 60 s each. One capture per image.
- Because no RE app was connected, **Navigation showed a static status screen**. Its figures below measure an idle screen, not turn-by-turn updates.

Refresh time `us` per `lvp=refresh` line (first 25 s skipped). "Time per second" is the sum of `us` divided by the span in that mode. Raw lines and summary: `evidence/2026-12-04-speedrpm-redraw/board2-*`.

| Mode / page | Base: refreshes, median ms (all full-panel), time per second | Retained scenes: refreshes, partial median / p95 ms, pixels median, full-panel refreshes, time per second |
|---|---|---|
| Telemetry Health | 90, 47.7, 34.5 ms | 88, 3.3 / 7.8, 10,224, 9, 6.3 ms |
| Telemetry Riding | 82, 46.5, 31.8 ms | 62, 3.5 / 4.9, 11,088, 8, 5.1 ms |
| Telemetry Tuning | 87, 47.4, 33.5 ms | 32, 5.1 / 5.6, 16,848, 8, 4.1 ms |
| Hybrid | 120, 59.0, 119.8 ms | 59, 5.7 / 6.2, 11,136, 1, 6.1 ms |
| Navigation (static screen) | 120, 55.2, 111.8 ms | 1 (entry, 56.6 ms), none after |
| Speed and RPM (retained in both) | 98, partial 14.4 / 32.2, 27.2 ms | 103, partial 12.7 / 24.3, 23.4 ms |

The full-panel refreshes in the retained run are page, mode and entry changes (the Telemetry pages rotate every 5 s). Fewer refreshes happen than ticks because unchanged values cause none. No reset, backtrace or abort line in either capture.

Restore: the app read back before the first flash (SHA-256 of the 3 MiB read `647d20bc4edca8d6c53750ac75b065a1decd8d120ed64ebd15f15babf877fb79`; the 2,320,624 B app image inside it hashes to `d3d81d76761b3790…`, the `live` from main `5dc4a2b`) was written back at `0x10000` and read back identical; a 20 s capture shows the dashboard booting. NVS/PHY (`0x9000`) differs before and after (`05d1d173…` to `498cbbb7…`); the running firmware writes it, as in the earlier session. Owner's check afterwards (2026-12-04): the Telemetry, Hybrid and Navigation screens looked right on the glass and the phone still connects to the restored board.

Interpretation: on this bench, Hybrid and the Telemetry pages dropped from about 32–35 ms (Telemetry) and 120 ms (Hybrid) of refresh time per second to 4–6 ms, and a typical update from 46–59 ms to 3–6 ms. The Navigation gain with real guidance is **not measured**: its content changes with the RE app, which was not connected. Not verified on the board: the day palette, Navigation with live guidance, real engine data, run-to-run variance.

Owner decision (2026-12-04, relayed by the coordinating session): the retained Telemetry, Navigation and Hybrid scenes worked as expected, and `live` is to carry `MFD_GEN3_RETAINED_SCENES=ON` together with the earlier options (LVGL PSRAM, retained Speed and RPM, ribbon transition). The option stays default-off in CMake; `MFD_REFRESH_LOG` is not in `live`.
