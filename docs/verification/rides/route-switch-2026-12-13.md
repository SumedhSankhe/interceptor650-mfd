# Route switch and call banner: verification (2026-12-13)

Spec: owner-agreed 2026-12-13, recorded in [mfd-hmi-gen3.md](../../research/mfd-hmi-gen3.md#route-start-and-per-turn-pull-back-owner-decisions-2026-12-13) and [phone-alerts.md](../../research/phone-alerts.md#call-banner-during-a-route-2026-12-13). Code: `firmware/include/mfd/gen3_route.hpp` (`RouteSwitch`), `Navigator::jump_to`, `CruiseGate::step_serial` and `turn_shown`, wiring in `gen3_face_render`. Statements are kept apart: **measured** (with date), **not done**.

## Owner decisions (2026-12-13, on PR #200)

The owner confirmed four choices the spec left open (relayed by the coordinating session): (1) a reroute does not end the route; (2) the call banner is on Navigation and Hybrid only; (3) a straight instruction gets no banner; (4) a distance that drops out and returns counts as a new step.

## Host tests (measured, 2026-12-13, agent, after the last code change)

Every `firmware/test/*_test.cpp` built as `host.yml` builds them (g++ 13.3.0 in the build container, `-std=c++17 -Wall -Wextra -Werror -pedantic`): **41 of 41 PASS**, including the new `gen3_route_test` (`gen3 route switch assertions passed`). `gen3_route_test` is added to `host.yml`. It covers: `Navigator::jump_to`; `CruiseGate` step identity; start from Telemetry, Speed and RPM and Codes; Navigation and Hybrid untouched; a route already running at boot (far and close step); start after each of Disconnected, Idle, Arrived, Unavailable and Stale; the grace reconnect not counting (lost link and silent app); the return after the grace counting; a reroute not counting (and a Rerouting state with no route before it not making one); the next step not counting; one pull per step at the handover (distance rule and time rule); a second swipe respected; the next step pulling again; the immediate pull for a step that arrives close; a step used up while the rider is on a nav screen; the pull from all three away modes; last-used Hybrid or Navigation (and forgotten on a new route); never pulling off Navigation or Hybrid; a straight instruction pulling nothing; the greyed hold pulling nothing; a return inside the grace through the `Unavailable` gap (see below) not counting, and `Unavailable` after the grace or with no drop ending the route; the call banner (cruise full screen, banner from the handover, Hybrid, the next step far again, grace, no route, route over, other modes, straight, pull due during a call).

## Renders (measured, 2026-12-13)

`tools/render/render.sh` (LVGL 8.3.11 off-board mock-up, not a photograph of the panel): 114 scenes, `layout_conflicts=0` in all. The 96 scenes that existed keep their mode and page; two of them (`call-hybrid-lamp-on`, `call-navigation-lamp-on`) now show the banner because the harness route is at 400 m, and `telemetry-health-light-on` differs by the ride-time text (the harness now starts its clock earlier). The scene harness stages the route start so that it lands on Navigation. New scenes are in `docs/research/mfd-hmi-gen3/route-switch-2026-12-13/`: route start landing on Navigation, calls at cruise (full screen) and at the turn (banner) on Navigation and Hybrid, WhatsApp, long name, number and no-name callers, the pull due during a call, calls with no route (full screen).

## Builds (measured, 2026-12-13, from commit `6a945f045f4f`, clean tree, `v0.1.1-30-g6a945f045f4f`)

Commands, Git Bash, one build at a time: `firmware/build.sh live live-alerts live-alerts-rotx`. Manifest dirty flag `false` for all three.

| Variant | App | Margin | App SHA-256 | ELF SHA-256 | `sha256_excluding_build_time` |
|---|---|---|---|---|---|
| `live` | 2,976,656 B | 169,072 B under the 3 MiB factory slot | `c2569e7cf32b884e3f6f40e66d55d53befac1e6defb6275ddf29a37c3a41e332` | `ba6ad88b8247d995645f56d55c7d970aba2556d30b4090c1cfa6587d3e5d33c9` | `ba0c56f8b50ceb770a59d93a026b5dd443b6c0b357b4054e33efe4b3c1d64f70` |
| `live-alerts` | 3,130,880 B | 14,848 B under the 3 MiB factory slot (below the 20 KB stop line of the phone-alerts record: a bench variant that runs from `ota_2`, 1,063,424 B free there); +4,464 B against 3,126,416 B recorded in the night-ride record | `133afd12d911f0ed02cf7eebeec75a0ac17a05f152b11dc3827db52c4ff15ac2` | `1c45b4adc913063add0f43f88208f94b0aaf02c84e23c1342b4cd403b47be4bf` | `735f1a22401c556a15593d22cf7ff85719cb56662fb25fa98d33f14f31b2bcf5` |
| `live-alerts-rotx` (bench, swipe injection) | 3,131,200 B | n/a | `131637c16277cbba3dadccfbdf47dbe70e0fb9bdf9106c5539805fd291db1bc0` | `70e87db9ea4ad31abdad76360369ca6ebd3bec6c68217aba614038f865ca5f97` | `f2446bf1c7aa90974386e48cce665f013eb6cd52546acaa7394875e90d3ffe54` |

Earlier builds of the same change were replaced: `73aa01dccda4` (no log line), `dc21228a7f54` (a dirty build from stray files of mine, deleted, then rebuilt clean). The clean `dc21228a7f54` images were flashed and gave the first board results below; the fix that followed changed only `gen3_route.hpp`, one condition in `gen3_face_render` and the tests.

## Board (measured, 2026-12-13)

**Procedure** as in the 2026-12-12 record. `ota_2`, `otadata` and `nvs` were read back first into a private folder (`otadata` SHA-256 `6bcdd11f…2f93`, unchanged after every flash). The app was written only to `ota_2` (0xC00000) with `esptool write-flash`, "Hash of data verified", `verify-flash` "digest matched". `factory`, `ota_0`, `ota_1`, `nvs` and `otadata` were not written. Serial was captured with the `tools/cts/bench.py` console (no reset; one board reset by `esptool --after hard-reset` after each flash). The owner handed over the board and the phone link for this. Navigation frames came from a scratch PC script (not committed) that connects to the board's pod characteristic as the RE app and resends one frame a second; the frames carry a Right turn (icon `0x15`, or Left `0x14`) with the distance in metres. The speed was not sent, so the distance rule decides the handover. The face logs each jump: `ROUTE jump from=<mode> to=<mode> step=<n> turn_shown=<0|1>`; modes 0 Telemetry, 1 Speed and RPM, 2 Hybrid, 3 Navigation. `live-alerts-rotx` adds the console `swipe up`, which stands in for the rider's swipe.

**Finding that changed the code.** In the first swipe-driven run (`dc21228a7f54`) a link that came back inside the grace was counted as a route start: when the link returns the Navigation model reports `Unavailable` until the app's first frame (the default snapshot), so guidance passes through a `Status` render, and the route switch saw Live after Status. The first host tests did not cover this path. The fix (`RouteSwitch::holds_route`, host-tested) keeps the route through `Unavailable` for the grace after the drop and the face keeps its `CruiseGate` step across it. It also means that, on this board, a returning link no longer starts a new step.

**Result of the swipe-driven run on `6a945f045f4f` (`live-alerts-rotx`, 20:12 to 20:14 UTC, log kept private):**

| Case | Result |
|---|---|
| Route start from Telemetry (far step, 5000 m) | `ROUTE jump from=0 to=3 step=1 turn_shown=0`, `mode=3` |
| Rider swipes to Telemetry; link drops; the same step returns inside the grace (4900 m) | no jump |
| Same step reaches 1500 m while on Telemetry | `ROUTE jump from=0 to=3 step=1 turn_shown=1`, one jump |
| Rider swipes away again; same step at 1000 m | no jump |
| Next step (Left) far, 6000 m, rider on Telemetry | no jump |
| That step at 1400 m | `ROUTE jump ... step=2 turn_shown=1` |
| Rider swipes away; a new step (Right) arrives at 800 m (no cruise phase) | `ROUTE jump ... step=3 turn_shown=1` at once |
| Rider swipes away; frames stop for about 32 s (past the 3 s stale and the 20 s grace); a far step arrives | `ROUTE jump ... step=4 turn_shown=0` (a start) |

An earlier run (`live-alerts` `dc21228a7f54`, 19:54 UTC) showed the route start from Telemetry the same way. A first attempt at the other cases (19:56 to 20:00 UTC) is **not valid** and no pass is claimed from it: the owner's phone was running a real route on the board and my PC took the phone link, so two sources interleaved.

**Final state of the board.** `live-alerts` `6a945f045f4f` (app `133afd12…`, ELF `1c45b4ad…`) in `ota_2`, flashed app-only and digest-verified, `otadata` unchanged. Boot check: `MAINT boot=normal slot=ota_2`, `elf=1c45b4ad`. The phone was left for the owner to reconnect.

## Not done (untested)

- **Calls on the board.** No call was placed: the call banner is checked by host tests and off-board renders only. On the board it needs an iPhone call during a route, at a turn.
- **Hybrid as the last-used screen on the board.** Host-tested; the swipe cases on the board all used Navigation.
- **Speed-based handover** (the 60 s rule) on the board: the PC script sent no speed. Host-tested.
- **Real RE-app routes**, a reroute, and a route already running at boot, on the board. A reroute and the boot case are host-tested. The app's `Rerouting` frame (icon `0x1C`) was not sent.
- **Touch swipes.** `swipe up` on the console runs the same face call as a touch gesture; a real touch was not used.
- **On-bike timing:** the 1 mi / 60 s handover and the 20 s grace are still placeholders; how the pull-back feels at riding speed, whether a pull during a manoeuvre is welcome, and the banner's legibility on the mounted panel are untested.
- **Call banner on Telemetry, Speed and RPM and Codes:** by decision there is none (full screen there); the owner may want one.
- **The call icons** (handset 40 and 64 px, WhatsApp 32 and 48 px, Teams stand-in) are rendered, not seen on the panel.
- **`live` was built, not flashed.** The route switch also changes `live` (no calls); it was not run on the board.
- **Chromium and Node tests** were not run (none here); nothing in the simulator changed.
- **Image size.** `live-alerts` is 14,848 B under the 3 MiB factory slot, below the 20 KB stop line; it matters only if `live-alerts` is ever a release build.
