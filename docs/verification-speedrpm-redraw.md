# Speed and RPM redraw investigation

Status: code analysis and emulator measurements done on 2026-12-04. **No board measurement yet**: the prototype has not been flashed, and its refresh time on the panel is unmeasured.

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

### Host test

`firmware/test/gen3_speed_update_test.cpp`, built in the pinned container with `g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include` (the flags of `.github/workflows/host.yml`): printed `Gen3 speed update assertions passed` on 2026-12-04. Other host tests were not re-run.

## Interpretation

- **Where the full redraw comes from.** It is not specific to Speed and RPM and not caused by rotation. Every mode is rebuilt from scratch on every render, and that rebuild invalidates the whole panel: the screen style set, plus deleting and creating large objects. Telemetry, Navigation and Hybrid report the same 217,156 pixels. Speed and RPM is slower only because its full-panel repaint draws more: 30 masked arcs of 442 × 442 each, the meter and the big digits.
- **Rotation.** The software rotation path does not force a full-area refresh here (no `full_refresh`). It still costs time on each flush; the base's 49 flush calls per frame come from rotating the full panel in chunks.
- **Update rate.** The render timer fires every 500 ms in `live` whether or not data changed, so the unchanged ticks also repaint the full panel in the base.
- **Prototype.** `MFD_GEN3_RETAINED_SPEED=ON` builds the Speed and RPM scene once and then: skips an unchanged value, sets label text only when it differs, redraws only the RPM ring segments whose tone changed (each invalidated by its own box) and moves the needle with two small boxes. The ring and the needle are drawn by one transparent object each, with the same `lv_draw_arc` and `lv_draw_line` calls the arc and line widgets make, so pixels match (frame CRCs above). A palette or unit change, or entering the mode, rebuilds the scene as before.
- **Expected gain on the board (hypothesis, not measured).** If refresh time scales with painted pixels, the median Speed and RPM update (13.5 % of the panel in the emulator fixture, which changes many values at once) could fall from about 80 ms toward the low tens of milliseconds; fixed per-flush costs and the label areas will set the floor. In riding the ring changes by one or two segments per update, so most updates should be smaller than the fixture's. The Telemetry, Navigation and Hybrid pages keep their 45–57 ms because they were not changed.
- **Display design note.** The digit labels' own boxes (the 121 px speed digits are about 300 × 124) are most of each remaining update. Narrowing them is possible but outside this prototype.

## Not verified

- Refresh time on the board, with or without the prototype. The prototype has not been flashed. Board runs need the owner's go-ahead: one board is shared, and the Vgate is on the motorcycle (the bench simulator `tools/obd/vgate_sim.py` is in PR #113, not merged).
- The `live` image with the option (`MFD_POD_LISTEN`, SD log, startup animation): only the QEMU endurance variants were built. The change touches only `gen3_face.cpp`.
- Touch swipes and the day palette: the endurance image has no touch, and its day/night switching was not compared per tick here beyond the matching frames above.
- Visual review by the owner. The CRC comparison covers the emulator's fixture only.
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

The two options are default-off CMake options in `firmware/waveshare/main/CMakeLists.txt`: `MFD_REFRESH_LOG` (one log line per refresh; the frame checksum exists only with `MFD_VIRTUAL_PANEL`) and `MFD_GEN3_RETAINED_SPEED`. No variant that runs on the bike enables either.
