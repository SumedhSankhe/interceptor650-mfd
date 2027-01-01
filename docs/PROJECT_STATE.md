# Project state — hardware-validation checkpoint

Last updated: 2027-01-01: fill-up trip counter built, in a pull request, not flashed ([section](#fill-up-trip-counter-2027-01-01-pr-open)). Earlier the same day: release `v0.3.2` of `live` published: the watchdog restarts (#236) and the RE app's late opening (#235) are fixed, and crash dumps can be downloaded from the maintenance page (#238) ([section](#release-v032-of-live-published-2027-01-01)). Earlier the same day: release `v0.3.1` published ([section](#release-v031-of-live-published-2027-01-01)). Earlier, 2026-12-31: Pictures screen and maintenance page merged (#231), pre-turned startup animation merged, off by default (#232); two more interrupt-watchdog resets on the development board, cause open ([section](#pictures-screen-and-smoother-startup-2026-12-31-merged-231-232)). Earlier, 2026-12-22: the bike board runs release `v0.3.0` from its factory slot, with an SD card fitted ([section](#bike-board-flashed-with-v030-2026-12-22)). Earlier, 2026-12-19: city ride with Google Maps over ANCS recorded, and `ota_2` now logs Apple Maps too ([section](#city-ride-with-google-maps-over-ancs-2026-12-19)). Earlier, 2026-12-18: release `v0.3.0` of `live` published ([section](#release-v030-of-live-published-2026-12-18)); verification records moved into `docs/verification/<area>/`; phone pairing at the board merged (#223), bench-tested ([section](#phone-pairing-at-the-board-2026-12-18-pr-open)); a second identical board was ordered for the bike, and the current board stays the development board. Earlier, 2026-12-16: thermal brightness derate merged (#221) and bench-tested on the board ([section](#thermal-brightness-derate-2026-12-16-merged-221)). Earlier, 2026-12-15: iMessage and Teams alert icons from Flaticon merged (#219) and `ota_2` holds the ANCS dump bench image ([section](#alert-icons-and-ota_2-2026-12-15)). Earlier, 2026-12-14: release `v0.2.0` of `live` prepared, not tagged ([section](#release-v020-of-live-prepared-2026-12-14)); decided 2026-12-13: one image with TripperDash++ navigation ([section](#one-image-with-tripperdash-navigation-2026-12-13-decided)); merged on 2026-12-13/14: route start auto-switch and call banner (#200), Telemetry glance (#201), image cleanup (#202), the four features in `live` and `live-alerts` retired (#205), IMU radar (#204, #206) and its tilt calibration from the maintenance page (#209). Earlier, 2026-12-12, night: the night-ride build merged (#196; [section](#night-ride-build-2026-12-12-merged)). Earlier that night: **first ride with `live-alerts`, 69.6 min, no reset** ([section](#night-ride-with-live-alerts-2026-12-12)). Earlier, 2026-12-12: phone battery logging merged (#193, `live-alerts`) ([section](#phone-battery-logging-2026-12-12-merged)). Earlier, 2026-12-11: phone alerts Stage 1 in a pull request ([section](#phone-alerts-stage-1-2026-12-11-pr-open)). Earlier, 2026-12-10, evening: **resets decoded: both ride core dumps stop in the I2C interrupt handler**, phone bond and phone date over CTS (#179), structured link and I2C logging (#180), every crash kept: summary line and copy to the SD card (#183), decode and ELF archive scripts (#182) ([section](#ride-resets-decoded-phone-pairing-and-structured-logging-2026-12-10)). Earlier, 2026-12-09: core dump to flash proven on the board, `v0.1.1` tagged ([section](#core-dump-to-flash-and-v011-2026-12-09)). Earlier, 2026-12-08: first ride with the ride image (`live` from `336f5e1`, fast profile and IMU); **two interrupt-watchdog resets while riding, cause unknown**; fast profile, 16.5 % throttle limit and the IMU ride item measured ([section](#first-ride-with-the-ride-image-2026-12-08)). Earlier, 2026-12-07: IMU capture merged with its start-up memory fix (#153), 6-hour bench soak recorded (#157), ADR-019 log convention accepted and implemented (#158), `live` from `5eba8c4` flashed to the factory slot; **owner: no more testing until the unit is ready to be mounted on the bike in its enclosure** ([section](#bench-pause-and-2026-12-07-merges)). Earlier, 2026-12-06 Pacific, night: Wi-Fi maintenance mode merged (#149) and `live` from main flashed, bench-checked with the Vgate simulator; the real-ECU check of the final throttle limit is pending ([section](#wi-fi-maintenance-mode-116-merged-2026-12-06-pacific)). Earlier, 2026-12-05 Pacific, evening (2026-12-06 UTC): navigation display changes #136–#139 merged and flashed, bench-checked with the Vgate simulator and the RE app, ride check pending ([section](#navigation-display-changes-136139-2026-12-05-pacific)). Earlier, 2026-12-05 Pacific (reconciled with GitHub through PR #134 and #131: [checkpoint](#checkpoint-2026-12-05)). Earlier, 2026-12-04 Pacific, night (`v0.1.0` tagged, draft pre-release checked and flashed, board checks recorded: [section](#first-release-v010-of-live-prepared-2026-12-04)). Earlier, 2026-12-03 Pacific, night (owner bench check: the board runs in the Tripper housing on 12 V through a step-down module into J1; vertical header pins and a fitted microSD card do not fit the housing; [power and housing](#header-power-and-housing-fit-owner-bench-check-2026-12-03)). Earlier that late evening (gen3 face merged into `live`: #99, #102, #106; owner bench check; ride check pending; [gen3 section](#display-language-third-generation-implemented-3-7-2026-12-03)). Earlier that night (repository licensed Apache-2.0, [Licence](#licence-owner-decision-2026-12-03)). Earlier that evening (gen3 display design after the first logged ride, design only: [gen3 record](research/mfd-hmi-gen3.md)). Earlier that evening (first ride with `live`, logged; PR #93 fixes a phone-reconnect race found on it; PR #95 adds the SD-card ride log downloaded over USB; [ride record](verification/phone/tripper-pod.md#first-ride-with-the-unified-image-2026-12-03)). Earlier 2026-12-03 (one image: the Tripper pod navigation and RE-app clock folded into `live`, ADR-018; the `pod` variant retired; next is the logged on-bike stationary session with the Vgate and the RE app together). Earlier 2026-12-03 (PR #87: the RE app's directions draw on the gen2 face through the community icon table; the depart step showed a straight arrow on the board, stationary; PR #86, merged only into the stacked branch, reaches main with it; [pod record](verification/phone/tripper-pod.md#community-icon-table-2026-12-03)). Earlier 2026-12-03: Tripper pod navigation reaches the gen2 face ([record](verification/phone/tripper-pod.md#navigation-on-the-face-2026-12-03)). 2026-12-02 Pacific, evening (ANCS bench: native Google Maps sends no turn-by-turn over ANCS; the board is left on the `ancs` bench image at the owner's request; [record](verification/phone/ancs.md)). 2026-12-02 Pacific (PR #82 merged: the #75 startup animation is in the `live` image and `panel.c` starts every image from a black screen. Earlier the same day, checkpoint reconciled with GitHub after PRs #68–#79: the OBD provider, the gen2 face and the `live` base image are on main. Earlier on 2026-12-02 UTC: PRs #61–#65; reproducible firmware builds, PR #61; on-bike OBD discovery, PR #64; portable OBD parser and replay, PR #63; Vgate and iPhone time bench; physical coexistence session 2). This is a dated checkpoint, not a substitute for inspecting live repository state. Sections below are dated; where an older section conflicts with [Current milestone](#current-milestone) or the [issue inventory](#issue-inventory-checkpoint-2026-12-02-utc), those two are current.

## Fill-up trip counter (2027-01-01), PR open

The board integrates ECU speed (`010D`) into a distance since the last fill-up, kept in NVS, shown on the Telemetry fuel-trim page, and reset by a 3 s hold that opens a nudge wheel for the bike's own trip-meter number and then one for the fuel added (skippable). Each of up to 100 fill-ups keeps both distances, the fuel amount and time-weighted averages of how the tank was ridden; no mpg or range is computed. Design and the history format: [research/fill-up-counter.md](research/fill-up-counter.md). Record: [verification/obd/fill-up-counter.md](verification/obd/fill-up-counter.md).

- **Verified:** host tests, the entry's touch handling off-board, and the `live` build.
- **Not verified:** nothing was flashed; no board, touch, power-cut or on-bike result. A history view is separate work.

## Release v0.3.2 of `live` (published 2027-01-01)

Published by the owner as a full release. Notes: [release-notes/v0.3.2.md](release-notes/v0.3.2.md).
- **Contents since `v0.3.1`:** the corrected I2C driver (#236, [record](verification/board/i2c-watchdog.md)), the RE app answered first (#235, [record](verification/phone/re-app-reopen.md)), and crash dump downloads from the maintenance page (#238, [record](verification/radio/wifi-maintenance.md#crash-dump-downloads-2027-01-01)). Partition table and `live` build options unchanged.
- **Release build:** tag `v0.3.2` on `b891df1`, `"dirty": false`, app 2,628,272 B, SHA-256 `16a7c7dbc9e4799108b85855fd97dee3cd34a966bc07c38f02f1b2a134c4b73d`, ELF SHA-256 `dced4131…`. `SHA256SUMS` passed.
- **Board check (development board, the draft's own files, `factory` slot):** the boot log shows `v0.3.2`; the phone reconnected without pairing and alerts subscribed; the OBD simulator was polled for 50 s; no panic and no I2C timeout in about 110 s of running; `LOG00448.TXT` was fetched over USB (209,998 B). In maintenance mode over Wi-Fi: 86 crash dump files (43 dumps) listed, the 1,782,272 B tar matched the list, 33 of 33 dumps matched earlier USB copies, bad names were refused, and the log list and a log download worked.
- **An earlier draft** of `v0.3.2`, built from `4fb9733` without #238 (app SHA-256 `09281a82…`), was replaced before publishing. The RE app was checked on that draft only: opened twice about 15 minutes after start, it connected both times. The code for it is the same in the release.
- **Longer bench run:** both fixes together ran four hours with no reset, no I2C timeout and no link drop, before the release build ([record](verification/board/i2c-watchdog.md)).
- **Boards:** the development board runs `v0.3.2` from `factory`. The bike board still has `v0.3.0`.
- **Not tested:** a ride, the RE app opened with the engine off, the startup animation watched on this build, and crash dump downloads in a phone's browser.

## Release v0.3.1 of `live` (published 2027-01-01)

Published by the owner as a full release. Notes: [release-notes/v0.3.1.md](release-notes/v0.3.1.md). It has the two faults fixed in `v0.3.2`.
- **Contents since `v0.3.0`:** the maintenance page only (fast log list, pages, search, new order; #231). `MFD_PICTURES` and `MFD_STARTUP_TURNED` are off. The `live` build options and the partition table are unchanged.
- **Build check:** `firmware/build.sh live` on a clean `239d24a`: exit 0, `"dirty": false`, app 2,626,464 B. This is not the release build; the workflow builds from the tag.
- **Draft check:** the draft's own files were flashed to the development board and tested before it was published.

## Pictures screen and smoother startup (2026-12-31), merged (#231, #232)

- **Pictures screen (#231).** A slideshow from the SD card with the Dust transition, the sideways page after Radar. Option `MFD_PICTURES`, off in `live`; bench variant `live-pictures`. Record: [research/pictures-screen.md](research/pictures-screen.md).
- **Maintenance page (#231).** Pages and search for the log list, which loads in 0.06 s instead of 11.1 s for about 630 files. This part is in `live` from the next build; the picture upload is only in images with `MFD_PICTURES`.
- **Startup animation (#232).** The frames are stored already turned for the housing and sent straight to the panel: all 150 frames, none late, 3.78 s instead of 4.86 s. Option `MFD_STARTUP_TURNED`, off in `live`; bench variant `live-startup`. Record: [verification/display/startup-turned.md](verification/display/startup-turned.md).
- **Interrupt-watchdog resets: cause found 2027-01-01** (a race in ESP-IDF's I2C driver; [record](verification/board/i2c-watchdog.md)); the fix is merged (#236), a ride is pending. Earlier record: Two on `live-startup` on 2026-12-30 (`CD00365`, `CD00366`), the same cause, task and routine as `CD00313` from an image before this change, and the pattern of #165 (closed). Not reproduced in one hour each of `live-startup` and `live-pictures`, without and then with the Vgate simulator and the phone linked. The runs are too short to compare the rates.
- **Not verified:** either option on the bike's board or on a ride; the RE app sending navigation during the long runs.

**Board slots now (development board, 2026-12-31; replaces the `ota_2` entry of 2026-12-19).** `ota_2`: `live-startup`, app 2,675,280 B, ELF `de4f23f4…`, version `v0.3.0-7-g6ec5a7cd7e59-dirty` (built before #232 was committed). Flashed app-only. `ota_1` and `factory` were not written. The bike's board still runs `v0.3.0`.

## Bike board flashed with v0.3.0 (2026-12-22)

The second board (the bike unit; the first board stays the development board) arrived and runs release `v0.3.0`.
- Chip check over USB: ESP32-S3 (QFN56) revision v0.2, 8 MB embedded PSRAM, 16 MB flash.
- Release zip from the published `v0.3.0` release: `sha256sum -c SHA256SUMS` passed for all 10 files, and the bootloader, partition table and app hashes match the release notes. The manifest shows commit `230be18`, `"dirty": false`, version `v0.3.0`.
- Flashed with `esptool` 5.7.0, `write-flash "@flash_args"` (bootloader, partition table, app at `0x10000`, initial OTA data). There was no `erase-flash`; the stock Waveshare firmware was overwritten. Every region was hash-verified.
- Boot log after a USB reset: `App version: v0.3.0`, `Defaulting to factory image`, `MAINT boot=normal slot=factory ... unhealthy_boots=1 crash=0`, startup animation complete, no panic. **Not checked:** the cause of `unhealthy_boots=1`. The likely reason is the reset straight after flashing.
- SD card: a new 8 GB microSD card (maker unknown), fitted without preparing it on a computer. It mounted as supplied, with no format. `SD log=on file=LOG00002.TXT`; `sd status` reported `written_kb=47 dropped_bytes=0`. `sd probe` was refused while the logger held the card. The card's size and name were not read.
- Not done yet, by owner decision: phone, Vgate and RE app pairing. The board name is unset, so the pairing screen shows the default `I650`.

## City ride with Google Maps over ANCS (2026-12-19)

Record: [verification/rides/ride-2026-12-19.md](verification/rides/ride-2026-12-19.md). One log (`LOG00343`), two city legs, 69.8 min, no reset.
- Google Maps sent one category 10 notification per maneuver (title `Navigation Guidance`, the instruction in the message, no distance). Where the RE app ran alongside, all 6 matched the RE maneuver, and 3 of the RE app's 9 maneuvers had no Google Maps notification.
- **Inferred:** Google Maps over ANCS is not enough on its own for city navigation.
- Not verified: Apple Maps over ANCS.

**Board slots now (2026-12-19; replaces the `ota_2` entry of 2026-12-18).** `ota_2`: `live-ancsdump` from the local branch `ancs-dump-apple-maps` at `f1686c9` (`dd4fc5c` plus `com.apple.Maps` in the logged bundles), app 2,618,976 B, ELF `4e327cc1…`. Flashed app-only; the hash was verified, and the previous image was read back privately. `otadata` was unchanged. Boot check: the new ELF hash, phone link up, no panic. `ota_1` and `factory` were unchanged.

## Release v0.3.0 of `live` (published 2026-12-18)

The owner asked for `v0.3.0` on 2026-12-18. Tagging and publishing are owner actions ([releases](releases.md)); this section is the checkpoint the release checklist asks for.

**Published.** Tag `v0.3.0` on `230be18` (the merge of #224), pushed by the owner; Release workflow run 50404897041 (build and draft success). Published by the owner at 2026-12-18 22:54 UTC as a full release (not marked pre-release). App `interceptor650_mfd.bin` 2,617,792 B, SHA-256 `3843efe0ff495aee9c471768735dc41bb6540eb086f4e4f89d6bb881acca740f`; excluding build time `4f1856ae8fa2660e6f6c9fce495a0f5d19322312a4e8078aaa41611e7c83a5a0`; manifest clean, version `v0.3.0`, ESP-IDF v5.5.6. The draft's zip was downloaded and all 10 files matched `SHA256SUMS`. **Not done:** checklist step 5 (flashing the release's own files and the stationary board check); the published notes carry only the generated sections, not the text of [release-notes/v0.3.0.md](release-notes/v0.3.0.md). Release notes text: [release-notes/v0.3.0.md](release-notes/v0.3.0.md).

**Contents since `v0.2.0`** (`45f8056`), in the `live` image:
- Phone pairing at the board: 5 s Radar hold, board name and passkey over a photo, one phone, refused only when moving, Fast link while pairing; the advertised name stays `RE_DISP` (#223, #123 closed).
- Thermal brightness derate: one step to 25 % at a 60 C averaged die temperature, stepped recovery (#221).
- iMessage and Teams alert icons from Flaticon (#219).
- Phone link host split from the pod stand-in, no behaviour change on `live` (#215).
- Not in `live`: the K1G navigation decoder and the `live-nav` variant (#213, #214), and the bench tools (`vgate_sim.py --fixed`, `live-advname`).

**Checks before tagging (2026-12-18).** Candidate `ea12483` (#223): Embedded firmware and Host tests passed on its push; `firmware/build.sh --version` on a clean checkout printed `v0.2.0-12-gea12483ab512`; `build.sh` and `third_party_notices.py` changed since `v0.2.0`, so the Release workflow dry run was run on `main` at that commit: run 50403812746, build job success, draft job skipped as designed; `live` app 2,617,792 B (17 % of the slot free). The partition table is unchanged since `v0.2.0`. Tag the merge commit of the release PR, after checking its CI and `--version` again.

**On the board before release (bench, stationary).** The candidate's code ran on the dev board in `ota_1` (pairing gesture, photo panel, relaxed gate; [record](verification/phone/phone-pair.md)) and, as `live-ancsdump` on top of it (local branch `ancs-dump-main`, `v0.2.0-16-gdd4fc5c376e4`), in `ota_2`: boot, iPhone link bonded and encrypted, alerts subscribed. Thermal derate: [record](verification/board/thermal-derate.md).

**Not verified on the bike:** pairing at the bike, the Fast link during pairing, the thermal derate in the housing, the new alert icons on a real notification.

**Factory slot (2026-12-18, night).** `factory` now holds the published `v0.3.0` app, written app-only at 0x10000 from the release's own `interceptor650_mfd.bin` (SHA-256 `3843efe0…`, checked against the release's `SHA256SUMS`); it replaced `v0.2.0` (read back first, kept privately). `otadata` was not touched, so the board still boots `ota_2`. Boot of the factory image itself not checked.

**Board slots now (2026-12-18, night; replaces the entry below).** `ota_2`: `live-ancsdump` rebuilt on `main` at #223 (`dd4fc5c`, `v0.2.0-16-gdd4fc5c376e4`, app 2,618,896 B, clean), flashed app-only; the previous `40d21ac` image was read back in full first and kept privately. `ota_1`: unchanged, `live` with the pairing gesture. `otadata` boots `ota_2`.

## Phone pairing at the board (2026-12-18), merged (#223)

A second, identical board was ordered for the bike; the current board stays the development board (owner, 2026-12-18). A sealed board cannot use the USB console to pair, so `live` gets #123 (merged as #223, `ea12483`): a 5 s hold in the centre of the Radar screen, with the adapter linked, speed a fresh zero and the engine running, shows the board's name and a passkey for 60 s; a completed pairing forgets other phones. Option `MFD_PAIR_GESTURE`, on in `live`. Decisions, design and every result: [verification/phone/phone-pair.md](verification/phone/phone-pair.md).

- **Bench (dev board, owner's iPhone, Vgate simulator with the new `--fixed 0D=0,0C=1100`).** Already-paired, fresh pairing and re-pairing passed; the last fresh pairing finished 8.2 s after the phone started it. The window asks for the Fast link (not exercised: the link was already fast).
- **Owner changes the same day.** The hold is refused only when a fresh speed from a linked adapter is above zero; no adapter or no data does not block pairing. The panel shows the owner's photo (half size, 54 KB of flash, expanded into PSRAM).
- **RE app and the name.** The RE app finds the pod only as `RE_DISP` (bench variant `live-advname`), so both boards advertise `RE_DISP`; `I650` / `I650 Dev` show on the pairing panel only. iOS still needs an app (nRF Connect) for the first link.
- **Names.** The dev board's NVS holds `I650 Dev`; the bike board will default to `I650`.

**Board slots now (2026-12-18, evening).** `ota_1`: `live` with the pairing gesture and the half-size photo from branch `pair-gesture` (tree as of `b762fb9`, app 2,617,872 B), replacing `live-thermal-stage2` (read back first, kept privately). `ota_2`: unchanged, `live-ancsdump` (first 1 MiB hashed the same before and after the session). `otadata` was restored byte for byte, so the board boots `ota_2` for the owner's ride. NVS holds one phone bond (made with the new pairing), the RE app's pod pairing for this board and the name `I650 Dev`.

## Thermal brightness derate (2026-12-16), merged (#221)

**Merged: #221** (`4e28d95`, `live` only). The ESP32-S3 die temperature, averaged over about 5 s and sampled every 1 s, steps the panel brightness (register `0x51`). Owner decisions of 2026-12-16: at 60 C the brightness drops in one step to 25 %; on a falling temperature it climbs in 2.5 C steps (57.5 C 33 %, 55 C 41 %, 52.5 C 49 %, 50 C 56 %, 47.5 C 64 %, 45 C 72 %, 42.5 C 80 %), holds 80 % down to 35 C and is 100 % below 35 C; it never rises while the temperature rises and only a return to 60 C drops it again. No blanking. A fade of about 1.5 s on recovery. Each change logs `THERMAL level=<pct> temp_c=<avg> reason=trip|recover|boot|sensor_lost`. Option `MFD_THERMAL_DERATE`, on in `live` only; `live-nav` (the experimental V1+V2 integration) does not have it. Record, datasheet limits and every result: [verification/board/thermal-derate.md](verification/board/thermal-derate.md).

- **Why 60 C.** The lowest component rating found is the ESP32-S3R8 at 65 C recommended ambient (85 C with PSRAM ECC); the die sensor reads above ambient. The SH8601Z driver, FT3168, QMI8658C, PCF85063A and W25Q128JV are rated 85 C or better. Waveshare publishes no rating for the AMOLED module, and the ETA6098 charger datasheet was not found. 60 C on the die is a conservative owner choice; the die-to-housing-air offset is unknown.
- **Bench evidence (2026-12-16).** Log analysis of 438 boots (no housing, low ambient): die temperature on the bench mean 41.6 C, maximum 53.9 C; rides with the board in a bag or pocket mean 29.2 C, maximum 35.9 C. Stage 1: an injected-temperature sweep, 18 of 18 steps passed on the board, and the owner watched the panel dim and brighten. Stage 2: a compressed test table (trip at 48.0 C) on the real sensor; two-core load raised the die from 43.9 C to 48.5 C in 242 s, the trip and seven recovery steps happened in order. The 100 % step and a rise partway through a real recovery were not reached.
- **Bench variants** (local only, not in CI or `all`): `live-thermal-test` (USB commands `thermal sim <C>`, `thermal sim off`, `thermal status`) and `live-thermal-stage2` (adds the compressed table and `thermal stress on|off`); PC scripts `tools/bench/thermal_sweep.py` and `tools/bench/thermal_warmup.py`.
- **Not verified.** Nothing on the bike or in the housing: how often 60 C is reached, the offset between die temperature and housing air, the percent-to-brightness mapping step by step, readability at 25 % in sunlight, and the production table on a real temperature. The 0x51 write during LVGL flushes was reasoned from the code and ran without a visible fault in the two bench runs; its cost to rendering is not measured. [#151](https://github.com/SumedhSankhe/interceptor650-mfd/issues/151) stays open (`BAT_ADC` check and the other protective actions are undecided).
- **Burn-in, face changes shelved (owner, 2026-12-16).** Nothing in the code dimmed, shifted or timed out the panel before this. The display audit found the day palette's paper-white ground (`0xF2E8D5`, 07:00 to 17:00) lights the whole disc and is the largest burn-in exposure; the night face is black with dim static rings (RPM ring about 13 % of the disc, Navigation ring about 12 %, Telemetry rim track about 2 %). Off-board renders of three dark day alternatives (high-contrast dark, mid grey, warm dark) and the idea of keeping night all day were drawn and are not decided. A pixel shift of about 2 px every few minutes was agreed in principle (best hook: the rotation stage, `display_rotation.hpp`). The owner shelved the day palette and pixel shift until rides with the board in its housing are done; the thermal derate continues.

**Board slots now (2026-12-16).** `ota_1`: `live-thermal-stage2` at `049da23` (`v0.2.0-16-g049da23de63b`, 2,558,288 B), flashed app-only over USB for the stage 2 test; it replaced the earlier v2 and stage 1 images there (private backups kept). `ota_2`: unchanged, `live-ancsdump` at `d16defc` (first 1 MiB hashed before and after the tests); `otadata` was restored byte for byte, so the board boots `ota_2`. To boot `ota_1` for a bench run an `otadata` record has to be written with esptool (the `live` command does nothing in an image running from `ota_1`). `factory`, `ota_0`, `coredump` and `nvs` were not touched.

## Alert icons and `ota_2` (2026-12-15)

**Merged: #219** (`15d85e7`). The iMessage and Teams alert icons are the Flaticon PNGs the owner supplied, replacing the drawn stand-ins; WhatsApp keeps its official glyph. They are pre-scaled on the PC (32, 48 and 72 px, `LV_IMG_CF_INDEXED_8BIT`, 256-colour palette) and cost 23,168 B against 14,912 B for the removed masks. Credits are in `NOTICE` and the generated notices; the Apple and Microsoft marks are not licensed by their owners. Detail: [phone alerts, Stage 4b](research/phone-alerts.md). Checks run: firmware Python tests (45 passed), host renders of the takeover, Hybrid, call and Navigation screens, `live` and `live-nav` builds inside the 3 MiB slot, CI green. **Not verified:** the icons on the panel; no WhatsApp, iMessage or Teams alert arrived during the boot check.

**Board slots now (2026-12-15).** `ota_2`: `live-ancsdump` at `d16defc` (`v0.2.0-10-gd16defc58173`, 2,555,424 B): `main` at #219 plus two commits from the local, unpushed branch `ancs-log-other-app` (log the bundle identifier of non-shown ANCS apps; bench variant that dumps every ANCS attribute of them). Flashed app-only over USB, hash verified, `otadata` unchanged, so the boot choice is as before. Boot check, 75 s: `slot=ota_2`, no panic, phone bonded and encrypted, alerts subscribed, link at Slow, SD on. The previous `ota_2` image was read back first and is kept privately as the way back. The dump variant writes notification text to the log: keep those logs out of the repository. `factory`, `ota_0` and `ota_1` were not touched. The owner wants `ota_2` for the 2026-12-16 ride.

## Release v0.2.0 of `live` (prepared 2026-12-14)

The owner asked for `v0.2.0` on 2026-12-14. Tagging and publishing are owner actions ([releases](releases.md)); this section is the checkpoint the release checklist asks for. Not tagged at the time of writing.

**Contents since `v0.1.1`** (`f85000e`), all in the `live` image:
- Route start auto-switch, per-turn pull-back and the call banner during a route (#200).
- Telemetry glance: 10 s pages, rim page timer, 64 px values, stacked bottom row (#201).
- Image cleanup: gen2 face dropped, one font family, no stock Montserrat, LVGL themes, unused widgets and examples off, platform trimming; Zopfli startup animation and 4-bit icons kept by the owner (#202).
- Phone alerts (ANCS), display rotation 60 degrees (ADR-021), phone battery logging and three-state link speed (ADR-022) enabled in `live`; the `live-alerts` variant retired (#205).
- IMU radar, the sideways page of Speed and RPM, with lean from sensor fusion and a tilt calibration from the maintenance page (#204, #206, #209; ADR-023 proposed).
- The night-ride build (#196) and the link-speed wake fix (#198), merged after `v0.1.1`.

**Checks before tagging (2026-12-14).** Candidate `3ecbe91` (#209): Embedded firmware and Host tests passed on its push; `firmware/build.sh --version` on a clean checkout printed `v0.1.1-34-g3ecbe914678e`; the Release workflow dry run on `main` at that commit passed (run 49195726402, build job success, draft job skipped as designed). `build.sh` and `third_party_notices.py` changed since `v0.1.1`, which is why the dry run was required. The tag goes on the merge commit of this checkpoint (documentation only after `3ecbe91`).

**On the board before release (bench, stationary; detail in the linked records).** `main` with #202 (`e5e0d55`) as `live-alerts` in `ota_2`: boot, startup animation, Codes mode, icons, the Vgate simulator link, maintenance mode with an iPhone download, the iPhone link with alerts, and the RE app with guidance frames once the link was at Slow ([image cleanup record](verification/display/image-cleanup.md)). #200's swipe-driven route cases ran on the board ([route switch record](verification/rides/route-switch-2026-12-13.md)). #204 drew on the board, uncalibrated ([radar record](verification/board/imu-radar.md)). The release image itself (`live` at the tagged commit, built by the workflow) has not been on the board yet; the checklist's board step covers it.

**Not verified on the bike:** everything since `v0.1.1` that needs riding: the route pull-back timing and the call banner, the 10 s dwell, radar lean, axes and tilt calibration in the housing, and the display rotation's open gate items (ADR-021). Known bench behaviour: with the engine off the link sits at Slowest and the RE app can stay on "connecting"; the owner chose to leave it (2026-12-13).

## One image with TripperDash++ navigation (2026-12-13), decided

Owner decisions of 2026-12-13, recorded in [ADR-024](adr/README.md#adr-024--one-image-tripperdash-navigation-over-wi-fi-as-a-fifth-screen). Tracking issue #210; research in [docs/research/v1-v2-integration](research/v1-v2-integration/README.md) (#208). Nothing is built or flashed yet.

- **One image.** The Royal Enfield app path (the BLE Tripper-pod stand-in) is dropped; every v1 screen and function is kept. TripperDash++ navigation over Wi-Fi is added: the board acts as the Tripper Dash (access point, K1G on UDP 2000, RTP H.264 map video on UDP 5000).
- **Screens.** The vertical cycle is Telemetry, Speed, Hybrid, Nav, then the new map screen Nav++ before Codes. Radar stays off Speed. Auto-switch, pull-back and the call banner stay on Nav only.
- **Wi-Fi.** Maintenance Wi-Fi is unchanged (stopped-only, own boot). Navigation Wi-Fi is allowed while riding, in the normal boot, with no HTTP server.
- **Approach.** Build on `main` as a separate variant `live-nav` (`MFD_MAPNAV`); `live` stays unchanged until the owner switches it. Slots (owner, 2026-12-13): `live-nav` builds go to `ota_1`, retiring the stand-alone v2 build there; `live` dev and bench builds stay in `ota_2`. Build plumbing (`live-nav` variant, `esp_h264`, notices) in a pull request.
- **Measured.** iPhone BLE reconnect without the Royal Enfield app, bench 2026-12-13 on `live`: reconnected by itself after a Bluetooth toggle and after a cold power-on (connected 1.07 s after boot, ANCS subscribed at 2.75 s) ([record](research/v1-v2-integration/7-b1-reconnect-2026-12-13.md)). Recheck after the BLE rename and with Wi-Fi up.
- **Not done.** The rest of the ADR-024 gate: internal RAM, coexistence with a real Vgate and iPhone, Nav++ core load, a logged TripperDash++ session.

## IMU radar (2026-12-13), merged (#204, #206, #209)

Owner decisions from the 2026-12-13 voice design session; host work only (the board was in use by another session), not merged, not flashed. Record: [verification/board/imu-radar.md](verification/board/imu-radar.md), [ADR-023](adr/README.md#adr-023--imu-radar-lean-from-sensor-fusion-the-axis-chain-and-a-tilt-calibration) (proposed), [gen3 record](research/mfd-hmi-gen3.md#imu-radar-owner-decisions-2026-12-13), renders in `research/mfd-hmi-gen3/imu-radar-2026-12-13/`.

- **A new mode, Radar, the sideways page of Speed and RPM** (a Left or Right swipe on Speed and RPM goes to it and back; the vertical cycle Telemetry, Speed and RPM, Hybrid, Navigation, Codes skips it; owner, 2026-12-13, after the first version put it in the vertical cycle): a friction circle with lean left and right and acceleration and braking, a live dot with a 2.5 s trail, a peak envelope and four ride peaks as numbers at the axis ends. Lean comes from a gyro and accelerometer filter; the route switch treats the mode like Telemetry.
- **Axis chain:** sensor +Z out of the back is measured; +X toward the port and +Y toward 9 o'clock are **inferred** from the six-position order; the board's turn in the housing uses the display's `MFD_DISPLAY_ROTATION_DEG`; the tilt calibration is a USB console command (`tilt cal`, stored in NVS, uncalibrated until run).
- **Rides:** peaks reset when the engine has been off 45 s (link speed's constant) and the engine next runs; per boot with no RPM.
- **Not verified:** everything on the board. The inferred X and Y axes, mounting and calibration, real lean, stillness detection under engine vibration, the sampler's stack (raised 512 B), the dot's frame rate on the panel (a 100 ms tick while the mode shows). Every ride log so far is from a jacket pocket. Ranges, the red threshold and the wording are placeholders.

## Four features in `live` (2026-12-13), merged (#205)

Owner decision of 2026-12-13: the four features that were only in the `live-alerts` bench image are enabled in `live`: phone alerts (`MFD_PHONE_ALERTS`), display rotation 60 degrees (`MFD_DISPLAY_ROTATION*`, ADR-021), phone battery logging (`MFD_PHONE_BATTERY`) and three-state link speed (`MFD_LINK_SPEED`, ADR-022). The change is one line of the `firmware/build.sh` variant table plus documentation; not merged, not flashed. Measurements are in the pull request.

- `live` and `live-alerts` now have identical options and sdkconfig layers; the only remaining difference is the variant class (`live` ordinary, `live-alerts` bench). `live-alerts` was a duplicate after this change and was retired in the same PR (owner, 2026-12-13); its derived bench variants still build under their names.
- ADR-021 gate items still open: swipes in all four directions, the maintenance QR code scanned from the panel, and the by-eye items 3 to 6 of [verification/display/display-rotation.md](verification/display/display-rotation.md). ADR-022 and the phone-battery and alert records keep their own open points.
- Releases are unchanged (`live` stays the release image); no tag was pushed.

## Image cleanup (2026-12-13), merged (#202)

Owner decisions of 2026-12-13 after #200 and #201 left `live-alerts` with 6,688 B spare in its 3 MiB slot; not merged, not flashed. Record and measurements: [verification/display/image-cleanup.md](verification/display/image-cleanup.md).

- **Decided and implemented:** gen2 face dropped (the Codes mode draws the gen3 Codes page); one font family (Liberation Sans Bold from `gen3_fonts.py`, Orbitron kept for the Speed and RPM digits), sizes unchanged, no stock Montserrat, the LVGL default font is `gen3_l16`; fonts that save at least 1,000 B are RLE-compressed (Orbitron included); LVGL: no theme, no unused widget, no examples; platform: silent assertions, no IPv6, no BLE 5 feature set, `-Os` for platform components. Kept as decided: `ESP_ERR_TO_NAME_LOOKUP`, NimBLE logging, the log level, full printf, assertions on, the partition table.
- **Image size** (clean builds): `live` 2,984,944 B to 2,529,632 B; `live-alerts` 3,139,040 B to 2,619,760 B (525,968 B spare in the slot).
- **Trials:** T-A (Zopfli startup animation) and T-B (4-bit icons) each have their own commit at the end of the branch; the owner saw both on the board on 2026-12-13 and **kept both** (record: board results).
- **Not verified:** everything on the board (boot and startup animation, Codes mode, maintenance screen and a download with IPv6 off, BLE to the Vgate and the iPhone on the 1M PHY, Wi-Fi speed at `-Os`, the CPU cost of the compressed fonts). `MFD_LEGACY_FACES` does not build (stock fonts). The `scanner` local-only variant builds again with its own bar-widget layer and `gen3_l40` font; it stays off the board unless the owner wants to scan all the codes.

## Route switch and call banner (2026-12-13), merged (#200)

Owner-agreed spec of 2026-12-13 ([gen3 record](research/mfd-hmi-gen3.md#route-start-and-per-turn-pull-back-owner-decisions-2026-12-13), [phone alerts](research/phone-alerts.md#call-banner-during-a-route-2026-12-13)): a route start moves Telemetry, Speed and RPM and Codes to Navigation; each turn pulls a rider who swiped away back to the last-used nav screen once, at the cruise-to-turn handover; with `live-alerts`, a call during a route is a banner from that handover. Logic in `mfd/gen3_route.hpp`, tests `gen3_route_test.cpp`. Verified: 41 of 41 host suites, builds, off-board renders and the swipe-driven route cases on the board (`live-alerts-rotx`), then `live-alerts` `6a945f045f4f` back in `ota_2`; one board finding fixed (a link returning inside the grace passes through `Unavailable`). **Not verified:** calls on the board, Hybrid as last-used on the board, on-bike timing, the icons on the panel. Record: [verification/rides/route-switch-2026-12-13.md](verification/rides/route-switch-2026-12-13.md). Not merged; the owner decides.

## Telemetry glance (2026-12-13), merged (#201)

Owner decisions from a voice design session on 2026-12-13 (reading four values in 5 s was too hard on the bike); stacked on the Navigation auto-switch branch, not merged, not flashed. Spec and renders: [gen3 record](research/mfd-hmi-gen3.md) (Implementation status) and `research/mfd-hmi-gen3/telemetry-glance-2026-12-13/`.

- **Rotation** 10 s a page; **page timer** as an arc on the upper rim (every Telemetry page, Codes included; paused rotation shows the track alone); **64 px tile values** (`gen3_l64`); **19 px loop text**, stacked above the lamp and count when both show (Tuning).
- **Image size** (measured, `firmware/build.sh`, same commit with and without the change; the factory slot is 3 MiB = 3,145,728 B): `live` app 2,975,360 B to 2,983,632 B (+8,272 B, 162,096 B spare); `live-alerts` 3,127,536 B to 3,135,312 B (+7,776 B, **10,416 B spare**, 18,192 B before). On the Navigation auto-switch base (`040a6bf`) with this change: `live` 2,984,944 B (160,784 B spare), `live-alerts` 3,139,040 B (**6,688 B spare**). Not flashed.
- **Untested:** on the panel, in sunlight and through the display rotation (the rim arc, the 64 px values, the stacked bottom); the 10 s dwell on a ride; the cost of repainting the arc once a second (an arc's area is the whole disc).

## Night-ride build (2026-12-12), merged

Owner decisions from the voice talk-through after the 69.6 min night ride (`live-alerts` from `061725c`, one boot, no reset; [ride record](verification/rides/ride-2026-12-12.md), #195). One branch `claude/night-ride-build-8c726a`, pull request #196, merged by the owner; flashing and the board check follow in this section's record. The owner authorised the list inside the hardware-validation freeze and reviews the renders before any board work.

- **Distances** show the unit the RE app sends (`0.4 mi`, feet rounded to 10 ft) on the main number and the bottom line; stale extras keep the board's formatting.
- **Roundabouts:** a new icon drawn from arcs and lines (ring, entry stem, short exit arrow; directions guessed from the exit number, fallback up-left for exit 4 and up and for no number) and a new Hybrid layout; Navigation keeps its layout with the new icon.
- **`0103` wording (proposed, owner's call, inferred meanings):** `44` `LOOP DECEL`, `21` `LOOP START`, `65` `LOOP STOPPED`; other undefined bytes keep `LOOP ? <byte>`.
- **Phone link speed** (`MFD_LINK_SPEED`, `live-alerts` only): Fast (engine running and navigating), Slow (engine running), Slowest (engine off 45 s), asked of the iPhone through connection parameter update requests within Apple's rules; the supervision timeout is 6 s or 18 s in every state instead of 720 ms. [ADR-022](adr/README.md), proposed.
- **Checks run:** 40 host suites and the Python suites pass, the renders ran with no layout conflicts, `live` and `live-alerts` build (`live-alerts` 3,126,416 B, 19,312 B under the factory slot). **Not verified:** everything on the board and on a ride, above all whether the iPhone grants the link requests.
- Records: [verification/rides/night-ride-build-2026-12-12.md](verification/rides/night-ride-build-2026-12-12.md), [verification/phone/link-speed.md](verification/phone/link-speed.md), renders in `research/mfd-hmi-gen3/night-ride-2026-12-12/`.

## Night ride with `live-alerts` (2026-12-12)

Record: [verification/rides/ride-2026-12-12.md](verification/rides/ride-2026-12-12.md). Image `live-alerts` from `061725c` (ELF `578a5375…`), one boot, 69.6 min.

- **No interrupt-watchdog reset** with the IMU on, the first IMU-on boot past 2,129 s. Nothing in the I2C path changed, so the cause stays open. The I2C status read `0x8` (`END_DETECT`, the bit in both ride dumps) on four 5 s lines without a reset, and one touch transfer took 1.0 s while the IMU lost about 1 s of samples at 300 s.
- Phone link up for the whole ride, bonded, date set from the phone (#179); OBD up until the end; 3,813 navigation frames. The structured lines (#180) are in an SD ride log for the first time.
- No WhatsApp, iMessage or Teams notification arrived, so alerts were not drawn; 85 other notifications were filtered out. Phone battery 47 % to 37 %.
- `0103` showed undefined values `44`, `65`, `40`, `20` besides `21` (about 16 % of reads), drawn as `LOOP ?`.
- Owner: cruise view works; roundabout icons need a redesign; "2000 ft" reads oddly. The board shows feet up to 5,280 ft, while the RE app switches to tenths of a mile above 492 ft.
- Logs: fetch only the named log over Wi-Fi maintenance (owner, 2026-12-12; [procedure](log-download.md#wi-fi-one-named-log)).

## Phone battery logging (2026-12-12), merged

Owner decisions 2026-12-12: the v1 board logs the iPhone's battery percentage whenever it is connected to the phone, to build a battery history; the controlled phone-battery comparison is shelved until the board is mounted and will be analysed from ride logs.

- **Measured** (read-only probe on the board, owner-approved): the iPhone's Battery Service holds only Battery Level (0x2A19, read + notify). There is no charging state (no 0x2BED); charging can only be inferred from a rising percentage.
- **Merged** #193 (`ae0a4b5`): option `MFD_PHONE_BATTERY`, on in `live-alerts`, off in `live` when merged; on in `live` from 2026-12-13 ([section](#four-features-in-live-2026-12-13-pr-open)). One read per secured connection, then notifications; one `PHONEBATT level … pct= src=read|notify` line each. Navigation state, alerts, link state and RPM come from existing log lines.
- **Board check** (`c581f08`, 2026-12-12): read 24 %, subscription accepted, notification 24 → 23 %; ANCS and CTS unaffected. Not tested: charging, reconnects, Service Changed, navigation frames alongside.
- Record: [verification/phone/phone-battery.md](verification/phone/phone-battery.md).

## Phone alerts, Stage 1 (2026-12-11), PR open

Branch `claude/alerts-stage1-messages-6ccf91`, PR against `main`, not merged, not flashed. Owner decisions of 2026-12-11 (sources, what is shown, layouts per mode, 6 s placeholder), the stage plan and the freeze exception for Stage 1 are in [research/phone-alerts.md](research/phone-alerts.md). Stage 1 is message alerts from WhatsApp, iMessage and Teams: a production ANCS client behind `MFD_PHONE_ALERTS` (variant `live-alerts`, not in `live`), a portable alert model with host tests, and drawing in Navigation, Hybrid, Speed and RPM and Telemetry with stand-in icons (the bike warning lamp stays visible under every alert, owner 2026-12-11) (renders in `research/mfd-hmi-gen3/phone-alerts/`). Host suites and both builds ran; `live-alerts` is 3,111,568 B (34,160 B under the 3 MiB factory slot). Nothing has run on the board, so heap and the ANCS behaviour are unmeasured; the bench test waits for the owner. Calls, the missed-call badge and the official logos are Stages 2 to 4, not started.

## Bike status on the face, PR open (2026-12-10, late)

Branch `claude/bike-status-v1-dash-obd-6f5833`, PR against `main`, not merged, not flashed. The gen3 face draws the warning light and stored-code count (`0101`, now every 5 s, stale after 15 s), the fuel system loop (`0103`; the bike's undefined `21` shows as `LOOP ? 21`) and the trouble codes (a Codes page in the Telemetry rotation while codes exist; code reads also triggered by a change of `0101`). Read-only, no new command. Host model: priority group unchanged at 1 Hz; about 0.25 requests a second taken from the medium group. Record: [verification/obd/bike-status.md](verification/obd/bike-status.md). Nothing seen on the board or the bike. Owner decisions open: placement and wording, the medium-group cost when the link saturates, `0121`/`0112` on the face.

## Ride resets decoded, phone pairing and structured logging (2026-12-10)

**Rides.** Two rides on 2026-12-10 (morning commute, evening return) with the board in the jacket pocket, powered from the iPhone's USB-C, as on 2026-12-03. Image: `live` from `main` at `a254ca1` (ELF SHA-256 `2c219ee8…`). Three interrupt-watchdog resets with the IMU on (two in the morning, one in the evening), after two on 2026-12-08. Private logs and dumps are kept outside the repository.

**What the dumps show (measured).** The morning dump (the second reset) and the evening dump decode alike, against the saved ELF: `InterruptWDTTimoutCPU0`, crashed task `btController` (whatever core 0 was running), PC `i2c_isr_handler_default+20` (`i2c.c:571`, the instruction after the read of the I2C interrupt status register), and register `a5 = 0x8` in both. Bit 3 of the S3 I2C interrupt status is `END_DETECT`. The `imu` task was blocked in `i2c_master_cmd_begin` reading the QMI8658 (register 0x30, 17 bytes). Core 0 spent more than the 800 ms watchdog inside the handler.

**What the code allows (inferred, not proven).** `i2c_isr_handler_default` (IDF 5.5.6, `i2c.c:563-610`) clears the status only when the driver's own state is writing or reading. In any other state, an `END_DETECT` falls to the "no proper event" branch and returns without clearing, and a level interrupt then fires again at once. What puts an `END_DETECT` in that state, and why it happens only on rides, is not known. The driver state at the crash is not in the dump.

**Ruled out by the logs.** No OBD link event before any of the three resets (the adapter connected once at start and stayed up, ECU answering). The phone link was connected throughout, with navigation frames arriving up to 0.2 to 0.4 s before each log ended. Heap, SD write errors and IMU digests showed nothing before any reset. The pocket and the phone power supply are not the difference: 2026-12-03 was the same, with no reset, but that build had no IMU and a different memory profile.

**Timing.** Time from boot to reset with the IMU on: 842 s, 566 s (2026-12-08), 1293 s, 1045 s (morning), 2129 s (evening); boots that ended without a reset: 1484 s, 563 s, 1077 s. The IMU and touch poll at fixed rates, so the transfer count tracks time; no fixed count or time is visible. The 2026-12-03 ride (64 min, no IMU) had no reset, which at this rate is not strong evidence.

**Open.** No reproduction on the bench yet. Proposed, not done: a bench image that abandons I2C reads mid-transfer to test the driver path; a ride with the IMU off. The new `I2CSTAT` lines (below) are meant to show whether the bus misbehaves before a reset. The evening dump was copied to the SD card by the new boot-time copy and the partition erased (below); the dump is also saved privately.

**Phone pairing and date (#179, merged).** The phone's Current Time Service was already read on every ride, and was refused each time (`status=261 att=5`, link `enc=0 bonded=0`), because the pod link never pairs. #179 adds a console `pair` command (type `key NNNNNN`, then `pair`, then enter the passkey on the phone). Bench check 2026-12-10, owner's iPhone: bonded (`enc=1 auth=1 bonded=1 keysize=16`), Current Time read `status=0` with the phone's date and zone; after a restart and after a USB power cycle the phone reconnected, encrypted by itself and the date was read (about 2 s and 25 s after boot); the RE app still connected and navigated (owner check). The automatic RTC setting now sets the RTC from the phone at boot; the RTC still loses the time at power-off. Not verified: a ride with the bond, the bond across a firmware update.

**Structured logging (#180, merged).** `LINK` (link events with the disconnect reason), `LINKSTAT` (every 5 s, link state and age of the last frame) and `I2CSTAT` (every 5 s, per-device transfer, error, timeout and lock counters, longest transfer, and the raw I2C interrupt status) lines, documented in [log-download.md](log-download.md). Touch cannot report errors (the vendor code discards the driver's return code); a NACK cannot be told from other errors. Checked on the board console only; not yet seen in an SD log or on a ride. Log files are still named `LOGnnnnn` with no date; the date appears in the `CTS result` line once the phone connects. Naming by date was discussed and not started.

**Every crash kept (#183, merged).** One short task at boot (`cd_save`) checks the `coredump` partition. A valid dump gets one `COREDUMP found=1 valid=1 exc_cause=… task=… pc=… a0..a15=… bt=… app_sha256=… saved=CDnnnnn.BIN erased=1` line in the SD log and is copied to `/COREDUMP/CDnnnnn.BIN` plus a text sidecar `CDnnnnn.TXT` (a folder separate from `/LOGS`; nnnnn is the log number of the boot that found it, the dump is of the boot before). The flash copy is erased only after the file is written, read back and its length and CRC-32 match; with no card or a failed write it stays in flash. A blank partition prints nothing. `tools/bike/fetch.py --coredumps` downloads the folder over USB (`sd cdls`, `sd cdget`); the Wi-Fi maintenance page does not list it yet. Compiled out of `live-coredump-test`. Checked on the board 2026-12-10 with the stale evening dump: `saved=CD00012.BIN erased=1` at +10.7 s, stack high-water 1,780 B free of 6,144, the phone link stayed up through the copy and the erase (no OBD adapter attached), and the downloaded `.BIN` is byte-identical to the dump read over USB earlier. Not verified: a fresh crash followed by a copying boot, the no-card and failed-write paths on hardware, two crashes in a row, the copy with the adapter linked. The summary's `pc` is 3 bytes below the one `esp-coredump` decodes for the same dump (cause not checked); use the decode for the source line. With this in place the first read of a crash no longer needs USB and esptool.

**Decode and archive scripts (#182, merged).** `tools/coredump/decode.py` trims a raw partition read or a `CDnnnnn.BIN`, reads the app ELF hash the dump records (9 hex digits), finds the matching ELF (`--elf`, or `--archive DIR`), refuses a wrong ELF (exit 1), runs `esp-coredump` in the pinned container (`--local` for an installed one) and prints the exception, task and PC. `firmware/archive-build.sh <variant> [dest]` copies a build's ELF, app image and manifest into `<dest>/<variant>-<version>-<elf sha8>/`, verifies the copies, refuses a destination inside a git checkout and refuses to overwrite a different archive. Checked on this repository's two ride dumps against their ELF (both decode to `InterruptWDTTimoutCPU0`, `btController`, `i2c_isr_handler_default+20`), a wrong ELF refused, and the `CD00012.BIN` above decoded. Not verified: `--local`, the archive script on Linux, crash types other than the two interrupt-watchdog dumps. See [coredump-tools.md](coredump-tools.md).

**Board slots now (2026-12-10, evening; replaces the `ota_2` entry above).** `ota_2`: `live` built from the core-dump branch at `d13d58e` (`v0.1.1-13-gd13d58e168dc`, ELF SHA-256 `75e7727d…`, app SHA-256 `bcca80b1…`; the firmware source equals `main` after #183, which only adds #182's tools files), flashed app-only over USB, hash verified, with the phone bond stored in flash. The `coredump` partition is empty (the evening dump is on the card as `CD00012.BIN` and saved privately). The earlier `a254ca1` and `d7178e0` builds' ELFs are kept privately for old dumps. The other slots are unchanged.

**Board slots now (2026-12-13, after #198; replaces the `ota_2` entries below).** `ota_2`: `live-alerts` from `main` at `a3668d7` (#198, `v0.1.1-26-ga3668d7237c9`, app SHA-256 `16405ab2…`, ELF SHA-256 `c2f036df…`), flashed app-only, digest verified, `otadata` unchanged. Boot check (90 s, owner's iPhone): `MAINT boot=normal slot=ota_2`, bonded and encrypted at 1.1 s, alerts subscribed at 2.6 s, Slow granted at 13 s and Slowest (1005 ms, latency 0) at 51 s; no panic. ELF and manifest kept privately. Other slots unchanged.

**Board slots now (2026-12-12, late night; replaces the `ota_2` entries below).** `ota_2`: `live-alerts` from branch `claude/link-speed-wake` at `41b7c7c` (the link-speed wake fix, PR open, not on `main`), flashed app-only, digest verified, `otadata` unchanged; ELF and manifest kept privately. Before it, `live-alerts` from `main` at `083b224` (#196) was flashed and bench-checked (PR #197); that image is kept privately and is the way back to `main`. Other slots unchanged.

**Board slots now (2026-12-12, night; replaces the `ota_2` entries below).** `ota_2`: `live-alerts` from `main` at `083b224` (#196, `v0.1.1-24-g083b2246f07d`, app SHA-256 `6b04f717…`, ELF SHA-256 `ca11bbab…`), flashed app-only, digest verified, `otadata` unchanged (selects `ota_2`). Bench check: [board check](verification/rides/night-ride-build-2026-12-12.md#board-check-2026-12-12-night-agent-owners-iphone-nearby). The previous `ota_2` (`live-alerts` `061725c`) is backed up privately. Other slots unchanged.

**Board slots now (2026-12-11; replaces the `ota_2` entry above).** `ota_2`: `live-alerts` built from `main` at `02117d6` (`v0.1.1-18-g02117d636a35`, app SHA-256 `2e71339a…`, ELF SHA-256 `9088ad96…`), flashed app-only over USB, digest verified, booted from `ota_2` with the phone bond and ANCS subscribed; the owner keeps it as the everyday image (record: [phone-alerts.md](research/phone-alerts.md#live-alerts-flashed-as-the-everyday-image-2026-12-11)). `otadata` selects `ota_2`, unchanged. `factory`: `v0.1.1`. `ota_0`: `live-coredump-test`. `ota_1`: v2 build, untouched. The `ota_2` backup of `live` `269e61c` (ELF `f47add50…`) is private and restores that image.

## Core dump to flash and v0.1.1 (2026-12-09)

Answers the open question of the [2026-12-08 ride](#first-ride-with-the-ride-image-2026-12-08) (two `INT_WDT` resets, no backtrace kept). PR #174 (merged) adds a 256 KiB `coredump` partition at 0x620000 and enables core dump to flash (ELF, CRC32) in `live`. The free gap is now 0x660000 to 0x7FFFFF. A dump decodes only against the exact ELF of the build that wrote it, so keep the ELF of every flashed image.

**Measured on the board, 2026-12-09, by the agent.**
- The partition table on the board matched `partitions.csv` before the change; `nvs` was not written; the new table was read back byte for byte.
- Crash-only image (`coredump-test`, PR #175, merged) in `ota_0`: `crash wdt` gave reset reason `int_wdt` and a valid 9,124 B dump, decoded to `InterruptWDTTimoutCPU0` with a backtrace.
- The core-dump `live` (`v0.1.1-1-g95a874f9c00a`, 2,940,864 B) in `ota_2` boots, finds a stored dump and enters Wi-Fi maintenance. A `live` with test crash commands (`live-coredump-test`, PR #176, merged) in `ota_0`: `crash wdt` with the full image running wrote a 31,172 B dump in about 85 ms, decoded with the crashed task `cts_bench`, the backtrace and 16 or more other tasks. Not exercised on hardware: `wdt1`, `abort`, `null`, `stack`, and an INT_WDT under real riding load.
- Cost: 4,472 B of internal RAM (static); steady free memory fell 75,267 to 70,799 B; boot low-water fell from 39,828 to 29,604 to 31,108 B across single boots, about 4 KB more than the static cost, unexplained.
- Reading a dump needed USB and esptool (the board resets). Since 2027-01-01 the maintenance page can download the dumps saved on the card ([procedure](log-download.md)).

**Boot-slot finding.** Typing `live` in the `live-coredump-test` image returned to `factory` and erased `otadata`, because `ota_2` (flashed over USB) was not marked confirmed. `otadata` was rewritten (seq 3, valid, selecting `ota_2`) with esptool; the board then booted `ota_2` and the health counters cleared. An image flashed directly to a slot may need this before `live` returns to it.

**Release.** `v0.1.1` was tagged at `f85000e` by the owner's instruction and the workflow made a draft pre-release; all 10 files in its zip pass `SHA256SUMS`. The owner publishes it as a full release ([releases](releases.md), #173). It is not run on the board as a package.

**Board slots now (2026-12-10).** `factory`: `v0.1.1` (no core dump; the earlier dirty v0.1.0 app was backed up). `ota_0`: `live-coredump-test` (an older build, from before it was merged as #176). `ota_1`: v2 build, untouched. `ota_2`: `live` built from `main` at `a254ca1` (`v0.1.1-5-ga254ca1da23c`, ELF SHA-256 `2c219ee8…`), flashed app-only over USB, hash verified, boots from `ota_2` with the dump found at start-up. The test dump was erased, so the `coredump` partition is empty.

Other documents still describe the gap as 0x620000 to 0x7FFFFF (`research/did-scanner.md`, `verification/radio/wifi-maintenance.md`, `verification/radio/parallel-links.md`); they are not updated here.

## First ride with the ride image (2026-12-08)

The owner rode a morning commute with the unit on the motorcycle, then connected the board to a Mac. The logs were read over USB. The board was not flashed or reset. Record: [verification/rides/ride-2026-12-08.md](verification/rides/ride-2026-12-08.md).

**Board state (corrects the 2026-12-07 section).** The board runs `live` from `336f5e1` (#133 + ride image: fast profile and IMU record), app `v0.1.0-31-g336f5e176228`, `elf=c60df628`, read from the card logs. The owner flashed it after the 2026-12-07 checkpoint. Flash method and slot are not recorded.

**Resets.** Two `INT_WDT` resets in 47 min of riding, at 76 to 87 km/h. No warning line, no health anomaly and no IMU anomaly before either. The backtrace goes only to the USB console and there is no core-dump partition, so the cause is unknown. The same image ran a 17.8 min ride without navigation and a 2 h run without a reset. Getting a backtrace needs an owner decision. The preferred option is a core-dump partition in the free flash at 0x620000 to 0x7FFFFF, added before the unit is sealed; it needs a new partition table and image ([options](verification/rides/ride-2026-12-08.md#interrupt-watchdog-resets-measured)).

**Measured on the ride.**
- Fast profile (#127): key items and the priority group at 1.00 Hz, others 0.78 to 1.00 Hz, 0 % stale. The simulator gave 0.31 to 0.52 Hz.
- Closed-throttle limit (#116): closed reads raw `0x28` or `0x29` only; entry gate passes at 6 of 6 stops.
- IMU (#150): 318,625 samples, 0 lost; vibration 0.03 g at idle to 0.16 g at 5,000 to 6,000 rpm; no saturation while riding. The unit rotated about 16° in its mount.
- Map fit (#127): 1,052 s at 4,500 to 6,000 rpm, 3 s above 5,500 rpm.
- Board health (#151): health lines through every boot; chip 27 to 36 °C; `sd_werr` 0.

**Open.** The reset cause; the mount; the cruise hand-over (#136, display state not logged); coverage above 5,500 rpm.

## Bench pause and 2026-12-07 merges

**Owner, 2026-12-07: no more testing until the unit is ready to be mounted on the bike in its enclosure.** The next evidence comes from the installed unit: #5 (power and mounting), then #15 and #6 on the motorcycle, then the on-bike items of #150 and #151. Bench sessions, soaks and new board images wait until then.

**Board state.** The bench board's factory slot runs `live` from `5eba8c4` (#158): app 2,848,544 B, SHA-256 `3ff84296…8c76621e`, `v0.1.0-29-g5eba8c4c38ee`, clean tree. It was flashed app-only at `0x10000` and verify-flashed. `otadata` is blank, so the board boots factory. `nvs`, the partition table and the other slots were not written. Backups of the previous factory app, `nvs` and `otadata` are private (`~/mfd-private/flash-live-2026-12-07/`). On boot it showed `boot_id=0c212d16` on the reset line, health lines every 10 s and `MAINT healthy=1`.

| PR | Change |
|---|---|
| #152 | Board health log (#151): reset reason once per boot and a 10 s health line, on in `live`. [Record](verification/board/health-log.md). |
| #153 | QMI8658 raw capture (#150) behind `MFD_IMU`/`MFD_IMU_LOG`; on in `live` from the ride-image PR (owner, 2026-12-07), and `live-imu` stays as the bench variant without the fast profile. The IMU starts after the startup animation and radios, and its buffers are in PSRAM: boot low-water 39.4 KB against 39.6 KB for `live`. Sensor at `0x6b`, measured 110.80 sets/s. **Owner, 2026-12-07: 110 is fine** (ADR-019). [Record](verification/board/imu.md). |
| #157 | 6-hour bench soak of `live-imu` with the Vgate simulator. No resets, one OBD link, flat heap (−31 B/h), no SD errors. 2,619,900 IMU samples, with one 0.99 s sensor outage at 2 h 27 min (cause unknown). [Record](verification/rides/soak-2026-12-07.md). |
| #158 | ADR-019 accepted and implemented: per-boot `boot_id` on the reset line (the only `live` change, +928 B), IMU header `boot_id=`/`text_log=`, 10 s `imu_digest` line in IMU builds, decoder reports in-block jumps, `fetch.py` by stem with collision-safe saving, `summarize.py` IMU section. [Record](verification/rides/adr019-2026-12-07.md). |
| #133 + ride image | `live` gains the OBD fast profile (#127) and the IMU record (#150), owner request 2026-12-07 for the first ride with both. Built clean at `65e6245`: app 2,864,320 B, SHA-256 `d1957160…8adff78e30`. 13-minute bench run on `ota_1`: no panics, boot low-water 39.8 KB, IMU lost/missed 0, `sd_werr` 0. **On the simulator the medium group ran at 0.31 to 0.52 Hz, not 1 Hz (link saturated), with 1 to 11 % stale** (not the bike's latency). [Record](verification/obd/fast-profile.md). Board restored to factory `5eba8c4`. |

**Issues.** #150 was closed automatically by #153's text and has been reopened. It stays open until the on-bike tests (owner). #150, #151 and #116 carry progress comments, and epics #56, #58 and #59 are updated.

**Known gaps.** The USB card fetch is not reliable while the board is logging: a single-process fetch of a closed 1.8 MB text log came up 1,536 B short, cause unknown. Use Wi-Fi maintenance for logs. The `.IMU` pairing keys and digest lines have not been read back from a card on the board. Item 3(iii) of ADR-019 (power cut with both files open) is open. Watchdog restarts are not tested, and the task watchdog does not panic in `live`.

## Navigation display changes (#136–#139, 2026-12-05 Pacific)

Owner decisions and their evidence are in the [gen3 record](research/mfd-hmi-gen3.md#cruise-view-owner-decisions-2026-12-05) (Hybrid relayout, Cruise view, and the Navigation bottom line). These changes were made outside the hardware-validation freeze, at the owner's request. All four PRs are merged into `main`.

| PR | Change |
|---|---|
| #136 | **Cruise view.** While the next turn is far away, a road-ahead glyph replaces the turn arrow, with the coming turn in the corner labelled `NEXT`. The turn arrow returns at about 60 s at ECU speed or about 1 mi, whichever comes first, and is latched per step (`mfd::gen3::CruiseGate`, host-tested). **Hybrid relayout:** the hint stacks under the distance, the arrow grows to up to 170 px (was 130 with a hint), and the rule, tiles and bottom line move 23 px lower. |
| #137 | The `OBD BENCH` footer label is no longer drawn by `live`. `live` defines `MFD_OBD_BENCH` for its acquisition supervisor, which had also turned the label on. |
| #138 | The route distance remaining is drawn at 30 px. `gen3_l30.c` gains `.`, regenerated with `lv_font_conv` 1.5.3 from Liberation Sans Bold 2.1.5; the tarball and TTF SHA-256s match `font-notices.txt`. |
| #139 | Phone states on the bottom line are icons only, drawn before the distance in place of the flag: phone battery low, no mobile data and reconnecting. The four warning strings leave `gen3_text.hpp`, and `gen3_l23.c` is regenerated. |

**Board.** `live` was built clean from `e34ea84` (#139): app 2,342,240 B, SHA-256 `09ed8c35e782254c9d9f5043c371f66a53b19a4035ec7466eb48b08e064f65fb`, version `v0.1.0-14-ge34ea843f2fa`. It was flashed app-only at `0x10000`, with NVS and the partition table untouched. Before flashing, the board's partition table was read back: it already matched the #131 OTA layout, and `otadata` was blank, so the factory app boots. The board now runs `e34ea84`. (Earlier the same evening, `38163a9` from #136 was flashed the same way.)

**Bench check (stationary).** The Vgate simulator (`tools/obd/vgate_sim.py`) and the owner's phone with an RE app route were both connected. OBD polling ran with no timeouts. Route frames arrived about every 1.3 s, all of them the depart step (straight, 0 ft, then right), because the app does not advance while the phone is stationary. The owner confirmed on the panel that the bottom line looks right: flag, 30 px distance, no footer label. After a reset with the phone linked first, the Vgate connect failed with `rc=519` until the phone's Bluetooth was turned off: #126 again, not a regression.

**Not verified.** The cruise hand-over (needs the app to advance, so a ride with a long straight followed by a turn); the 60 s and 1 mi thresholds (placeholders); the phone-state icons on the panel (they need a warning from the app); the day palette; and highway timing above about 60 mph, which is still open research.

## Wi-Fi maintenance mode (#116, merged 2026-12-06 Pacific)

PR #149 is merged into `main` as `c28155c`. `live` now carries a maintenance boot: the same image, started without Bluetooth, as a WPA2 access point (`MFD-MAINT`, page at `http://192.168.4.1`) for ride-log download, log clearing and firmware update with rollback. The record, with every result and its source, is [verification/radio/wifi-maintenance.md](verification/radio/wifi-maintenance.md). Issue #116 stays open for the untested items below.

**Owner decisions (2026-12-06), all in the record.**

- One image, no separate maintenance image; the internal RAM cost in normal `live` is accepted.
- Update slots `ota_1` and `ota_2` are 4 MiB each; `factory` and `ota_0` (scanner) are never written by an update.
- Automatic entry after 3 crash-class boots in a row or 5 short power-ons in a row (the sixth power-on enters); the total-count limit is off.
- Entry by long press on Speed and RPM: with the adapter linked, speed a fresh zero, throttle closed and RPM fresh, held 3 s; with no adapter since power-on, 60 s after power-on and held 8 s.
- **Closed-throttle limit 16.5 %.** The first choice, 20 %, failed the owner's stationary bike test the same evening: no refusal with the engine held up to about 2600 RPM, where the throttle read at most 18.8 %. Closed reads 15.7 to 16.1 %. 16.5 % admits raw `0x28` to `0x2A` and refuses `0x2B` and above (host-tested on decoded values).
- The access point password is stored in NVS by the owner over USB before sealing; none is stored yet, so a random one is shown on the panel at each entry.
- Use: maintenance is not used while riding. At the bike a phone only downloads logs; firmware uploads come from a PC.

**Board.** `live` was built clean from `main` at `c28155c`: version `v0.1.0-25-gc28155c56b8b`, app 2,847,536 B, SHA-256 `e124244418284ffe1d7436bbff2a29133c51eef0916667b9d2111747a80aafba`. Flashed over USB with `write-flash @flash_args` (bootloader, app, partition table, `otadata`; `nvs` not written), every section verified. It boots `factory`, printed `MAINT healthy=1 uptime_ms=30000 counts=0`, and logs to the card with the #151 health lines. No press was made on this exact build; the same source as branch build `9a267ce` was pressed on the bench (next paragraph).

**Tested (see the record for who observed what).** Owner bench tests on the earlier build `b15448a`: page in a desktop browser, single-log and tar download, clear, browser upload to `ota_1` and `ota_2`, card removed, sixth power-on entry, power cuts during upload at three points and during logging. On the merged code, 2026-12-06 evening: refusals on the panel with the Vgate simulator linked ("Stop the bike first", "Use the Speed and RPM screen" on Hybrid, Navigation and Telemetry, "Adapter lost, not allowed", "Wait after power-on"); the no-adapter entry; the page and a single-log download in a phone browser. On the 16.5 % build with the simulator pinned to fixed values: 16.9 % refused with "Close the throttle", an early release answered "Hold longer", 16.5 % entered on the 3 s path, and the decision line reached the card.

**Not verified.** The 16.5 % limit against the real ECU (the bike run used the 20 % build); an unreadable or corrupt card; the internal memory floor with the phone linked on the merged build; ride logging through a power cut with the #151 health lines present; the phone bond across an update; the bench 12 V lead; maintenance from the accessory socket (the feed is not built).

**Found on the way, open.**

- A phone cannot open the tar of all logs, so at the bike logs come off one file at a time. Owner to decide whether the page should offer another form.
- `tools/bike/fetch.py` (USB log download) failed its size and CRC check on large files: 1,536 bytes short on first attempts at three files, and on every attempt at an 8.2 MB file; 3,072 short on a 9.3 MB file. Not investigated. The maintenance page is the working route for those files.
- The "Download all logs as one tar" control is a text link; the owner did not see it at first.

## Checkpoint 2026-12-05

Reconciled with GitHub on 2026-12-05 (main at `8a01328`, #131). Where an older section or the [issue inventory](#issue-inventory-checkpoint-2026-12-02-utc) disagrees with this section, this section is current.

**Issues.** Open: #5, #6, #15, #116, #123, #126, #127, #130 and epics #50, #51, #52, #54, #55, #56, #58, #59. Closed since the 2026-12-02 inventory, each on an owner decision recorded in the issue:
- 2026-12-03: #7 (navigation feasibility answered; native Google Maps over ANCS infeasible), #23 (rider clock delivered), #28 (CTS superseded as the clock source by the RE-app time, ADR-018).
- 2026-12-05: #3 (bring-up done for project purposes; its unticked items continue in #5, #6, #55, #58, #116, #126 and #123), #14 (see below), #19 (not planned: the RE app is the navigation route, ADR-018; reopenable), #27 (not planned: the RE-app time makes a backup cell unnecessary; nothing bought), #32 (stand-in study plus real-peer run judged sufficient), #53 (epic D, overtaken by ADR-018), #57 (epic H, delivered items listed in the issue) and #75 (all boxes ticked).
- Closing an issue did not make its unticked boxes pass. Two closures leave measurements that no open issue tracks: the original Tripper's current draw (#1's protected characterisation) and electrical qualification of a custom wired CAN link (only an idea under #59).

**Merged since the 2026-12-04 checkpoint.** #121 (v0.1.0 record), #122 and #124 (radios start during the startup animation, on in `live`), #125 (radio-start task pinned to core 1), #128 (ECU calibration check, read-only Mode 09 CALID/CVN and 3 s trims, #127), #129 (UK Euro 4 wiring sheets), #132 (`build.sh all` builds only an allowlist of CI images) and #134 (the socket voltage record under #14).

**Open and just-merged pull requests.**
- #133 (OBD fast profile for the highway run, #127): the build check failed in the site screenshot step with a failed request to its local server; the PR touches no site files. It needs a re-run and a review.
- #131 (#130 identifier scanner image) merged 2026-12-05 at 23:42 UTC as `8a01328`, after the review above; it is no longer open. Beyond the read-only UDS 0x22 scanner it changed the `live` code path (`boot_switch.c` and `cts_bench.c` add a `scanner` slot switch) and `partitions.csv`, which needs a full USB flash and adds an `ota_0` slot. #130 had said the scanner never goes in `live`. No owner decision on the `live` hook is recorded in the PR or issue; the owner merged it. Owner report, 2026-12-05: the board now holds only the `live` image; the scanner image exists only in the repository. Not stated: whether the board's partition table was reflashed, and whether the `live` that includes the `scanner` switch has been run on the board.

**#126 (open bug).** The Vgate connect fails with `rc=519` while a phone is linked. A real-Vgate log reproduced it with `live` on 2026-12-05: the phone linked first and the Vgate connect failed repeatedly until the phone left. Vgate first, then phone, worked. `live` sets `MFD_STARTUP_PARALLEL_LINKS=ON` by owner decision, with this question open on purpose; no fix is merged. The issue's todo boxes are unticked.

**#14.** PR #134 records 0 V across the unplugged, unloaded socket in STOP and RUN and about 13.25 V at idle with correct polarity (see #134 for the exact readings). Not verified: the feed under load, ground under load, the route from F5 to the socket, the cavity orientation and the 10 A legend against the owner-reported 15 A shared feed. The owner's likely cause, a harness mated in reverse, is a hypothesis. #5 still holds the harness work; these checks are not separate boxes there.

**Telemetry evidence (#15, #6, #51).** One ride (2026-12-03) and two stationary runs with the real Vgate (2026-12-05) are logged, so the earlier line "no logged on-bike run" no longer holds. They are link evidence only. Reference accuracy is open: the one battery meter check at key-on failed the ADR-016 gate (−0.31 / −0.24 V), running voltage was never metered, and oil, intake air temperature and RPM were never compared with an independent source.

**Other open items found in review.** The startup animation's renderer, sources and previews are not preserved (only the approved asset), the asset has no run-time CRC, and the ribbon record still says the visual check is pending. The Waveshare tree is still fetched at build time (#57: no vendoring planned).

## Licence (owner decision, 2026-12-03)

The repository is Apache-2.0 as a whole, with `NOTICE` crediting the author and listing the third-party files that keep their own licences (the Liberation-derived firmware fonts and the site fonts, SIL OFL 1.1). `CITATION.cff` gives a citation. Fonts added later, such as an Orbitron-derived gen3 face, get a `NOTICE` entry and their licence text in the PR that commits them. For binaries, `firmware/build.sh` writes `THIRD_PARTY_NOTICES.txt` for ordinary images from what the linker placed, and fails on linked code that no reviewed package covers ([build README](../firmware/docker/README.md#third-party-notices)). Releases (owner, 2026-12-03): every GitHub release of `live` is a pre-release for now, versions stay `0.x`, and the first tag is `v0.1.0`. `build.sh` takes the app version from the `vX.Y.Z` tags ([build README](../firmware/docker/README.md#app-version)); this changed every image's `sha256_excluding_build_time` once. A pushed `vX.Y.Z` tag on `main` builds `live` and creates a draft pre-release, which the owner checks on the board and publishes by hand ([releases](releases.md)). The first tag, `v0.1.0`, is pushed and its draft [checked](#first-release-v010-of-live-prepared-2026-12-04); publishing is the owner's.

## First release, v0.1.0 of `live` (prepared 2026-12-04)

The owner wants `v0.1.0`, the first release of `live`, as a draft pre-release ([releases](releases.md)). Tagging and publishing are owner actions. This section is the checkpoint the release checklist asks for.

**Release record (2026-12-04 Pacific).** Tag `v0.1.0` (annotated) on `53df18978c08043100ba4ef9acd530c09446a70d` (#120). Embedded and Host workflows run by hand on `main` at that commit passed (docs-only commits do not trigger Embedded); the Release dry run passed; the Release workflow on the tag created a draft pre-release. App SHA-256 `f1abc1a4b4f0a663918842d0cd28f86e9d213ad7e6693e616f530c4316216e55`. The draft's zip passed `sha256sum -c SHA256SUMS`, and its files, not a local build, were flashed and checked on the board, stationary: [record](verification/build/release-v0-1-0.md). Not published at the time of writing: publishing is the owner's action.

**Radios during the animation (owner, 2026-12-05).** `live` on `main` now sets `MFD_STARTUP_PARALLEL_LINKS=ON` ([verification/radio/parallel-links.md](verification/radio/parallel-links.md)): NimBLE and both links start during the startup animation, in a task pinned to core 1 (`MFD_STARTUP_LINKS_CORE=1`; owner decision 2026-12-05 after a 50-boot test: no slow link start in 49 boots against 7 of 30 on core 0). It was enabled with two questions open, on purpose so the SD logs capture them in normal use: the intermittent slow link start (2.77 s instead of 153 ms; internal-heap floor 40.2 KB instead of 43.3 KB) and the Vgate connect failing with `rc=519` while a phone is linked. `v0.1.0` itself did not include this. The `rc=519` cause was found on 2026-12-06 UTC (#126): the controller refuses the adapter connect while the pod advertises beside a linked phone; a fix that holds the advertiser for the connect is bench-tested with the simulator and the owner's iPhone and awaits review and the real-Vgate check ([verification/radio/adv-gate.md](verification/radio/adv-gate.md)).

**What `v0.1.0` contains.** `live` as built by `firmware/build.sh live` from `main` after the checkpoint PR that adds this section. Its options are `MFD_REDUCED_DRAW_BUFFERS`, `MFD_OBD_PHONE`, `MFD_STARTUP_ANIMATION`, `MFD_POD_LISTEN`, `MFD_SD_CARD`, `MFD_SD_LOG`, `MFD_LVGL_PSRAM`, `MFD_GEN3_RETAINED_SPEED`, `MFD_RIBBON_TRANSITION` and `MFD_GEN3_RETAINED_SCENES`. Relative to the `live` of 2026-12-03 it adds, all merged 2026-12-04 Pacific:

| PR | Change | Record |
|---|---|---|
| #113 | `tools/obd/vgate_sim.py`, a bench Vgate adapter simulator (tooling, not in the image) | [HANDOFF](HANDOFF.md#vgate-adapter-handoff-2-15) |
| #114 | LVGL object memory in PSRAM, enabled in `live`. Steady internal free heap 4–11 KB higher, lifetime minimum 5.6–7.1 KB higher, refresh about 2–4 % slower. LP3 failed against its pre-registered rule (at least 10 KB); the owner adopted the change anyway and the LP3 verdict is unchanged | [verification/display/lvgl-psram.md](verification/display/lvgl-psram.md) |
| #117 | Retained Speed and RPM scene. On the board, a Speed and RPM refresh fell from 82 ms median (full panel, every tick) to 11 ms (partial) | [verification/display/speedrpm-redraw.md](verification/display/speedrpm-redraw.md) |
| #118 | Retained Telemetry, Navigation and Hybrid scenes. Refresh time per second: Telemetry 32–35 ms to 4–6 ms, Hybrid 120 ms to 6 ms; Navigation measured only as an idle screen | [verification/display/speedrpm-redraw.md](verification/display/speedrpm-redraw.md#board-comparison-of-the-retained-scenes-2026-12-05-utc-2026-12-04-pacific-evening) |
| #119 | Ribbon-away hand-off from the startup animation, enabled in `live`. The dashboard is complete 951 ms after the hold ends (cut: 46 ms); the transition lasts 0.904 s | [verification/display/ribbon-transition.md](verification/display/ribbon-transition.md) |

`MFD_REFRESH_LOG`, `MFD_HEAP_REFRESH_LOG` and `MFD_STARTUP_HANDOFF_LOG` are not in `live`. Every option is default-off in CMake.

**Other 2026-12-04 outcomes, not in the image.**
- **#116 (new):** Wi-Fi maintenance mode, for ride-log download and desktop firmware update (epic #52, M6). Draft, no implementation. Entry by long press on Speed and RPM only while speed and RPM are fresh zeros; Wi-Fi only in a boot without Bluetooth, because starting it costs about 56.6 KB of internal RAM against a 42–49 KB floor with the links up; OTA slots need a partition-table change that keeps `nvs`. Unresolved: sealed-unit log storage (#56), access-point password handling, update image checks and rollback.
- **PR #115 (board capability audit) closed unmerged,** with owner decisions: brightness by time of day dropped; a flash log partition dropped (a 64-minute ride made about 10 MB of console log); OTA moved to #116; IMU logging wanted later; RTC backup (#27) not pursued now; core affinity not pursued (about 11 % of one core); header GPIO, supply ADC, TE sync and sleep set aside. Open from it: whether PPA and 2D-DMA exist on the S3 (believed to be ESP32-P4 only, unchecked), and TWAI as a long-term, separately qualified idea.

**Not verified, and so not claimed by `v0.1.0`:**
- the ribbon transition by eye on the panel (owner check pending; only timings were measured);
- the day palette on the panel;
- Navigation with live guidance (the retained-scene board run had no RE app, so Navigation was a static screen);
- the new screens and retained scenes on live ECU data (all board runs used the Vgate simulator);
- the ±0.2 V battery reference accuracy (ADR-016; the ride log showed −0.31 / −0.24 V at key-on);
- Codes mode with `MFD_LVGL_PSRAM` on, and run-to-run variance (one capture per condition throughout);
- a ride on this image, and internal heap headroom with both links up and the SD logger running.

The board now runs the `v0.1.0` draft's app.

## Backlog organization

The owner-approved epic structure is tracked in #50–#59, with reciprocal links from all 17 existing issues. See [roadmap](roadmap.md#epic-organization-2026-12-01) for milestone alignment and conventions. The hierarchy is administrative: it closed no issue, changed no verification verdict and authorized no new feature implementation. Live telemetry remains the critical path (#51): #2 is closed, so the path is now #15, then #6.

## Reproducible firmware builds (#48, PR #61, 2026-12-02 UTC)

PR #61 (merged 2026-12-02 as `7dac69e`) gives every firmware image one entry point, `firmware/build.sh <variant>|all`. It builds in a project container `FROM espressif/idf@sha256:bf72fe7a15c22849a9a94147301165a545fb8905d97c176cf748e3e4614cac84`. The container fetches the Waveshare tree by commit and verifies it, so builds need no local vendor checkout. It also carries the bench tools, hash-pinned. Each build writes a JSON manifest. CI builds all 14 variants through it, including the combined Vgate/CTS image.

- **Variants build, and options and sdkconfig layers are unchanged.** All 14 variants built locally three times and once in CI.
- **Retired benches (owner decision, 2026-12-02).** Ten finished qualification benches (`rtc`, `wifi`, `ble-*`, `cts*`, `vgate`, `vgate-cts`, `coex`) left `build.sh all` and CI. They still build when named, so records stay reproducible, but nothing checks that they compile. CI firmware runs had taken 23–37 min for 15 variants.
- **CI builds only bike images (owner decision, 2026-12-02).** `build.sh all` and CI build `live` alone, from an allowlist (`CI_IMAGES` in `build.sh`; every other non-retired variant is local only, so a new bench is not built by CI until added; `links-core0` and `links-core1` had slipped into `all` in #125). The mock dashboard, the endurance and OBD benches and the QEMU image (`dashboard`, `endurance`, `endurance-58`, `obd`, `qemu-endurance`) are local only: they build when named, but nothing checks that they compile.
- **Unchanged against main.** For the dashboard and vgate-cts images, the new path matches main's documented `idf.py` flow except for compile-time fields.
- **Rebuilds are not byte-identical.** ESP-IDF embeds the compile time. Every image's build-time-masked app hash reproduced across rebuilds, commits, Windows and Linux.
- **The app version depended on the checkout.** It read `1` wherever Git could not read the checkout inside the container. Superseded 2026-12-03: the version now comes from the release tags (see [Licence and releases](#licence-owner-decision-2026-12-03)).
- **Owner decision, 2026-12-02: keep the timestamps.** `CONFIG_APP_REPRODUCIBLE_BUILD=y` gave byte-identical rebuilds in a scratch test but changes images; it stays off, and rebuilds are compared by the masked hash.

New records cite the full digest. See the [reproducible-build record](verification/build/reproducible-builds.md).

## Vgate adapter and iPhone time on one board (#15, #28, #32; 2026-12-02 UTC)

A bench image (`MFD_VGATE_CTS_BENCH`) ran two BLE links on one NimBLE host:
- central to the real Vgate on the bench supply (no ECU), sending only `ATI`, `AT@1` and 1 Hz `ATRV`;
- peripheral to the owner's iPhone (iOS 26.6.1), reading Current Time with persistent bonds.

The plan was owner-approved and pre-registered. The image (ELF `1352e044…`) was frozen after three independent reviews.

**Results:**
- **Voltage tile:** equal to `ATRV` in every compared frame; it went stale 3.1 s after adapter power loss.
- **Clock:** set from trusted phone time after power loss. Checkpoint reads stayed within 380 ms of the phone.
- **Endurance:** 30 min with zero timeouts, link drops, `ENOMEM` or allocation failures. Free internal heap stayed at about 155 kB, and the largest DMA-capable block at 69,632 B.

| Case | Result |
|---|---|
| P0 (pairing), B1, S1, A1, F1, R1, E1 | PASS |
| S2 | FAIL as written, PASS by owner decision (first-reply interval 894.5 ms) |
| F2 | Not run, by owner decision |
| S1, S2, A1 repeats | Skipped by the owner |

**Findings:**
- After every board power-on, the phone needs one tap in Settings > My Devices. The adapter needs nothing.
- The Control Center Bluetooth button leaves a phone link with no time service, which the board does not retry.
- A 5.3 V brownout reading reached the tile once as the adapter lost power.
- Adapter sleep is untested.

The ordinary dashboard and NVS were restored and verified. See the [Vgate and iPhone time record](verification/obd/vgate-cts-bench.md).

## Draw-buffer physical qualification (#34, PR #42)

On 2026-11-30/12-01 the configurations from the PSRAM display-buffer study (PR #40) were qualified on the board against criteria revised and pushed before any run. Results:

- **Single internal 58-row buffer: no instrumented failure and no new radio failure, but not a clean pass.** It recovered 54,276 B of internal and DMA-capable heap with no measurable refresh, CPU or first-dashboard cost. The owner's swipe check passed and a partial visual check (one cycle) found nothing. Its dual, central and peripheral BLE results show only the failures the same-session baseline also shows, which remain FAIL (pre-existing).
- **A second buffer adds nothing,** because LVGL's software rotation serializes drawing and sending. This was confirmed within 0.35 %.
- **The single 116-row buffer** kept its refresh time, but failed the pre-registered lifetime low-water threshold.
- **PSRAM draw buffers were rejected.**
  - Drawing into PSRAM made full refreshes 12–22 % slower.
  - `psram_dma_direct` underflowed and aborted in every run with NVS writes (1–249 resets per 630 s) and in none without.
  - The fixed bounce buffer avoided the underflow but not the slowdown. At 116 rows it asserted, because LVGL's in-place square is larger than the study's rows × rows bound.
- **In the dual BLE image only 5,120 B of the recovery became contiguous.**
- **Wi-Fi was not run;** it needs the owner present for UAC prompts.

**Owner decision, 2026-12-01:** 58-row radio images (BLE central, peripheral and dual, CTS and the combined-radio diagnostic) now allocate one internal draw buffer; `-DMFD_DOUBLE_DRAW_BUFFER=ON` restores two for baselines. The ordinary 116-row image and the Wi-Fi diagnostic are unchanged. Only the BLE images ran on the board with one buffer; the CTS image has not run with it, and the combined-radio image only in esp-emu (configuration F). Whether the ordinary image moves to one 116-row buffer is still open. See the [draw-buffer record](verification/display/draw-buffers.md#owner-decision).

## Rider clock and RTC (#23, merged 2026-11-30)

PR #25 (merged into main 2026-11-30) added a portable UTC clock model, zone rules, 12/24-hour presentation and PCF85063A decoding with host tests, a candidate top-center clock in the simulator study and on the LVGL dashboard, and an RTC bench build. Schematic V1.2 identifies a PCF85063ATL at 0x51 on the shared I²C bus, now run at the RTC's 400 kHz limit. Physical results on 2026-11-30: communication, trusted set, software-restart retention and invalid-state handling passed; the RTC ran about 45–54 ppm slow against the bench PC over one hour; with no J2 cell, a USB interruption of at most 2.06 s stopped the oscillator, so any key-off loses the time and the panel correctly shows `--:--`. Touch worked at 400 kHz. The clock build passed the 620-refresh endurance check with zero layout conflicts. Whether to fit backup hardware, and the clock placement, are owner decisions; no cell was bought or connected. See the [RTC record](verification/board/rtc.md) and the [capability matrix](verification/README.md#current-waveshare-capability-matrix).

## Phone time over Bluetooth CTS (#28, bench tested 2026-11-30)

A bench-only image (`-DMFD_CTS_BENCH=ON`; PR #29, merged into main with PR #25 on 2026-11-30) advertises a Current Time Service solicitation, pairs with LE Secure Connections (MITM, RAM-only bonds) and reads the phone's Current Time and Local Time Information as a GATT client. Portable decoding, UTC conversion and the trust rule (trusted only on an encrypted, authenticated, bonded link; rejected for unknown or invalid fields or offsets; unverified on a jump of more than 300 s from a trusted RTC) are host-tested in `firmware/include/mfd/cts.hpp`. Results are logged only; the RTC is written only by an explicit console command. Apple's Accessory Design Guidelines (R32 Update 1) document that iOS serves CTS without an Adjust Reason and may not expose it immediately after connection. Whether the accessory appears in iOS Settings through solicitation alone is reported, not documented. Tested on the owner's iPhone (iOS 26.6.1) on 2026-11-30. iOS Settings did not list the board with CTS or ANCS solicitation, so a one-time scanner-app connection was needed to pair. After that, with no app:

- iOS refused unencrypted reads (0x05) and served trusted time within tens of milliseconds of host UTC.
- The link survived a locked phone and zone changes, and the board set its RTC from the phone.
- After an iPhone Bluetooth toggle, one tap in Settings reconnects; a board restart needs pairing again (RAM bonds).

The test found a notification trust bug, which was fixed and rechecked. CTS reports manual phone time exactly like automatic time. A persistent-bond variant keeps the pairing across restarts and power loss (iOS still needs one tap in Settings to reconnect), and the owner approved automatic RTC setting: correction within 300 s of a trusted RTC, or two agreeing reads 5 s apart after power loss. Owner decisions: persistent bonds, zone adoption, manual-time risk. See the [phone time record](verification/phone/cts.md).

## Concurrent BLE central and peripheral (#32, bench tested 2026-11-30)

A bench-only image (`MFD_BLE_BENCH=dual`, PR #38, merged 2026-12-01 as `920e8ac`) runs one NimBLE host with two links. Toward an adapter stand-in it is central and GATT client; toward a phone stand-in it is peripheral and GATT server, and also GATT client of a time service. Both peers were Windows 11 stand-ins on one PC, with Wi-Fi off and 58-row draw buffers. Both links held 1 and 5 Hz representative traffic for 1,831 s with every frame verified. The dashboard refreshed on every tick at the same median as the radio-free image, the clock held, and free heap drifted 316 B over 25 minutes. Forty reconnection cycles left the other link undisturbed. Representative load costs about 11 % of one core, mostly rendering, and leaves 55.5–66 kB of internal heap free at the lowest samples, with a 31,744 B largest block.

Seven of eleven pre-registered criteria FAILED, each with a recorded cause:
- Unpaced floods exhaust NimBLE buffers the two links share (`BLE_HS_ENOMEM` on the other link; also an allocation failure under M6).
- After stress, a 3 s attribute timeout dropped links.
- The Windows peer couples the two stand-ins.
- Acknowledged 10 Hz exchanges reach only 8.2 Hz.
- The radio-cycle heap rule failed because of dashboard allocations.
- The phone service was read over the adapter link; the board refused every attempt.

NimBLE's default bond eviction disconnects the other link; the diagnostic replaces it. [ADR-015](adr/README.md) proposes the single-host design with these rules. The ordinary firmware is unchanged (`MAX_CONNECTIONS=1`) and was restored and flash-verified. The real adapter, an iPhone, RF loss and concurrent Wi-Fi remain untested. See the [concurrent BLE record](verification/radio/ble-concurrent.md).

## Concurrent BLE and Wi-Fi, physical sessions 1 and 2 (2026-12-01/02)

Stages 1 and 2 of the owner-approved [physical plan](research/ble-wifi-physical-plan.md#physical-session-1-approved-subset) were run on the board over USB, with the owner reachable remotely. The image was the frozen `MFD_COEX_BENCH` in its production layout, with one 58-row buffer (ELF `4002003b…`). The adapter side was a Windows stand-in (`tools/ble/coex_adapter.py`). Before freezing, the image gained a service-UUID match for that stand-in and fixes for the two known residuals.

- **Memory at boot: PASS.**
  - With all three radios started, the lowest sampled free internal heap was 79,519 B (floor 24,576 B) and the smallest DMA-capable largest block 31,744 B (floor 16,384 B). No allocation failed and the board did not reset.
  - BLE initialisation costs 38,124 B with the controller (the virtual host-only figure was 6,532 B). Wi-Fi costs 56,648 B, as virtually.
  - The all-radio low-water was 44,332 B, 24 kB below the virtual one-buffer figure. The largest internal block was 31,744 B, equal to the virtual two-buffer figure and below the virtual one-buffer figure (36,864 B).
- **Adapter burst: PASS, 5 of 5 runs.** A 200-frame burst caused no abort or reset, and the board's status lines showed no frame errors. The phone link was advertising and Wi-Fi was scanning; neither was connected. Isolated bursts did not abort in the emulator either. The virtual assert came only in the full scenario with all three links connected, which is still untested on the board.
- **Restored.** The ordinary dashboard and NVS were restored from the session backups and verified.

**Session 2 (2026-12-02 UTC, owner at the bench with the iPhone, iOS 26.6.1)** ran stages 3 and 4. The Windows Mobile Hotspot with a new TCP 7777 echo (`tools/wifi/coex_echo.py`) carried the Wi-Fi side.

- **Stage 3, 30 min endurance: FAIL as written, PASS by owner decision.**
  - All three links held for 30 min with zero frame errors, zero allocation failures and no reset.
  - C8's drift rule missed (−1,057 B over 25 min against ≤ 512 B). The owner judged it an artifact of the per-minute-minimum method, because the largest block and the per-minute maxima were flat.
  - The edge-reconciliation sub-check of C5 was not shown. That is also a miss as written, and it was reported to the owner before the decision.
- **Stuck adapter connect (Stage 4 FAIL on the session 1 image).** In 4 of 9 boots an adapter connect attempt got no completion event. On the session 1 image the link then never came up (180 s). A reviewed watchdog (commit `07d06bc`, new frozen image ELF `5aac9362…`) recovers it in about 12 s. The root cause is open.
- **Stage 4: FAIL**, on both images: the stuck connect above on the first, adapter liveness on the second.
  - On the new image, Wi-Fi cycling, restart and wrong password passed.
  - Stopping the adapter stand-in left Windows holding the LE link. The board kept a silent link marked ready with no recovery: it has no liveness check.
  - The flood case and Stage 5 were not run.
- **Restored.** The ordinary dashboard and NVS were restored and verified again.

See the [physical coexistence record](verification/radio/coex-physical.md#session-2-2026-12-02-utc).

## Concurrent BLE and Wi-Fi, virtual only (PR for this study, 2026-11-30)

A diagnostic image (`-DMFD_COEX_BENCH=ON`; since PR #42 with one 58-row draw buffer by default) runs NimBLE as central toward an adapter stand-in and as peripheral toward a phone stand-in, plus a Wi-Fi station, with the endurance dashboard. Virtually it ran in esp-emu against two Bumble peers and an echo service behind the emulator's access point; physical sessions 1 and 2 are above. Ordinary defaults are unchanged.

- **Phase 2 cause found.** esp-emu 1.3.0 does not intercept BLE for these images while `CONFIG_SPIRAM_FETCH_INSTRUCTIONS` is on: 0 of 8 runs with it, 5 of 5 without. An emulator-only overlay turns it off.
- **Fidelity limit.** Interception removes the BLE controller, so virtual BLE heap figures omit its internal memory.

Results:

- **Coexistence.** All seven radio combinations initialised and exchanged verified payloads with the dashboard rendering, in each of the three 58-row draw-buffer configurations.
- **Faults.** Wi-Fi cycling, peer disappearance, delayed and malformed replies, connection-order changes, restart, wrong password, a missing hotspot service and late peers all recovered or were contained.
- **Shared-buffer starvation (#32) reproduced.** A sustained flood on the phone link caused `BLE_HS_ENOMEM` on the adapter link.
- **Bursts.** A 200-frame adapter burst aborted the firmware with a FreeRTOS scheduler assert in 5 of 6 runs of the full scenario. The cause is not established; an emulator artefact is suspected.
- **Not measured.** RF coexistence, airtime, latency and the iPhone hotspot are not measurable virtually.

See the [virtual coexistence record](verification/radio/virtual-coex.md) and the [physical plan](research/ble-wifi-physical-plan.md).

## Independent BLE bench

On 2026-11-29/30 the Waveshare was qualified over Bluetooth LE in two separate bench-only images, as a central and as a peripheral, against one Windows 11 PC. Each role completed a connected endurance run with the dashboard rendering (656.005 s with 1,950 verified exchanges; 661.097 s with 1,455), authenticated LE Secure Connections pairing, and fault recovery, with no reset. BLE images need the 58-row draw buffers; the 116-row configuration asserts at boot. NimBLE initialization costs 37,044 B of internal heap. The [BLE qualification report](verification/radio/ble.md) records measurements, failed attempts and limits; [ADR-013](adr/README.md) records the stack decision. The Vgate adapter, an iPhone and concurrent BLE and Wi-Fi remain untested; concurrent roles are covered in the section above. The ordinary dashboard was restored and flash-verified.

## Independent Wi-Fi bench

The Waveshare completed 655 verified periodic exchanges over 655.004 s with 656 full-panel refreshes. Windows also completed two secured ESP AP connections and 120 verified exchanges. The ordinary dashboard was restored and flash-verified. The [Wi-Fi qualification report](verification/radio/wifi.md) records the physical station and access-point checks, allocation limits, dashboard timing and recovery procedure. Reproduce the USB bench with the dedicated diagnostic configuration in [PR #22](https://github.com/SumedhSankhe/interceptor650-mfd/pull/22). Keep independent Wi-Fi results separate from BLE and motorcycle integration.

## Display design language, second generation (#3, 2026-12-02)

A desk design exploration followed the on-bike discovery. On 2026-12-02 the owner chose one direction, Warm minimalist, with night as the reference palette. Other owner decisions that day:

- the voltage is labelled BATTERY;
- vertical swipes change mode, and telemetry pages rotate automatically at 10 s each;
- trouble codes get their own mode, present only while codes exist;
- battery and oil values are coloured by range in place of status words.

The day palette is unresolved (black or paper ground, to be judged on the panel). The oil colour edges are provisional placeholders, and the owner's battery limits (12.5 V and 15 V, engine running) need the voltage correction under #15 first. Reading trouble codes has not been tried on the motorcycle.

The record itself changed no firmware. See the [design language record](research/mfd-hmi-gen2.md) for decisions, proposals, geometry and colour tokens.

**Implemented later on 2026-12-02 (PRs #72, #73, #78).**
- **Logic (#73, host-tested):** derived battery and oil classes, exception precedence, the swipe navigator and the theme schedule. `mfd::Application` owns the OBD parameter and trouble-code stores.
- **Face (#78):** the gen2 LVGL face draws Telemetry (three pages), Hybrid, Navigation and Codes, in Liberation Sans. It is the only face in flashed images; the three earlier faces are source only, behind `-DMFD_LEGACY_FACES=ON`.
- **Themes (owner, later on 2026-12-02):** night and paper-ground day both ship. Day runs 07:00–17:00 local time and night otherwise, switched by the rider clock, with no manual switch. This supersedes "day palette unresolved" above for the first port; the paper ground is still to be judged on the panel.
- **Merge path:** #76 (face) and #77 (`live`) merged into stacked branches and never reached main. #78 replayed them.
- **Not established on the panel:** refresh time with full-screen rebuilds, heap in use, how the fonts look at 466 px, readability of both palettes and the theme switch.

## Display language, third generation, implemented (#3, #7, 2026-12-03)

A design session after the first logged ride (2026-12-03, 20:31–21:35 UTC, `live` image; [raw log](evidence/2026-12-03-ride/README.md)). The [gen3 design record](research/mfd-hmi-gen3.md) holds the decisions and the evidence. In short:

- **Telemetry.** No hero numeral; three pages of four equal tiles, with icons only where a standard symbol exists. Rotation every 5 s with no holds. A horizontal swipe pages manually and pauses the rotation. The oil tile keeps its colours at 60 and 120 °C (owner-accepted for colour only). The oil chips are gone. `NO ADAPTER` and `ECU STALE` merge into one ECU-chip state.
- **New Speed and RPM mode.** Blocky speed, RPM digits and a rim arc, and a C/D charge needle driven by averaged battery voltage, neutral at 12.5 V.
- **Navigation and Hybrid.** Arrow without caption, a rim proximity ring, the "then" hint, the roundabout exit number, a bottom line with the route distance remaining that calls and phone warnings take over, and a greyed grace on short phone drops. Hybrid keeps navigation primary over oil and battery tiles.
- **Evidence.** The design draws on the first logged ride; its results are in the [ride record](verification/phone/tripper-pod.md#first-ride-with-the-unified-image-2026-12-03).

**Implemented and merged the same evening** (owner authorized lifting the freeze for gen3). `live` now draws gen3; only the Codes screen is still drawn by gen2. The [record's implementation status](research/mfd-hmi-gen3.md#implementation-status) has the detail.
- **#99, logic:** host-tested logic: the mode cycle, paging, ride time, the RPM arc, the charge needle.
- **#102, the face:** Telemetry and the Speed and RPM mode. Liberation Sans and Orbitron fonts and the icons are generated by scripts. The display model gains speed and the bank-2 trim. Main's notices generator now credits both fonts.
- **#106, Navigation and Hybrid:** extras taken from each app frame, and the 20 s dropout grace.
- **Testing:**
  - each PR had an independent black-box test pass by a separate agent, which found six defects, all fixed;
  - all suites run in host CI;
  - built in the pinned container and flashed at `0x10000`, NVS kept;
  - the owner checked every screen on the bench (Navigation and Hybrid with a route running in the app).
- **Not yet established:**
  - a ride: real turns, roundabouts and phone drops, the arc and needle moving, the oil and battery colours on live values;
  - incoming calls, because the app's call frame is undocumented;
  - internal heap headroom: the lowest free internal memory on the bench is 55,400 B, against 77,548 B with gen2 on the ride.

## Physical dashboard bench checkpoint

The USB-powered board runs the shared mock timeline in Telemetry, Navigation and Hybrid. The owner reviewed Cool minimalist, Warm minimalist and Instrument-inspired at the same panel drive and liked all three. See the [physical verification record](verification/display/physical-mfd.md) and [embedded target](../firmware/waveshare/README.md). *Historical: since PR #78 flashed images carry only the gen2 face (section above). Its qualification on the panel and in sunlight is open.*

## Live image on the motorcycle (2026-12-02, owner observation)

The `live` image (PR #77: Vgate OBD acquisition, phone time and the gen2 face) ran on the stationary motorcycle. The board was powered over USB from a MacBook, with the Vgate in the diagnostic socket. The phone was paired beforehand, and the owner reports the clock appeared.

The owner toggled through the telemetry screens and reports that the board "worked as expected". No serial log was captured, because the capture command was run with a placeholder port name. This is therefore an owner observation, not measured evidence.

Still to capture with a log:
- reply times;
- link stability and reconnects;
- heap and stack headroom with both links;
- the trouble-code reply layout;
- the ±0.2 V battery check (ADR-016);
- the theme switches.

## Native Google Maps over ANCS (#7, bench 2026-12-02)

The [ANCS record](verification/phone/ancs.md) ran validation-plan stages B and C with the owner's iPhone 15 Pro (iOS 26.6.1) and the `ancs` bench image (`live` plus ANCS capture).
- **ANCS works on this board.** Discovery, subscription, the iOS sharing prompt and text fetch all work; other apps get an AppIdentifier lookup only. Three firmware defects were found and fixed during the run.
- **Native Google Maps gives no turn-by-turn over ANCS.** Driving mode posted nothing. With its Live Activity on, guidance went only to the Live Activity. Walking and transit posted occasional status notifications (destination hours and ETA, a transit step) with no maneuver or distance, never updated in place. Stage C: FAIL.
- **Direction.** The owner's Beeline-style concept, a phone companion app that routes and sends maneuvers over the existing 20-byte contract, is the remaining iPhone path. Android notification access (OnePlus 6) is untested.
- **Board state.** At the owner's request the board stays on a bench image (now `pod`, with the navigation change of 2026-12-03) with its phone bond; restore `live` the usual way when needed.

## Tripper pod stand-in (#7, bench 2026-12-02)

The [pod record](verification/phone/tripper-pod.md) shows the board accepted by the official Royal Enfield iPhone app as a Tripper pod:
- PIN pairing completes, and navigation frames arrive with valid CRCs.
- The app reconnects without a PIN after board power cycles and an app relaunch.
- The board shows the app's time (owner decision: RE-app local time while no trusted time).
- Since 2026-12-03 `live` (originally the `pod` bench image) feeds the app's navigation frames to the gen2 face through a portable, host-tested translator, with staleness and disconnect verified on the board, stationary.
- Icons and units use the community-documented table (owner decision 2026-12-03: correct only what a ride contradicts). On the board, the depart step showed a straight arrow with `0 m`, and all 42 frames in the run were active guidance. Real turns, roundabouts, rerouting and arrival await a ride ([handoff](HANDOFF.md#tripper-pod-stand-in-handoff-7)).
- The app's time frame codes AM and PM in bits 7–6 of the hour byte (12 AM captured); a parser bug that hid the clock after midnight is fixed.
- This is the owner's Beeline-style path (phone routes, board displays). It replaces native Google Maps over ANCS, which failed.
- Not shown: the app's "then" next maneuver, because the v1 navigation frame has no field for it.
- Process note: stacked PR #86 merged into `claude/ancs-validation` after #85 had merged, so it never reached main; PR #87 carries it. Base new PRs on main.

## First ride with the unified image (2026-12-03)

About 57 min of engine running; the board and a MacBook logging it were in a backpack. Full results are in the [ride record](verification/phone/tripper-pod.md#first-ride-with-the-unified-image-2026-12-03).
- **Telemetry (#15, #6):**
  - The Vgate link stayed up for the whole ride (one timeout, no reconnect), with about one value per second per metric, all valid, plus 21 other parameters.
  - No trouble codes. Oil reached 113 °C during the ride and 122 °C at the end.
  - Internal-heap minimum 77.5 KB.
  - The ADR-016 battery gate fails at key-on (−0.31 / −0.24 V against the meter). The owner deprioritised it: other accessories load the battery at key-on.
- **Navigation:**
  - 1,510 frames, all CRC-valid.
  - The fields are decoded (remaining route distance, next turn within about 100 m, a proximity step in byte 6, reroutes).
- **Phone link:**
  - 8 drops were radio loss, most likely from the body between the phone (chest) and the board (backpack).
  - The app does not reconnect on its own until the phone is handled.
  - One drop was a board race on a fast reconnect, **fixed in PR #93** (stale GATT callbacks ignored and logged; `summarize.py` reports each connection).
- **Ride logging (PR #95):**
  - `live` writes its console to the microSD card, one file per boot; `tools/bike/fetch.py` downloads the logs over USB.
  - The owner expected the card to stay in the sealed unit, with logs later retrieved over the planned Wi-Fi/OTA path. Superseded later that night: a fitted card does not fit the housing ([power and housing](#header-power-and-housing-fit-owner-bench-check-2026-12-03)).
  - The SD logger lowers the internal-heap minimum to about 68 KB (about 61 KB during a download), not yet measured with both links up.
- **Open:**
  - The `0xFFF6` "no distance" after reroutes shows as about 65.5 km (priority 2).
  - The full Navigation mode content (next turn, remaining distance, proximity, call alert, phone warnings) is wanted and waits on the decoding above.
  - IMU logging is wanted for testing, later.
  - A second ride, with the board mounted in front and both fixes, to confirm the reconnect behaviour.

## Current milestone

**M2 — live telemetry PoC** (Epic #51; [roadmap](roadmap.md#delivery-milestones-planning-identifiers-not-native-github-milestones)). The diagnostic prerequisites are complete:
- #2 was closed on 2026-12-02 when the owner accepted the delivered Vgate and cable. Independent socket metering was waived, not performed.
- The target ECU answered read-only over CAN 11/500 (#64).
- The portable parser and replay are merged, host-only (#63).

The on-board provider is implemented and merged (2026-12-02):
- the portable read-only acquisition state machine and the parser fixes (#68);
- the `obd` bench image that drives the Vgate link with it (#69);
- every advertised Mode 01 PID and read-only trouble codes (#71, ADR-017);
- the `live` base image, which adds phone time and the gen2 face (#78); since 2026-12-03 it draws the gen3 face (#99, #102, #106).

What M2 still lacks is logged evidence from the motorcycle. The one on-bike run of `live` is an owner observation with no log ([above](#live-image-on-the-motorcycle-2026-12-02-owner-observation)). Next is a logged stationary run for #15 and #6, on the installed unit: since 2026-12-07 the owner has paused testing until the unit is ready to be mounted on the bike in its enclosure ([above](#bench-pause-and-2026-12-07-merges)). There is no feature freeze (owner, 2026-12-16).

**Main CI gap (found 2026-12-02, closed).** No workflow ran on `main` for `9bca70b` (#63) or `c9d69ec` (#65). Push runs have since resumed: the host and embedded workflows both passed on `main` at `a7bd478` (#79). The embedded workflow builds only `live` since #79.

### Phase history

Phase 1D reviewed implementation baseline (historical): [c074ed13](https://github.com/SumedhSankhe/interceptor650-mfd/commit/c074ed13fb4130ca373a37f800cbcaae9bf29f45) (squash merge of #13).

| Milestone | Evidence |
|---|---|
| Phase 0: architecture and requirements | #8 merged |
| Phase 1A: portable telemetry, desktop renderer | #9 merged; browser verification #10 merged |
| Phase 1B: navigation decoder, simulator, CI | #11 merged |
| Phase 1C: engine/session lifecycle, recording, persistence | #12 merged |
| Phase 1D: integrated runtime and ride replay | #13 merged |
| Phase 2 preparation: diagnostic photographs | #16 merged, 42751f9; seven original cropped photographs |
| Phase 2 preparation: hardware research | #17 merged, 460ee97; documentation only |
| Phase 2 preparation: comparative HMI study | #18 merged, 67b3a1e; four experimental designs and separate gallery |

Phase 1D hosted PR CI was independently checked successful (run 45948186300); Codex reported strict Windows builds, four C++ suites, seven Python tests, 20 Chromium cases, MSVC AddressSanitizer and actionlint passing. Windows runs were not independently repeated by the reviewer. Nine captures are in simulator/screenshots/phase-1d; four were independently inspected. These are host tests, not hardware validation. See [verification](verification/README.md) and [Phase 1D evidence](verification/phases/phase-1d.md).

## Product and decisions

Target: 2023 US-market Royal Enfield Interceptor 650, considering reuse of the now bench-functional OEM Tripper enclosure while retaining factory instruments. Initial priority: trustworthy oil temperature, intake air temperature and charging-voltage telemetry; navigation/hybrid modes and local recording supplement it. ECU label cross-reference identifies Bosch ME17.9.71 (Euro 4 family) with high confidence; diagnostic transport, pinout and PID availability remain unverified. No ECU writes or actuator commands. No fueling changes based solely on inferred temperatures.

- Portable C++17 domain and single-owner application runtime; value-owned snapshots, independent source lifecycles, bounded recording FIFO (four items provisional), newest sample dropped when full, ordered synchronization barrier retained. No embedded task implementation yet.
- Ignition-switched protected power, minimal additional hardware; no main battery, supercapacitor, external shutdown controller or custom shutdown circuitry. Required electrical adaptation and protection are exceptions. RTC backup optional/deferred.
- A recording session corresponds to a device power cycle. Fresh RPM > 0 means running; valid zero means stopped; missing/stale/error/unsupported means unknown. An observed running-to-stopped transition triggers a best-effort sync, not session termination. Stalls and kill-switch stops retain the same session; continue sampling available data. Key-off may remove power without warning.
- One-second sample and five-second sync targets, versioned CSV with per-record CRC-32, prefix recovery on cold boot, separate settings persistence. Never resurrect previous live data. Host file sync is not proof of microSD or directory metadata durability.
- Phone-independent telemetry and recording. Navigation uses the provider-independent 20-byte v1 frame; physical BLE and iOS companion/provider selection are open. Owner prefers Google Maps only if feasible, ideally its native iPhone app without a companion; investigate ANCS before committing to an app. No paid service adopted. See [navigation research](research/navigation.md). 2026-11-30 ANCS desk sprint ([native Google Maps research](research/native-google-maps-ios/README.md), PR #24 merged): Google Maps guidance over ANCS has insufficient evidence and no physical test; Google Maps end-user terms on real-time navigation with other products are a new owner gate; next step is the phone-only Stage A check.
- See [architecture](architecture.md), [runtime](runtime.md), [requirements](requirements.md), [ADRs](adr/README.md), [ride format](protocol/ride-recording.md) and [BLE contract](protocol/navigation-ble.md) for normative detail.

## Hardware status

*Checkpoint 2026-11-28/29, historical. The Vgate and cable have since been delivered and verified under #2, and #14 remains open; see the [issue inventory](#issue-inventory-checkpoint-2026-12-02-utc).* See [BOM and enclosure notes](../hardware/README.md) and [original Tripper diagnostic readings](diagnostics.md). Received Waveshare ESP32-S3 1.43-inch AMOLED module. Ordered variable 3–24 V supply, mini grabbers, extended probes. Exact board revision, SD, power capabilities and fit remain unverified; the RTC (PCF85063ATL) keeps no time across USB removal without a backup cell and ran about 45–54 ppm slow in a one-hour bench test (#23). Adjustable voltage supply is not established to be current-limited. Original Tripper booted, displayed clock and active RE-app navigation independently of the bike on 2026-11-28. Nominal 12 V adapter delivered 0.25 A to a separate bulb; 11.9 V under that bulb load. Owner additionally reports the running Tripper needs somewhere above 8.25 V to stay on; approximate sustain boundary only, not a verified terminal voltage, cold-start threshold or rated minimum. Tripper current and rails not measured; no fuse or verified adjustable current limit. Vehicle-side unloaded tests later on 2026-11-28: F5 10 A continuity passed; 11.8 V at F5 ignition ON/kill RUN (separate test-point readings not recorded); yellow two-pin socket 0 V across pins in STOP and RUN and both pins 0 V relative to battery negative; battery positive to one socket pin 12.5 V. Positive feed suspected missing; ground reference present but not load-tested; F5 routing and kill-switch gating unverified. Mechanic tracing and repair were tracked in #14. Owner will not reconnect disassembled Tripper or disconnect battery for continuity tests. Original adhesive joints/seal compromised. Native Google Maps navigation did not appear on OEM Tripper in the tested setup. See [diagnostic log](diagnostics.md). Owner reports ordering candidate RE six-pin-to-OBD-II cable (AMHTDOL candidate) and Vgate iCar Pro BLE 4.0; owner-supplied order prices recorded in the hardware BOM on 2026-11-29; exact SKU, delivery, electrical compatibility and BLE protocol unverified. Owner photographed the ECU label on 2026-11-27: RE2A050P1EU4003, RAC00312/a. External cross-references indicate Bosch ME17.9.71, HW 0261S18895, SW 10SW052973; this is not direct diagnostic readback. Evidence and remaining gates: [#2 ECU compatibility](https://github.com/SumedhSankhe/interceptor650-mfd/issues/2#issuecomment-7224263970).

Today's ECU housing photos show Bosch 1928405160/1928405161 lever-lock housings (56 positions each). Diagnostic branch photographed: capped six-position connector, five populated wires and one blanking plug. DOL identity very high confidence; exact pinout/protocol not confirmed. No diagnostic port electrical probing. See #2 and #15. ADR-012 records the owner-approved independent USB prototype sequence; permanent power architecture unchanged.

2026-11-29 power packaging checkpoint: owner reports an existing two-pin connector fits the detached yellow Tripper connector; verify correct mating half and polarity on the bike before use. Proposed off-the-shelf three-port motorcycle USB charger (two USB-C, one USB-A) and Xilaghy right-angle USB-C ribbon extension are in cart, not confirmed ordered. Route the ribbon toward the original rear cable exit if actual fit permits; no original transparent lens. See [hardware BOM and qualification gates](../hardware/README.md) and #5. At that checkpoint the missing vehicle feed (#14) was unresolved; prototype USB power and hardware freeze are unchanged.

2026-12-01 power harness proposal (#5; PR #45, merged 2026-12-02 as `03eb2bd`, design only). Yellow socket → owner's mating plug → vehicle input protection (pending review) → owned DORHEA C120503 → rear-entry 5 V cable → J1 pin 4 (VBUS) and pin 6 (GND). Cable ties are on hand. The owner reports that the yellow socket shares a 15 A fused feed with the auxiliary lights and phone charger. Available current depends on their simultaneous draw and the ratings of the socket, contacts and wiring. Input protection review remains open. The socket feed is **not repaired** (owner, 2026-12-02): the positive (live) continuity test has not been done yet, #14 was closed by mistake that day and reopened. The socket's switched feed, polarity and capacity remain unverified for #5. See the [harness design](../hardware/power-harness.md).

### Header power and housing fit (owner bench check, 2026-12-03)

Owner-reported, no meter readings ([bench record](../hardware/power-harness.md#10-bench-record)):
- **Header power works.** A bench 12 V supply fed the owned step-down module, and its 5 V went into J1 pin 4 (VBUS) and pin 6 (GND) through a temporary connection, USB-C unused. The board, seated in the original Tripper housing, booted and rendered the gen3 face. This is the first run on header power. Header voltage, current, run time and temperature were not recorded, so no first-power step in the harness checklist has passed.
- **Header plug.** There is no room for vertical pins at J1. The harness plug P1 is now a 2 × 7, 1.27 mm right-angle header (candidate Samtec FTSH-107-01-L-D-RA or a generic equivalent), not purchased or fit-tested. If that does not fit either, the fallback is soldering directly to the J1 pins.
- **Converter placement.** The owner plans to mount the converter outside the pod, under the gauges, with sheathing over the wiring. Not installed.
- **microSD.** A fitted card's overhang conflicts with the housing, so a card cannot stay in the closed unit. Ride-log storage is open again (#56); options are recorded in the [hardware README](../hardware/README.md#enclosure). No decision.
- Issue comments: #3, #5, #55, #56. The bike feed (#14) is unchanged.

## Phase 2 preparation — merged research and evidence

[Photographic evidence](evidence/2026-11-28/README.md) and [ECU](research/phase-2-ecu.md), [BLE diagnostic transport](research/phase-2-ble-diagnostics.md), [Waveshare integration](research/phase-2-waveshare.md) research are on main. Reviewed PRs #16 and #17 passed hosted host CI (46234254679 and 46235038273). External 2019 Interceptor capture supports ISO 15765-4 CAN 11-bit/500 kbit/s and advertises 015C, 010F and 010C; 0142 was not advertised in that capture. These are not target-bike results. Actual pinout and supported responses remain #2 gates. Vendor IDF/LVGL 8 baseline is in use on the board; NimBLE is bench-qualified one role at a time (ADR-013) and both roles concurrently against Windows stand-ins (#32, ADR-015 proposed). No new firmware or hardware tests were performed. The original ECU label photograph is still missing from the repository.

[UI/UX design study](research/mfd-ui-ux-sprint.md) (#18) is merged. Instrument-inspired, Minimalist digital, Warm minimalist and Technical digital remain experimental; no final production selection. Hosted CI passed (46238308820); Codex reported 96 experimental face checks, not independently rerun. Compare on the native AMOLED at matched drive and measured viewing distance after #3; warm minimalist is a reviewer preference, not an owner decision. Owner requires direct access to native touchscreen glass and excludes reuse of the original Tripper transparent lens. Housing/mount reuse depends on fit; perimeter sealing, touch and ingress remain unqualified. No ambient light sensor or automatic brightness behavior assumed.

## Next work: M2 live telemetry (2026-12-02)

Steps 1–4 are on the critical path, in order. Step 5 can run alongside them. Each needs the authorization noted.

1. **Recheck `main` CI: done.** Both workflows pass on `main` at `a7bd478` (see [Current milestone](#current-milestone)).
2. **Portable acquisition state machine (#15): done, PRs #68, #69 and #71.** It reuses `firmware/include/mfd/obd.hpp`, drops a silent link after 3 consecutive timeouts and is independent of LVGL and storage.
3. **Voltage (decided 2026-12-02, [ADR-016](adr/README.md)).**
   - The tile shows `ATRV + 1.0 V`, labelled as corrected adapter voltage. Raw `ATRV` stays available to logs and recordings. No `ATCV`.
   - No further bench sweep is needed: within the charging range the earlier sweep cannot distinguish offset from scale.
   - Remaining: one on-bike check at idle, with a meter on the battery terminals read at the same moment as a logged `ATRV`. Acceptance is ±0.2 V (owner, 2026-12-02).
4. **Stationary qualification of `live` (#15, #6; owner present). This is the next step.**
   - The image exists: `live` (#78), Wi-Fi never started, one 58-row draw buffer.
   - Waveshare on USB power, Vgate on the diagnostic socket, with the serial log captured by `tools/cts/bench.py` (no reset).
   - Sustained read-only polling with disconnect, reconnect and engine stop and start cases; reference comparisons per #6.
   - Record the items listed under [Live image on the motorcycle](#live-image-on-the-motorcycle-2026-12-02-owner-observation), including the first real trouble-code reply layout.
5. **Parallel, not gating M2:**
   - coexistence Stage 4 rerun after the liveness change, then the flood case;
   - CTS image with one draw buffer;
   - phone-time production decisions (#28) and CTS rediscovery while linked;
   - RTC backup (#27);
   - board revision and vendor example (#3);
   - positive (live) continuity test on the yellow socket feed (#14), then enclosure fit by calipers and input protection for the #45 harness (#5);
   - ANCS Stage A phone-only check (#7).

Never connect motorcycle 12 V directly to the Waveshare board. No road use with temporary hardware.

Record exact procedures, raw measurements, photos where appropriate, results and unresolved gates in the relevant issue and verification record. Do not publish identifiers or personal information.

## Issue inventory (checkpoint 2026-12-02 UTC)

*Superseded by the [2026-12-05 checkpoint](#checkpoint-2026-12-05) for which issues are open.* At that checkpoint: open #3, #5, #6, #7, #14, #15, #19, #23, #27, #28, #32, #75 and epics #50–#59. Closed since the previous checkpoint: #2, #33, #34, #48.

- #1 closed by owner approval: functional boot, clock, pairing and navigation verified. Protected V01 characterization deferred, not passed.
- #2 **closed 2026-12-02** on owner acceptance of the delivered Vgate and cable (Epic #51); custom wired CAN would need separate electrical qualification. ECU and diagnostic connector physically identified with high confidence. Delivered cable mapped off-bike and Vgate identified on a bench supply (2026-12-02 UTC, [Vgate bench record](verification/obd/vgate-bench.md)); read-only discovery reached the ECU at the motorcycle on 2026-12-02 UTC ([results](verification/obd/vgate-bench.md#on-bike-pid-discovery-results-2026-12-02-utc)): CAN 11/500, responder `7E8`, `010C`, `015C` and `010F` supported, `0142` unsupported. Socket pinout works in use but is not metered; the owner waived independent socket metering as a prerequisite.
- #75 cinematic AMOLED startup animation: optional HMI polish under Epic #50, not a PoC gate. Version C (60 fps, 2.5 s) is owner-approved and a bounded-lookahead player met every deadline in esp-emu but not on the board, where the refresh path falls up to 0.46 s behind at 60 fps ([record](verification/display/startup-animation.md)). The owner watched it on the board and approved a schedule that slips instead of catching up; that player is in the `live` image and `panel.c` starts from a black screen (PR #82, merged 2026-12-02). It blocks the dashboard and radio for about 3.4 s. Still open under #75: a run with the adapter and phone linked, a tearing and banding assessment, exercising the fallback paths on the board, and preserving the renderer, source artwork and previews in the repository.
- #3 Waveshare board bring-up; the gen2 face and the `live` base image are on main (#78), with panel measurements open; independent Wi-Fi and BLE qualification and concurrent BLE roles recorded; concurrent BLE and Wi-Fi physically in progress (stages 1–3 run; stage 4 FAIL on a stuck adapter connect, now bounded, and on adapter liveness); remaining peripherals open.
- #4 mock dashboard, closed 2026-11-30.
- #5 automotive power and enclosure.
- #6 live telemetry and road readiness.
- #7 iOS navigation feasibility.
- #14 trace missing positive supply at OEM Tripper connector: **closed 2026-12-05** (see the [2026-12-05 checkpoint](#checkpoint-2026-12-05)); the rest of this entry is the 2026-12-02 state: open (closed by mistake and reopened 2026-12-02). The feed is not repaired and the positive (live) continuity test has not been done yet. The work and blocks powering the #45 harness from the socket (#5); it does not affect USB-powered stationary telemetry.
- #33 virtual hardware verification and emulator feasibility: closed 2026-12-02 on owner approval, with all five acceptance criteria ticked.
- #34 PSRAM display buffers, closed 2026-12-01 (PR #42).
- #48 reproducible firmware builds, closed 2026-12-02 (PR #61).
- #15 implement and validate ESP32-S3 BLE OBD telemetry provider; the #2 prerequisite is met and this is the next critical-path item. On 2026-12-02 UTC a bench image (`MFD_VGATE_BENCH`) connected the board to the real Vgate on a bench supply, with no ECU. It reconnects on its own in either power order: `ATI` 3.6 s after a board power-on and 4.6–5.4 s after a board reset. The adapter's `ATRV` voltage reaches the dashboard tile through the application, matching in all 2,474 compared frames and going stale 3.15 s after the last reading. Reconnect timing after adapter power returns was not measured. The adapter reads about 1 V below the supply (11.0 V at 11.9 V; 13.4 V at an owner-reported 14.5 V); whether that is a scale or an offset error is open, and any correction is an owner decision. The motorcycle does not support `0142`, so the ECU cannot supply the voltage ([on-bike results](verification/obd/vgate-bench.md#on-bike-pid-discovery-results-2026-12-02-utc)). See the [Vgate bench record](verification/obd/vgate-bench.md#board-as-client-results-2026-12-02-utc). On 2026-12-02 UTC the same adapter ran alongside the iPhone time link on one host (`MFD_VGATE_CTS_BENCH`), with no cross-link interference ([record](verification/obd/vgate-cts-bench.md)). PR #63 (merged 2026-12-02 as `9bca70b`) adds the portable read-only parser `firmware/include/mfd/obd.hpp`, host tests that share vectors with the Python reference, and `tools/obd/replay.py`. Replaying the five private 2026-12-02 captures through it matched the Python summaries with no differences. At that merge it was host-only. A 2026-12-02 review found gaps, which PR #68 closed; see the [handoff](HANDOFF.md#vgate-adapter-handoff-2-15). The provider followed the same day: the acquisition state machine (#68), the `obd` bench image (#69), all advertised Mode 01 PIDs and read-only trouble codes (#71), and the `live` base image (#78). The `obd` bench image ran on the board only with the Vgate unpowered. `live` ran on the stationary motorcycle as an owner observation with no log. On that basis the owner had the provider-integration and stationary-demonstration boxes ticked in #15 (2026-12-02); sustained acquisition, reference accuracy, measured cadence and logged hardware evidence stay open.
- #23 rider-facing clock and RTC qualification (PR #25 merged 2026-11-30; physical RTC results recorded; backup hardware, clock placement and font, and zone/format persistence await owner decisions).
- #27 RTC backup source for J2 (research only; nothing bought or connected).
- #32 concurrent BLE central and peripheral: stand-in bench results merged with PR #38 (2026-12-01); real-peer repetition belongs with #15 and #7. Real peers (Vgate and iPhone) on one host: [Vgate and iPhone time record](verification/obd/vgate-cts-bench.md), 2026-12-02 UTC.
- #28 phone time over Bluetooth CTS (iPhone bench results merged with PR #29; pairing needs a one-time scanner app; persistent bonds keep the pairing but iOS needs one tap in Settings to reconnect; production bonds, key encryption, zone adoption and manual-time handling await owner decisions). Run alongside the Vgate link on 2026-12-02 UTC: after a board power-on the phone still needs one tap; the clock was set from it within about 9 s ([record](verification/obd/vgate-cts-bench.md)).

Open physical gates include USB/display, glare/readability, glove operation, board scheduling, actual ECU data, BLE pairing and companion, RTC quality, power interruption, microSD integrity/endurance and environmental testing. Live SD replacement is unsupported pending mount identity design. Session IDs are scoped to the retained directory. Archive scan and queue sizing need measured embedded evidence.

## Resume

Read [HANDOFF.md](HANDOFF.md) and [AGENTS.md](../AGENTS.md), reconcile this dated record with live main, open PRs and issues, then proceed only with the next authorized task. Update this checkpoint whenever a milestone or blocker changes.
