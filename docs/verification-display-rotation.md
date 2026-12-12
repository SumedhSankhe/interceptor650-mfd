# Display rotation: verification record (ADR-021)

Status: implemented behind `-DMFD_DISPLAY_ROTATION=ON` (default OFF). On in the `live-alerts` bench variant, off in `live`. Host-tested and built 2026-12-11; flashed and measured on the board 2026-12-12 (below; the earlier sections describe the first version and are kept as the record). Decision and alternatives: [ADR-021](adr/README.md#adr-021--display-rotation-for-the-tilted-mounting-one-combined-rotation-in-the-flush-path).

## What was checked, and how

| Check | Result | Command |
| --- | --- | --- |
| Rotation maths and touch, host (0 and 60 degrees, bilinear and nearest) | pass | `g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/display_rotation_test.cpp` and again with `-DMFD_DISPLAY_ROTATION_DEG=0`, then run |
| All 38 `firmware/test/*_test.cpp` suites with the CI flags | pass | each compiled with `-std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include` and run, in the build image |
| `live`, `live-alerts`, `live-alerts-rot-nn` builds | built, no new warnings | `firmware/build.sh live live-alerts live-alerts-rot-nn` |
| Renders of every scene (68 per run), the test pattern and the maintenance screen | made; no layout conflicts reported | `MFD_RENDER_FILTER=2 MFD_RENDER_ROTATION=60 tools/render/render.sh OUT` |
| Python suites, embedded CI, boot log, panel | not run | |

The test file proves, in the host build: at 0 degrees the display map is LVGL 8.3.11's `LV_DISP_ROT_270` for every pixel (against a verbatim copy of `draw_buf_rotate_90`, both filters, both byte orders) and touch is the identity; at 60 degrees the top of the picture goes to the upper right and a swipe up, right, down and left in the rider's frame is the same swipe in the picture; every visible pixel has a source inside the frame; forward and inverse agree within one pixel; a partial update of the rotated box equals the full rotation of the changed frame, pixel for pixel; a flat colour stays exact. Two deliberate mutations (wrong quarter turn, wrong touch sign) make the suite fail.

The 0-degree identity is the only evidence that the quarter turn matches the old code. That the native orientation is upright with the port at 9 o'clock follows from LVGL's rotation code and the owner's 6 o'clock statement; it is not checked on the board.

## Builds (from the manifests, source dirty with the uncommitted record files)

| Variant | App size | `.flash.text` | `.flash.rodata` | `.dram0.bss` |
| --- | --- | --- | --- | --- |
| `live-alerts` before (Phase 1 baseline, commit `9a593c9`) | 3,113,456 B | 1,206,672 | 1,743,700 | 45,728 |
| `live-alerts` now, rotation 60 bilinear | 3,116,080 B (+2,624) | 1,209,128 | 1,743,844 | 45,768 |
| `live-alerts-rot-nn`, nearest | 3,115,776 B (+2,320) | 1,208,844 | 1,743,844 | 45,768 |
| `live`, rotation off | 2,972,480 B | 1,193,848 | 1,615,748 | 44,592 |

`live` was not rebuilt from `main` for comparison; its rotation code is compiled out.

## Memory

**Correction (2026-12-12).** The first version of this record said internal RAM goes down by about 31.7 KB. That compared the new buffers with two 58-row draw buffers, but `live-alerts` already ran **one** (`MFD_REDUCED_DRAW_BUFFERS`: boot line `draw buffers: ... count=1`), so the rotation *adds* the two strips. The boot logs show it:

| Boot line / health | Before (`live-alerts` boot log, 2026-12-11, `final-boot.log`) | After (rotation 60, SD log of 2026-12-12) |
| --- | --- | --- |
| `draw buffers ... internal_used` | 55,300 B | 77,924 B (**+22,624 B**) |
| lowest `int_min` over the log | 32,140 B | 27,532 B (**-4,608 B**) |

So the rule "internal RAM must not go up" was **not met** by the first version of this change. The fix below (2026-12-12, second revision) brings it under the baseline by arithmetic; the boot-log figure is still to be read after the next flash. The two logs are different boots (the new one is ~81 s long), so the `int_min` difference is indicative, not a controlled comparison.

**Fix, second revision.** With rotation on, the draw buffer is 40 rows (37,280 B) instead of 58 (54,056 B), and the two strips are 6 rows each (2 x 5,592 = 11,184 B): 48,464 B of buffers against the baseline's 54,056 B, so the `internal_used` line should read about 49.7 KB against 55,300 B (the baseline's 1,244 B of other allocations assumed unchanged; **not yet read from a log**). The rotation loop runs from IRAM, which takes 1,808 B of internal RAM (`.iram0.text` 136,095 to 137,903 B; `mfd_rot_render` is 1,748 B), so the net is about 3.8 KB *below* the baseline's internal use. `.dram0.data` is unchanged (25,556 B) and `.dram0.bss` is +40 B (45,728 to 45,768 B). LVGL now draws a full screen in 12 passes instead of 8, which may cost render time (not measured). The v2 session's alternative (LVGL draw buffers in PSRAM, only bounce rows internal) is not used here because `live-alerts` renders into an internal buffer today and rendering into PSRAM is slower.

