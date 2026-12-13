# Night-ride build: distance units, roundabout icon, `0103` wording (2026-12-12)

Owner decisions from the 2026-12-12 voice talk-through after the night ride (69.6 min, `live-alerts` from `061725c`, one boot, no reset; evidence in [verification-ride-2026-12-12.md](verification-ride-2026-12-12.md), open PR #195, not yet on `main`). One branch, `claude/night-ride-build-8c726a`, one pull request against `main`; not merged, not flashed. The project is in the hardware-validation freeze; the owner authorised this list. The link-speed part has its own record: [verification-link-speed.md](verification-link-speed.md).

Renders: `docs/research/mfd-hmi-gen3/night-ride-2026-12-12/` (made with `tools/render/render.sh`; a mock-up, not a photograph of the panel; the rider state is synthetic).

**Owner approvals (2026-12-12, after the renders):** the `0103` wording (`LOOP DECEL`, `LOOP START`, `LOOP STOPPED`) and the roundabout fallback (arrow up-left, up-right clockwise, for exit 4 and up and for no exit number).

## 1. Distances follow the RE app

**Measured on the ride** (LOG00074): the app sends unit 3 (tenths of a mile) down to 0.1 mi, then unit 4 (feet) from 492 ft (150 m) in steps of about 33 ft (10 m) to 0. `0xFFE0` is "no distance" (already handled). The board converted both to metres and `display_distance` redrew anything under 5,280 ft in feet, so 0.4 mi showed as `2110 ft` and 0.5 mi on the bottom line as `2640 ft`.

**Change.** `mfd::pod::Extras` now carries the main distance and the remaining distance as the app sent them (`AppDistance`: raw count and `AppUnit`). `pod::app_distance_text()` formats them in that unit: tenths of a mile as `0.4 mi` (`12.4 mi`, whole miles from 100), feet rounded to 10 ft (`492` to `490 ft`, `459` to `460 ft`, exact below 10 ft), metres as `950 m`, tenths of a km as `1.2 km`. `nav_distance` (the big number) and `bottom_line` (the route distance) in `gen3_face.cpp` use it while the extras are fresh (5 s, as before); an unknown unit or stale extras keep the board's earlier formatting (`display_distance` of the metres). Nothing else in the face changed.

| Frame | Before | After |
|---|---|---|
| exit 2, 262 ft, remaining `00 05 03` | `260 ft`, bottom `2640 ft` | `260 ft`, bottom `0.5 mi` |
| exit 1, 196 ft, remaining `00 04 03` | `200 ft`, bottom `2110 ft` | `200 ft`, bottom `0.4 mi` |
| exit 2, 295 ft, remaining `00 2A 03` | `300 ft`, bottom `4.2 mi` | `300 ft`, bottom `4.2 mi` |

Tests: `check_app_units` in `firmware/test/pod_navigation_test.cpp` (the three ride frames, the measured foot steps, every unit, an unknown unit, no drift against `community_units`).

## 2. Roundabout icon and Hybrid layout

**New icon (owner's "option B", short exit arrows).** Drawn by `roundabout_icon()` in `gen3_face.cpp` from LVGL arcs and rounded lines instead of a scaled 120 px mask, so it is sharp at every size used (140 to 176 px in the main slots, 34 to 52 px as a "then" hint). A dim ring with dim stubs at the compass exits, a lit entry stem from the bottom (shortened by 20 % on the owner's review: 66.9 to 53.5 px at 176 px, 54.3 to 43.5 px at 143 px; the ring, arrows and box are unchanged, so the ink now ends about 0.076 of the box height above its bottom edge), a lit arc round the ring in the direction of traffic, and a short lit arrow with an open head (like the other glyphs) at the exit direction.
- **Exit directions are a guess from the exit number** (owner: short arrows "until we have proper exit numbering"). Counter-clockwise (right-hand traffic, icons `0x31` to `0x3A`): exit 1 right, exit 2 straight up, exit 3 left. Clockwise (`0x0A` to `0x13`): the mirror image.
- **Fallback, for the owner to check:** exit 4 and up, and an icon with no exit number (`0x31`, `0x0A`), draw the arrow up and away from the entry side (up-left counter-clockwise, up-right clockwise) with the arc lit most of the way round. Exits 4 and up are not distinguished from each other. Pick a different fallback if you prefer one.
- Cost: no new data. The static RAM did not change except `line_points` (16 to 48 entries, +256 B); the 120 px roundabout masks in `maneuvers.inc` stay in the table (the array is indexed by maneuver) and are no longer drawn, so no flash is saved. Code size was not measured separately: the whole `live-alerts` image grew by 3,648 B, together with the link-speed code. Sizes below.
- The 52, 40 and 34 px "then" icons use the same drawing, with the exit of the next maneuver (`then_exit`) when the app sends one.

**Hybrid.** The icon fills the left area from y 86 (under the clock) to just above the rule (y 282): up to 176 px, shrinking only when a wide distance needs the room (minimum 120). The exit number (44 px font) and a small EXIT label sit in the pocket to the left of the entry stem, below the ring, clear of the proximity arc (inner radius 199 from the centre) and the rule. The separate exit-number column is gone. The distance sits at the ring's centre height to the right, 22 px clear of the icon box, so the exit-1 arrow does not touch it; its position depends only on the distance text and the icon size, never on the exit number. A following maneuver still goes to the bottom line.

**Navigation.** Layout unchanged (owner finds it acceptable); the new icon replaces the old one in the same 143 px box.

Renders (all 6 real roundabout frames; `layout_conflicts=0` for every scene):
- `roundabout-hybrid-before-after.png`, `roundabout-navigation-before-after.png`: before = `061725c`, after = this branch.
- `roundabout-hybrid-other-exits.png`, `roundabout-navigation-other-exits.png`: exit 3, no exit number, exit 4, the clockwise icons, and a `0.4 mi` main distance. Not seen on the ride; these check the guessed directions and the fallback.

Not checked: any of this on the panel (rotated 60 degrees, bilinear): the renders are unrotated. Thin lines (the dim ring, 4 to 5 px at 176 px) may soften under the rotation filter.

## 3. Fuel system `0103` wording

Observed on the ride (inferences; nothing public defines them, a search found no source): `44` is throttle closed, engine braking (low bits `04` plus `40`); `21` is the first 10 to 15 s after any start, hot or cold (oil 19 C and 105 C both seen), so not "cold"; `65` is key on, engine off. `20` and `40` appeared once or twice in transitions and keep the raw byte. Each of these was drawn as `LOOP ? <byte>`.

Proposed wording (the owner's call; every word uses letters the 23 px font already holds, so no font regeneration):

| Byte | Meaning (inferred) | Text now | Was |
|---|---|---|---|
| `44` | throttle closed, engine braking | `LOOP DECEL` | `LOOP ? 44` |
| `21` | first 10 to 15 s after any start | `LOOP START` | `LOOP ? 21` |
| `65` | key on, engine off | `LOOP STOPPED` | `LOOP ? 65` |
| `20`, `40`, any other undefined | unknown | `LOOP ? 20` (raw byte kept) | same |

Render: `loop-texts.png` (Telemetry, Tuning page). `LOOP STOPPED` is the longest and is shorter than `CLOSED LOOP FAULT`, which already fits. The letters G, I, K and W are not in the font, which ruled out `ENGINE OFF`, `KEY ON`, `FUEL CUT`, `IDLE`; the font can be regenerated if the owner wants those. The log line `loop=` gets the names `decel`, `start`, `key_on`; `loop_raw=` still carries the byte. The meanings are marked inferred in `bike_status.hpp`.

Tests: `bike_status_test.cpp` (the three values, the two that stay undefined, the exhaustive classification, the log line).

## Verification

| Check | Result (2026-12-12) |
|---|---|
| Host suites, every `firmware/test/*_test.cpp` as `host.yml` builds them (g++ 13, `-std=c++17 -Wall -Wextra -Werror -pedantic`), in the build container | 40 of 40 PASS, including the new `link_speed` and the extended `pod_navigation` and `bike_status` |
| Python suites of `host.yml` (`tools/ble`, `bike`, `coredump`, `scanner`, `obd/test_vgate_sim`, `maint`, `imu`, `fonts`), `tools/obd/test_replay.py`, `simulator/test_render.py`, `display_rotation_zero` | PASS |
| Chromium tests (`npm test`, `clock_study.js`) | Not run (no Node or browser here); nothing in the simulator changed |
| `tools/render/render.sh` | PASS, all scenes, `layout_conflicts=0`; the six real frames in both modes are in the PR |
| `firmware/build.sh live` | PASS: app 2,975,360 B, 170,368 B under the 3 MiB factory slot (3,145,728 B); ELF SHA-256 `df2e3796...` |
| `firmware/build.sh live-alerts` | PASS: app 3,126,416 B, **19,312 B** under the 3 MiB factory slot, 1,067,888 B under the 4 MiB `ota_2` slot; ELF SHA-256 `a1c80813...`; +3,648 B against 3,122,768 B recorded for `live-alerts` before this change ([phone battery](verification-phone-battery.md)). The margin is below the 20 KB stop line recorded in [phone-alerts.md](research/phone-alerts.md); `live-alerts` is a bench variant that runs from `ota_2`. |

Builds were from a tree with uncommitted changes (`-dirty` in the version string). One existing warning (`draw_speed` unused) is unchanged.

## Board check, 2026-12-12 (night, agent, owner's iPhone nearby)

**Image.** `live-alerts` built with `firmware/build.sh live-alerts` from `main` at `083b224` (#196), clean tree, `v0.1.1-24-g083b2246f07d`. App 3,126,432 B, SHA-256 `6b04f717b86f986dcfcbdd40f1e6d742b20087d4a2c916ba93fc22dcc92c7ca8`; ELF 21,659,668 B, SHA-256 `ca11bbab05dcd535c70af85f175a9baef3bd123d66a9fceaed27a9c765198b62` (the board printed `elf=ca11bbab0`). Before flashing, `ota_2`, `otadata` and `nvs` were read back into a private folder (SHA-256 `ota_2` `86013fe6…5bb1`, the previous `live-alerts` `061725c`; `otadata` `6bcdd11f…2f93`; `nvs` `e8362691…8a00`). App written only to `ota_2` (0xC00000), `verify-flash` "digest matched"; `otadata` read back unchanged. `factory`, `ota_0`, `ota_1` and `nvs` not written. Serial log 05:20 to 05:31 UTC kept private.

**Link speed with the owner's iPhone (bonded, `enc=1 auth=1`; no OBD adapter except the PC simulator, no RE app route).**

| Time (board s) | Request | Result |
|---|---|---|
| 12.7 | Slow 285–300 ms, latency 0, timeout 6 s (engine counted as running in the first 45 s) | granted 0.5 s later: 300 ms, 0, 6000 ms, `ok=1` |
| 47.7 | Slowest 1980–1995 ms, latency 2, timeout 18 s (no engine) | granted 3.8 s later: 1995 ms, 2, 18000 ms, `ok=1` |
| 62.7 | Slow (PC Vgate simulator connected, engine running) | applied 21.0 s later, logged as a phone-started update (`speed_phone`), not as `speed_res` |
| 100.7 | Slow again (the board had not credited the update above) | `ok=0 status=554` (HCI 0x2A, different transaction collision); the link already sat at 300 ms |
| 132.7 | Slow again | `ok=1` at 300 ms |
| 147.7 | Slowest (simulator gone) | granted 3.6 s later, `ok=1` |

Findings: the iPhone grants both Slow and Slowest. **Waking from Slowest takes about 21 s** (one request at a 1995 ms interval with latency 2), and the board then does not recognise the change as the answer to its own request: it logs `speed_phone`, retries 38 s later, collides (554) and needs a third request. Fast was not requested of the iPhone (no RE app route on the bench).

**`0103` wording.** PC Vgate simulator (`tools/obd/vgate_sim.py --fuel-status`): `4400` gave `OBD bikestatus loop=decel loop_raw=4400`, `2100` gave `loop=start loop_raw=2100`. `6500` not checked: after two simulator restarts the PC's GATT server stopped answering (the board connected, the simulator received no command), so the board dropped and re-tried the adapter link; this is the bench PC, not the firmware. What the panel drew was not seen by the agent.

**Navigation replay from the 2026-12-12 ride.** A PC script (scratch, not committed) connected as the RE app and wrote the ride's raw frames (`POD rx ... hex=` lines of `LOG00074.TXT`, ride time 2340–2510 s) at their original spacing: **169 of 169 frames received (`phone_bad=0`) and applied**, including exit 2 (`0x33`) from 0.1 mi through 492 ft to 32 ft, the unit switch from miles to feet, and exit 1 (`0x32`, 8 frames). With guidance arriving the board asked for Fast (30–45 ms) and the PC granted 45 ms; 45 s later, with no engine data, it asked for Slowest and the PC granted 1995 ms; frames still arrived at that interval. The board takes one phone link: the replay's PC connection replaced the iPhone's (the board ended the iPhone link, `0x216`), and the iPhone did not reconnect on its own within 3 minutes afterwards (one tap in iOS Bluetooth settings reconnects it, as after a power-on).

**No panic, reset or error lines** in the 10.7 min capture.

**Not verified here.** The panel itself (icons, distances, `LOOP` texts as drawn): to be looked at by the owner. Fast with the iPhone and the RE app. `65`. A ride.

## Not verified (everything on the board and on a ride)

- No board test of any of this: nothing was flashed. The owner reviews the renders first and flashes.
- On the panel: the roundabout icon under the 60 degree rotation, its sharpness and the thin ring, the pocket's clearance from the proximity arc, the exit-1 arrow against the distance, the day palette (not rendered for the new frames).
- That the app's unit changes at the same moments on the road as on the ride; the three formats for km and metres (not seen from this app) are from the community table.
- The guessed exit directions: no ride has shown whether exit 2 is really straight on; exit 3, exit 4 and the clockwise icons were never seen.
- The `0103` meanings are inferences from one ride's data; `LOOP STOPPED` for `65` is chosen by its use (key on, engine off), not by a source.
- Memory and timing on the board: the new icon adds up to ten LVGL objects per roundabout screen; not measured (refresh time, heap low point).
