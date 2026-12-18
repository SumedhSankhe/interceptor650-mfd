# Identifier scanner (#130): design note

Status 2026-12-05: **built, flashed to the board and switch-tested at the PC (no Vgate, no ECU traffic); not yet run on the bike.** The board was at the bike when
this was written. Everything below that says "measured" refers to host tests with a scripted fake ECU, not to the ECU.
Owner design of 2026-12-05 is followed as given (two images, automatic start, resumable, no brute-force marathon).

Scope is unchanged from #130: **read-only**. Mode 01, Mode 09 (never `0902`) and UDS service `0x22` in the default
session. See [Read-only rules](#read-only-rules-and-their-tests).

## What is known and what is not

| Kind | Statement | Source |
|---|---|---|
| Fact (bench) | Standard OBD on this ECU is CAN 11-bit 500 kbit/s, responder `7E8`; only the Mode 01 PIDs already polled are advertised. | [verification/obd/vgate-bench.md](../verification/obd/vgate-bench.md), [ecu-map-fit.md](ecu-map-fit.md) |
| Public claim, unverified | A 2019 Interceptor 650's ECU label reads Bosch Motronic ME17.9.71; the project notes list only standard PIDs and a to-do "try Bosch proprietary KWP2000 commands". | [debug/CONTEXT_2.md](https://raw.githubusercontent.com/moca-owner-dev/RoyalEnfieldObd/main/debug/CONTEXT_2.md) (read 2026-12-05) |
| Public claim, unverified | "Only a subset of PIDs are accessible", "non-standard CAN protocol"; the non-standard PIDs the author credits to owner forums are **not listed**. | [project page](https://moca-owner-dev.github.io/RoyalEnfieldObd/) (read 2026-12-05) |
| Not found | Any published list of service `0x22` identifiers (DIDs), scalings or session requirements for a Bosch ME17 on a Royal Enfield 650 twin, or for another motorcycle ME17. | Searches on 2026-12-05: Royal Enfield 650 ME17 DID, Bosch ME17.9 UDS DID list, GitHub project notes above. The nearest hits are EDIABAS job descriptions of Bosch **car** ECUs ([MED17.2 `$22` entries](https://emdzej.github.io/ediabasx-docs-sgbd/sgbd/med17_2)) that use KWP2000 common identifiers, which do not transfer to this ECU. |
| Public standard | ISO 14229-1 Annex C names the identification block `F180`-`F19F` (software and hardware numbers, supplier, VIN `F190`, ECU serial `F18C`, dates). | ISO 14229-1 (not reproduced here) |

So no identifier list is invented or copied. The scan order below is a heuristic, labelled as such.

## Flash layout and the two images

`firmware/waveshare/partitions.csv` (shared with the OTA plan of #116):

| Name | Type | Offset | Size | Holds |
|---|---|---|---|---|
| `nvs` | data/nvs | `0x9000` | `0x6000` | unchanged: phone bond, static identity address, **scanner progress** (`scan/progress`, 24 bytes) |
| `phy_init` | data/phy | `0xf000` | `0x1000` | unchanged |
| `factory` | app | `0x10000` | 3 MB | `live` (unchanged address: an app-only flash of `live` still works) |
| `otadata` | data/ota | `0x310000` | `0x2000` | which slot boots; blank = `factory` |
| `ota_0` | app | `0x320000` | 3 MB | the **scanner** image |
| `ota_1` | app | `0x800000` | 4 MiB | #116 update slot A (4 MiB since the owner's decision of 2026-12-06; was 3 MB). Unused here. |
| `ota_2` | app | `0xC00000` | 4 MiB | #116 update slot B, ends at `0x1000000` (the end of the flash). Unused here. |

`0x620000`-`0x7FFFFF` stays free; the startup-fault test image reads a raw flash word at `0x700000`. Sizes today:
`live` 2,335,264 bytes and `scanner` 2,324,448 bytes, each in a 3,145,728-byte slot (build record below).

Only the partition table and bootloader sectors change; `nvs` is neither moved nor resized nor written by the flash
commands below, so the bond survives (to be verified by reading it back, see [First flash](#first-flash-owner-approval-needed)).

### Switching

- `live` image, USB console command `scanner`: checks that `ota_0` holds a valid app image, calls
  `esp_ota_set_boot_partition(ota_0)` and restarts. (`boot_switch.c`, the only change `live` gets, plus its CMake line
  and the command hook in `cts_bench.c`.)
- Scanner image, command `live`: sets the boot partition to `factory` (ESP-IDF erases `otadata`, which boots factory) and restarts.
- Default boot is whichever slot `otadata` names. After a full flash `otadata` is blank, so the board boots `live`; type
  `scanner` once and every later power-up starts the scanner, as the owner wants during the test phase. Type `live` to return.
- Both commands refuse (and say why) if the other slot has no valid image (old partition table or not flashed). Neither
  touches `nvs`.

The scanner image is variant `scanner` (local only, not in `all` or CI): the `live` sources plus `-DMFD_SCANNER=ON`, which
swaps `obd_bench.cpp` (the acquisition) for `scanner.cpp`. It keeps the face, the touch, the startup animation and the
Tripper pod link, so the RE app still pairs and sets the real-time clock. It does **not** keep live telemetry: the Vgate
takes one request at a time, so the scanner owns the link and the face shows the ECU as missing. (Keeping both would mean
interleaving scan and dashboard polling on one link; not attempted.)

## Session flow

```
power-up (ignition on) -> scanner boots -> waits up to 20 s for the card -> loads NVS progress and SD answer list
 -> link to the Vgate (scan, connect) -> Setup: ATE0 ATL0 ATS1 ATH1 ATRV 0100
 -> Mode 03 (stored codes)                                 -> record "C ... window=start"
 -> Probe: first 16 identifiers (F180..), verdict
      service 0x22 denied by all that answered (7F 22 11 / 7F 22 7F) -> STOPPED: flag saved, no escalation
 -> Sweep: tier A, then tier B (tier C only after "scan full on"); checkpoint every 32 identifiers
 -> sweep complete: checkpoint, Mode 03 again               -> record "C ... window=end"
 -> Poll: only identifiers that answered, one pass about every second, plus 0111 and 010C for cross-checks, ATRV every 5 s
```

### Scan order

Positions 0..65535 form one list of disjoint ranges (`plan` in `uds_scan.hpp`; a test proves it covers every identifier once):

| Tier | Ranges | Count | Basis |
|---|---|---|---|
| A | `F180`-`F19F`, then `F100`-`F17F`, `F1A0`-`F1FF` | 256 | ISO 14229-1 identification block and neighbours (public standard) |
| B | `0000`-`03FF`, `1000`-`13FF`, `2000`-`23FF` | 3072 | **heuristic**: low blocks manufacturers commonly use; no public source for this ECU |
| X | other read-only services (added 2026-12-05 after tiers A and B were refused everywhere): service 0x21 read by local identifier `00`-`FF`, Mode 06 test ids `00`-`FF`, Mode 09 items `02` (VIN) and `0A` (ECU name) | 514 | KWP2000/OBD standards; nothing says this ECU answers them |
| C | everything else of service 0x22 (`0400`-`0FFF`, `1400`-`1FFF`, `2400`-`EFFF`, `F000`-`F0FF`, `F200`-`FFFF`) | 62,208 | only after the owner types `scan full on` |

Default scope is tiers A, B and X: 3,842 positions, scanned in that order. Tier X sits between B and C so the positions of A
and B keep their meaning: a progress marker saved at 3,328 (end of B) resumes into the first 0x21 request.

**Identifying data (owner decision 2026-12-05).** Earlier the scanner never requested `F18B` (manufacturing date), `F18C`
(ECU serial), `F190` (VIN), `F198`, `F199`, `F19D` or Mode 09 `0902`. The owner decided there is no practical downside for
their own bike, so the scanner may request them (`0902` and `090A` are in tier X, the 0x22 ones are in tier A). What does
not change: the values go only to the private card and PC logs (`~/mfd-private`), never to git, the PR, the design note or
a chat reply (AGENTS.md: no VINs or personal identifiers in this public repository). `live` and `obd.hpp` still never
request `0902`.

### Rate

Not fixed. `RateTuner` starts at an idle gap of 100 ms between a reply and the next request and steps down through 50, 25,
10 and 0 ms after 40 clean replies in a row. A clean reply is a positive response, a negative response or NO DATA. A
timeout, bus error (`CAN ERROR`, `BUFFER FULL`, `?`), bad frames or an overflowing reply steps one level back and caps the
session at that level, so the pace settles at the fastest level that ran clean. The round trip (about 40 ms on the bench
adapter) bounds the rate even at gap 0, so the ceiling is roughly 25 requests per second. The level is saved with each
checkpoint and logged (`R` records: gap, level, cap, replies). Whether the ECU is slower than the adapter is exactly what
the first run will show. NO DATA replies take the adapter's own timeout (not changed: `ATST` is not sent), so a silent
ECU makes tier B much slower than the clean-answer figure; the first run measures that too.

Eight NO DATA replies in a row trigger a `0100` liveness check. If the ECU answers it, silence was the ECU's answer to
unknown identifiers and the scan goes on; if not, the last eight positions are taken back (they may only have been the
ECU going quiet) and the session waits.

## Resume and logging

**NVS** `scan/progress`, 24 bytes: magic `SCN`+version, next position, answered count, session count, rate level, flags
(`Unsupported`, `SweepDone`, `Full`, `ProbeDone`), CRC-32 over the first 20 bytes. A record that fails its CRC is ignored
(the scan starts over). It is written **only after** the log and answer files were flushed and `fsync`ed to the card, so
the marker never gets ahead of the records. A checkpoint happens every 32 identifiers, at sweep end, when the session
starts waiting, and when `0x22` is found unavailable.

**Power-up** resumes at `saved position - 32` (re-scanning the last chunk), skips the probe if it was done, and goes
straight to polling if the sweep is complete.

**Card** (private; never commit or paste raw files): `/sdcard/SCAN/ANS.TXT` (cumulative answered list, appended) and one
`/sdcard/SCAN/SCnnnnn.LOG` per session. A partial last line is harmless: ANS.TXT gets a leading newline before the next
append so lines cannot merge, and every reader discards lines without a newline or with a bad checksum.

**Record format**, one text line per record:

```
KIND,SEQ,MONO_MS,UNIX_MS,BODY*CRC32
```

`KIND` one letter, `SEQ` per-session counter, `MONO_MS` board milliseconds, `UNIX_MS` real time in ms (0 while the clock is
unset; set by the RE app through the pod link, read from the board's RTC every 30 s and extrapolated), `CRC32` eight
upper-case hex digits (zlib polynomial) over every byte before the `*`. Test vector: `Q,12,3456,1764900000123,F187,P,3,AABBCC*3373A1AF`
(checked by both the C++ and the Python tests).

| Kind | Body |
|---|---|
| `H` | header: `scanner=1 elf=... clock=trusted|unverified|unset resumed=0|1 ordinal=... sessions=... flags=... gap_level=...` |
| `Q` | scan result: `DID,R,len-or-nrc,hex` where `R` is `P` positive (length, data), `N` negative (NRC), `D` no data, `E` error, `M` malformed, `U` unexpected, `O` overflow, `T` timeout |
| `K` | the same body for a polled identifier |
| `M` | polled Mode 01 reference: `PID,R,hex` (`0111` throttle, `010C` RPM) |
| `A` | (ANS.TXT and log) an identifier that answered: `DID,length,hex` |
| `C` | stored codes: `mode=03 ... status=... codes=... window=start|end` |
| `V` | `volts=12.4` (ATRV) |
| `S` | state notes: link up/down, probe verdict, waiting, ping results, write failures |
| `R` | checkpoint and rate: `ordinal answered gap_ms level cap replies` |

Console copy: every record is also printed as `SCAN <line>` (so the USB capture and the console log on the card carry it).

### Ignition off, power cut, adapter trouble

| Situation | Behaviour |
|---|---|
| ECU stops answering (liveness `0100` fails) | positions since the last proof of life are taken back; checkpoint; log flushed and **closed**; state Waiting: only `0100` and `ATRV` every 2 s |
| `ATRV` below 9.0 V (a guess, not measured on the bike) | same as above |
| ECU answers again | log reopened (new file), stored codes read again, scan resumes at the exact position |
| Adapter silent (no prompt in 3 s, three times) | checkpoint, log closed, link dropped; on reconnect Setup runs again and the scan resumes |
| Link lost | same, without the drop |
| Power simply disappears | at most the last second of records is unsynced; the marker is older than the synced records, and the next power-up re-scans 32 positions; partial last lines fail their checksum and are discarded |
| No card | progress still resumes from NVS; the answer list and the log are not kept (the console copy still prints) |

The Mode 03 read at the **end** of a session happens when the sweep completes or when the ECU comes back; if the ignition
is switched off first there is no read, because the ECU no longer answers. Read stored codes by hand at the end of a session.

## Scenario marking without touch

The board never takes marks. Note the time of each step on the phone ("14:03:09 S2 side stand up"), then:

```powershell
python tools/scanner/align.py --notes notes.txt --tz=-08:00 SC00001.LOG SC00002.LOG
```

It verifies every record's checksum, reads the positive `K` (and `Q`) values, and for each identifier compares the last
value in the 5 s before a step with the first in the 5 s after. It prints the identifiers that changed at a step
boundary, ranked by how quiet they are inside steps (a counter or sensor noise changes everywhere; a switch changes at the
steps), and lists the constant ones. `--clock-offset-s` corrects a phone-versus-board skew. It flags candidates only: it
decodes nothing and claims nothing about meaning.

## Read-only rules and their tests

`uds::make_wire()` is the only thing that builds adapter bytes. It accepts `ATE0 ATL0 ATS1 ATH1 ATDPN ATRV ATSH7E0 ATSH7DF`,
`01xx`, `03`, `07`, `0A`, `06xx`, `0900`, `0902`, `0904`, `0906`, `090A`, `21xx` and `22xxxx`. Everything else is refused. `firmware/test/uds_scan_test.cpp` proves it: an explicit list of refused commands (`10`, `27`, `2E`, `2F`, `31`,
`14`, `11`, `28`, `85`, `34`-`37`, Mode 04, `0901`/`0903`/`0905`, `ATZ`, `ATSP`, `ATWS`, `ATCV`, `ATPP` and variants), every service byte
with ten argument shapes, the plan (every position maps to an allowed request), and a run of every session scenario in which each written command
is re-checked against the allowlist. The same refusals are tested in `tools/obd/test_vgate_sim.py` for the simulator. The
existing `obd.hpp` allowlist is untouched (the scanner has its own), so there is no overlap with the Mode 09 work of #127/#128.

If `0x22` is not served in the default session (every answer is `7F 22 11` or `7F 22 7F`), the scanner records that,
saves the flag and **stops**. It never sends `0x10`, `0x27` or anything else to change that.

## Simulator

`python tools/obd/vgate_sim.py --uds-test-data` also answers `0x22` from **synthetic** data: four invented identifiers
(`F187`, `F1A0` long enough for a multi-frame reply, `0102` a switch, `1005` a counter), NRC `31` for the rest, silence when
the ECU is "asleep", `?` for the identifying identifiers and every forbidden service. None of it comes from a motorcycle.
The same flag also answers the tier-X requests with synthetic data (`215A`, Mode 06 id `00`, a made-up 17-character "VIN" for `0902`, an ECU name for `090A`). Without the flag nothing changes.

## First flash (owner approval needed)

Done on 2026-12-05 with the owner's approval (record below). The steps, for repeating it:

1. Read the whole flash back and keep the file privately: `esptool --port COM3 read_flash 0 0x1000000 flash-backup.bin`.
2. `firmware/build.sh live scanner`, then from `firmware/waveshare/builds/live`: `esptool --port COM3 write_flash @flash_args`
   (bootloader, partition table, initial otadata, `live` at `0x10000`), and `esptool --port COM3 write_flash 0x320000 ../scanner/interceptor650_mfd.bin`.
3. Read `0x9000`-`0xF000` back and compare it with the backup (the bond), then boot, pair or reconnect the phone, and type
   `scanner` to make the scanner the default.
4. First bike session: ignition on, engine off, Vgate in the OBD port, SD card in. Watch `SCAN` lines for the probe verdict and the first rate level.

This changes the app offsets only for new slots; `live` stays at `0x10000`.

## Validation record (offline, 2026-12-05)

- `g++ -std=c++17 -Wall -Wextra -Werror -pedantic` host test `firmware/test/uds_scan_test.cpp` in `espressif/idf:v5.5.6`:
  294,592 checks passed (allowlist, reply parser, plan, records, progress, tuner, scripted ECU sessions).
- `python -m unittest discover -s tools/scanner` (9 tests) and `-s tools/obd -p test_vgate_sim.py` (29 tests): OK.
- `firmware/build.sh scanner live`: both build; `scanner` app 0x2377e0 bytes (about 26 % of its slot free).
- Not done: any ECU traffic; the actual rate, probe verdict and identifier list are unknown. Board checks are in the next section.

## Board record (2026-12-05, COM3, no Vgate, no ECU traffic)

- Flash read back first (16 MiB, kept privately). Written: bootloader, partition table, initial otadata, `live` at `0x10000`, scanner at `0x320000`; esptool verified every hash.
- `nvs` was **not byte-identical** to the backup, but the backup was taken before the board rebooted into the old image, which rotated an NVS page (`phy:cal_data`). The `nvs_tool.py` key listing of both copies differs only in that page rotation, so the stored keys (bond, identity) are unchanged. A same-session backup taken right before the write would have been byte-comparable; it was not.
- `live` (v0.1.0-7-gbf9a7ffb2c50, includes #128) boots from the new table: `Defaulting to factory image`, `SD mount=ok`, no errors.
- `scanner` command: `ota_0` valid, `set=ESP_OK`, restart, `Loaded app from partition at offset 0x320000`; scanner starts (`SCAN start resumed=0`), card mounted, log file opened, scanning for the adapter (none present). `live` switches back, `scanner` forward again; the board was left on the scanner (the owner's test-phase default).

## Phone and Vgate links (#126), and what the scanner does

The scanner image shares `live`'s BLE stack and Vgate link layer (same NimBLE host, `vgate_bench.c`), so it has the same
two-link behaviour that #126 reproduced on the real Vgate on 2026-12-05 ([verification/radio/parallel-links.md](../verification/radio/parallel-links.md)):

- **Vgate first, then the phone: fine.** The scanner keeps scanning; the phone can connect and disconnect without
  affecting the link.
- **Phone first: the Vgate connect fails** (`rc=519`, about once a second, 27 times in #126) until the phone disconnects.
  The scanner keeps retrying (`vgate_link_poll` scans whenever no link is ready), so it recovers about 0.3 s after the
  phone drops, but while the phone stays connected it never reaches the ECU: `SCAN status` stays `phase=idle`,
  `replies=0`, and the log holds only the `H` record. Not changed here (no fix for #126 in this PR).
- The board advertises to the phone from about 0.9 s, and a phone that reconnects at once can beat the Vgate scan. So
  keep the phone's Bluetooth off (or the RE app closed) until the Vgate link is logged.

**Clock before the first record.** The board's clock is read from the RTC every 30 s and extrapolated; the RE app sets it
once it connects. Records before that carry `unix_ms=0`. `tools/scanner/align.py` stamps them afterwards from the
boot-relative offset (`unix_ms - mono_ms`, median per boot) of the later records, and says how many it stamped, so the
RE app can connect after the Vgate link and the first records. If the clock is never set during a boot, those records
cannot be aligned. (If the RTC still holds an earlier time, records are stamped with that time until the app corrects it; the
`H` record's `clock=` says `unverified` then, and the correction shows as a step in `unix_ms` between records.)

## Status screen (the owner has no console at the bike)

The scanner image draws a full-screen status page on LVGL's top layer, over the face (`scanner_screen_init`, updated every
0.5 s from a snapshot the scan task publishes; it never touches the link). Banner and meaning:

| Banner | Meaning | Owner action |
|---|---|---|
| `WAIT: VGATE` (amber) | no Vgate link yet | phone Bluetooth stays off |
| `LINKING` / `READING CODES` | link up, setup or Mode 03 | wait |
| `SCANNING nn%` (blue) + progress bar | probe and sweep: the bar is position out of the sweep size (3,328 for tiers A and B); "about N min left" is the remaining positions over the smoothed measured rate (an estimate that moves as the rate settles or the ECU is slow on some ranges) | wait; not ready yet |
| `POLLING` + `START SCENARIOS` (green) | sweep done, answered identifiers polled once a second | connect the phone (clock), run the scenarios |
| `ECU SILENT` (amber) | ECU not answering (ignition off?); position saved | switch ignition on, or stop |
| `NO 0x22` (red) | service 0x22 not answered in the default session; stopped, nothing more sent | tell the session |

Below the banner: Vgate linked or not, position out of the sweep size, identifiers found, gap and reply count, clock
(`set`, `unverified`, `not set`), log (`on` or `NO CARD`), and the last `ATRV` battery voltage. The screen was built and the
image boots, but **its rendering has not been looked at yet** (the session could not see the display).

**Battery.** Ignition on with the engine off runs the ECU, the board and the Vgate from the battery; the draw is not
measured. The scanner's own cutoff (9 V) is far too low to protect a battery, so watch the battery line: when it falls
toward the engine-off resting value, stop (ignition off; the scan resumes next time) or start the engine, which S5 and S6
need anyway. Sessions are meant to be short.

## Bike checklist (stationary tests only)

1. Vgate in the OBD port, microSD card in the board, **phone Bluetooth off or the RE app closed**. **Ignition on, engine off, bike on its stand**, then power the board. It boots into the scanner by itself.
2. **Wait for the Vgate link before the phone connects** (the screen leaves `WAIT: VGATE`) (#126: with the phone linked first the Vgate connect fails, see below). With a laptop on the USB console, watch for `VGATE link state=ready` and then `SCAN ... link up` and `ping 0100 alive=1`; without one, give it 30 s (the Vgate linked in 2.3 s in the Vgate-first boots of #126). Only then turn the phone's Bluetooth on or open the RE app so it sets the clock. Records written before the clock is set are stamped afterwards by `align.py`.
3. When the sweep is done (console `SCAN status ... phase=poll`), run the scenarios in order and note the clock time of each on the phone: **S1** baseline 60 s, nothing touched; **S2** side stand up/down 5 times; **S3** engine off, gears neutral/1/2/..., 10 s each; **S4** engine off, throttle 0, full, 0 slowly, 3 times; **S5** start, idle cold to warm; **S6** warm idle, blip throttle 3 times; **S7** clutch and brake levers in and out, engine off; **S8** (separate session) fuel level before and after a refuel; **S9** ignition on engine off, then idle (battery).
4. Ignition off ends a session; the scanner saves its place and the next ignition-on resumes. Read stored codes by hand at the end.
5. Afterwards: `python tools/scanner/align.py --notes notes.txt --tz=-08:00 SC*.LOG` with the files from `/sdcard/SCAN/`. Keep the files private.
6. `scan status` shows progress; `scan full on` widens the sweep; `live` returns to the normal image; if the first probe says `service 0x22 not available`, that is the answer: it stops.

## First bike session (2026-12-05, console log LOG00251, private)

Measured, engine **off**, ignition on, Vgate first then phone (28 s):
- Vgate link ready 2.4 s after boot, `0100` alive, stored codes (Mode 03): none. Probe: `proved=1 denied=0`.
- **All 3,322 requests of tiers A and B (`F100`-`F1FF`, `0000`-`03FF`, `1000`-`13FF`, `2000`-`23FF`) were answered `7F 22 22` (conditionsNotCorrect).** No identifier answered positively. Service 0x22 is implemented in the default session (NRC `22`, not `11`/`7F`) but refuses everything under those conditions. Whether the engine running, a different voltage or a session (not tried: read-only rules) changes that is **unknown**.
- Rate: 3,322 requests in 243 s (13.7/s, about 73 ms per request, adapter round trip included); the tuner reached gap 0 with no unclean reply.
- Battery (`ATRV`) 10.7 V during the sweep with the engine off (low: charge it before more tests; the ECU may refuse diagnostics at low voltage, not established), 13.0-13.3 V with the engine running.
- The sweep finished, so polling started with an empty list and the screen said `POLLING / START SCENARIOS`; the scenarios that followed were polled against nothing. Fixed: the screen now says `NOTHING FOUND`.
- The board's RTC stayed unset (`oscillator-stopped`): the RE app sends only the time of day (`50` frame) and nothing writes the RTC from it, so every record has `unix_ms=0`. The assumption "the board logs real time set by the RE app" was wrong for this path. `align.py` now takes `--poll-time HH:MM:SS` (phone time the screen showed POLLING) or `--boot-time`.
- `sd get` could not open files while the scanner ran (the SD mount allowed 3 open files, all in use); the scanner build now allows 6. Workaround used: switch to `live` first.

## Second bike session: engine running (2026-12-05, console log LOG00257, private)

Rescan from position 0 with the engine **on** (`ATRV` 13.2 V at the start, RPM up to about 1,324 during the sweep): **again all 3,322 requests of tiers A and B answered `7F 22 22`**, none positive, in 238 s. So the refusal is the same with the engine off at 10.7 V and with the engine running at 13.2 V. Together the two sweeps say service 0x22 is implemented but refuses every identifier in the default session whatever the engine or battery state, so this route stays closed under the read-only, default-session rules. Not tried (outside the rules): the extended session, security access. Not scanned: tier C (about 62,000 identifiers), and other read-only services (0x19, 0x21, 0x1A) that the scanner does not send.

## Tier X (0x21, Mode 06, identification) added 2026-12-05

Built after the two refused sweeps, with the owner's agreement to try 0x21 and to capture identifying data privately:
the plan gains 514 positions after tier B (`uds_scan.hpp`, `Tier::X`), the allowlist gains `21xx`, `06xx`, `0902` and `090A`,
and records name their item as `F187` (0x22), `21:5A`, `06:01` or `09:02`. A board whose last sweep ended at 3,328 (SweepDone)
resumes into the new tier by itself: the saved flag is cleared because the sweep is now wider.

### Tier X result (2026-12-05, console log LOG00260, private)

The plan ran to the end (position 3,842 of 3,842). 7 of the 514 new positions answered:

| Item | Reply | Reading |
| --- | --- | --- |
| `21:00`..`21:FF` | all refused | 0x21 is refused in the default session, like 0x22 |
| `06:00`, `06:20`, `06:40` | 4 bytes each | supported-test-id bitmaps: the ECU lists test ids `01`, `20`, `40` and `41` only |
| `06:01` | 17 bytes | two result records, each TID `00`, unit-and-scaling id `0x14`, value, minimum and maximum all 0x0000 |
| `06:41` | 8 bytes | one result record of the same shape, all zeros |
| `09:0A` | 21 bytes | ECU name `ECM-EngineControl` (the generic J1979 form; no model or software information) |
| `09:02` | 18 bytes | a 17-character VIN with a valid check digit (value kept in the private log, not here) |

Reading (hypotheses, not verified): the all-zero records look like unpopulated test slots, and TID `00` is not a standard test id. Test ids `01` and `41` are probably the first oxygen-sensor monitor and its heater monitor, from memory of SAE J1979-DA, which is paywalled; no readable source defines `41` or unit id `0x14`. A fetch of LOG00259 failed its CRC check and was not read; LOG00260 holds the whole tier-X answer set.

### Public-source search (2026-12-05)

Three web-research agents found no public document of this ECU's identifiers, sessions or security access.
The only open project, RoyalEnfieldObd, reads standard Mode 01 PIDs (`0C`, `0D`, `0B`, `0F`, `11`, `04`, `5C`) and calls the protocol non-standard.
General UDS sources say `0x22` access is set per identifier and that NRC `0x22` means a prerequisite is unmet (an unknown identifier gives `0x31`, a security lock `0x33`), which fits a session requirement; no source confirms that for this bike.

### Decision (owner, 2026-12-05)

The extended session (`0x10`) and security access are not worth trying; read-only access has gone as far as it can on this ECU.
Tier C (65,536 identifiers, `full on`) stays off. The scanner build stays in the repository as a tool; the board returns to `live`.

## Open items

- Functional (`7DF`) addressing is used; if it gets no `0x22` answer the first run may need physical `7E0` (`ATSH7E0` is on the allowlist; the session does not send it yet).
- Replies longer than about 60 data bytes overflow the 256-byte adapter reply buffer and are recorded as `O`.
- `ota_1` and the `otadata` slot logic are shared with #116; its update flow will need to choose between `ota_0` (scanner) and `ota_1`.