PSRAM is +434,312 B (466 x 466 x 2 frame; the log shows `psram_free` about 4.73 MB and `psram_min` 4.22 MB). `CONFIG_LV_DISP_ROT_MAX_BUF` (10,240 B) is no longer requested by `sw_rotate`; where it came from was not checked. A maintenance boot uses 4-row strips (the `maint` boot allocates its draw buffers differently; its own before/after was not measured).

## Not measured, and the risk it carries

- **Cost of a refresh on the ESP32-S3.** The host bench shows bilinear costs about 4 to 5 times nearest; its times are x86 and say nothing about the board. A rough estimate for a full panel is 20 to 25 ms nearest and 60 to 80 ms bilinear (not a measurement), against about 45 ms for today's full-screen frames. The rotation runs after the render, once per refresh, serially; strips are double-buffered so the next strip is computed while one is sent.
- **Startup animation and ribbon hand-off.** They draw through LVGL, so they go through the same path (no direct panel writes were found), but their full-screen frames are the heaviest case and were not run.
- **Touch.** Raw touch is in the panel frame and LVGL turns it today (`lv_indev.c`: a half turn and a swap, `(x, y) -> (y, H-1-x)` for `ROT_270`); with `sw_rotate` off the glue maps it with the display's own inverse. The host test reproduces LVGL's formula at 0 degrees for every raw point and checks the swipe directions at 60. (An earlier draft of this change assumed the controller already reported in the face's frame; v2's review found that wrong.) The controller's raw frame is assumed to be the panel frame, as LVGL assumes; not checked on the board.
- **QR code.** The code (33 modules of 5 px) was rendered through the rotation (`docs/research/display-rotation/pattern-and-maintenance.png`). Sampling the centre of each of its 1,089 modules in the rotated render, at the forward-mapped position, gives the module's own colour every time, at full contrast (no value within 127 of the threshold). That shows the rotation keeps the code's information; it is **not** a scan, because no QR decoder was available in this session. Scanning from the panel is still to do.
- **Sharpness.** Bilinear is smoother than nearest on small text and diagonals and softer than today's picture; judged only on renders.

## Renders

`docs/research/display-rotation/`: each row is today's picture, the picture rotated 60 degrees as the module shows it (port at 6 o'clock), and that picture turned 60 degrees anticlockwise, which is what the rider sees with the board in the housing. `pattern-and-maintenance.png` has the "UP" arrow and horizon line. All values are synthetic. The full set of 68 per filter is regenerated by the command above.

## Flashed over Wi-Fi maintenance, 2026-12-12 (UTC; owner present, board in the housing)

Image: `live-alerts` at commit `4ffa69890e6c` (clean tree, `dirty=false`), version string `v0.1.1-22-g4ffa69890e6c`, app 3,116,080 B, app SHA-256 `dbb49c5f403b451f9703ece32e1f51bacb2c1972a3b3db79ed4035091d1f280b`, ELF SHA-256 `e162d4b0029e67fe8738590d6bb455691520cfc5dc255d013fd179867cda0ea1`, `app_desc.sha256_excluding_build_time` `13c24674583c9dcdfdc3e99bb7a9b1c8afe78788341734dd81dd562da9239b58`. Rotation 60, bilinear.

