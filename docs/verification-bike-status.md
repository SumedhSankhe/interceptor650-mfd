# Bike status on the gen3 face: verification record

**2026-12-10 · `live` image · read-only standard OBD polling only · nothing tested on the motorcycle or on the board**

The warning light (MIL) and stored-code count (`0101`), the fuel system loop (`0103`) and the trouble codes (Modes `03`, `07`, `0A`) are now drawn on the gen3 face, not only written to the SD log. Mode `04` (clear), Mode `02` and VIN stay forbidden; no new command was added to the allowlist. Owner: the earlier feature freeze does not apply to this work.

## Design

**Poll schedule** (`firmware/include/mfd/obd_acquisition.hpp`).

- `0101` moves from the 60 s info tier to a new status tier, every 5 s on a fixed phase (`poll_status_ms`), stale after 15 s (3 × 5 s). In the fast profile it is a key item, served before the non-key medium items.
- Trouble codes: once per link, every 60 s (unchanged) and **at once when a valid `0101` changes its first byte** (light bit or stored-code count) from the previous valid `0101` on the same link. Triggered reads are served before everything except the priority group. The first `0101` of a link only records the byte. The 60 s repeat stays because pending codes (`07`) are not counted by `0101` and a list older than 180 s is not trusted. In the fast profile the 60 s code reads also rank with the key items (0.05 requests a second).
- `0103` is unchanged (medium tier, key item in the fast profile: 1 s).
- `0112` and `0121` are unchanged (info tier, logged only).

**Display** (`firmware/include/mfd/bike_status.hpp`, `firmware/waveshare/main/gen3_face.cpp`). PROPOSED placement:

