# Wi-Fi maintenance mode prototype (#116)

Recorded 2026-12-05 to 2026-12-06 (Pacific evening, UTC 2026-12-06 early hours), from main at `043699f` plus this branch. Prototype for issue #116, started on the owner's go-ahead of 2026-12-05. It includes the owner's later decisions of the same day: entry with the engine idling (closed throttle, not an RPM limit), entry with no adapter (bench), power loss during an update, short timeout, and a speed report. Raw serial logs and the flash backup are private and not in the repository; sanitised excerpts are in [evidence/2026-12-06-wifi-maintenance](../../evidence/2026-12-06-wifi-maintenance).

**Status words.** PASS and FAIL are results of a check that was run. UNTESTED was not run, with the reason given.

## Summary

- The maintenance mode works on the board: a WPA2 access point, a web page, log list and download, log clearing with free space reported, firmware upload into the slot that is not running, confirmation after boot, rollback of a crashing or hanging image, and an automatic maintenance boot after three crashes in a row or five short power-ons in a row (the owner's limits, 2026-12-06).
- **Normal `live` pays 8.6 KB of static internal RAM** for the single-image design (accepted by the owner, 2026-12-06; no separate maintenance image) (21.2 KB before the review; `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY` moved 12.7 KB of Wi-Fi state to PSRAM). With the Vgate simulator linked and polling for 330 s, the lifetime internal floor is 42,200 B against 41,560 B on main, and the steady-state free memory is 8.8 KB lower. Details, and what a separate maintenance image would cost, under [Memory](#memory).
- **Main was merged into the branch on 2026-12-07 (`d361da8`, with #152's health log among others); the merged `live` is 2,846,816 B, 67.9 % of a 4 MiB slot, SHA-256 `a3523ff0...a5a0e3`. Every figure below that names `b15448a`, 2,836,112 B or `1d8ca97e...` describes the earlier build; see [Merge with main](#merge-with-main-2026-12-07-d361da8). The merged build was then flashed and put through the owner's panel tests the same evening (reported, no log); see the section named above.**
- Owner bench tests on the final build `b15448a`, 2026-12-06, by hand (long-press entry, desktop browser, card removed, five real power-ons, real power cuts during upload and logging): all reported PASS, as pass/fail and slot names only, with no serial log; see [Owner bench tests](#owner-bench-tests-2026-12-06-owner-reported).
- Still not tested: an unreadable or corrupt card (the owner skipped it), a phone browser, the memory floor with the phone linked, refusal texts with an adapter linked (stale, moving, throttle open, adapter lost), entry on the bike at idle from the accessory socket, and the bench 12 V lead.
- The bootloader and the partition table on the board were changed, after a full flash backup. The sealed unit cannot take such a change, so the owner must be happy with the layout below before sealing.

## Design

### One image, flag-gated, not a separate image

`live` restarts into maintenance mode: the same binary, selected by a one-shot flag (and by two automatic rules, below). In that boot `app_main` decides first (`maint_boot_early`), starts no ride logger, no NimBLE and no OBD link, draws a status screen with a 16-row draw buffer instead of the 58-row one, and runs `maint_server_start`.

Why not a separate image:
- **Slots.** A separate maintenance image needs a slot of its own. If it is fixed (USB-flashed once) it freezes the maintenance code at the moment of sealing; if it is updatable it needs the same A/B machinery again. One image keeps `live` and its maintenance mode updated together.
- **Recovery.** The confirm rule makes an update prove that the new image's own maintenance mode works before it is marked valid, so a bad maintenance path cannot be installed silently.
- **Memory.** Against that, one image carries the Wi-Fi code in normal operation, which is the cost measured below. A separate image would leave `live` exactly as it is. This is the main decision for the owner.

### Slot plan (`partitions.csv`)

| Slot | Offset | Role |
|---|---|---|
| `nvs`, `phy_init`, `factory` | unchanged | `nvs` keeps the phone bond. `factory` is the USB-flashed recovery image: an update never writes it, and the bootloader falls back to it. |
| `otadata` | 0x310000 | unchanged; blank means `factory` boots |
| `ota_0` | 0x320000 | the #130 scanner (local only), never written by an update |
| `ota_1` | 0x800000, **4 MiB** | update slot A (was reserved for #116; 3 MiB until the owner's decision of 2026-12-06) |
| `ota_2` | 0xC00000, **4 MiB** | update slot B, **new**; ends at 0x1000000, the end of the 16 MB flash, so the flash is fully allocated above the free gap 0x620000 to 0x7FFFFF (the startup-fault test image reads a raw word at 0x700000, inside that gap, and is untouched) |

An update always goes to the one of `ota_1` and `ota_2` that is not running (`mfd_update_target`, host-tested), so the running, known-good image is never overwritten and the previous image survives an update. A third slot was added so the scanner in `ota_0` is not sacrificed as the second update slot. `boot_switch.c` (`scanner` and `live` console commands) is unchanged: `live` erases `otadata` and boots `factory`.

**Bootloader rollback is needed and was enabled** (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`, `sdkconfig.maintenance.defaults`). A newly selected image starts in the "pending verify" state; if the board resets before the image calls `esp_ota_mark_app_valid_cancel_rollback()`, the bootloader marks it aborted and boots the other slot. The bootloader on the board had no rollback, so this needed a USB flash of the bootloader (and of the partition table, for `ota_2`; the update slots became 4 MiB later, see decision 7).

### Update sequence

1. Upload (`POST /update`, raw body): size against the slot, ESP32-S3 image header check, every byte written to the other slot and hashed (SHA-256), `esp_ota_end` (the image's own checksum and hash), project name must match, optional `X-Sha256` must match.
2. Only after all of that is `esp_ota_set_boot_partition` called. A reset at any earlier point leaves `otadata` untouched, so the board boots the previous image. `otadata` itself has two sectors and the bootloader uses the valid one.
3. The board restarts into the new image, which is pending verification, so it boots into maintenance mode (not normal operation). It confirms itself after the access point is up and the page answers a request sent through the TCP/IP stack to the board's own address (`self_test`). That is "maintenance mode is available again".
4. A 90 s deadline timer is armed first thing in a pending image. If the image has not confirmed by then (a hang, which a reset-triggered rollback cannot catch), it restarts, and the bootloader rolls back.
5. A crash or reset before confirmation rolls back through the bootloader. A power cycle before confirmation does too.

### Ways into maintenance

| Path | Needs |
|---|---|
| USB console `maint` (and `maint pass <8-63 chars>`, which stores the access point password) | USB only; the bench path |
| Gated long press on the Speed and RPM screen | display, touch, and the entry rules below; **not tested on the board** |
| Automatic: consecutive normal boots that did not run for 30 s, counted apart by why they started (`esp_reset_reason()`): crashes (panic, watchdog), power-ons, and a total of any kind. Owner's limits (2026-12-06): `MFD_MAINT_CRASH_LIMIT` 3, `MFD_MAINT_POWER_CYCLE_LIMIT` 5, `MFD_MAINT_TOTAL_LIMIT` 0 (off). Why 5: three quick engine stalls must not enter maintenance by accident, while five deliberate power cycles are the way in with a dead touchscreen. Limits are compile-time and overridable. **"Other" resets (software restart, USB or external reset) are still counted in the total but, with the total off, can never enter maintenance by themselves**; they neither raise the crash nor the power-on count. A healthy 30 s boot clears all three counts | nothing: no display, touch or OBD |
| Automatic: a freshly installed image | nothing |

The counts live in NVS namespace `mfd_maint` (own namespace, never the phone bond's). Entering any maintenance boot, and a normal boot that runs 30 s, clears them, so leaving maintenance retries the normal image.

**The touch-free way in for an image that runs but has a dead display or touch** is the power-cycle limit: five short power-ons in a row (owner's number). **Counting rule (owner, 2026-12-06: keep as built).** A boot enters maintenance when it finds the stored count at the limit. For power-on that is the **sixth** short power-on (five counted before it). For crashes it is the **fourth crash-class boot**: a fresh image that crashes in its normal boot crashes **four times** before maintenance comes up, because its first boot starts from a software restart (class `other`, not counted as a crash) and the three boots after it are crash-class, and the fourth crash-class boot is the one that finds `crash=3`. Host-tested (`firmware/test/maintenance_test.cpp`: four do not enter, the fifth counted does, a mix of two crashes, four power-ons and fifty other resets does not), and run in QEMU with the real `maint_boot_early` on a flash image that survives eight power-on launches (`qemu-P1-power-on-limit.txt`: counts 0 to 4 stay normal, `power=5` enters `maintenance-power-cycles`, the next boot is normal). **Not run on the board with real power cuts**: this PC cannot interrupt the board's power, so five real power cycles are an owner test. The reset class showed `crash` for the faulty images on the board and in QEMU, and `power-on` on the first boot after a USB power cycle. With no stored password the access point password exists only on the screen, so for a sealed unit with a dead display a **stored password looks necessary, not optional** (decision 2 below).

**Hazard seen in testing (before the owner's limits).** Six resets 6 to 16 s after boot (the SD power-cut test) hit the old total limit of 3 and put the board into maintenance. With the owner's limits that no longer happens: such resets are class `other` and cannot enter (board check below, six USB resets). A run of starts that each lose power within 30 s, such as cranking dips, now needs five in a row, and the mode times out after 3 minutes and returns to normal. The 30 s window is unchanged.

**Wi-Fi outside the owner's rule.** The automatic paths start Wi-Fi without knowing the bike's speed. That is the point of them (the normal image may be broken), but it departs from "never start Wi-Fi while the motorcycle is moving". Owner decision.

### Entry gate (`firmware/include/mfd/maintenance.h`, host-tested)

All four rows of the issue's table, with the owner's final on-bike rule (closed throttle, no RPM limit: the idle is raised by opening the throttle). The inputs include the real link state, so "never linked" is not inferred from missing telemetry:

| Situation | Result |
|---|---|
| Adapter linked now; speed a fresh, valid zero; throttle position (PID `0111`) fresh, valid and at or below `MFD_MAINT_CLOSED_THROTTLE_MAX_PCT`; RPM fresh and valid (any value); every sample during the press passed; held `MFD_MAINT_HOLD_MS` (3 s) | allowed |
| Adapter never linked since power-on; at least `MFD_MAINT_NO_ADAPTER_WAIT_MS` since power-on; held `MFD_MAINT_NO_ADAPTER_HOLD_MS`; no speed, RPM or throttle needed | allowed |
| Adapter linked; speed, throttle or RPM missing, stale, error or unsupported; or speed not zero; or throttle open | refused |
| Adapter linked earlier in this power cycle, now lost | refused |

**Closed-throttle limit: 16.5 % (owner, 2026-12-06 evening; was 20 %, then briefly 17 %; see [Closed-throttle limit 16.5 %](#closed-throttle-limit-165--owner-decision-2026-12-06-evening)).** The 20 % below was the owner's decision earlier that day; the bike test overturned it. Evidence for the 20 % decision from the 2026-12-03 ride log (private): 226 summaries at zero speed with speed, RPM and throttle all valid; 214 of them read raw `0x28` to `0x2A` (15.7 to 16.5 %); nothing in the ride read below `0x28`; 20 % also admits 2 samples (18.0 % and 19.6 %) taken during blips, which the owner accepted. Still placeholders, to be set by the owner: `MFD_MAINT_NO_ADAPTER_WAIT_MS` = 60 s and `MFD_MAINT_NO_ADAPTER_HOLD_MS` = 8 s. The old RPM limit constant is gone.

Where the link state comes from: `vgate_bench.c`. "Linked now" is `vgate_link_connected()` (a GAP connection to the adapter). "Ever linked" is a new flag, `vgate_link_ever_connected()`, set when the GAP connect to the adapter succeeds and never cleared. Speed, throttle and RPM come from the application snapshot (`s.obd` vehicle speed and throttle position, `telemetry[Rpm]`, `Quality::Valid` only), so staleness is the firmware's existing rule. The gate runs in the LVGL touch callback (`mock_dashboard.cpp`); it needs the press to start and stay in the centre circle (90 px) on the Speed and RPM screen. While the finger is down and the adapter is linked, the readings are sampled about every 250 ms, and one sample that is not fresh and in range spoils the whole press (`data-lost-during-press`). A refused press prints `MAINT entry gate=<reason>` on the console and shows the reason on the panel in plain words (`mfd_maint_entry_text`, host-tested to fit). After 0.7 s of a still press in the centre of the Speed and RPM screen, a line "Maintenance: hold 1.4 of 3 s" (8 s on the no-adapter path) shows the progress. The overlay is an LVGL label on the top layer and is not clickable. It is **not tested on the panel**.

**Is the 3 s throttle poll a problem?** No, by reading the code, not by a test on the bike. `0111` is in the medium tier, polled every 3 s, but a medium reading only goes stale after three poll intervals with a 3 s floor, so 9 s (`obd_parameters.hpp`). A healthy link therefore has a fresh throttle reading throughout a 3 s press. A link with replies slower than about 3 s would spoil presses. Polling `0111` faster while the press is held would be a small change (a one-shot priority read from the press handler into the acquisition queue), but it is not needed for freshness and was not done.

The motion sensor (QMI8658) is not used. It would need a driver: the tree only mentions the part and has no QMI8658 driver, so it is a small but real addition, not a one-line one.

### Page and server

`GET /` page; `GET /status`; `GET /logs`; `GET /log/<name>` (names `LOG*` upper-case only, `Range` supported); `GET /all.tar`; `GET /crashes`, `GET /crash/<name>` and `GET /crashes.tar`, the same for the crash dumps in `/COREDUMP` (`CDnnnnn.BIN` and `.TXT` only); `POST /clear` (needs header `X-Confirm: clear-logs`, deletes only `LOG` names in `/LOGS`); `POST /update` (a digest is required outside the bench variants); `POST /exit`; `POST /rollback` (boot the other update slot, only when it reads `valid`: after a visit to the scanner it does not, until the next update). Every request must have `Host` equal to the board's address, and every `POST` must carry `X-Mfd-Action: maintenance`; a request from a web page on another site cannot add that header without a preflight, which the board never answers. The access point is WPA2-PSK, channel 1, two stations, SSID `MFD-MAINT`, no open network, and **no default gateway is offered by DHCP**, so a client keeps its own internet route (checked on this PC, below). Maintenance mode restarts into normal operation after 180 s without page activity (`MFD_MAINT_IDLE_EXIT_MS`; every transfer chunk counts as activity) or on `POST /exit`. The screen is full amber with black text, "MAINTENANCE MODE", "No bike data" and a restart countdown.

**Access point password.** Without a stored password, a random 10-character password (look-alike characters removed) is made at every maintenance boot and shown on the screen. That does not help a board whose display is broken. `maint pass <text>` stores a password in NVS (own namespace) for a repeatable one. Decided: a stored password (decision 2). The password for this test was set and cleared again; none is in the repository or in the evidence files.

## Build and flash

| | Value |
|---|---|
| Baseline `live`, main `043699f` | app 2,343,248 B (rebuilt for the floor runs: SHA-256 `a678b25e…6e1d`; the first baseline build was `6ae2c9a2…81e3`) |
| Prototype `live`, clean build (b15448a, 2026-12-06; **superseded by the merged build in [Merge with main](#merge-with-main-2026-12-07-d361da8)**; the figures in this row, the Speed, Memory and Acceptance tables and the owner bench tests describe `b15448a`, not the branch tip) | commit `b15448a7c3fa1731e19c325155a0b42d7be5a9c4`, `dirty: false`, version `v0.1.0-34-gb15448a7c3fa`, app 2,836,112 B (**67.6 % of a 4 MiB update slot**; 90.2 % of the old 3 MiB), SHA-256 `1d8ca97e878f1724d82857b7c13abdab595c3f59b0d4ce4430db03a79dc920be`; bootloader `62739c8f...71f4`, partition table `cfde6d8a...1a94` (4 MiB `ota_1` and `ota_2`); `firmware/build.sh live scanner maint-bench maint-fault-crash maint-fault-hang maint-fault-normal` in one run, manifests kept privately with the images. Includes the owner's limits (crash 3, power-on 5, total off). Earlier clean builds (`5fa98bb`, `e01a1c3`) are superseded; the limit tests and re-timing above ran on `e01a1c3` and were not repeated on this one, whose difference is the partition table and the version string |
| Other images, same commit | `scanner` (app 2,428,800 B), `maint-bench`, `maint-fault-crash|hang|normal` (test only, local only, never distributed). The earlier `maint-limits` test variants are removed: the defaults are now the limits they checked. Recorded builds before the limit change are commit `5fa98bb`; the limit tests below and the re-timing use commit `e01a1c33c574` (`live` app 2,836,112 B, SHA-256 `067ab1cbc235a7eed734153951df626c9a38c303a9a686d321f13e1a94bccbd7`) |

New variants in `firmware/build.sh`: `live` now carries `-DMFD_MAINTENANCE=ON` and `sdkconfig.maintenance.defaults`; `maint-fault-crash|hang|normal` are bench images. `firmware/third_party_notices.py` gained a package for the prebuilt Espressif Wi-Fi libraries (the notices check refused the build without it). No third-party file was committed, so `NOTICE` is unchanged.

The earlier measurements in the Speed and Performance sections were taken on dirty-tree builds of the same code (`v0.1.0-19..21-g…-dirty`); the board checks in the next section were repeated on the clean images.

Board: the full 16 MiB flash was read first (private, SHA-256 `7c2be93a…bfb5d`), and the table on the board matched the earlier `partitions.csv`. Then bootloader, partition table, `otadata` and app were written with `write-flash @flash_args`; `nvs` was not written. The table was read back afterwards and matches the new `partitions.csv`.

## Tests run

### Host

```text
firmware/test/maintenance_test.cpp   g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include   -> "maintenance tests passed"
echo '#include "mfd/maintenance.h"' | gcc -std=c11 -Wall -Wextra -Werror -pedantic -Ifirmware/include -fsyntax-only -x c -   -> ok
python -m unittest discover -s tools/maint -p "test_*.py"   -> Ran 4 tests, OK
```

Run in the `mfd-idf:dev` container (ESP-IDF v5.5.6 image, the host has no g++). They cover the entry table and each refusal, unknown-is-not-zero, the boot decision and failed-boot counting, exit rules, the slot plan, upload size, header and digest checks, log names, ranges and password rules. They are wired into `.github/workflows/host.yml` (not run there by this session).

### Emulator (Espressif QEMU, bundled in the pinned image)

`firmware/virtual/qemu_maint` links the real `maint_boot.c` with the real bootloader rollback and `otadata` handling, and a stub `app_main` that installs a staged image into the slot `mfd_update_target` picks, with the same `esp_ota_*` sequence as the page. Run with `firmware/virtual/qemu_maint_run.sh`. Evidence: `qemu-A-good.txt`, `qemu-B-crash.txt`, `qemu-C-hang.txt`, `qemu-D-normal-crash.txt`.

| Scenario | Result |
|---|---|
| A: good image | PASS: installed in `ota_1`, boots pending-verify into maintenance, confirms, becomes `valid`, exits, normal boot on `ota_1` |
| B: crash before confirming | PASS: the new image aborts, the bootloader returns to `factory`, `ota_1` shows `aborted` |
| C: hang before confirming | PASS: the confirm deadline restarts the board, `ota_1` is `aborted`, `factory` runs |
| D: maintenance works, normal boot crashes | PASS: three crashed normal boots, then `maintenance-failed-boots`, repeating |

What QEMU cannot cover: Wi-Fi (no model; `esp_wifi_start` blocks), the HTTP handlers, the SD card, the display, touch, timing. Nothing here is evidence for radio behaviour. esp-emu models Wi-Fi and could run the HTTP handlers (`firmware/virtual/README.md`), but it is not installed on this PC and it is a downloaded third-party binary, so it was not run: the handlers were tested on the board instead.

### Board

The Wi-Fi tests joined the access point from this PC's own Wi-Fi adapter with a temporary Windows profile (removed afterwards). The PC is on Ethernet; before joining and while joined the only default route was Ethernet (`10.0.0.1`), because the board offers no gateway. The profile was added and removed through `netsh`; interface metrics were not changed.

- **Entry and page.** Console `maint` restarted into maintenance; the access point came up; `/status`, `/logs` and downloads were reached with `tools/maint/maint_client.py`. The page's HTML was not loaded in a browser; its script passed `node --check`.
- **Download.** `LOG00264.TXT`, 4,158,216 B, 13.37 s, 303.8 KiB/s, SHA-256 `f7a47a18…6f7b` identical to the copy read earlier over USB. `LOG00270.TXT` (the largest on the card), 4,732,172 B, 13.36 s, 345.8 KiB/s; its hash is `9b0e3d4d…4c78`, with no second copy to compare. No 10 MB log existed on the card, so the 10 MB-class time is not measured; at these rates it would be about 30 to 34 s.
- **Before clearing**, all 329 logs (85,070,951 B) were downloaded to the private folder with every size matching.
- **Clear.** 329 files, 85,070,951 B deleted, none failed. Free space went 63,174,803,456 B to 63,264,915,456 B (+90,112,000 B; 5.04 MB more than the deleted file sizes, which is cluster rounding of 329 files on 32 KiB clusters). The next boot's own mount of the card reported 60,333 MiB free (the page reported 60,334 MiB), so the reported figure matches the card.
- **Upload.** 2,822,528 B in 8.1 to 12.7 s (217 to 340 KiB/s) into the slot not running; boot into it, pending verify, confirmed by `self_test` in about 2 s.
- **Refused uploads.** A file under 64 KiB `too-small`; a text file `bad-magic`; random bytes starting 0xE9 `bad-segment-count`; the good image with a wrong SHA-256 `digest-mismatch` (after the full transfer, nothing selected); a malformed digest `bad-digest-format`. The running slot stayed as it was each time.
- **Broken images.** `maint-fault-crash` uploaded over Wi-Fi: it aborted before confirming, the bootloader returned to the previous slot, normal `live` ran, with no cable action. `maint-fault-hang`: 90 s later the deadline restarted the board and it rolled back (restart at 08:09:55, previous slot booted 08:09:56). `maint-fault-normal`: maintenance confirmed it, a normal boot crashed three times, then the board came up in maintenance mode on its own, reachable over Wi-Fi, and a good image was uploaded and confirmed.
- **Reset during upload.** Using a USB reset (esptool's `hard_reset`) at 1.0, 3.0, 5.0, 7.0 and 9.5 s into a 2.8 MB upload (about 11 s in all): five of five times the client connection was reset, the board booted the previous image normally (`pending_verify=0`), and a following new upload was accepted and confirmed. The target slot alternated between `ota_1` and `ota_2` across the five runs. A USB reset stops the CPU mid-write as a power cut would, but it is not a power cut: the card, supply droop and flash brown-out were not exercised. **A true power cut is UNTESTED.**
- **SD logger reset.** Six resets at random times 6 to 16 s after boot in normal `live`: the card mounted after every one that reached the mount (five; the third went to maintenance, above), logging resumed in a new file each time, and the four interrupted files read back over USB each ended on a complete line. True power cuts are UNTESTED.

### The 4 MiB update slots (owner decision, 2026-12-06)

`ota_1` is 0x800000, 4 MiB; `ota_2` is 0xC00000, 4 MiB, ending at 0x1000000 (the end of the 16 MB flash). `nvs`, `phy_init`, `factory`, `otadata` and `ota_0` keep their offsets and sizes (checked by decoding the built table: `nvs` 0x9000/0x6000, `phy_init` 0xF000/0x1000, `factory` 0x10000/0x300000, `otadata` 0x310000/0x2000, `ota_0` 0x320000/0x300000, `ota_1` 0x800000/0x400000, `ota_2` 0xC00000/0x400000).

| Check | Result |
|---|---|
| What hard-coded the old layout | searched for `0xB00000`, `0xE00000`, `0xF00000`, `0x700000`, 3 MiB and `3145728` in firmware, tools and docs. Code: only the host test's slot size (`3u * 1024 * 1024`, now 4 MiB with a case for a 3 MiB + 1 B body that must be accepted) and the QEMU table and run script. Nothing in `boot_switch.c`, `mfd_return_slot()`, `maint_server.c` or `tools/maint` held an offset or a size: slots are found by partition type and label, and the upload limit is the target partition's size read at run time. Docs: this record and `docs/research/did-scanner.md` updated |
| Startup-fault test word at 0x700000 | untouched. It lies in the free gap 0x620000 to 0x7FFFFF, below `ota_1`; no partition covers it |
| QEMU table | `stage` and `stage2` moved from 0xE00000 and 0xF00000 (now inside `ota_2`) into the gap: `stage` 0x620000 (0x80000 long), `stage2` 0x6A0000 (0x50000 long), both clear of 0x700000. They must be listed before `ota_1`, as the table generator wants ascending offsets. Their images are 225 to 233 KB, so QEMU cannot hold an image larger than 3 MiB; that is covered on the board and by the host test |
| Does an upload erase the whole slot? | **No, only the image length.** `esp_ota_begin(target, total, ...)` is called with the body's length, and in ESP-IDF 5.5 (`components/app_update/esp_ota_ops.c`, read in the pinned image) a known size erases `ALIGN_UP(image_size, erase_size)`; the whole partition is erased only for size 0 or `OTA_SIZE_UNKNOWN`. Measured: `esp_ota_begin` took 3.44 to 3.47 s for the 2,836,112 B image into either 4 MiB slot, and 4.15 s for a 3,670,016 B body, so it scales with the image, not the slot. The bigger slots therefore cost no upload time |
| Upload re-timed, 4 MiB slots (`board-4mib-slots-2026-12-06.txt`) | four uploads, alternating `ota_1` and `ota_2`, 2,836,112 B each: 11.5 s, 11.5 s, 12.9 s and 13.2 s at the client (server side 11.1 to 12.7 s: begin 3.44 to 3.47 s, receive 0.17 to 1.80 s, SHA-256 0.18 s, write 7.25 to 7.27 s, verify 0.18 s). Was 13.0 to 13.3 s; the spread is in the receive time (0.17 s in the first two, 1.6 to 1.8 s in the others), which is the Wi-Fi link and not the flash. Every upload was confirmed after its boot |
| A body larger than the old slot | `live` padded with 0xFF to 3,670,016 B (3.5 MiB) with its own digest: accepted, written to `ota_1`, `esp_ota_end` passed (it ignores bytes after the image), confirmed, 14.5 s. A body of 4,198,400 B (over 4 MiB) answered 400 `too-large`, so the real limit is the new slot |
| Table flashed over USB | `0x8000` (3,072 B) plus the app at `0x10000`, flash-verified; `nvs` (0x9000, 0x6000) read before and after: byte-identical, SHA-256 `5f918605...1d5b16`; the table was read back and compared. The phone bond and counters were in `nvs`, which this flash does not touch |
| Board: both slots, rollback, boot previous, fault images | the whole verify run on the final build: refused cross-site requests (all 403), digest mandatory, update into `ota_1` then `ota_2` (each confirmed), `POST /rollback` 409 with no confirmed other slot and 200 with one (booted `ota_1`, state `valid`), crash image rolled back (the other slot `aborted`), hang image rolled back after the 90 s deadline, a normal-boot crash image entered `maintenance-failed-boots` with `crash=3` and was reachable, and clean `live` was uploaded to recover |
| Board: scanner round trip from each slot | the real `scanner` (in `ota_0`, built without the rollback option) from a running `ota_1` and from a running `ota_2`: switched to offset 0x320000 and resumed its session, a USB reset kept it there, `live` returned to the slot that was running (`remembered=1 return=ota_1`, loaded 0x800000; `remembered=2 return=ota_2`, loaded 0xC00000, the new offset), no maintenance boot and no Wi-Fi on the way back; after the visit the slot reads `undefined` and `POST /rollback` answers 409 as before |
| QEMU scenarios A to D and S1 to S4 on the new table | all rebuilt from clean and rerun, same results as before: A the good image confirmed; B a crashing image rolled back (`aborted`); C a hung image rolled back by the deadline; D three crashes then `maintenance-failed-boots` with `crash=3`; S1 a scanner that does not confirm itself is rolled back to `factory`; S2 a scanner that confirms stays in `ota_0`; S3 the return from the scanner reselects and confirms `ota_1` directly; S4 a crashing update after a scanner visit installs into `ota_2` (0xC00000, `aborted`) and the board stays on `ota_1`. Files `qemu-A-good.txt` to `qemu-S4-crash-after-scanner.txt`, replaced by the new runs (the earlier ones are in the branch history) |

### Review items, on the clean build (2026-12-06)

| Check | Result |
|---|---|
| Scanner regression (review item 3), QEMU, `qemu_maint` with the stage image installed into `ota_0` and selected the way `boot_switch.c` does | CONFIRMED. A scanner that does not confirm itself starts `pending-verify`, restarts, and the bootloader returns to `factory` (`qemu-S1-scanner-no-confirm.txt`). With the fix (the scanner calls `esp_ota_mark_app_valid_cancel_rollback()` at the top of `app_main`, `MFD_SCANNER` only) the slot is `valid` at every later restart and `ota_0` keeps running (`qemu-S2-scanner-confirms.txt`). The real `scanner` variant builds with the change (2,428,080 B); the scanner itself was not run on the board |
| Boot-flow scenarios A to D re-run after the reset-class change | PASS (good image confirms; crash and hang roll back; a crashing normal boot reaches maintenance). `reset_class=crash` appears on the crashed boots |
| `live` console command | from an update slot it no longer discards the update (`BOOT switch=live already-running=1`); from the scanner it returns to the remembered update slot, and to `factory` only when that slot is not confirmed (see the scanner rows). Run on the board from the scanner |
| Cross-site guards (board, clean image) | every request without the `X-Mfd-Action: maintenance` header on `POST /exit`, `/clear`, `/update`, `/rollback` got 403; a wrong, missing or other-port `Host` got 403 on `GET /status` and on `POST /exit` with a good header; a good `Host` got 200; the board stayed in maintenance after the refused requests |
| Digest mandatory | an update without `X-Sha256` got `digest-required`; a wrong digest got `digest-mismatch`; the bench variants still accept no digest |
| Upload, confirm, boot previous | clean `live` uploaded to `ota_1`, pending-verify boot into maintenance, confirmed; second upload to `ota_2`; `POST /rollback` with the other slot valid booted `ota_1` again (state `valid`); with no confirmed other slot it answered 409 |
| Real scanner image on the board, under the rollback bootloader (final build) | `live` in an update slot, `scanner` typed: it switched to `ota_0` (offset 0x320000), the scanner resumed its own session (`SCAN start resumed=1`), a USB reset while in the scanner kept it in `ota_0`, and `live` typed in the scanner went back to the update slot that was running (`BOOT switch=live remembered=1 return=ota_1`, loaded offset 0x800000) with no maintenance boot and no Wi-Fi on the way back |
| Return from the scanner, QEMU (`qemu-S3-return-from-scanner.txt`) | update slot, then scanner, then `live`: `ret_slot` remembered, the slot reselected and confirmed directly (`MAINT reselected slot=ota_1 confirmed-directly=ESP_OK`), `maintenance boot` absent, normal boot. The reselect flag is written only after `esp_ota_set_boot_partition` succeeds and counts only if the running slot equals `ret_slot` |
| State of the update slots after a scanner visit (board) | the scanner image is built without the rollback option, so the slot it reselects is **not** marked pending verification: the board's own direct confirm had nothing to do, the slot booted normally, and its recorded state reads `undefined`, the other slot `no-ota-state`. `POST /rollback` therefore answers 409 until the next update (it needs the other slot to read `valid`). The record keeps this as is; the page text says the other-slot button needs a confirmed image. Building the scanner with the rollback layer would make the direct-confirm path run on the board too |
| A crashing update installed after a scanner visit, QEMU (`qemu-S4-crash-after-scanner.txt`) | rolls back to the update slot, not to `factory`. The scanner stand-in is built with the rollback option off, as the real scanner is, so after `live` the slot `ota_1` reads `undefined`; a crashing image then installed into `ota_2` aborted (`ota_2` reads `aborted`) and the bootloader started `ota_1` again (`STUB final running=ota_1`). The bootloader skips an aborted entry and takes the other otadata entry whose state is not invalid, `undefined` included. So the scanner does not need the rollback layer for recovery to work; it would only make the slot read `valid` |
| Owner's limits on the board, 2026-12-06 (`board-limits-2026-12-06.txt`, clean `live` and `maint-fault-normal` at `e01a1c33c574`) | (a) **crash image**: the normal boot of `maint-fault-normal` aborts every time. It crashed four times (four `test-fault=crash-in-normal-boot` lines in the log): its first boot started from the software restart after the update (class `other`), the next three boots were crash-class and read `crash=0`, `1`, `2` before counting, and the fifth boot, the fourth crash-class boot, found `crash=3` and entered `maintenance-failed-boots`. Not before that (see the counting rule above); the page was reachable with no other input and the clean `live` was uploaded and confirmed. (b) **six USB resets** 8 s apart on the clean `live` (class `other`): all six boots normal, the crash and power counts stayed 0, the total rose to 7 and decided nothing. (c) **five real power cycles: UNTESTED, an owner test** (no hands: this PC cannot cut the board's power); the counter path is host-tested and run in QEMU (`qemu-P1-power-on-limit.txt`) |
| Rollback cases on the clean fault images | crash image: aborted and the board returned to `ota_1` (the other slot shows `aborted`); hang image: `confirm-deadline-expired`, rollback to `ota_1`; normal-boot crash: confirmed in maintenance, three crashed boots (`reset_class=crash`), then `maintenance-failed-boots`, reachable, and recovered by uploading the clean `live` |

## Speed (phase 1 baseline)

Method for everything below: client is this Windows PC's Intel Wi-Fi 6E adapter, joined to the board's access point (802.11n, channel 1, link rate 150 Mbit/s each way as Windows reports it, signal 99 % by `netsh`; the distance was not measured). The board is powered from this PC's USB port, nothing else running on it. The card is a 64 GB SDHC at 20 MHz SPI. The image is `maint-bench` (`live` plus the `mkbench` test-file generator and the `/zero`, `readbench` bench commands; same maintenance code as `live`, with the phase 1 serial read-then-send download). Every figure is one run unless noted; there is no repeat, so treat each as about ±10 %.

**How each transferred byte was verified.** The test files are written by the board from a seeded generator (`mkbench`) and the PC regenerates the same bytes (`tools/maint/bench_content.py`, with a host test that the first words match the C generator). Each download is hashed and compared with that regeneration, never with another Wi-Fi copy. The real-log downloads in the first section are compared against copies read earlier over USB with their own CRC.

| Measurement | Size | Duration | Rate | Verification |
|---|---|---|---|---|
| Small file | 4,096 B (five files) | 21 to 23 ms each | per-request overhead: a new TCP connection, the request and the reply | PC generator, all match |
| One 10 MB file | 10,000,000 B | 24.4 s, then 20.4 s on a repeat | 400 and 479 KiB/s; first byte after 0.15 to 0.17 s | PC generator, match both times |
| The set: 329 files, one request each, sequential | 73,337,779 B (median file 69 KB, largest 1.27 MB; a stand-in for the real 329-file, 85 MB set, which was cleared before this build existed) | 172.4 s | 415.5 KiB/s overall; 0.52 s per file on average | PC generator, 329 of 329 match |
| Real ride log (earlier, `live`-sized image, serial read then send, `fread` card path) | 4,158,216 B and 4,732,172 B | 13.4 s each | 304 and 346 KiB/s (superseded by the read() path below) | first one against the USB copy (match); the second has no second copy |
| Card write by `mkbench` | 10 MB file; the 73 MB set | 9.9 s; 81.2 s | 985 and 881 KiB/s | n/a |
| Clear | 329 files, 73.3 MB; also 28 files, 11.2 MB | 10.1 s; 0.28 s | about 31 ms per file | the response's free space and a following listing |
| Firmware upload | 2,825,168 B (`interceptor650_mfd.bin`) | whole request 13.3 s (client 13.8 s) | 208 KiB/s | image header, `esp_ota_end` (its own checksum and hash), SHA-256 against a SHA256SUMS line, all passed |
| Upload, where the time went | | receive 2.42 s, SHA-256 0.18 s, flash write 7.23 s, image verify (`esp_ota_end`) 0.18 s; the other 3.3 s is not timed separately yet (it includes `esp_ota_begin`, which erases the slot) | | |
| Update to confirmed | | the board restarted 2.5 s after the reply (1.5 s of that is a deliberate delay), the access point was up 1.0 s after boot, and the new image confirmed itself 2.0 s after boot: about 4.5 s from reply to confirmed | | |
| Entry to joinable | | console `maint` to the access point up: 1.0 s after the restart began booting (`uptime_ms=1012`); Windows then took 6.5 s to join, which includes its scan | | |
| Entry to page | | first HTTP request served 2.0 s after boot in the confirm case (the board's own self-test); from the PC, after the join, the status page answered at once | | |

What these say: raw throughput is about 400 to 480 KiB/s, well under the link rate; per-file overhead (22 ms) is only 4 % of the set, so many small files are not the problem, the stream is. A 10 MB log takes 20 to 24 s, and the full 85 MB would take about 3.5 minutes at that rate. In an upload, flash writing is 55 % of the request.

Not measured: a phone as the client; distance; other channels; the card at a higher clock; the throughput with the PC's other traffic; memory during the set download (the last readings were with internal minimum 68,724 B).


## Performance phase (2026-12-06)

Target: on the motorcycle the engine idles for the whole session, so shorter is better, and internal RAM is the scarce resource. Same conditions and verification as the Speed section above (generated files regenerated on the PC; one change at a time, each flashed and run on the board; the noise between runs of the same build is large, 10 to 20 %, so a change needs a clear margin to count).

### Where the time went (measured before changing anything)

| Part | Rate | How measured |
|---|---|---|
| Radio plus TCP alone (`GET /zero/10000000`, PSRAM buffer, no card) | 1.66 to 2.4 MiB/s | five runs, PC client |
| Card read alone (`readbench`, no network) | 576 to 813 KiB/s | 13.4 to 17 s for 10 MB, with 16 KB or 64 KB PSRAM buffers or 16 or 32 KB internal DMA buffers (no systematic difference) |
| Card write (`mkbench`) | 881 to 1,005 KiB/s | |
| A download, card read then send in series (phase 1) | 320 to 490 KiB/s, five runs averaging about 430 | the harmonic sum of the two rates above predicts about 515 |

So the card, not the radio, sets the pace: reading 10 MB takes about 14 s and the link needs about 5 s. The card is on SPI at 20 MHz; with a raw SPI byte rate of 2.5 MB/s it delivers a quarter of it through the SD-SPI driver and FatFs. Per-file overhead is small (22 ms per request, 4 % of the 329-file set).

### Changes, one at a time

| Change | Result | Decision |
|---|---|---|
| SPI clock 40 MHz for the maintenance mount (live and the ride logger untouched) | the card does not initialise: `ESP_ERR_INVALID_RESPONSE` | dropped |
| SPI clock 26.67 MHz (the next step below 40) | the same failure; 20 MHz is the highest that works on this board | dropped |
| Internal DMA-capable read buffer instead of PSRAM | 658 and 796 KiB/s against 721 to 813: no gain, and it costs internal RAM | dropped |
| 64 KB read chunk instead of 16 KB | 576 to 729 KiB/s: no gain | dropped |
| Reader task overlapping card read with send (4 x 16 KB PSRAM buffers, one 4 KB internal stack), not pinned | 284 to 487 KiB/s over two runs: not distinguishable from the baseline | kept as the base for the next row |
| The same, reader pinned to core 0 (with the Wi-Fi task; httpd stays on core 1) | 10 MB: 454, 509, 544 KiB/s, then in the final build 509, 462, 461 (mean 477, against about 430 before: about +11 %). The 329-file set: 158.5 s against 172.4 s (+9 %) | **kept** |
| `/all.tar`: all logs in one request (ustar, Content-Length known up front) | 83.6 MB, all 329 checked members match the PC generator, 182 s = 448.6 KiB/s: the same rate as one file at a time, because per-request overhead is only 4 % | **kept** for convenience (one request, one file, no per-file clicking), not for speed |
| Range requests for resume | tested on the board this phase: a request from byte 5,000,000 returned 206 with `Content-Range`, the 5,000,000 bytes matched the generator; a request past the end returned 416 | kept (from phase 1; now tested) |
| Firmware upload: `OTA_WITH_SEQUENTIAL_WRITES` (erase as it goes, instead of erasing the slot first) | 17.9 s against 12.8 to 13.1 s | dropped |
| Firmware upload: a writer task so the receive overlaps the flash erase and write | 12.82 to 12.93 s against 12.79 to 13.1 s: no gain | dropped (reverted). Flash erase and write stop both cores, so the radio does not receive while they run |
| Compression | not adopted. The only compressor in the ESP32-S3 ROM (miniz `tdefl_compress_mem_to_output`) returned failure at once when called here, and a software deflate was not written. Real logs compress 6.9 times with zlib level 1 on the PC (76.5 MB to 11.0 MB), but the card read is about 70 % of the download time and compression does not shorten it; the gain would only come from taking the send off the contended path, at most 25 to 30 % | not done; the best remaining idea |
| TCP window, Wi-Fi buffers, bandwidth | not changed: the link alone is 3 to 4 times faster than the card | not needed |

Upload, where the time goes (three runs): erase 3.40 to 3.43 s, receive 1.35 to 1.78 s, SHA-256 0.18 s, flash write 7.24 s, image verify 0.18 s, whole request 12.8 to 13.1 s. Erase plus write is flash-bound at about 10.6 s for 2.8 MB.

### Final figures against the phase 1 baseline

| | Phase 1 baseline | After | Change |
|---|---|---|---|
| 10 MB file, mean (runs) | about 23.6 s (five runs, 19.9 to 30.4 s) | 20.5 s (three runs, 19.2 to 21.2 s) | about 13 % shorter |
| 329-file set, 73.3 MB | 172.4 s, 415 KiB/s | 158.5 s, 452 KiB/s | 8 % shorter |
| All logs in one request | n/a | 83.6 MB in 182 s, 449 KiB/s | one request |
| Upload, 2.83 MB | 13.3 s | 12.8 to 13.1 s | none |
| Clear, 329 files | 10.1 s | 7.6 s for 331 files and 83 MB | within noise |

Memory, in the same maintenance mode: internal free during a download 109,527 B, minimum 68,556 B, largest block 31,744 B, PSRAM free 5.55 MB (phase 1: 111,759 / 76,076 / 34,816 / 5.57 MB). The 7.5 KB lower minimum comes with the `maint-bench` image (about 2.6 KB more static data and code, bench endpoints and the reader task's 4 KB stack); it was not separated further. The new buffers are PSRAM (4 x 16 KB for a download). Normal `live` is unchanged by this phase except for the code that is linked: the SD-SPI clock hook is inactive outside the maintenance mount, and the final `live` image is 2,828,272 B (SHA-256 `afde198a814c13e2f2062cd2e94c76c29439142ec65de9e013bcb52554ee1ea1`).

### Re-measured on the clean build (after the review changes)

The clean `maint-bench` (commit `e021f35`, with the Wi-Fi state in PSRAM) behaves differently from the dirty-tree builds above, and faster. Same conditions, same checks against the PC generator:

| Measurement | Dirty-tree build (above) | Clean build |
|---|---|---|
| Radio plus TCP alone (`/zero/10000000`) | 1.66 to 2.4 MiB/s | 3.26 and 3.40 MiB/s |
| Time the sender spends sending a 10 MB file | 9.6 to 13.3 s | 2.8 to 3.1 s |
| 10 MB file | 19.2 to 21.2 s (461 to 509 KiB/s) | 14.7, 14.6, 17.6 s (664, 668, 556 KiB/s) |
| 329-file set, 73.3 MB | 158.5 s (452 KiB/s) | 122.4 s (585 KiB/s), 329 of 329 verified |
| All logs in one request | 83.6 MB, 182 s (449 KiB/s) | 88.1 MB, 136.7 s (629 KiB/s), 329 checked members verified |
| **329-file set after the `read()` card path** (the two rows above are before it) | n/a | 73.3 MB in 69.5 s and 70.2 s (1,031 and 1,020 KiB/s; 0.21 s per file), 329 of 329 verified each time, no size or status errors |
| **All logs in one request, after the `read()` card path** | n/a | 83.8 MB (329 set files plus 3 other logs) in 73.5 s and 70.0 s (1,114 and 1,169 KiB/s), the announced length equal to the bytes received, 329 of 329 set members verified, 0 bad |
| Clear | 7.6 s for 331 files and 83 MB | 7.9 s for 340 files and 87.8 MB |
| Upload, 2.84 MB (three runs; re-timed on the 4 MiB slots: see the 4 MiB section) | 12.8 to 13.1 s | 13.0 to 13.3 s (erase 3.44 s, receive 1.6 to 1.9 s, write 7.27 s, verify 0.18 s) |
| Internal free in maintenance, download end / minimum / largest block | 109,527 / 68,556 / 31,744 B | 122,051 / 81,080 / 45,056 B |

Two things changed between the builds besides the code of the review: the Wi-Fi libraries' `.bss` moved to PSRAM (`CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY`), and the tree is clean. The radio sends faster and the maintenance mode has 12 KB more internal memory; I did not find out why the send path got faster (it is not the code of the transfer, which is the same), so treat the cause as unknown and the figures as measured. With the send now taking 3 s of a 14.6 s download, the card read (14.6 s for 10 MB) is the whole bound: the reader overlaps it with the send fully (`wait_ms` 11.9 s against `send_ms` 2.8 s). Nothing left to gain from TCP window or Wi-Fi settings, so they were not changed; the review's suggestion of a larger TCP send buffer was therefore not run. The next step down is the card driver: the SD-SPI driver delivers about 0.8 MB/s of the 2.5 MB/s the 20 MHz clock allows, and the clock cannot be raised on this board (40 and 26.7 MHz fail to initialise).

Against the phase 1 baseline (serial read then send, dirty tree): 10 MB 23.6 s to about 15.6 s (about 34 % shorter), the 329-file set 172.4 s to 122.4 s (29 % shorter), upload unchanged at about 13 s (flash erase 3.4 s plus write 7.3 s, flash-bound).

**Re-timing after the `read()` fix (2026-12-06).** Image `maint-bench` built from commit `e01a1c33c574` (the version string shows `-dirty` because `git status --porcelain` was not empty when the build started: the tree held only this record, edited that hour, and the new untracked evidence files `board-limits-2026-12-06.txt` and `qemu-P1-power-on-limit.txt`; every firmware, tool and CMake file was at the commit. It is the bench variant, never distributed; the clean `live` and the other images of that commit report `dirty: false`), the same PC, access point and 20 MHz card; the 329-file stand-in set written by `mkbench set` (81.6 s, 878 KiB/s) and every download checked against the PC generator. The 329-file set, one request each: 122.4 s before, **69.5 s and 70.2 s** after (43 % shorter, 1.0 MiB/s; the per-request cost is now 0.21 s per file against 4 % of the earlier total, so it is visible: 329 requests of a median 69 KB file). `/all.tar`: 136.7 s before, **73.5 s and 70.0 s** after (about 49 % shorter, 1.1 MiB/s), a little faster than the per-file set because it makes one request. Clear of 332 files and 83.5 MB: 8.4 s, `failed` 0, free space reported before and after (63,175,000,064 B to 63,264,849,920 B). The card held 62 files before the set was written (a 10 MB bench file, a partial earlier set and two small logs from bench boots, no ride logs); the clear removed those too.

### The card read path: `read()` instead of `fread` (the largest gain)

The review's hypothesis, run: every read was `fread` on a `FILE *`, which refills through newlib's 128-byte stdio buffer (`CONFIG_FATFS_VFS_FSTAT_BLKSIZE=0`), so FatFs never saw a multi-sector request. `readbench` (card only, 10 MB file, KiB/s, three rounds interleaved):

| Read call and buffer | Round 1 | Round 2 | Round 3 |
|---|---:|---:|---:|
| `fread` into PSRAM, 16 KB | 809 | 791 | 791 |
| `read()` into PSRAM, 16 KB | 1,506 | 1,496 | 1,494 |
| `read()` into internal DMA memory, 16 KB | 1,582 | 1,574 | 1,573 |
| `read()` into internal DMA memory, 32 KB | 1,614 | 1,610 | 1,608 |
| `read()` into PSRAM, 32 KB | 1,501 | 1,493 | 1,491 |
| `read()` into PSRAM, 64 KB | 1,458 | 1,458 | 1,267 |
| `fread` into internal DMA memory, 16 KB | 657 | 652 | 795 |

The call decides, the buffer does not: `read()` into PSRAM is 1.9 times `fread`, and an internal DMA buffer adds only 5 to 8 % for 16 to 32 KB of internal RAM, so the transfer buffers stay in PSRAM. (`setvbuf(_IONBF)` with `fread` is not a usable variant: newlib then asks for one byte at a time and the 10 MB read does not finish.) FatFs settings were not touched, so `live` and the ride logger are unchanged; the change is `open()`/`read()` in the maintenance download and tar readers only.

**Whole download, alternating images, five rounds, 10 MB over Wi-Fi, every download hash-checked against the PC generator:** image A (`fread`): 14.95, 14.99, 17.49, 15.09, 17.59 s (555 to 653 KiB/s); image B (`read()`): 8.81, 8.81, 8.81, 8.81, 8.85 s (1,104 to 1,108 KiB/s). B is 41 to 50 % shorter, with a spread under 1 %. The earlier claims of 13 % and 8 % gains from the pipelined reader (taken as 3 and 5 runs, with one run for the set) are **not established** on their own: the five-run spread of the baseline (19.9 to 30.4 s) covers them. The reader task is kept because it costs nothing in memory (PSRAM buffers, a 4 KB stack with 2,140 to 2,204 bytes never used) and the whole-download figures above include it.

**Overlap follow-up** (five alternating rounds each, same checks): the card alone reads 10 MB in about 6.7 s, yet the pipelined download took 8.8 s. The reader task on core 0 (with the Wi-Fi task) took 8.77 to 8.87 s; on core 1 (with the HTTP task) 7.60 to 7.86 s, which closes about 1.1 s of the 2.1 s gap; a single internal DMA staging buffer (16 KB, copied into the PSRAM ring) 8.40 to 8.48 s and costs 8 KB of internal minimum (67.9 KB). The reader now runs on core 1 for `/log` and `/all.tar`; the staging buffer was dropped.

**Memory and the reader stack on the final `live` image** (measured on the 3 MiB-slot build `5fa98bb`; the 4 MiB table changes no code in the image) (not the bench image), two 10 MB downloads from the maintenance mode: 7.91 and 8.21 s (1,235 and 1,189 KiB/s), internal minimum 76,320 and 76,660 B, largest internal block 40,960 and 45,056 B, PSRAM free 5.55 MB, reader stack never used 2,192 of 4,096 B. The minimum is 7.7 KB below an image that reads with `fread`, because the SD driver takes a transient 16 KB internal bounce buffer for a PSRAM destination; the margin over the 56.6 KB the Wi-Fi start needs is 19.7 KB.

**Compression, restated.** Real logs compress 6.9 times (zlib level 1, 76.5 MB to 11.0 MB). With the card at 1.1 to 1.2 MiB/s and the radio at 3.3 MiB/s, the radio is still about three times faster than the card, so sending fewer bytes cannot shorten a download, and the ROM compressor failed anyway. No deflate was written. The card read stays the bound: its next limit is the SD-SPI driver, with the clock capped at 20 MHz on this board.

**`/all.tar` notes.** It has no resume: an interrupted transfer starts again (the page says so; the per-file route keeps `Range`). A log that cannot be opened is archived as an empty member while the announced length still counts it, so the transfer ends short and logs `complete=0`. More than 2,048 logs are refused with a message instead of being dropped without telling the client. The SD-clock hook from the experiment (`MFD_MAINT_SD_KHZ`) is removed.

## Memory

Same board, no adapter and no phone, card fitted, console capture without reset. `free`, `min`, `largest` are internal 8-bit-capable heap bytes; PSRAM in bytes.

| State | Internal free | Internal min-ever | Internal largest | PSRAM free (min) |
|---|---:|---:|---:|---:|
| Baseline `live` (main `043699f`), idle 7 s to 215 s | 101,387 | 41,648 | 31,744 | 5,957,208 (5,407,136) |
| Prototype `live`, idle 7 s to 47 s | 79,999 | 30,516 | 31,744 | 5,474,736 (4,934,976) |
| Prototype `live`, a later boot after a maintenance exit | 79,999 | 20,532 | 31,744 | (not recorded) |
| Maintenance, before Wi-Fi | 191,175 | 152,012 | 106,496 | 5,664,348 |
| Maintenance idle, access point and page up | 112,939 | 76,076 | 34,816 | 5,578,552 (5,568,156) |
| During a 4.7 MB log download (end of transfer) | 111,759 | 76,076 | 34,816 | 5,573,728 (5,527,236) |
| During a firmware upload (end of transfer) | 111,567 | 76,076 | 34,816 | 5,576,840 (5,525,544) |

### Normal `live`: static cost 8.6 KB (was 21.2 KB), floor unchanged

The review was right that the Wi-Fi state can go to PSRAM. The linker fragments of `esp_wifi` (for `libnet80211.a` and the other Wi-Fi archives), `lwip` and `wpa_supplicant` all map `* (extram_bss)` when `CONFIG_ESP_ALLOW_BSS_SEG_EXTERNAL_MEMORY` is set, and that turns on with `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y`, which `sdkconfig.wifi.defaults` had and the first version of the maintenance layer left out. The record's earlier statement that the Wi-Fi libraries' state cannot go to PSRAM was wrong. Static internal sections of `live`, from `xtensa-esp32s3-elf-size`:

| Section | Main (baseline) | First prototype | With the option (clean build) |
|---|---:|---:|---:|
| `.iram0.text` | 131,691 | 135,683 | 135,683 |
| `.dram0.data` | 19,700 | 23,852 | 23,964 |
| `.dram0.bss` | 39,792 | 52,744 | 40,168 |
| Static total | 191,183 | 212,279 | 199,815 |
| Cost against main | | +21,096 | **+8,632** |

Other settings tried on the same elf (disabling `ESP_WIFI_ENTERPRISE_SUPPORT`, `ESP_WIFI_GMAC_SUPPORT` and `ESP_WIFI_MBEDTLS_TLS_CLIENT`) changed none of the three sections, so they were not adopted. The remaining 8.6 KB is Wi-Fi library code and data that must be in internal RAM (+4.0 KB IRAM, +4.3 KB data, +0.4 KB bss).

**Floor with the Vgate simulator linked and polling** (`tools/obd/vgate_sim.py --seed 42`, one instance, the real Vgate unpowered, card fitted and the SD logger on, no USB download, no phone; 330 s of console from boot; `OBD status` showed `link=1 ecu=1 acq=polling`, zero timeouts and desyncs in both runs):

| | Main (rebuilt from `043699f`) | Prototype `live`, clean build |
|---|---:|---:|
| Internal lifetime minimum (the floor) | 41,560 B | 42,200 B |
| Internal free, lowest after 60 s / highest | 92,151 / 101,643 B | 83,307 / 92,803 B |
| Largest internal block, minimum after 60 s | 31,744 B | 31,744 B |

So the floor, which is set during start-up, did not move (the 640 B difference is run-to-run), and the steady-state free memory is 8.8 KB lower, matching the static cost. The procedure follows `docs/verification/display/lvgl-psram.md` for conditions, but it is one 330 s run per image, not the several-minute series of that record, and the RE app was not linked. The old figure (42 to 49 KB) and these runs agree on the floor.

**If the owner wants no cost at all**, a separate maintenance image would leave `live` byte-identical to main. In the current slot plan that image has to live somewhere: `factory`, `ota_1` and `ota_2` hold `live`, and `ota_0` holds the scanner. Options: (1) replace the scanner in `ota_0` (the #130 scanner then needs its own slot or is dropped); (2) a new slot in the 1.9 MiB gap at 0x620000 to 0x7FFFFF (the 0xE00000 area it used to be offered in is now `ota_2`), which fits an image of up to that size (the Wi-Fi bench image was 1.66 MB), needs one more table change (frozen at sealing) and would sit across the startup-fault test word at 0x700000; (3) the image would also need its own update path, because a running image cannot rewrite its own slot, so maintenance could not update itself without a third copy. The single image avoids all three. The cost of the single image is the 8.6 KB above.

### Where memory sits in maintenance mode

Internal: the Wi-Fi and PHY drivers (their static state, 6 static receive buffers, the Wi-Fi task and the event and TCP/IP tasks), the 16-row DMA draw buffer (14,912 B instead of 54,056 B), the SD card and panel DMA buffers, the HTTP server task stack (8 KB, internal because its handlers call flash-write code), and the small tasks. PSRAM: the Wi-Fi and lwIP dynamic buffers (`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`), the 16 KB transfer buffers used by the download and the upload, all LVGL object memory (`MFD_LVGL_PSRAM`), and static data. No large LVGL draw buffer is allocated. Task stacks were not moved to PSRAM: a task that writes flash must not run on a PSRAM stack, and the gain would be a few KB. HTTP server buffers other than the transfer buffer are IDF's own and were not measured separately.

Margin: during the heaviest operations in maintenance mode the internal minimum was 76,076 B, 19 KB more than the 56.6 KB the issue quotes for starting Wi-Fi, and it did not move during a download or an upload (the transfer buffers are in PSRAM). The largest internal block is 34,816 B. What would break first, were memory short: a new internal allocation larger than that block, such as a second HTTP connection with its socket buffers; `httpd_start` already needed `max_open_sockets` lowered to 3 (it returned `ESP_ERR_INVALID_ARG` with 4 against `CONFIG_LWIP_MAX_SOCKETS=6`). PSRAM is never close: 5.5 MB free.

## Merge with main (2026-12-07, `d361da8`)

Main moved by #145, #146, #147, #148 and #152 (board health log, issue #151) while this branch was in draft; main was merged into the branch (merge commit `d361da8`, no rebase, no force-push). **Every figure elsewhere in this record that names `b15448a`, 2,836,112 B or SHA-256 `1d8ca97e...` describes that earlier build, not the branch tip.** The agent that made the merge did not flash the board; the owner had the merged build flashed by another session the same evening, and what was seen on it is under [Merged build on the board](#merged-build-on-the-board-2026-12-06-evening-owner-and-reviewer-reported) (observations as reported, no serial log kept).

| Item | Result |
|---|---|
| Conflicts | `firmware/build.sh` (the `live` row and the four maintenance variants) and `.github/workflows/host.yml` (host tests). Resolved by keeping both sides: the maintenance host test, the C header syntax check, `tools/maint` unit tests and `health_log_test` are all in the CI step list; `live` carries both `-DMFD_MAINTENANCE=ON` and `-DMFD_HEALTH_LOG=ON` (with `sdkconfig.maintenance.defaults`), and `maint-fault-*` and `maint-bench` were given `-DMFD_HEALTH_LOG=ON` too so that they stay `live` plus one difference, as before. No variant or CI step was dropped |
| Host tests, merged tree | all 28 programs in `firmware/test` build with `-Wall -Wextra -Werror -pedantic` and pass in the `mfd-idf:dev` container, including `maintenance_test` and the new `health_log_test`; the 8 `tools/maint` unit tests pass. The `tools/bike` Python tests from main were not run |
| Clean build of the merged tree | `firmware/build.sh live scanner maint-bench maint-fault-crash maint-fault-hang maint-fault-normal`, tree clean, `dirty: false`, version `v0.1.0-43-gd361da8e03d4`. **`live` is 2,846,816 B, SHA-256 `a3523ff070b8699f35cbfd593c1b2a994522d4bd413c35de2e7dd68f95a5a0e3`**; scanner 2,428,800 B; maint-bench 2,850,032 B; maint-fault-crash and -hang 2,844,432 B; maint-fault-normal 2,846,848 B |
| 4 MiB slot margin | holds: `live` is **67.9 %** of a 4 MiB slot (2,846,816 of 4,194,304 B; 1,347,488 B free), +10,704 B against `b15448a`; the scanner (2,428,800 B) fits `ota_0` (3 MiB) |
| Bootloader and table | table SHA-256 `cfde6d8a...1a94`, identical to `b15448a`. The bootloader file differs (`0f4a7154...` against `62739c8f...71f4`) in 39 of 22,000 bytes: the build date and time in the app descriptor (`Dec 7 2026 03:32:51` against `Dec 6 2026 16:12:46`), its checksum and its trailing SHA-256 digest, nothing else. The bootloader code is unchanged, so a unit already flashed with the earlier bootloader needs no bootloader reflash |
| Static internal RAM | `.iram0.text` 135,879 (+196 against the earlier 135,683), `.dram0.data` 23,980 (+16), `.dram0.bss` 40,576 (+408 against 40,168): static total 200,435 B, +620 B over the earlier build, which is #152's code. The earlier 8,632 B cost of the maintenance mode is against a main without #152 and is not re-derived here (that needs a build of the new main). #152's `health` task also takes runtime internal heap in normal boot (4,096 B stack plus its control block); the lifetime internal floor with the phone linked was **not re-measured** on the merged build, and the 42,200 B floor above describes the earlier build |
| QEMU, merged tree | all stand-ins rebuilt and rerun: A to D and S1 to S4 give the same results as on `b15448a` (A confirmed; B crash rolled back, `aborted`; C hang rolled back by the deadline; D three crashes then `maintenance-failed-boots` with `crash=3`; S1 to S4 as in the 4 MiB section), and the power-on run (`qemu_maint_poweron.sh`, six launches) counted `power=0` to `4` on normal boots and entered `maintenance-power-cycles` at `power=5`, the sixth launch. The first batch run of D was cut short before its second crash (its 100 s window was too short on a loaded machine; not a result); it was rerun alone with 200 s and gives the committed evidence file. The QEMU stand-in links only `maint_boot.c` and `boot_switch.c`, which this merge did not change, so these runs say nothing about #152's code |

### Does #152 interact with the maintenance boot? (read from source, not run on the board)

- **Reset reason.** `board_health_boot()` calls `esp_reset_reason()` and prints a line; it is read-only. The maintenance gate (`maint_boot_early()`) runs first in `app_main`, before `sd_log_start()` and `board_health_boot()`, and takes its own reading of the reset reason for its counters, so counting by reset class is unchanged. Neither reads or writes the other's state.
- **The 30 s healthy window.** It is an `esp_timer` started in `maint_boot_early()`; #152's 10 s health task starts later, in the normal boot only, and does nothing to NVS, the timer or the counters.
- **The maintenance boot.** `app_main` returns from the maintenance branch (`maint_server_start`) before `board_health_start()`, so no health task and no link-health calls run in a maintenance boot (they would query NimBLE, which a maintenance boot never starts). `board_health_boot()` does run before that branch and writes one reset-reason line to the console only (a maintenance boot starts no ride logger, so nothing reaches the card). The maintenance server does not use `sd_log`; it uses the card through `sd_card.h` as before.
- **What changes for a normal boot.** The ride log gains the health lines (typically 257 B every 10 s, about 100 KB per hour, per `health_log_test`), the writer task calls `esp_vfs_fat_info` for the free space (the first call may scan the FAT; its duration is logged once as `health sd_free_first_ms`, and #152 itself says this was not measured on the board), and it keeps counters of write errors and the slowest write. None of this changes the maintenance code; it changes what the ride log writer does, which matters for the logging power-cut test.
- **Verdict.** Nothing found argues against flashing the merged build on interaction grounds. The merged binary has since run on the board (next section), but the memory floor and the ride-log behaviour with #152's lines on top of the maintenance code are still unmeasured.

### Which owner bench tests the merge leaves valid

The owner's tests ran on `b15448a`. The merge changes no maintenance source file (`maint_boot.c`, `maint_server.c`, `maint_screen.c`, `boot_switch.c`, the page, the partition table and the bootloader code are the same; `panel.c` gained only `#ifdef MFD_HEALTH_LOG` lines), but the binary differs, so none of the following is a result on the merged build. They are valid by source identity only.

| Owner test | Status after the merge |
|---|---|
| 1, 2 Long-press entry and the 60 s refusal | Valid by unchanged source; a short repeat on the merged build is cheap |
| 3, 4, 5 Browser join, single download, tar and clear | Valid by unchanged source (the maintenance server and page are unchanged; maintenance runs without the ride logger) |
| 6 Browser upload | Valid by unchanged source; the first upload of the merged image is itself a good check (it is larger, 2,846,816 B) |
| 7 Card removed | Valid by unchanged source for the maintenance side. In normal mode with the card removed, #152's `sd_log` changes are on the path (`health_state` 2, "logging off"), so a card-removed normal boot should be looked at once on the merged build |
| 9 Five power-ons, sixth enters | Valid (the counting code is unchanged and the QEMU run above repeats it) |
| 10 Power cut during upload, three points | Valid by unchanged source (the update path is unchanged) |
| **11 Power cut while logging** | **Rerun on the merged build.** The ride log writer changed (health lines, free-space lookup, error counters), and this test exercises that writer |
| Not yet run, as before | unreadable card, phone, memory floor with the phone linked (now also with #152's health task), refusal texts with an adapter, bike at idle, bench 12 V lead |

## Merged build on the board (2026-12-06 evening, owner- and reviewer-reported)

**Source of these observations.** The flash and the serial reading were done by the reviewer session at the owner's instruction; the panel and phone tests are the owner's own reports. No serial log was kept, and the owner gave pass/refusal texts, not figures. The agent that wrote this record saw none of it. (Dates as given: 2026-12-06 local evening, about 19:55 for the flash, before the merged-tree QEMU runs finished.)

**Flash.** `live` at `d361da8` (version `v0.1.0-43-gd361da8e03d4`, 2,846,816 B, SHA-256 `a3523ff070b8699f35cbfd593c1b2a994522d4bd413c35de2e7dd68f95a5a0e3`), esptool 5.7.0 on COM3, `write-flash @flash_args` (bootloader, app at 0x10000, partition table, `ota_data_initial`; `nvs` not written), every section reported "Hash of data verified". The board then boots the `factory` slot. Serial for about 48 s after the flash: a normal boot, `MAINT healthy=1 uptime_ms=30000 counts=0`, and `health` lines every 10 s with `sd=on`, `sd_werr=0`, chip temperature 35.9 to 36.9 C.

**Owner's panel and phone tests on that build (owner-reported):**

| Test | Owner's result |
|---|---|
| Vgate simulator (`tools/obd/vgate_sim.py` on the PC) linked, 3 s centre press on Speed and RPM | refused: "Stop the bike first" |
| Long press on Hybrid, on Navigation and on Telemetry | each refused: "Use the Speed and RPM screen" |
| Simulator stopped, then a long press | refused: "Adapter lost, not allowed" |
| After a power cycle, a press inside 60 s | refused: "Wait after power-on" |
| After 60 s, an 8 s hold | maintenance entered. The owner's photo of the amber screen (read by the reviewer): MAINTENANCE MODE / No bike data. Restarts in 2:30 / Wi-Fi MFD-MAINT / Password (8 characters) / http://192.168.4.1 / Ready / Card 63.2 of 63.3 GB free / slot factory 0 clients. All lines inside the round panel, none clipped (the reviewer's reading of the photo) |
| Phone browser (first phone test) | joined MFD-MAINT, page loaded, the Version row read `v0.1.0-43-gd361da8e03d4`; one log downloaded and opened on the phone |
| "Download all logs as one tar" on the phone | **not tried**: the owner says the phone cannot read a tar. Open item for the owner, not a task; the page is not changed for it |
| Clear and upload on the phone | not tried |
| "Restart into normal operation" | the board returned to the normal display |

**Not seen on the panel:** "Hold longer", "Close the throttle", "Readings dropped, try again", and entry on the 3 s adapter-linked path. The refusal texts seen cover the simulator linked and moving, other pages, adapter lost, and the 60 s wait; the stale, throttle-open and no-readings texts remain untested.

**What these results show against the merge.** The merged build boots, runs normal operation with #152's health lines (sd_werr 0) for 48 s, enters maintenance by the no-adapter long press, serves the page to a phone, and restarts into normal operation. That puts the maintenance mode and #152 together on the board for the first time. It does not cover the rerun the merge calls for: owner test 11 (power cut while logging) on the merged build is still to do, as are a card-removed normal boot, an upload of the merged image, and the memory floor with #152's health task and the phone linked.

**Owner's usage statement (2026-12-06), for what still needs testing.** Maintenance is never used while riding. At the bike a phone only downloads logs. Firmware uploads always come from a PC (Mac or Windows). Recorded as stated; no change to the page for it. It lowers the weight of the adapter-linked 3 s path and the phone upload and clear, and raises the weight of the PC upload and the phone log download.

## Faults found on the bike with `d361da8`, and the fix

**Owner's bike test of the merged build `d361da8`, 2026-12-06 evening (owner-reported, no log):** board on a power bank, engine idling, the real adapter linked. Two faults:

1. **"Hold longer" never appears on the panel.** The decision code evaluated the gate only once the press had been held for the full hold (3 s, or 8 s without an adapter); a release before that only hid the counter, so `MFD_MAINT_ENTRY_HOLD_TOO_SHORT` could not reach the panel.
2. **The 20 % closed-throttle limit is wrong.** Closed throttle reads 15 to 16 % from a cold start, and "Close the throttle" never appeared with the engine held up to 2200 RPM: so the throttle reading stayed at or under 20 % (the agent's inference from the gate never refusing). The owner's conclusion: the limit is incorrect. This overturns the 2026-12-06 decision recorded above.

**Fix (commits `844b864` and `ac4a8b6`; the first had a stray carriage return inside a `printf` string that broke the build, the second repaired it and the file's line endings; no image was built from the first).**

| Change | Detail |
|---|---|
| `MFD_MAINT_CLOSED_THROTTLE_MAX_PCT` 20.0 to **17.0** (superseded the same evening by 16.5, next section) | the figure proposed in `docs/research/sd-logger-power-loss.md` (closed 15.7 to 16.1 % steady, 16.5 % and 16.9 % seen rarely, the next reading up 18.0 %; the research note counts 12 such samples above the steady closed value, all admitted at 17.0 %; a reading above 17.0 is refused with "Close the throttle"). No RPM limit added: the throttle, not the RPM, says "idle". The comment in `maintenance.h` records that the owner's bike test overturned the 20 % decision |
| "Hold longer" on release | `mfd_maint_release_feedback()` in `maintenance.h`, used by `maintenance_press_event` in `mock_dashboard.cpp`. A release answers only when the press **started and ended in the centre of the Speed and RPM screen and had reached 0.7 s** (`MFD_MAINT_FEEDBACK_MS`, the point where the counter appears); a shorter tap, an off-centre press, or another screen shows nothing. The answer is the gate's own, so with no adapter inside the first 60 s it stays "Wait after power-on", with the adapter lost it stays "Adapter lost, not allowed", and otherwise it is "Hold longer". A release never says "Starting maintenance". The counter's own 0.7 s test uses the same constant. The console prints `MAINT entry gate=<name> (released)` for such a release |

**Tests run.** Host: `maintenance_test` has two new cases: `closed_throttle_limit_is_17_percent` (15.7, 16.1, 16.5, 16.9 and 17.0 allowed; 17.1, 18.0, 19.6, 20.0 and 25.0 refused, also with RPM 2200) and `release_feedback` (linked release at 0.7 s and at 2,999 ms gives "Hold longer"; 699 ms and 0 ms give nothing; off-centre start, off-centre end and another screen give nothing; no release says "Starting maintenance" at any held time; no adapter inside 60 s gives "Wait after power-on", after 60 s and short of 8 s gives "Hold longer"; adapter lost gives "Adapter lost"; stale readings still give "Hold longer"). All 28 host programs pass in the container and the C header syntax check passes. **The wiring in `mock_dashboard.cpp` (that the touch release event calls the helper with the right values) is compiled into the image but is untested off the board**: no host or QEMU test drives the touch events.

**Fix build, clean tree, superseded by the one below** (`firmware/build.sh live`, `dirty: false`, version `v0.1.0-47-gac4a8b692325`, commit `ac4a8b6`): `live` 2,847,312 B, SHA-256 `3a3252b2eed9965b3164e1b7a389a6deae426fe2b0a1a6cf931f66c62fcb793e`. It lacks the log flush described below. **This build has not been flashed and has not been on the bike.** Until the owner has tested it, the 17 % limit and the release feedback are host-tested only; the figures for the idle throttle on the bike (what 0111 reads cold, warm and with the engine held up) come from the owner's remark and the ride log, not from a log of this test, and the 17 % margin above the steady closed reading (16.1 %) is 0.9 percentage points, so a bike whose closed reading sits at 16.9 % or higher would be refused and needs a look.

### The owner's bike logs, and the log flush before a restart (reviewer's evidence, checked)

The reviewer pulled the card over USB after the owner's bike sessions on `d361da8` (logs private, figures only here). `LOG00012`, `LOG00013` and `LOG00014` are the bike sessions: power-on, real ECU, speed 0 throughout (checked: no non-zero `010D` sample in any of the three), engine RPM at most 1,839 / 2,604 / 2,265. I re-read the `OBD param pid=0111` lines against the RPM readings within 1.6 s of each (valid, `ok=1` samples only):

| Raw `0111` | Throttle | Samples | RPM near it | Where |
|---|---:|---:|---|---|
| `28` | 15.7 % | 57 | 1,325 to 1,657 | idle, all three logs |
| `29` | 16.1 % | 14 | 0 (engine stopped, ignition on) to 1,862 | idle, and the stopped engine in `LOG00014` |
| `2B` | 16.9 % | 1 | 1,648 to 1,806 | `LOG00013` t=9.4 s, throttle being opened |
| `2C` | 17.3 % | 5 | 1,600 to 1,839 | steady hold, `LOG00012` t=99.9 to 108.9 s (4 samples), `LOG00013` t=12.3 s |
| `2E` | 18.0 % | 2 | 1,829 to 2,265 | `LOG00013` t=15.3 s, `LOG00014` t=27.9 s |
| `2F` | 18.4 % | 4 | 1,958 to 2,435 | steady hold, `LOG00013` t=84.3 to 93.3 s |
| `30` | 18.8 % | 1 | 2,147 to 2,604 | `LOG00013` t=18.3 s (the highest RPM in the three logs) |

Nothing the owner held, up to 2,604 RPM, read above 18.8 %, which is why 20 % never refused. At 17.0 % the gate admits raw `28`, `29`, `2A` and `2B` and refuses raw `2C` and above, so every steady hold from about 1,700 RPM up in these logs would now get "Close the throttle". (The `29` RPM spread up to 1,862 comes from the 1.6 s window around a reading while the RPM was rising; the steady idle readings are 1,325 to 1,670.) The throttle and RPM figures come from the three bike logs only; they are three short sessions on one bike.

**No `MAINT entry gate=` line is in any of the three logs.** `LOG00012` ends at 111.0 s with the throttle at 17.3 % and RPM about 1,800, and `LOG00013` at 94.9 s at 18.4 % and about 2,300 to 2,400 RPM, each seconds after a steady hold began. That fits an allowed entry whose console lines never reached the card, but the logs do not prove it. **The cause in the code:** the ride log writer drains its ring every 0.5 s and syncs the file every 2 s, and `maint_request_restart()` printed its `MAINT request=` line, flushed only the console, waited 100 ms and restarted; the gate line and the request line were still in the ring.

**Change (`0862977`):** `sd_log_flush(timeout_ms)` asks the writer to drain the ring and sync at its next pass and waits up to the timeout; `maint_request_restart()` calls it with 1,500 ms before the 100 ms wait. When no card log is active (a maintenance boot, no card, logging off) it returns at once. It has no host test (the writer is board code). It was **run on the board afterwards** (see [Bench test of the 16.5 % build](#bench-test-of-the-165--build-2026-12-06-evening-reviewer--owner-reported)): the decision line and the request line reached the card. Before that run, the open question was whether a `MAINT entry gate=allowed` and `MAINT request=ESP_OK restart=1` line reach the end of the log. A restart now takes up to about 1.6 s instead of 0.1 s.

**Build with the flush and the 17 % limit, clean tree; superseded by the 16.5 % build below** (`firmware/build.sh live`, `dirty: false`, version `v0.1.0-49-g086297702c63`, commit `0862977`): `live` is **2,847,456 B** (+640 B against `d361da8`), 67.9 % of a 4 MiB slot, **SHA-256 `d077655211857a23444944da21a1be6556bd698aae442945ef897b6cf2bb2cb6`**; partition table unchanged. Later commits on the branch change only this record. **Not flashed, not on the bike.**

**Noted, not pursued (reviewer):** `tools/bike/fetch.py`'s `sd get` lost exactly 1,536 bytes on the first attempts at `LOG00003`, `LOG00008` and `LOG00015` (they passed on retry) and on all three attempts at `LOG00005` (8.19 MB); `LOG00001` (9.29 MB) lost 3,072 bytes. A separate issue from this PR, and not part of the maintenance mode (the maintenance page's download path is the one measured above). Health lines in the bike logs, as reported: `sd_werr=0` throughout, chip temperature 28.9 to 31.9 C, internal heap minimum 40,020 B (`LOG00013`), adapter RSSI about -22.

### Closed-throttle limit 16.5 % (owner decision, 2026-12-06 evening)

The owner first said 16 %; shown that the closed throttle itself reads 16.1 % in part of the idle samples, the owner chose **16.5 %**. This supersedes 17.0 %. The 17.0 % build (`v0.1.0-49-g086297702c63`, `live` SHA-256 `d0776552...b2cb6`) was flashed by the reviewer session at about 21:10, booted normally, and was never tried on the panel or the bike, so no result exists for 17.0 % beyond the host tests.

`MFD_MAINT_CLOSED_THROTTLE_MAX_PCT` is now **16.5** (commit `9a267ce`; no other change). The gate compares the decoded number with `<=`. PID `0111` is decoded by `mfd::obd::decode` as `round(raw * 1000 / 255) / 10`, which gives these values (checked in the host test, not computed by hand): raw `28` 15.7, `29` 16.1, `2A` 16.5, `2B` 16.9, `2C` 17.3, `2E` 18.0. So the limit **admits raw `28`, `29` and `2A` and refuses `2B` and above**. 16.5 is exactly representable in binary and the decode divides an integer by 10, so `2A` compares equal to the limit and is inside; a rounding difference cannot move the boundary without the test failing.

**Host test.** `closed_throttle_limit_is_16_5_percent` decodes the raw bytes through `mfd::obd::decode` (the code the firmware runs) and requires: `static_assert` that the limit is 16.5; raw `00`, `10`, `28`, `29`, `2A` allowed; `2B`, `2C`, `2E`, `2F`, `30`, `33`, `80`, `FF` refused with "throttle open", also with RPM 2,200; and the decimal values 15.7, 16.1, 16.5 allowed and 16.6, 16.9, 17.0, 17.3, 18.0, 19.6, 20.0, 25.0 refused. All 28 host programs pass.

**Against the bike logs.** In the three bike logs, raw `28` (57 samples) and `29` (14) are inside; no `2A` was seen; `2B` (16.9 %, once, while the throttle was being opened) and every steady hold from about 1,700 RPM (`2C` and above) are refused. A closed reading of `2A` is admitted, `2B` at idle would be refused, and nothing in the logs shows a steady closed `2B`.

**Build, clean tree** (`firmware/build.sh live`, `dirty: false`, version `v0.1.0-51-g9a267ce4eb34`, commit `9a267ce`): `live` is **2,847,456 B** (unchanged in size from the 17 % build), 67.9 % of a 4 MiB slot, **SHA-256 `fa63a767cd67e94cc51716e846bdd61fe81fcfb1a58f7234a050d5966e9a8263`**; partition table unchanged. It includes the log flush before the restart. Later commits on the branch change only this record. **Flashed afterwards by the reviewer; bench-tested with a simulated adapter (next section); not on the bike with the real ECU.**

### Bench test of the 16.5 % build (2026-12-06 evening, reviewer- and owner-reported)

**Source.** The reviewer session flashed and read back; the owner pressed the panel and reported what it said; the board's own console lines were read back from the card (`LOG00017.TXT`, private; quoted here). The agent that wrote this record saw none of it.

**Flash.** `live` `v0.1.0-51-g9a267ce4eb34` (2,847,456 B, SHA-256 `fa63a767cd67e94cc51716e846bdd61fe81fcfb1a58f7234a050d5966e9a8263`) at about 21:14 local, all sections verified; normal boot, `MAINT healthy=1 uptime_ms=30000 counts=0`. Before it, the 17 % build `v0.1.0-49-g086297702c63` had been flashed at about 21:10 and was never pressed.

**Setup.** `tools/obd/vgate_sim.py` on the PC, unmodified, run through a scratch wrapper outside the repository that overrides `Simulator.step()` to pin PIDs `010D` (speed), `010C` (RPM) and `0111` (throttle) to values from a control file each second (seed 1). The simulator log confirmed the replies (`41 11 2B`, then `41 11 2A`; `41 0C 1C 20` = 1,800 RPM). This is a simulated adapter, not the real ECU.

| Press | Panel (owner) | Board console line (read from the card) |
|---|---|---|
| throttle raw `2B` (16.86 %), speed 0, 1,800 RPM, 4 s | "Close the throttle" | `+162.487 MAINT entry gate=throttle-open linked=1 speed_known=1 throttle_known=1 rpm_known=1 held_ms=3002` |
| same values, about 2 s, then released | "Hold longer" | `+196.335 MAINT entry gate=hold-too-short (released) linked=1 held_ms=2102` |
| throttle raw `2A` (16.47 %), speed 0, 1,500 RPM, 4 s | the counter, then the amber maintenance screen | `+247.073 MAINT entry gate=allowed linked=1 ... held_ms=3000`, then `+247.075 MAINT request=ESP_OK restart=1` as the last line of the file |

Then `exit` on the maintenance console: the board restarted to normal operation and opened `LOG00018`. The simulator was stopped afterwards.

**What this shows.** The 16.5 % boundary behaves as the host test pins it on the board (raw `2A` allowed, raw `2B` refused). "Close the throttle" and "Hold longer" were seen on the panel for the first time, and the release feedback fix works with the adapter linked. This is also the first entry on the 3 s adapter-linked path seen on the panel (simulated adapter). The log flush works: the decision line and the request line reached the card before the restart, which the bike logs of `d361da8` lacked. **Not done: the 16.5 % build on the bike with the real ECU.** Of the refusal texts, "Readings dropped, try again", "No speed/RPM/throttle reading" and the no-adapter "Hold longer" after 60 s remain unseen on the panel; this supersedes the earlier "not seen on the panel" list for the two texts seen here.

## Owner bench tests (2026-12-06, owner-reported)

Run by hand by the owner on 2026-12-06 on the final build `b15448a`. **These are the owner's reports of pass or fail and of slot names; no serial log was captured and no figures were given.** Setup as reported: board powered over USB, no OBD adapter in range, no phone, a desktop browser on the PC joined to `MFD-MAINT` with the on-screen random password. Nothing below was observed by the agent; it is recorded as told.

| # | Test | Owner's result |
|---|---|---|
| 1 | Bench long-press entry (no adapter, after the 60 s wait, 8 s hold on Speed and RPM) | PASS: hold counter shown, maintenance entered |
| 2 | The same press within the first 60 s | PASS: refused, board stayed in normal mode |
| 3 | Desktop browser joined `MFD-MAINT`, page at 192.168.4.1 | PASS: page loaded |
| 4 | One log downloaded in the browser | PASS, as expected |
| 5 | "Download all logs as one tar", then "Clear all logs" | PASS: list empty afterwards. Usability remark: the owner at first did not see a download-all control, because it is a text link and not a button. No change requested |
| 6 | Firmware upload from the browser form (`live` `b15448a`, no `SHA256SUMS` file) | PASS: installed, `ota_1` valid. First run of the page's upload script in a real browser |
| 7 | Card removed | PASS: board ran, "card missing" shown, upload worked, `ota_2` valid |
| 8 | Unreadable (exFAT) card | SKIPPED by the owner; still untested |
| 9 | Five short power-ons from a non-PC supply | PASS: the sixth power-on entered maintenance with no touch. Matches `qemu-P1-power-on-limit.txt` |
| 10 | Power cut during an upload, three points | PASS. (a) About half-way: booted normal, `ota_2` still valid, the next upload gave `ota_1` valid. (b) Within about 2 s of the start (the erase): booted normal, `ota_1` still valid, the next upload gave `ota_2` valid. (c) At the end of the upload: came up in maintenance by itself and confirmed, `ota_1` valid |
| 11 | Power cut while logging, four runs of about a minute each, then a fifth boot | PASS: card mounted, five files listed, an early file and the latest file downloaded and read cleanly |

The board was left by the owner running `ota_1` (valid), with no stored password.

**Still untested, kept listed:** unreadable or corrupt card; phone browser; memory floor with the phone linked; refusal texts with an adapter linked (stale, moving, throttle open, adapter lost); entry on the bike at idle from the accessory socket; bench 12 V lead.

## Acceptance (issue #116)

| Item | Result | Notes |
|---|---|---|
| Design note or ADR agreed by the owner | UNTESTED | This record is the design note; no owner agreement yet |
| Partition table with OTA slots adopted with `nvs` kept, verified on the board | PASS for the table | Read back from the board. The phone bond itself is UNTESTED (no phone; `nvs` was never written by any flash step and the NVS flags were in their own namespace) |
| Entry refused unless speed, throttle and RPM are fresh and speed is zero and the throttle closed | PASS on host, UNTESTED on the board | All four table rows host-tested, including warm idle, cold fast idle, open throttle at any RPM, stale throttle, and a stale sample mid-press. The long press was not tried on the panel. The console entry works on the board |
| Log download from the fitted card to a phone and a desktop browser, hashes match, 10 MB-class time recorded | PARTIAL | Desktop client (Python), real log matches the USB copy; a generated 10 MB file took 20.4 to 24.4 s and matched the PC generator (see Speed). No phone, no browser, no real 10 MB log |
| Firmware upload from a desktop, boot into the new slot, rollback on a failed boot | PASS | Upload, boot, confirm; crash and hang rolled back (board); QEMU as well |
| `live` memory and links unchanged when maintenance is not entered | PARTIAL | Static internal RAM +8.6 KB (21.2 KB before the review); floor with the simulator linked 42,200 B against 41,560 B on main; steady-state free −8.8 KB; links ran with zero timeouts for 330 s. Not unchanged: the owner decides whether 8.6 KB is acceptable |
| A deliberately broken image is flashed over Wi-Fi and the board recovers with no cable | PASS | Crash and hang images; a normal-boot crash reached maintenance by itself |
| Maintenance reachable when the normal image's display, touch or OBD is not working | PASS for a crashing normal boot | The automatic path needs none of them; a broken display or touch driver specifically was not injected |
| Logs cleared over Wi-Fi, free space reported afterwards matching the card | PASS | |
| Board boots and runs with the card removed and with a corrupt card, shows the card state, accepts an update | PASS for the card removed (owner-reported, test 7); corrupt card UNTESTED (owner skipped the exFAT test) | Needs the owner to pull the card; no corrupt card prepared. The code reports `no card found` or `card unreadable (<error>)` and does not format; its failure branch was not run |
| A full cycle with no cable and no card removal | UNTESTED | The steps were each done, not as a ride-download-clear-update-ride cycle |
| Power removed part-way through an upload, several points | PASS | Five points with a USB reset; true power cuts at three points by the owner (test 10, owner-reported, no log) |
| Power removed while the SD logger writes | PASS | Six resets with a USB reset; four true power cuts by the owner then a fifth boot (test 11, owner-reported, no log) |
| Maintenance on the motorcycle with the engine idling from the accessory socket; 10 MB-class time | UNTESTED | Not on the bike. Bench rate is 1.19 to 1.24 MiB/s on the final build (about 8 s for 10 MB) |
| No-adapter entry: host tests for all four rows; board checks with no adapter and with the Vgate simulator moving | host PASS; board PASS for the no-adapter press and its refusal inside 60 s (owner-reported, tests 1 and 2); refusal texts with an adapter linked UNTESTED | The agent's own run did not make the press (the hold feedback and the refusal text on the panel are also untested). The Vgate simulator ran with the clean `live`, so the link was up with polling and the throttle, speed and RPM readings existed, but nobody pressed the panel |
| Maintenance on the bench in the housing through its own connector from 12 V | UNTESTED | |

## Decisions and open items for the owner

1. **Single image and its RAM cost. Decided by the owner, 2026-12-06:** the 8,632 B of static internal RAM is accepted in `live`; no separate maintenance image. Floor unchanged in the 330 s simulator run; a ride-time floor with the phone linked was not measured.
2. **Access point password. Decided by the owner, 2026-12-06: a stored password**, kept in NVS (namespace `mfd_maint`, key `pass`) and set by the owner over the USB console (`maint pass <8-63 characters>`) before the housing is sealed. Reason: with a dead display a random password cannot be read, so the automatic maintenance entry (five power cycles) would not help without it. No behaviour change: the random-per-boot password stays the fallback when none is stored. **NVS is not encrypted in this build**: the final `sdkconfig` has no `CONFIG_NVS_ENCRYPTION` and flash encryption is not enabled (checked in `builds/live/sdkconfig`, not guessed), so the stored password is readable by anyone who reads the flash over USB. The password is never written to the repository or to logs kept in it (the bench password used in these tests is not in the evidence files, and was cleared from the board afterwards). **Known gap, not implemented now:** a sealed unit has no way to change the stored password (no control on the page; the console needs the USB port).
3. **Automatic maintenance and the deliberate power-cycle entry. Set by the owner, 2026-12-06:** crash 3, power-on 5, total off, healthy window 30 s. Five short power cycles put Wi-Fi up with no speed check; the cranking-dip risk above applies to the power-on limit. Counting settled by the owner (2026-12-06, keep as built): maintenance on the boot that finds the count at the limit, the sixth short power-on and the fourth crash-class boot of a fresh image (counting rule above).
4. **Timings: kept, pending the owner's own panel tests (owner, 2026-12-06; not final):** 3 s on-bike hold, 60 s no-adapter wait, 8 s no-adapter hold, 180 s idle exit. No code change. The closed-throttle threshold is 16.5 %, set by the owner on 2026-12-06 evening after the bike test overturned the 20 % decision (17 % was tried in between; see the section on the 16.5 % limit).
5. **Slot plan and bootloader.** Three update-capable slots plus `factory`, a new `ota_2`, and a rollback bootloader; the update slots are 4 MiB each (decision 7). All need the one USB flash that this board has already had (a second table flash was needed for the 4 MiB slots).
7. **Slot sizes. Decided by the owner, 2026-12-06: `ota_1` and `ota_2` are 4 MiB each** (`ota_1` 0x800000, `ota_2` 0xC00000 to 0x1000000), because the table cannot change once the unit is sealed. `nvs`, `phy_init`, `factory` (3 MiB, USB only), `otadata` and `ota_0` keep their offsets and sizes. The final `live` image is 67.6 % of a 4 MiB slot (2,836,112 B of 4,194,304 B; was 90 % of 3 MiB), leaving about 1.3 MB for later growth. The size limit of an upload is the target partition's size, read at run time (`mfd_upload_check_size(total, target->size)`), so nothing in the code hard-coded 3 MiB; the host test now uses 4 MiB and accepts a 3 MiB + 1 B body. The table change needed one more USB flash of the table.
6. The boot-time confirmation uses a loopback request, not a client's, so a bad page is not caught by it.

## Closed-throttle readings from the real ECU (2026-12-08)

On the first ride with the final build, a closed throttle read only raw `0x28` or `0x29`. A replay of the entry gate on the logged values admits entry at 6 of 6 stops of 3 s or more with the engine running. No panel press was made on the bike. Details: [ride record](../rides/ride-2026-12-08.md#closed-throttle-limit-against-the-real-ecu-116-measured).

## Reproduce

```text
firmware/build.sh live                      # then flash bootloader, table, app from builds/live (flash_args); keep nvs
python tools/maint/maint_client.py status | list | get NAME DIR | clear | update IMAGE [--sums SHA256SUMS] | exit
firmware/build.sh maint-bench               # then on the board console: mkbench file 10000000 | mkbench set
python tools/maint/speed_bench.py file10 | small | set | clear
firmware/build.sh maint-fault-crash maint-fault-hang maint-fault-normal      # test images, never distribute
firmware/virtual/idf.sh firmware/virtual/qemu_maint -B build-factory -DSDKCONFIG=build-factory/sdkconfig build    # and -B build-f1 -DMFD_MAINT_TEST_FAULT=1 etc.
firmware/virtual/qemu_maint_poweron.sh firmware/virtual/qemu_maint/build-factory 8 14 OUT.txt            # power-on counter: eight launches on one flash file
firmware/virtual/qemu_maint_run.sh firmware/virtual/qemu_maint/build-factory firmware/virtual/qemu_maint/build-f1/mfd_qemu_maint.bin 60 OUT.txt
```

Board state at the end (2026-12-06, after the 4 MiB table, its tests and the limit tests): the final clean `live` of commit `b15448a7c3fa` (app SHA-256 `1d8ca97e878f1724d82857b7c13abdab595c3f59b0d4ce4430db03a79dc920be`, read back from flash and matching) in the `factory` slot (`0x10000`), blank `otadata`, `ota_0` (scanner) and the first sectors of `ota_1` and `ota_2` erased, the new 4 MiB table, `nvs` untouched, the stored access point password cleared, the Wi-Fi profile removed. To go back to the baseline, build main `043699f` and flash its app at `0x10000`; the new bootloader and table are compatible with it, but its `live` has no maintenance mode.

## Wi-Fi join QR code (2026-12-09)

The maintenance screen shows a QR code beside the text, so the random access point password does not have to be typed off the screen.

- **What it encodes.** `WIFI:T:WPA;S:<ssid>;P:<password>;;`, the form Android and iOS cameras read. `mfd_wifi_qr_payload()` in `maintenance.h` builds it and escapes the characters the form reserves (`\ ; , : "`); the generated password alphabet has none, a password set with `maint pass` may. It returns 0 and an empty buffer when an argument is missing or the text does not fit.
- **Screen.** `maint_screen.c` reads the server's status text once a second (as before), draws the code in a white 200 px square on the amber ground, and rebuilds it only when the password changes. The code is hidden until the server has made its password. LVGL's QR widget is enabled in `sdkconfig.maintenance.defaults` (`CONFIG_LV_USE_QRCODE=y`) and is created in a maintenance boot only.
- **Host tests** (`firmware/test/maintenance_test.cpp`, new `wifi_qr_payload`): the plain form, escaping of all five reserved characters, a 63-character password in the 160-byte buffer the screen uses, every buffer size shorter than the text, and missing arguments. `maintenance tests passed` (MSVC, `/W4 /WX`, 2026-12-09).
- **Build.** `firmware/build.sh live` links; the image is 2,889,360 B, 0x3e970 B (8 %) below the 3 MiB factory slot.
- **Board (2026-12-09).** The image was flashed to the factory and first update slots; `maint` entered maintenance, the page answered at 192.168.4.1 and the status reported the stored password in use. Not yet checked: that the code scans and joins from a phone, and how the code looks on the panel. Those need the owner's eyes and phone.

## Crash dump downloads (2027-01-01)

Development board, `live` built from `4fb9733` plus this change (2,628,448 B, SHA-256 `c1437ed1…`) in `ota_2`, PC on `MFD-MAINT`. The card held 43 crash dumps (86 files).

| Check | Result |
|---|---|
| `GET /crashes` | 86 files in 0.08 s |
| `GET /crashes.tar` | 1,782,272 B, as announced, in 2.1 s; names and sizes match the list |
| Every dump's own length field against its file size | 43 of 43 match |
| Dumps also copied earlier over USB | 33 of 33 identical |
| `GET /crash/CD00441.BIN`, its `.TXT`, and a byte range | same bytes as in the tar |
| A log name under `/crash/`, a dump name under `/log/`, a path with `..` | refused (400); a missing dump 404 |
| `GET /logs` and one log | still work; no crash dump in the log list |
| The page at 375 px width | count, tar link and list shown, nothing wider than the screen |

Not tested: a phone's browser; a card with no crash dumps; that "Clear all logs" keeps the dumps (from the code and the host test of the name rule).