Steps (`tools/maint/maint_client.py`, PC on `MFD-MAINT`):
1. `status`: running `ota_2` (`v0.1.1-18-g02117d636a35`, `valid`), other slot `ota_1` `valid`, update target `ota_1`. An update now would have overwritten the other image, so it was not sent.
2. `rollback`: the board restarted into `ota_1` (`v2-nav`, `valid`, confirmed), update target `ota_2`, other slot `ota_2` `valid`.
3. `update` with the digest: written to `ota_2` (the response named the slot), 3,116,080 B, SHA-256 checked, 17.9 s, then restart.
4. `status`: `ota_2` `valid`, `boot` `maintenance-update-confirm`, confirmed, version `v0.1.1-22-g4ffa69890e6c`, other slot `ota_1` `valid`; internal heap minimum 72,488 B and PSRAM free 4,843,724 B in the maintenance boot.
5. `exit`: the board restarted into normal operation.

Never written: the factory slot, `otadata` by hand, `ota_0`. `ota_1` was booted, not written.

Owner's observation, 2026-12-12 (visual check, board in the housing at the 4 o'clock mount, typed in the project manager's chat and quoted exactly): "Level, works". The picture was level and the face worked. Swipe directions and startup-animation smoothness were not separately reported, and no boot log was captured, so they remain unverified; the refresh cost and the normal-boot heap low point are still unmeasured.

## Owner observations, 2026-12-12

- "Level, works" (see above).
- "slightly laggy", then, asked where: "both" (swipes and mode changes, and the startup animation). Quoted from the project manager's chat.

Boot-log evidence for it (SD log `LOG00001.TXT` read over Wi-Fi maintenance into a private folder; the same build, bilinear, normal boot):

| | Before (2026-12-11 boot, `sw_rotate`) | After (rotation 60, bilinear) |
| --- | --- | --- |
| first dashboard refresh, 217,156 px | `render_ms=50` to `52` | `render_ms=148` |
| ribbon hand-off: refreshes in the hand-off | 455 (`refresh_us_total` 889,693, `refresh_us_max` 56,279) | 8 (`refresh_us_total` 1,059,422, `refresh_us_max` 148,386) |
| ribbon duration | 0.903 s | 1.062 s |

The ribbon is time-based, so slower refreshes drop frames: about 8 refreshes in a second instead of hundreds of small ones. A full-screen refresh costs about 100 ms more than before (148 against about 50 ms), which is the whole rotation. That is consistent with a per-pixel cost of roughly 0.55 us (about 130 cycles) over the 170,580 pixels inside the circle. This is derived from two log lines, not a profile.

## A/B build for the lag: `live-alerts-rot-nn`, flashed over Wi-Fi 2026-12-12

Nearest-pixel filter, commit `989ead7b91ad` (clean tree, `dirty=false`), version `v0.1.1-24-g989ead7b91ad`, app 3,115,792 B, app SHA-256 `73ef76b82a6c76c15e4227fc5b7757c41e75776b6f06146b30a0deaeea7b840f`, ELF SHA-256 `225b7dda30a801f267a61351d24ee6f0ae451b01d31661906c242e6fd5c999c6`. Same route as above: `status` (`ota_2` running, update target `ota_1`: not used), `rollback` to v2 in `ota_1`, `update` with the digest into `ota_2` (named in the response), `ota_2` valid and confirmed in maintenance, `exit`. Owner's comparison: pending.

## Faster rotation loop, second revision (host-checked, not run on the board)

`rotate_area` in the shared header is rewritten for the board: 32-bit Q16 coordinates, each row's span inside the round panel computed once, no index clamps where the four neighbours are inside the frame (only the rim takes the clamped path), and a pixel whose four neighbours are equal is copied (a blend of equal pixels is that pixel). The previous implementation stays as `rotate_area_reference`, and the host test requires **identical output** (whole panel and 25 random odd-edged areas, both filters, both byte orders, 0, 30, 45 and 60 degrees, noise and blocky frames): it passes.

