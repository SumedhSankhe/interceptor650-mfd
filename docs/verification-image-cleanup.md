# Image cleanup (2026-12-13): measurements and checks

Owner decisions of 2026-12-13, after the auto-switch (#200) and the Telemetry glance (#201) left `live-alerts` with 6,688 B
spare in its 3 MiB factory slot. Two review-only audits measured what could go; the owner chose from them in a voice
session. This record keeps raw numbers apart from what they mean. Nothing here was run on the board.

## What changed

| Owner decision | Change |
|---|---|
| Drop gen2 entirely | The Codes mode draws the gen3 Codes page (`draw_codes_page`, the one the Telemetry rotation uses) with the status row under it, the clock, the missed-call badge and the bench label. `gen2_face.cpp/.hpp`, the 15 `gen2_<size>.c` fonts, `tools/fonts/gen2_fonts.py` and its test are removed. The clock text and the day/night choice are in `gen3_clock.cpp`. `Gen2FaceOptions` became `Gen3FaceOptions`; its `mock_navigation` field drew a label only in the gen2 Hybrid and Navigation screens, which gen3 replaced, so it is gone. The portable logic in `include/mfd/gen2_*.hpp` stays (gen3 uses its formatting and wording) with its host test. |
| One font family, sizes unchanged | 76, 44, 42, 14 px and the `gen2_23` glyphs (merged into `gen3_l23`) are generated as gen3 fonts with the glyph sets the gen2 fonts had. The maintenance screen (22 and 16 px), the alert sender names (28 and 32 px) and the badge count (16 px) moved from Montserrat to Liberation Sans Bold at the same sizes, with the whole printable-ASCII range at those four sizes. No stock font is in the image; the LVGL default font is `gen3_l16`. Orbitron stays for the Speed and RPM digits. |
| Compressed fonts | `LV_USE_FONT_COMPRESSED=y`; a font is compressed when that saves at least 1,000 B of bitmap data (table below). |
| LVGL trimming | Off: every widget but obj, label, img, line, arc and canvas (the maintenance QR code is a canvas), the flex and grid layouts, `LV_BUILD_EXAMPLES`, and all three themes. |
| Platform | `COMPILER_OPTIMIZATION_ASSERTIONS_SILENT`, `LWIP_IPV6=n`, `BT_NIMBLE_50_FEATURE_SUPPORT=n`, `BT_NIMBLE_DTM_MODE_TEST=n`, `BT_CTRL_DTM_ENABLE=n`, `ESP_COREDUMP_LOGS=n`, `ESP_PHY_ENABLE_VERSION_PRINT=n`, `ESP_WIFI_ENTERPRISE_SUPPORT=n`, `ESP_WIFI_MBEDTLS_TLS_CLIENT=n`, and `-Os` for bt, esp_wifi, lwip, wpa_supplicant, esp_http_server, http_parser, fatfs, sdmmc, nvs_flash, esp_netif, vfs, esp_event, espcoredump, app_update, log, mbedtls and esp_driver_sdspi (root `CMakeLists.txt`; the application and LVGL stay `-O2`). Kept, as decided: `ESP_ERR_TO_NAME_LOOKUP`, NimBLE logging and error names, the log level, full newlib printf, assertions on, the partition table. |

Where the options live: `sdkconfig.defaults` (LVGL, assertions, IPv6, PHY print: every image), `sdkconfig.ble.defaults` (1M PHY, test mode; the retired `ble-dual` bench turns the BLE 5 feature set back on because it uses extended advertising), `sdkconfig.maintenance.defaults` (Wi-Fi enterprise and TLS client) and `sdkconfig.coredump.defaults` (core dump logs).

**LVGL default font.** LVGL's Kconfig choice for the default font always selects one stock font (Montserrat 14 here), so a Liberation default cannot be set in sdkconfig alone. The root `CMakeLists.txt` defines `LV_FONT_DEFAULT=&gen3_l16`, `LV_FONT_CUSTOM_DECLARE` and `LV_FONT_MONTSERRAT_14=0` for every component. The generated `sdkconfig` still lists `CONFIG_LV_FONT_MONTSERRAT_14=y` and `CONFIG_LV_FONT_DEFAULT_MONTSERRAT_14=y` (the forced choice member); the symbol table of the `live` ELF has no `montserrat` symbol and one theme symbol, the core's `lv_theme_apply`.

## Image sizes

`firmware/build.sh`, clean builds, app `.bin` bytes; the factory slot is 3 MiB = 3,145,728 B. Baseline: `main` at `2b9b5d9`, as measured by the audit that started this.

| Image | Baseline | After the firm changes | Spare in the slot |
|---|---|---|---|
| `live` | 2,984,944 | 2,529,632 (−455,312) | 616,096 |
| `live-alerts` | 3,139,040 | 2,619,760 (−519,280) | 525,968 |

Clean builds of `89cd79e` (app version `v0.1.1-32-g89cd79e745b7`, not dirty): `live` app SHA-256 `aa3e356f…`, `live-alerts` `e9335437…`. An earlier build of the same firmware on the uncommitted tree gave 2,529,616 B and 2,619,760 B. Not attributed step by step: the audits measured the parts on the old tree (the gen2 face about 91.5 KB, the LVGL widgets, examples and default theme about 55 KB, the platform set about 119 KB, platform `-Os` about 44 KB), stacked trials that overlap; this record does not claim a split.

## Compressed fonts

Bitmap bytes per font, measured by generating each font both ways with lv_font_conv 1.5.3 (the glyph tables, curves and descriptors do not change). Compressed where the saving is at least 1,000 B.

| Font | Uncompressed B | Compressed B | Saved B | Used |
|---|---|---|---|---|
| `gen3_o121` (Orbitron) | 24,616 | 3,926 | 20,690 | yes |
| `gen3_l76` | 8,497 | 3,981 | 4,516 | yes |
| `gen3_l56` | 6,239 | 3,426 | 2,813 | yes |
| `gen3_l32` | 9,272 | 6,650 | 2,622 | yes |
| `gen3_l64` | 5,364 | 2,809 | 2,555 | yes |
| `gen3_l44` | 5,346 | 3,330 | 2,016 | yes |
| `gen3_o40` (Orbitron) | 2,879 | 1,022 | 1,857 | yes |
| `gen3_l28` | 7,277 | 5,500 | 1,777 | yes |
| `gen3_l42` | 3,295 | 1,835 | 1,460 | yes |
| `gen3_l22` | 4,787 | 3,862 | 925 | no |
| `gen3_l23` | 3,509 | 2,626 | 883 | no |
| `gen3_l30` | 1,763 | 1,254 | 509 | no |
| `gen3_l19` | 1,558 | 1,293 | 265 | no |
| `gen3_l16` | 2,833 | 2,577 | 256 | no |
| `gen3_l14` | 494 | 439 | 55 | no |
| `gen3_o23` (Orbitron) | 182 | 71 | 111 | no |

The nine compressed fonts save 38,812 B of bitmap data in all; the decoder adds code to `lv_font_fmt_txt.c` (not measured separately). The Orbitron source is the Google Fonts `Orbitron[wght].ttf` (SHA-256 `f42db2dd…`, as recorded in `font-notices.txt`), instanced at weight 900. The instance's own SHA-256 differs from the recorded one (fonttools writes a timestamp), but lv_font_conv made byte-identical `gen3_o23`, `gen3_o40` and `gen3_o121` from it (uncompressed), so the glyphs are unchanged. The extra CPU is on the LVGL task: every compressed glyph is decoded each time it is drawn (the Speed and RPM digits, the 64 px tile values, the Navigation and Hybrid distances). Not measured on the board.

## Off-board renders

`tools/render/render.sh docs/research/mfd-hmi-gen3/image-cleanup-2026-12-13` (LVGL 8.3.11 built with the same trimmed settings: no theme, no layouts, only the widgets the firmware creates, compressed fonts, `gen3_l16` as the default font). 133 scenes report a layout check (the face scenes by `gen3_face_layout_conflicts()`, the maintenance screen by a check added to the render harness for this record); 132 report `layout_conflicts=0`, the maintenance screen 1 (below). The 134th picture, `pattern.png`, is the harness's own test pattern.

Against a render of `main` made the same day, 66 scenes differ outside the right-hand rim; every other scene (Telemetry, Speed and RPM, Navigation, Hybrid, roundabouts, cruise view) is **pixel-identical**, which is the check that the compressed fonts and the font merge change nothing drawn. The differing scenes are exactly the ones that draw the Codes mode, a phone alert or call (sender names in Liberation instead of Montserrat), the missed-call badge (digits), the maintenance screen, and the harness's Montserrat test pattern (`pattern.png`). A few Speed and RPM scenes also differ in a 4 px strip at the right edge: the old render showed LVGL's default-theme scrollbar of the (scrollable) screen there; the board clears that flag on its screen, so it never showed, and with no theme it is gone from the render too.

- **Codes mode** is the gen3 page (`badge-codes-*`, `alert-codes-lamp-on`, `call-codes-lamp-on`): three codes with their service words, `+1 MORE`, the warning-lamp count, the clock and the badge.
- **Maintenance screen** (`maintenance-qr.png`): white QR box, amber ground, black Liberation text. The `qr_box` is styled explicitly in the code that already existed (white background, no border, no radius, no padding, not scrollable) and renders the same without the default theme. The render's check of that screen reports `layout_conflicts=1`: the title's line box (x 116 to 350, y 34 to 55) has its top corners about 5 px outside the radius-226 circle (231 px from the centre). The ink is inside; the same box was outside with Montserrat 22. This is the unchanged layout of that screen, not changed here.
- **Alerts with long senders** (`alert-navigation-long-name`, `call-speed-long-name`): cut with "..." as before, inside the circle.

## Tests run (this tree, `5b6a2a8`)

- All the steps of `.github/workflows/host.yml` except the browser (Chromium) steps, run in the build container from the workflow's own commands: the Python suites (tools/ble, bike, coredump, scanner, obd, maint, imu, fonts), every C++ host test with `-Wall -Wextra -Werror -pedantic`, `tools/obd/test_replay.py` and `simulator/test_render.py`: exit code 0.
- `python -m unittest discover -s firmware -p 'test_*.py'`: 43 tests OK.
- The font tests (`tools/fonts`, 36 tests) now also check that no source names a `gen2_<n>` font or, outside the legacy faces and the scanner, a Montserrat font, that every declared gen3 font is generated and in `CMakeLists.txt`, and that each font's Opts line carries exactly its table's glyphs and the right compression flag.
- Build: `live` and `live-alerts` build clean.

## Not tested (needs the board)

See the board results at the end of this record for what was later flashed; the list below is what was still open when this PR was written, and what is still open is restated there. Open: the boot and the startup animation; Codes mode on the panel; the maintenance screen on a phone, including a join and a log download with IPv6 off; the BLE link to the Vgate and to the iPhone with the BLE 5 feature set off and the platform at `-Os`; Wi-Fi download speed at `-Os`; the CPU cost of the compressed fonts on the Speed and RPM screen; the icons; a core dump with the dump logs off. The platform `-Os` and the options were measured by the audits as size only.

## Other variants

Built after the change (`firmware/build.sh`): `dashboard` (app 771,888 B), `qemu-endurance` (741,152 B) and the retired `ble-dual` (1,084,640 B) build. `dashboard`, the endurance and emulator images and the retired benches first failed to link, because the default font was referenced only by LVGL; `dashboard_start` now names it (second commit). **`scanner` (local only) built again (fixed on 2026-12-13 at the owner's request).** `scanner.cpp` used the bar widget and Montserrat 40 and 22. The variant now has its own layer `sdkconfig.scanner.defaults` (`CONFIG_LV_USE_BAR=y`; the bike images keep the widget off), the bar's track and indicator are styled explicitly (no theme), and the banner and detail text use Liberation Sans Bold at 40 and 22 px. `gen3_l40` (printable ASCII, compressed, from `gen3_fonts.py`) is compiled only into the scanner image; `gen3_l22` was already in the bike images. Build: `scanner` app 1,999,120 B. **The scanner stays off the board:** it is built only when the owner wants to scan all the codes (owner, 2026-12-13); it was not flashed and ota_0 was not touched. The bike images after this change (clean builds, same sizes as before): `live` 2,452,496 B and `live-alerts` 2,523,456 B, byte counts unchanged; their app SHA-256 differ from the earlier builds (`live` `79151aa4…`, `live-alerts` `00fc809d…`) because the app version string (git describe, `v0.1.1-39-g86d14678be43`) and the compile time are inside the image. The host suites and the font and firmware tests were rerun and pass. **`MFD_LEGACY_FACES=ON` does not build either** (the earlier three faces draw Montserrat; no variant or CI job sets it). Not built: the other local-only and retired variants.

## Trial T-A: Zopfli recompression of the startup animation

A separate commit at the end of the branch. **Kept by the owner on 2026-12-13** after seeing it on the board ("animation looks fine"; see the board results below). Drop the commit to return to the zlib-9 asset.

- **What.** `startup_animation.bin` is `firmware/virtual/startup75/approved.bin` repacked by `pack.py --level 9 --xor`: 150 frames, each a 16-byte header, the dirty-rectangle bounds and one zlib stream. The same payloads are compressed with Zopfli (`zopfli` 0.4.3 from PyPI, 60 iterations, run on a development machine in a scratch virtual environment; the build container has no Zopfli) and committed as `startup_animation.zopfli.bin` (1,015,082 B, SHA-256 `0809083510f11176…`); the build copies it. Zopfli writes ordinary zlib streams, so `startup_animation.c` and its `tinfl_decompress` call are unchanged.
- **Byte-identical decode.** `verify_zopfli.py` (standard library only) rebuilds pack.py's zlib-9 asset from `approved.bin` and, for each of the 150 frames, compares the header fields except the compressed length (raw size, area count, canvas CRC), the bounds, and the inflated payload with Python's `zlib`: all 150 are equal. The build runs it before it copies the asset, and `.github/workflows/host.yml` runs it. What this does not cover: the board's decoder is the ROM `tinfl` (miniz), which was not run on the host; both use standard deflate, but the animation on the board is the real test.
- **Size.** Asset 1,078,842 B to 1,015,082 B (−63,760 B, 5.9 %). Clean-tree builds with the trial: `live` 2,465,872 B (−63,760; 679,856 B spare), `live-alerts` 2,556,000 B (−63,760; 589,728 B spare).
- **Other iteration counts** (same frames): 5 iterations 1,016,310 B, 15 iterations 1,015,560 B, 60 iterations 1,015,082 B. Per-frame xz and whole-stream xz were measured offline by the audit (935,932 B and 803,008 B) but need a decoder that is not built.
- **Decode time.** Host `zlib` inflates both versions of all 150 frames in about the same time (9 ms a pass, indicative only). Not measured on the board: the animation's frame pacing and hand-off.

## Trial T-B: 4-bit alpha for every gen3 icon

A separate commit at the end of the branch (after T-A). **Kept by the owner on 2026-12-13** ("the icons look good"). Drop the commit to return to 8-bit masks.

- **What.** `tools/icons/gen3_icons.py` now writes every icon and logo mask as `LV_IMG_CF_ALPHA_4BIT` (16 opacity levels, two pixels a byte; level v is opacity v × 255 / 15). Before, only the four call handsets were 4-bit (the earlier stage kept the rest at 8 bits so their renders stayed byte-stable). The drawings are unchanged: the script renders the same SVGs with headless Edge at the same pixel sizes, and with the depth set back to 8 it reproduces the committed `gen3_icons.c` byte for byte (checked before the change). Only the edge shading drops from 256 to 16 levels. The WhatsApp mask keeps its one shared colour constant.
- **Size.** Mask data 73,647 B to 40,645 B (−33,002 B; 28 icons and logo sizes).
- **Look.** The same renders as above, redone with the 4-bit icons (not committed): 101 of the 134 pictures differ from the 8-bit ones, by at most 9 of 255 in any colour channel, around icon edges only; every layout check is unchanged.
- **Image size** (clean-tree build on top of T-A): `live` 2,452,496 B (−13,376 against T-A; 693,232 B spare), `live-alerts` 2,523,456 B (−32,544; 622,272 B spare). Less in `live` because it carries fewer icons than `live-alerts` (the alert and call icons are linked only there).

| Image | Baseline | Firm changes | + T-A | + T-B | Spare after T-B |
|---|---|---|---|---|---|
| `live` | 2,984,944 | 2,529,632 | 2,465,872 | 2,452,496 | 693,232 |
| `live-alerts` | 3,139,040 | 2,619,760 | 2,556,000 | 2,523,456 | 622,272 |

## Board results (2026-12-13, owner present)

Raw readings from the session that flashed the board; the owner's words are quoted.

- **Image and slot.** The clean `live-alerts` build of source `5baa4e2` (identical file for file in `firmware/` and `tools/` to the PR head `a74e0b1`; app SHA-256 `f3b4ea58…678c`, 2,523,456 B) was written to **ota_2 only**: `write-flash` "Hash of data verified", `verify-flash` "digest matched". otadata read back identical before and after (`6bcdd11f…2f93`); nvs, factory, ota_0 and ota_1 were not written. Backups are in the owner's private folder.
- **Boot log.** `elf=c2f158e6a` (matches the build manifest), `first_dashboard_ms=6442`, no W or E lines in about 45 s; `int_free` 109,763, `int_min` 58,404, `psram_free` about 5.34 MB. The MAINT boot/slot line was missed (capture started at about 13 s), so the slot is inferred from the ELF and otadata.
- **Startup animation (T-A).** The owner restarted the board: "animation looks fine". **T-A is kept.**
- **BLE link and Codes mode.** With `tools/obd/vgate_sim.py --stored P0133,P0171 --pending P0300 --mil-on` (synthetic codes), the board linked over BLE (1M PHY, Bluetooth 5 off, platform `-Os`) and polled normally (`0101`/`03`/`07` and the PID cycle, replies in about 50 ms). Owner: Codes mode on the gen3 page and the lamp "look good".
- **Icons (T-B).** "the icons look good". **T-B is kept.**
- **Maintenance mode.** Owner, same ota_2 image: "maintenance works, download completed". The iPhone joined `MFD-MAINT` with IPv6 off, the page loaded and a download completed. No speed was measured. **Owner decision, 2026-12-13:** after seeing the screen on the panel, the maintenance title "looks fine"; it stays where it is, with no nudge. The render harness's `layout_conflicts=1` on the maintenance scene (the title's line box corners about 5 px outside the radius-226 circle) is accepted by the owner.
- **Still untested:** the iPhone BLE link on this image; Wi-Fi download speed at `-Os`; the compressed-font draw cost on Speed/RPM.
