# Route switch and call banner: verification (2026-12-13)

Spec: owner-agreed 2026-12-13, recorded in [mfd-hmi-gen3.md](research/mfd-hmi-gen3.md#route-start-and-per-turn-pull-back-owner-decisions-2026-12-13) and [phone-alerts.md](research/phone-alerts.md#call-banner-during-a-route-2026-12-13). Code: `firmware/include/mfd/gen3_route.hpp` (`RouteSwitch`), `Navigator::jump_to`, `CruiseGate::step_serial` and `turn_shown`, wiring in `gen3_face_render`. Statements are kept apart: **measured** (with date), **not done**.

## Host tests (measured, 2026-12-13, agent)

Every `firmware/test/*_test.cpp` built as `host.yml` builds them (g++ 13.3.0 in the build container, `-std=c++17 -Wall -Wextra -Werror -pedantic`): **41 of 41 PASS**, including the new `gen3_route_test` (`gen3 route switch assertions passed`). `gen3_route_test` is added to `host.yml`. It covers: `Navigator::jump_to`; `CruiseGate` step identity; start from Telemetry, Speed and RPM and Codes; Navigation and Hybrid untouched; a route already running at boot (far and close step); start after each of Disconnected, Idle, Arrived, Unavailable and Stale; the grace reconnect not counting (lost link and silent app); the return after the grace counting; a reroute not counting (and a Rerouting state with no route before it not making one); the next step not counting; one pull per step at the handover (distance rule and time rule); a second swipe respected; the next step pulling again; the immediate pull for a step that arrives close; a step used up while the rider is on a nav screen; the pull from all three away modes; last-used Hybrid or Navigation (and forgotten on a new route); never pulling off Navigation or Hybrid; a straight instruction pulling nothing; the greyed hold pulling nothing; the call banner (cruise full screen, banner from the handover, Hybrid, the next step far again, grace, no route, route over, other modes, straight, pull due during a call).

## Renders (measured, 2026-12-13)

`tools/render/render.sh` (LVGL 8.3.11 off-board mock-up, not a photograph of the panel): 114 scenes, `layout_conflicts=0` in all. The 96 scenes that existed keep their mode and page; two of them (`call-hybrid-lamp-on`, `call-navigation-lamp-on`) now show the banner because the harness route is at 400 m, and `telemetry-health-light-on` differs by the ride-time text (the harness now starts its clock earlier). The scene harness stages the route start so that it lands on Navigation. New scenes are in `docs/research/mfd-hmi-gen3/route-switch-2026-12-13/`: route start landing on Navigation, calls at cruise (full screen) and at the turn (banner) on Navigation and Hybrid, WhatsApp, long name, number and no-name callers, the pull due during a call, calls with no route (full screen).

## Builds (measured, 2026-12-13, from commit `dc21228a7f54`, clean tree, `v0.1.1-29-gdc21228a7f54`)

Commands, Git Bash, one build at a time: `firmware/build.sh live live-alerts live-alerts-rotx`.

| Variant | App | Margin | App SHA-256 | ELF SHA-256 | `sha256_excluding_build_time` |
|---|---|---|---|---|---|
| `live` | 2,976,480 B | 169,248 B under the 3 MiB factory slot | `036983c83e11f88e194cfb1d9936f83dc3fba38d1dd1caf25e9ab9cebad3c756` | `35c67e1e46956551331fa4b954076cba55cd570abc9518c656b72a8f18ba2cb8` | `21323cf43f716396b6a11adb5acfaad87a34f93fb7921e7a5e31a6a08aec953f` |
| `live-alerts` | 3,130,608 B | 15,120 B under the 3 MiB factory slot (below the 20 KB stop line of the phone-alerts record: bench variant, runs from `ota_2`, 1,063,696 B free there); +4,192 B against 3,126,416 B recorded in the night-ride record | `a755c84f1928b77970c2c9f8bc027512ed33b843927b6071975bf4fbb659d51b` | `7942eb25dccb891859e365990a3138a3f6ac96d3a8bb5d369c3ae012e3422e53` | `60acc83f30c75f3b339f0b7d1ac59ef42c39abeff203e01dacd10d362f989c7d` |
| `live-alerts-rotx` | 3,130,944 B | n/a (bench) | `9e8b7ed7d377e9492198d3e6ed4f8b352f7edcf7887aa761843167908620e01e` | `e15af34e5c851ba99019d2aeee55d349f10b78c0adfd3b330ff212eb52c5b3d8` | `8bb2dec8417a93a60df52f9e23844877a25da70c7f7ec327731ce20ba31fa5cf` |

Manifest dirty flag `false` for all three. An earlier build of the same sources was dirty only because of stray files of mine in the tree; it was deleted and rebuilt. The image flashed first (commit `73aa01dccda4`, app `e1df6738…`) had no `ROUTE jump` log line and was replaced.

## Board (measured, 2026-12-13)

Procedure as in the 2026-12-12 record: `ota_2`, `otadata` and `nvs` read back first into a private folder (`ota_2` before: previous `live-alerts` a3668d7; `otadata` SHA-256 `6bcdd11f…2f93`, unchanged after every flash; `nvs` `12999079…35bd`). App written only to `ota_2` (0xC00000) with `esptool write-flash`, "Hash of data verified", `verify-flash` "digest matched". `factory`, `ota_0`, `ota_1`, `nvs` and `otadata` not written. Serial captured with `tools/cts/bench.py` code (no reset); logs kept private.

- **`live-alerts` (app `a755c84f…`), 19:54 to 19:55 UTC.** Booted on Telemetry. The PC played RE-app navigation frames (scratch script, not committed; a far Right turn at 5000 m, then 1500 m): `POD nav ... applied=active`, and the face logged `ROUTE jump from=0 to=3 step=1 turn_shown=0`, so **a route start from Telemetry went to Navigation**, and the heartbeat showed `mode=3` afterwards.
- **`live-alerts-rotx` (app `9e8b7ed7…`), swipe-driven cases.** First attempt 19:56 to 20:00 UTC was **not valid**: the owner's phone and RE app were already running a real route on the board, and my PC took the phone link (the board ended the phone's link, `0x216`) and frames from two sources interleaved. No pass is claimed from it.

## Not done