| Mode | Warning lamp | Other |
|---|---|---|
| Telemetry | Status row under the tiles, centred (the ECU chip's slot; with engine data lost the chip keeps it). Icon and stored-code count. | Tuning page: the fuel system loop beside the lamp. A fourth page, Codes, joins the rotation only while codes are present and trusted. |
| Speed and RPM | Left of the averaged voltage, with the count. | — |
| Navigation | Under the bottom line, centred, with the count. | — |
| Hybrid | On the rule above oil and battery, icon only; the rule parts around it. | — |

- **Lamp states.** On: engine icon in the alert colour, then the count (none when the count is 0). Off: nothing drawn. Unknown (not read on this link, stale, failed poll, unsupported, or no engine data): the icon in the secondary colour with a dash. A stale value is never shown as on or off.
- **Loop.** Single-bit J1979 values have their own text; the two fault values use the alert colour. Three values the bike sends have their own text as **inferences** from the 2026-12-12 ride (2026-12-12, [night-ride build](verification-night-ride-build-2026-12-12.md#3-fuel-system-0103-wording), wording proposed, the owner's call): `44` `LOOP DECEL`, `21` `LOOP START`, `65` `LOOP STOPPED`. Any other value shows `LOOP ?` and the raw byte (`20` shows `LOOP ? 20`). Not read or stale: `LOOP —`.
- **Codes.** Shown only while the summary is Present and the ECU data is trusted. Up to three, each with its service (STORED, PENDING, PERMANENT), then `+N MORE`. "No codes" (all three services read and empty) shows nothing, like not read; the log line tells them apart.
- **Labels.** Every new word is in `firmware/include/mfd/gen3_text.hpp` (`loop_*`, `codes_*`). All are placeholders.
- **Gestures.** None added. The Codes page reaches the rider through the rotation, so no swipe is needed.

## The `0103` value `21`

Measured: the bike sent `41 03 21 00` at the start of the 2026-12-10 ride.

Documented: the J1979 PID 03 tables (Wikipedia "OBD-II PIDs", and the summary that RealDash forum users quote) define only 0 (motor off), 1, 2, 4, 8 and 16. Wikipedia's table lists no other value.

What other software does: python-OBD's `fuel_status` decoder accepts a byte only when exactly one bit is set. For `0x21` it logs "Invalid response for fuel status (multiple/no bits set)" at debug level and returns no status.

Not found: any public source that defines bit `0x20` or a combination of bits. `21` is therefore shown as undefined with its raw byte. It is not mapped to "open loop, cold" (bit `01`). Possible readings (a manufacturer extension, or two states reported together) are not established.

## Request budget

Host model, `firmware/test/obd_acquisition_test.cpp` `measure_fast`, fast profile, 120 s window. Rates in Hz, before → after. Parentheses give the share of samples not valid, before → after.

| PID | 59–70 ms | 59–120 ms | 60–250 ms | 100 ms | 150 ms |
|---|---|---|---|---|---|
| 010C 015C 010F ATRV | 1.00 → 1.00 | 1.00 → 1.00 | 1.00 → 1.00 | 1.00 → 1.00 | 1.00 → 1.00 |
| 010B | 1.00 → 1.00 | 1.00 → 1.00 | 0.31 → 0.26 (19→27 %) | 1.00 → 1.00 | 0.33 → 0.30 (2→12 %) |
| 0111 | 1.00 → 1.00 | 1.00 → 1.00 | 0.30 → 0.26 (20→26 %) | 1.00 → 1.00 | 0.33 → 0.30 (2→11 %) |
| 0103 | 1.00 → 1.00 | 1.00 → 1.00 | 0.30 → 0.25 (18→26 %) | 1.00 → 1.00 | 0.33 → 0.30 (2→11 %) |
| 0104 010E 010D 0106 0108 | 1.00 → 1.00 | 0.66 → 0.63 | 0.26 → 0.25 (21→27 %) | 0.55 → 0.51 | 0.33 → 0.30 (2→12 %) |
| 0101 | 0.022 → 0.200 | 0.022 → 0.200 | 0 → 0.198 | 0.022 → 0.200 | 0 → 0.200 |
| 03 reads in 135 s | 3 → 3 | 3 → 3 | 0 → 3 | 3 → 3 | 0 → 3 |

- The priority group keeps 1.00 Hz in every row.
- The cost is about 0.25 requests a second: `0101` 0.2 and the codes 0.05. It comes out of the medium group.
- In the bike's measured band (median 62 ms, 90th percentile 123 ms between requests), the non-key medium items drop by 0.03 Hz and stay 0 % stale.
- In the saturated rows the medium group's stale share rises: 150 ms goes from 2 % to 11–12 %.
- On `main` before this change, `0101` and all three code reads did not run at all in 135 s in the saturated rows. They waited until they were 180 s overdue.
- `0101` maximum gap: 5.0–5.2 s at 59–120 ms, and 6.2–7.8 s when saturated.
- Default profile, everything advertised: `0101` maximum gap 6.1 s (59–120 ms) and 7.6 s (60–250 ms). Medium items are still never stale.

Trigger, host model: with `0101` changing from `00` to `82`, Modes `03`/`07`/`0A` were read +90/+180/+270 ms later in the default profile and +190/+280/+750 ms later in the fast profile. The list then held P0133 and P0171.

## Validation (2026-12-10, agent)

Run:

- **C++ host suites.** Every C++ test that `.github/workflows/host.yml` builds, plus the new `firmware/test/bike_status_test.cpp`. Built with `-std=c++17 -Wall -Wextra -Werror -pedantic` and run in `espressif/idf@sha256:bf72fe7a…cac84`. All passed, including `python3 tools/obd/test_replay.py` and `python3 simulator/test_render.py`.
- **Python suites** that `host.yml` and `embedded.yml` run, in the same container: `tools/ble`, `tools/bike`, `tools/coredump`, `tools/scanner`, `tools/obd/test_vgate_sim.py`, `tools/maint`, `tools/imu`, `tools/fonts`, `tools/wifi`, `tools/rtc`, `tools/cts`. All OK.
- **`firmware/test_*.py`.** 42 tests OK on the Windows host. In the container, the five `test_archive_build` cases cannot run, because git cannot follow this worktree's Windows `.git` path.
- **Fonts.** `tools/fonts/gen3_fonts.py` with lv_font_conv 1.5.3 and the recorded LiberationSans-Bold.ttf (SHA-256 `788abee4…9173`). Unchanged sizes regenerate byte-identical (`gen3_l30.c`). `gen3_l19`, `gen3_l23` and `gen3_l56` gained glyphs. The Orbitron fonts were not regenerated.
- **Icons.** `tools/icons/gen3_icons.py` regenerates the existing icons byte-identical and adds `engine` and `engine_small`, an engine outline drawn for this project. The script now waits for Edge's screenshot file, because on Windows the launcher returned before writing it.
- **Off-board render.** `tools/render/render.sh docs/research/mfd-hmi-gen3/bike-status` compiles the real `gen3_face.cpp`, fonts and icons against the vendor LVGL 8.3.11 on the host. All ten scenes report `layout_conflicts=0`: text inside the radius-226 circle, no text overlapping. Night palette only. Scene values are SYNTHETIC, except `00446C00` and `2100`.
- **Build.** `firmware/build.sh live` from commit `d1ebcd4f5e45`, manifest `source.dirty=false`, version `v0.1.1-13-gd1ebcd4f5e45`.
  - App 2,972,544 B, SHA-256 `774a75de…`; ELF SHA-256 `d416e483…`. Archived with `firmware/archive-build.sh live` outside the repository.
  - Against `main` at `269e61c` (`v0.1.1-12-g269e61c5aabb`, ELF `f47add50…`, clean): app +19,600 B (2,952,944 → 2,972,544; the 3 MiB factory slot keeps 173,184 B free).
  - Static internal RAM +440 B: `.dram0.data` +32 and `.dram0.bss` +408, from `xtensa-esp32s3-elf-size -A`. IRAM and PSRAM `.bss` are unchanged.
  - Runtime heap was not measured.

Not run:

- The Chromium browser tests (`simulator`, npm/playwright). They do not cover the gen3 face.
- The embedded workflow's CI build.

Not verified:

- Anything on the board or the motorcycle: how the lamp, the loop text and the Codes page look on the panel, in sun or at night.
- The day palette.
- LVGL refresh time and memory with the new objects.
- The rates and triggers on the real adapter and ECU.
- A reply that contains codes: the bike has never reported one, so the count-byte layout of Mode 03 with codes is still unconfirmed on this ECU.
- The simulator scenarios (`vgate_sim.py --stored/--pending/--permanent/--mil-on/--mil-after/--no-data/--fuel-status`) against the board.

## Proposed, not built

- **`0121` distance travelled with the light on.** A Codes-page line such as `MIL 12 km`, shown only with the light on. It is read every 60 s and stays 0 while the light is off, so it adds no requests.
- **`0112` secondary air status.** The bike advertises it; its use on a motorcycle without a secondary air pump is unclear. Keep it in the log only.