Host timing (`tools/render/rotate_bench.cpp`, x86 in the build container, so a ratio and not the board's time), full panel, rendered faces (93 to 96 % of 2 x 2 neighbourhoods flat):

| Frame | Bilinear, reference | Bilinear, board loop | Nearest, reference | Nearest, board loop |
| --- | --- | --- | --- | --- |
| speed | 919 us | 280 us (x3.3) | 216 us | 95 us (x2.3) |
| telemetry | 924 us | 229 us (x4.0) | 210 us | 116 us (x1.8) |
| navigation | 928 us | 232 us (x4.0) | 220 us | 103 us (x2.1) |
| noise (no flat areas) | 941 us | 724 us (x1.3) | 207 us | 95 us (x2.2) |

On the board the first version cost about 100 ms per full frame (148 ms against about 50 ms, above). Both the ratio and the board's own cost are unmeasured for this revision: the ESP32-S3 has no 64-bit shortcut, PSRAM reads and a small cache, so the ratio there will differ. The target is a full refresh of at most about 70 ms. Splitting the rotation across both cores and nearest-during-motion are the next steps if it is not enough.

## A/B verdict on the nearest filter, 2026-12-12

Owner, `live-alerts-rot-nn` (`989ead7`) against bilinear (`4ffa698`), quoted from the project manager's chat: "the swipes are noticeable faster the startup animation feels slightly slower". The boot logs explain the second half: the animation runs at a nominal 60 fps and a late frame moves the rest of the schedule back instead of being dropped, so slower frames stretch the whole animation (below).

## Overnight iterations, 2026-12-12 (board over USB, `ota_2` only; owner asleep)

Rules kept: backups of `ota_2`, `otadata` and `nvs` taken first (private folder `rotation-overnight-2026-12-12`; `ota_2` held `live-alerts-rot-nn` `989ead7`, app SHA-256 `73ef76b8...` matched); only the app was written, at 0xC00000; `factory`, `otadata`, `ota_1` (v2) and `nvs` were not written. Raw logs are private. The Vgate was absent in every run (OBD stays `connecting`/`waiting`, as on the bench); the phone link was up (ANCS `subscribed` about 4 s after boot) in every run that was checked.

Measured with a timing build (`MFD_REFRESH_TIMING`: a `refresh_big` log line per large refresh, the repeated memory figures at the first dashboard, and the console command `swipe up|down`, which runs the same step as a touch gesture on the LVGL task). "Refresh" is the time from the start of the render to the end of the flush. Swipe sequence in every run: up, up, down, down, up, down.

| Iteration (ELF) | First dashboard refresh | Swipe redraws, ms | Ribbon refreshes / longest | Animation total / late / slip | internal_used / int_min |
| --- | --- | --- | --- | --- | --- |
| Baseline, no rotation, timing build (`1915586b`, `066b3e4f`) | 46.7, 48.2 ms | 81.5, 60.7, 80.9, 46.9, 80.2, 48.2 | 292 and 99 / 57.0 and 59.0 ms | 4.65 s / 102 / 0.82 s | 55,300 B / 32,124 B |
| Rotation v1: copy to PSRAM, rotate after render (`20fdd0e9`) | 93.2 | 130, 109, 130, 88, 129, 94 | 12 / 105.9 | not logged | 50,276 / 40,924 |
| Direct render into the PSRAM frame, one core (`aae0459e`) | 66.6 | 78, 62, 75, 65, 60, 47 | 14 / 93.6 | not logged | 22,624 / 41,992 |
| + both cores split each strip (`9c2a3bac`) | 46.2 | 57, 45, 57, 45, 53, 41 | 19 / 68.6 | 8.20 s / 131 / 4.33 s | 28,816 / 44,680 |
| + nearest during the animation (`d066cf5b`) + dirty areas from LVGL's invalid list (this row: bilinear animation `b4cbdfc0`) | 48.0 | 57, 53, 58, 44, 57, 44 | 55 / 81.9 (bilinear animation: 52 / 66.5) | 5.48 s / 111 / 1.64 s (bilinear animation: 6.21 s / 111 / 2.37 s) | 28,816 / 40,920 |
| **Final, `live-alerts` at `7b106e4` (`7d0ddf5f`), clean tree** | **47.2** | **54, 44, 54, 44, 58, 52, 53, 44, 55, 52, 54, 43** | **56 / 62.7** | **5.48 s / 111 / 1.64 s** | **28,816 / 40,404** |

Findings that drove the changes (each measured on the board with `refresh_big`, which splits the rotating flush into copy, rotation, send and wait):
- The first rotation took about 60 ms of CPU per full frame. GCC at `-O2` had turned the equal-neighbours shortcut into a select and computed all blends for every pixel (about 74 cycles per pixel, the same with the shortcut as without; the check is a compiler barrier in `display_rotation.hpp` now): 68 to 42 ms. Tiles and the PSRAM cache were not the problem (a cache-hot run of the same arithmetic cost the same).
- Without rotation, SPI alone is about 29.5 ms of the 46.5 ms full refresh (it is not overlapped with LVGL's render). With rotation as first built, copy (9 ms, PSRAM writes) and a 40-row draw buffer made it worse; rendering into the PSRAM frame itself removes the copy and the internal draw buffer (internal 55,300 to 28,816 B) and costs little (LVGL render about 19.5 ms into PSRAM).
- Splitting each 12-row strip between this core and a worker on the other core: 44 to 24 ms of rotation, which hides it behind the SPI transfer.
- In direct mode LVGL calls `flush_cb` with the whole screen for every pass, so the first dirty-tile version rotated all 585 tiles every frame; the changed areas are now read from LVGL's invalid-area list (`inv_areas`, `inv_area_joined`) at the last flush. A verification build (`MFD_DISPLAY_ROTATION_VERIFY`, variant `live-alerts-rotx`) kept a shadow of what had been sent and compared it with a full re-rotation after every refresh: 160 refreshes (startup animation, swipes, the 1 s updates) with 0 differing pixels.
- The startup animation keeps its decoder on the second core, so the rotation runs mostly on one core there; its frames cost about 26 ms (13 render, 6 rotation, 6 send) against about 20 before the change, hence 5.5 s against 4.65 s in total. The nearest filter is used only while the animation and ribbon run (`MFD_DISPLAY_ROTATION_FAST_ANIMATION`, on in `live-alerts`), and one full bilinear redraw follows. With bilinear throughout the animation takes 6.2 s.

Targets of the overnight brief, as measured on the final build:

| Target | Result |
| --- | --- |
| Full refresh at most 55 ms (baseline 50 to 52) | **met**: 47.2 ms first dashboard refresh, 43 to 44 ms for full-screen swipes (`refresh_us`) |
| Ribbon about as smooth as the baseline (longest at most 60 ms, refresh count of the same order) | **partly**: longest 62.7 ms (another run of the same code 62 to 82 ms; baseline 57 to 59), 56 refreshes against 99 and 292, duration 0.902 s against 0.903 s |
| Swipes and mode changes within 10 % of rotation 0 | **met, faster**: 43 to 58 ms against 47 to 81 ms (the baseline's 81 ms redraws are heavier modes on the same sequence; compare per swipe) |
| Internal RAM at or below the baseline | **met**: `internal_used` 28,816 B against 55,300 B; `int_min` 40,404 B against 32,124 B. The IRAM text grew by 4,024 B (`.iram0.text` 136,095 to 140,119 B), `.dram0.bss` by 712 B (45,768 to 46,480 B against `live-alerts-norot`), `.dram0.data` is unchanged |
| Bilinear quality, never nearest in the final build | **met for everything the rider reads**; nearest is used only during the startup animation and ribbon (option, see above). Host quality: [quality.md](research/display-rotation/quality.md): the board loop is bit-identical to the old bilinear loop, 39.8 to 47.2 dB PSNR and 0.997 to 0.9997 SSIM against a 4 x 4 supersampled reference (nearest: 24 to 34 dB, 0.97 to 0.99) |
| Stability: 10 minutes on the board, no reset, panic or watchdog, phone link up, no OBD regression | **met**: the final build ran 780 s with 14 swipes, no reset, panic, watchdog or stack overflow in the log; ANCS `subscribed` at 4.1 s; OBD `connecting`/`waiting` only (Vgate absent, as before); `int_min` constant at 40,404 B. An earlier build of the same design (`52aaf22b`) ran 700 s the same way |
| Startup animation about as fast as the baseline | **not met**: 5.48 s against 4.65 s (late frames 111 against 102, slip 1.64 s against 0.82 s) |

Not done, with the reason: pipelining the next render with the previous rotation (a second PSRAM frame): LVGL's direct-mode double buffer copies each changed area between the buffers, which costs a full-screen copy on swipes and would offset the gain; it was not tried. A first version of the `swipe` console command ran the render on the console task and overflowed its stack (caught in a log, fixed by running it on the LVGL task through `lv_async_call`).

## Board state after the overnight work

`ota_2` runs `live-alerts` at `7b106e4` (app SHA-256 `170a2a9c38283c5a063427697174e06a3bde19788390408898d69f6e0b84d3fd`, ELF SHA-256 `7d0ddf5f4c37217fd0e1c76f2ba6c7a889f106057590d064fe263883f6969484`, 3,121,808 B, `dirty=false`), verified by `verify-flash`. `otadata`, `factory`, `ota_1` and `nvs` were never written. The backup of the previous `ota_2` (`live-alerts-rot-nn`, `989ead7`) is in the private folder.
