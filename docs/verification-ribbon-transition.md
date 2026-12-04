# Ribbon-away transition: build and emulator record

Status: implemented behind `-DMFD_RIBBON_TRANSITION=ON` (default OFF, in no ordinary image) and measured on the emulator, 2026-12-04. **The board stage has not been run**; see [Board stage](#board-stage-pending). The visual check on the panel is also pending. Emulator timing is informational: QEMU has no PSRAM or cache model and its refresh times are not performance evidence ([PR #114 record](verification-lvgl-psram.md)).

## What it does

After the startup animation's last frame (version C, held about 0.5 s as before), the 466 × 466 canvas is cut into **10 strips**, each an LVGL image object (`lv_img`) whose `data` points into the one canvas buffer in PSRAM (no copies; ten descriptors and objects only). The strips slide off sideways, alternating right (even strips) and left (odd), **centre strips first**, with a cubic ease-in, over **0.9 s** in total (each strip travels for 0.495 s; the last strip starts 0.405 s late). Slide only: no motion blur, no fade. The dashboard underneath is revealed. The design and its previews are the owner-approved ones (`design-preview-…gif`).

Time-based: every refresh places each strip for the time that has passed, so a slow refresh drops frames instead of stretching the 0.9 s. The code is `ribbon_away()` in [`firmware/waveshare/main/startup_animation.c`](../firmware/waveshare/main/startup_animation.c); it runs in `startup_animation_play()` after the hold, with the LVGL lock held, replacing `lv_obj_del(image)`. Any failure earlier in playback skips it, as before.

Options (all CMake, all need `MFD_STARTUP_ANIMATION`):

| Option | Meaning |
| --- | --- |
| `MFD_RIBBON_TRANSITION` | The transition (default OFF). |
| `MFD_STARTUP_HANDOFF_LOG` | Measurement lines for the hand-off, with or without the ribbon (`handoff mem=…`, `ribbon frame=…`, `ribbon: …`, `handoff: …`). It also does the first full dashboard refresh in place so it can be timed; without it that refresh is left to the LVGL task. |
| `MFD_FRAME_DUMP` | Emulator only: the virtual panel's flush stub writes every flushed area during the hand-off to the console (`FDA`/`FDD`/`FDF` lines). |
| `MFD_RIBBON_STEP_US=n` | Emulator only: a virtual clock of `n` µs per refresh, so a capture run is not distorted by the slow console. |

`MFD_STARTUP_ANIMATION` was refused with `MFD_VIRTUAL_PANEL` ("needs the physical panel"); that check is removed so the emulator images can play it (the flush there is a stub, so playback timing is not meaningful).

## Builds

Local-only variants in `firmware/build.sh` (not in `all` or CI): emulator `ribbon-emu-base`, `ribbon-emu`, `ribbon-emu-dump` (15 fps virtual clock), `ribbon-emu-dump30` (30 fps); board `ribbon-live-base` and `ribbon-live` (the `live` options plus the hand-off log, without and with the ribbon). All emulator images carry `-DMFD_ENDURANCE=ON -DMFD_VIRTUAL_PANEL=ON -DMFD_LVGL_PSRAM=ON -DMFD_STARTUP_ANIMATION=ON`.

The emulator images were built from the first commit of this branch on `8093a8e` (before the rebase onto `84d5229`, which adds `MFD_GEN3_RETAINED_SPEED` to `live`; no emulator image sets it). The board images were built from the rebased commit. Commands:

~~~sh
firmware/build.sh ribbon-emu-base ribbon-emu ribbon-emu-dump ribbon-emu-dump30
firmware/virtual/qemu_run.sh firmware/waveshare/builds/ribbon-emu 45 docs/evidence/2026-12-04-ribbon/ribbon-run1-uart.txt 8   # also ribbon-emu-base
firmware/virtual/qemu_run.sh firmware/waveshare/builds/ribbon-emu-dump 1500 <log> 8   # capture; needs a long timeout: the console dump is slow
python tools/ribbon_frames.py <dump log> <frame dir> --gif out.gif --ms 67
python tools/ribbon_summary.py <log>...
~~~

App SHA-256 of the emulator images: `ribbon-emu-base` `f027977ca4f8e3d855da39791ea3cc677443ac6c255e1beae47fe2f1456bb99a`, `ribbon-emu` `826b4c4de7ad564c656e5d12cb6fb4b3f71ad663d7ecce3351593395b3ad46e6`, `ribbon-emu-dump` `9daec02017bd103a60d62e9abf51be68a077f5512921baa2a4ee648bda73cfcc`, `ribbon-emu-dump30` `ea0a9efeff1b6df049368f9c63f7fda3685358add92ed68ae102c016772958d9`. Board images (not flashed): `ribbon-live-base` `7e6023f46feeda5fd6ccd2e788fc2a84b69550d8f77ba56fb1063b6f3f78a4df`, `ribbon-live` `8a77c1a1f172fe6394d0664dfd7d05c4ba59a60c04c72d0ee5fa65bc58f7027e`.

## Emulator measurements (Espressif QEMU, 8 MiB PSRAM, 2 CPUs; three runs each, ON and OFF run in parallel)

Raw logs: [`docs/evidence/2026-12-04-ribbon/`](evidence/2026-12-04-ribbon/). No fault, panic or watchdog line in any run; the dashboard appeared after the transition in every run (`startup animation: complete=1 frames=150/150`, then `first dashboard refresh`).

| | OFF (cut) run 1 / 2 / 3 | ON (ribbon) run 1 / 2 / 3 |
| --- | --- | --- |
| Hold end → first full dashboard frame | 20.7 / 20.4 / 25.3 ms | 960 / 980 / 978 ms |
| Of which the final full refresh (217,156 px) | 8.4 / 8.2 / 11.1 ms | 8.1 / 12.3 / 9.1 ms |
| Frames drawn during the transition | n/a | 66 / 64 / 52 |
| Frames with pixels to draw | n/a | 62 / 59 / 50 |
| Duration of the transition (designed 0.9 s) | n/a | 0.918 / 0.927 / 0.924 s |
| Area queued per drawn frame, median / max | n/a | 103,532 / 217,156 px (run 1; the max is the one-off full redraw when the strips are put over the dashboard) |
| Area queued, total | n/a | 6.10 / 6.08 / 5.03 million px |
| Refresh per drawn frame, median / p95 / max | n/a | 7.3 / 10.1 / 27.7 ms; 7.8 / 10.3 / 25.3 ms; 9.0 / 12.0 / 31.2 ms |

The "area queued" is the sum of LVGL's invalidated rectangles at the time of each refresh (an upper bound of the pixels drawn). The emulator's per-frame timing says nothing about the board.

Heap (`handoff mem=` lines; bytes), identical in all three ON runs and all three OFF runs:

| Point | Internal free (ON / OFF) | Internal lifetime min (ON / OFF) | PSRAM free (ON / OFF) |
| --- | --- | --- | --- |
| Hold end (before) | 78,523 / 79,003 | 45,828 / 46,308 | 5,947,640 / 5,947,848 |
| Strips created | 82,979 | 45,828 | 5,946,540 (−1,100) |
| Mid-transition | 82,979 | 45,828 | 5,946,540 |
| After (strips deleted, dashboard drawn) | 82,979 / 83,459 | 45,828 / 46,308 | 5,947,748 / 5,947,964 |

- The ten strip objects and descriptors cost 1,100 B of PSRAM (LVGL's allocator is in PSRAM with `MFD_LVGL_PSRAM`), returned afterwards. No internal heap is used by the strips. The 480 B internal difference between the images (ON lower, from hold end onward) is the larger binary's static data, not the transition: the internal figure does not move during the transition. The canvas (434,312 B) is the animation's own buffer, freed after the strips as before.
- Internal heap rises by about 4.4 KB when the cover image is removed, in both images.

Frame capture (virtual clock, so every refresh is one step of 66.667 ms or 33.333 ms): [`ribbon-emulator-15fps.gif`](evidence/2026-12-04-ribbon/ribbon-emulator-15fps.gif) (16 frames; total queued area 1,569,032 px) and [`ribbon-emulator-30fps.gif`](evidence/2026-12-04-ribbon/ribbon-emulator-30fps.gif) (30 frames; 2,849,844 px), next to the design preview `design-preview-n10-centreout-0.9s-15fps.gif`. They are the virtual panel's flushed pixels, un-rotated (the panel is driven with `LV_DISP_ROT_270`; `tools/ribbon_frames.py` rotates the capture back), with the circular mask and neutral corners applied by the tool. Raw dumps are `dump15-uart.txt.gz` and `dump30-uart.txt.gz`.

## What the emulator cannot show

- **Frame times and frame count on the panel.** A full refresh was estimated at 45–80 ms on the board. If refresh time scales with pixels (an assumption), the median queued area of about 104,000 px would take about 22–39 ms and the near-full-screen frames (up to about 200,000 px around the middle of the transition) about 42–74 ms, so some frames could exceed a 67 ms step and the time-based loop would drop frames to hold the 0.9 s.
- The effect of PSRAM reads (the canvas and the LVGL objects are in PSRAM) and of the rotated flush on the real panel timing.
- Tearing, flicker and the look of the motion (owner's eyes).
- SPI/QSPI transfer cost and the radio and OBD tasks running next to it.

## Board stage (pending)

Not run. It needs the board (app-only flash at 0x10000, NVS kept; `ribbon-live-base` against `ribbon-live`, at least five boots each) and the owner's visual check. The images `ribbon-live-base` and `ribbon-live` are built; the capture script is `tools/ribbon_board_capture.py`. Results will be added here.
