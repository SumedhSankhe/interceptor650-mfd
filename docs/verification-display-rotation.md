# Display rotation: verification record (ADR-021)

Status: implemented behind `-DMFD_DISPLAY_ROTATION=ON` (default OFF). On in the `live-alerts` bench variant, off in `live`. Host-tested and built, 2026-12-11. **Nothing has run on the board** (the board is in the housing; no board access in this session). Decision and alternatives: [ADR-021](adr/README.md#adr-021--display-rotation-for-the-tilted-mounting-one-combined-rotation-in-the-flush-path).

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

## Memory (arithmetic from the source, not a boot log)

| | Before | After |
| --- | --- | --- |
| Normal boot, internal DMA | two 58-row draw buffers, 2 x 54,056 = 108,112 B | one draw buffer 54,056 B + two strips of 12 rows 2 x 11,184 = 22,368 B: 76,424 B (**-31,688 B**) |
| Maintenance boot, internal DMA | 16-row buffer 14,912 B + the second buffer, allocated at 58 rows, 54,056 B = 68,968 B | 14,912 B + two strips of 4 rows 2 x 3,728 = 7,456 B: 22,368 B (**-46,600 B**) |
| PSRAM | | **+434,312 B** (466 x 466 x 2 frame); earlier records show 5.5 to 7.4 MB free |
| LVGL rotation buffer (`CONFIG_LV_DISP_ROT_MAX_BUF` = 10,240 B) | taken by `sw_rotate` | no longer requested; where it came from (internal or PSRAM) was not checked |

The internal-RAM rule (no increase against today's `live-alerts`) holds by this arithmetic. The heap low point after boot (about 32 KB before) must be read from a boot log; the new allocations happen once, at `app_main`, before the radios start.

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
