# v1 + v2 integration: one image with TripperDash++ navigation

Research, 2026-12-13. Read-only: nothing was built, flashed or run on the board (the bench pause of 2026-12-07 still holds). v1 = `main` at 23b95f0 (`firmware/waveshare`, `live`). v2 = PR #171, branch `v2/wifi-nav` at e98bdfb (`firmware/v2`).

## The decision (owner, 2026-12-13)

- Drop the Royal Enfield app path entirely: v1's BLE Tripper-pod stand-in goes.
- Keep every v1 screen and function.
- Bring in only v2's navigation: the board acts as the Tripper Dash over Wi-Fi for the TripperDash++ iOS app (access point, K1G control plane on UDP 2000, RTP H.264 map video on UDP 5000, navigation records).
- Screen layout: the vertical swipe cycle is Telemetry, Speed, Hybrid, Nav; Radar is a horizontal page off Speed. The TripperDash++ map ("Nav++") is a **new fifth vertical screen**. Nav and Hybrid stay with their v1 layouts and take their data from K1G navigation records.
- Auto-switch on route start, per-turn pull-back and the call banner keep their current behaviour, targeting Nav only. Any Nav++ involvement is a later UX topic.
- Image size is not a blocker: app slot sizes in the partition table can change as required. This replaces the 2026-12-06 note that the table cannot change once sealed.

This is not a feasibility study. Each blocker below comes with a way around it.

**Approach (owner, 2026-12-13):** build every capability of the merged image first, then measure and optimise down. The RAM, coexistence and load figures below are measured on the full build, not designed to in advance.

## Owner review (2026-12-13)

The owner went through the blockers after the reports came in. Outcome:

| # | Status after review |
|---|---|
| B1 | **Resolved on the bench (2026-12-13, [7](7-b1-reconnect-2026-12-13.md)).** With `live`'s persistent bond and no Royal Enfield app, the iPhone reconnected by itself after a Bluetooth toggle (with and without ANCS solicitation) and after a cold power-on: connected 1.07 s after boot and alerts subscribed at 2.75 s, before the dashboard. Message alerts and caller names are kept, so the iPhone BLE link stays; TripperDash++ cannot replace ANCS (its PRs #26 and #81: iOS gives apps no message or caller source). Recheck after the BLE rename and on the `live-nav` build with Wi-Fi up. |
| B2 | **Measure, not a blocker.** The first estimate leaned on v2's untrimmed Wi-Fi settings. v1 already runs lean Wi-Fi (see the B2 row). Revised estimate from v1's own figures: about 45–55 KB free steady. **Measured 2026-12-13, image `aeaf466`, first boot (USB reset, phone BLE bonded, no TripperDash++ client): the estimate was wrong.** 100.5 KB free after Bluetooth; `esp_wifi_init` and the access point took about 60 KB (40.2 KB free after, largest block 31.7 KB; the Wi-Fi transmit buffers were static, in internal RAM); RSA key and K1G task 15.1 KB free (largest 7.7 KB); the decoder task could not be created (12 KB stack, `video_failed`); after the startup animation 39.4 KB, steady 35.0 KB with no video running, lowest 12.8 KB, largest DMA-capable block 12.8 KB, lowest DMA-capable free 5.0 KB. `live` runs about 107 KB free steady, lowest about 57 KB. The access point and K1G cost about 70 KB, not the 42 KB assumed. The memory pass that followed and its expected effect: `firmware/waveshare/README.md`. Radios start one after the other: BLE, then Wi-Fi, then decoder warm-up, then the rest. |
| B3 | **Measure, not a blocker.** Coexistence has bench evidence (v1 STA tests, v2 SoftAP + one BLE link); the merged combination adds the iPhone link. |
| B4 | **Measure, not a blocker.** Only the visible screen does drawing work, and the decoder runs only on Nav++. Background work that runs on every screen (IMU sampling, OBD, ride log, K1G session, BLE) is light. Confirm that v1's retained gen3 screens skip updates while hidden. |
| B5 | **External.** Tracked in #165, independent of the merge. |
| B6 | **Mostly settled** by the app source; a logged session confirms. |
| B7 | **Settled on paper:** K1G time at every connect, CTS as the second source. Use whichever arrives. |
| B8 | **Not a blocker.** The rules were owner decisions and the owner has decided. What remains is record-keeping: mark ADR-018 and the "no Wi-Fi while moving" rule superseded for navigation Wi-Fi. |

Licensing: the TripperDash++ source is read only to learn what the app sends. The firmware implements the protocol in its own code and copies none of the app's code. The H.264 decoder (`espressif/esp_h264`) is compiled into the firmware, so it gets a NOTICE / third-party notices entry like the other components.

## Reports

| # | Topic | File |
|---|---|---|
| 1 | Firmware architecture, screen slot, LVGL, build, tasks, staged path | [1-architecture.md](1-architecture.md) |
| 2 | Internal RAM, PSRAM, CPU, radio coexistence | [2-resources.md](2-resources.md) |
| 3 | Removing the pod path; K1G data parity; carrying Nav/Hybrid/auto-switch over | [3-nav-source.md](3-nav-source.md) |
| 4 | Phone side: TripperDash++, iOS on a no-internet access point, BLE + Wi-Fi from one iPhone | [4-phone.md](4-phone.md) |
| 5 | Recorded rules, ADRs, licensing and PR sequencing | [5-decisions.md](5-decisions.md) |
| 6 | TripperDash++ source check: what the app actually sends | [6-app-source.md](6-app-source.md) |
| 7 | B1 bench check: iPhone reconnect without the RE app | [7-b1-reconnect-2026-12-13.md](7-b1-reconnect-2026-12-13.md) |

Reports 1–5 were written by separate research passes and kept as written, except where an owner decision made later the same day overrides them (listed below). Report 6 reads the app's public source to settle the protocol questions reports 3 and 4 left open.

## Findings

### What carries over cleanly
- The face's navigation logic (`GuidanceHold`, `CruiseGate`, `RouteSwitch`) consumes only `NavigationSnapshot` and keys glyphs on `mfd::Maneuver`, not on RE wire codes. Swapping the source is contained in a new provider; Nav, Hybrid, cruise view, roundabout ring, auto-switch and pull-back need no face-logic change ([3](3-nav-source.md)).
- The call banner is fed by ANCS, not by the RE app, and carries over unchanged.
- K1G and the pod use the same RE glyph family, and K1G adds data the RE app never sent: ETA, time left, next-stop text, roundabout exits 10–19, phone battery and the phone's local time.
- The K1G session (heartbeats and navigation records) runs on every screen, so Nav and Hybrid stay live while Nav++ is not shown; only video decoding needs Nav++ on screen ([2](2-resources.md)).
- Both images use LVGL 8.3.11. The 60-degree rotation is applied at flush, so the map canvas needs no rotation of its own ([1](1-architecture.md)).
- Size: merged image estimated at 2.7–3.1 MB; the 4 MiB update slots already hold it, and factory can grow with one table rewrite that keeps `nvs` (the phone bond) in place ([1](1-architecture.md)).
- No secret is committed in v2: the RSA key is generated at boot, and the access-point passphrase is the app's public constant ([4](4-phone.md), [5](5-decisions.md)).

### Blockers and the way around each

| # | Blocker | Way around | Evidence still needed |
|---|---|---|---|
| B1 | **The iPhone's BLE link may not reconnect without the RE app.** The RE app is what opens the BLE link today; ANCS alerts, phone time, phone battery and the call banner all ride on it. With no app, iOS did not reconnect for about 90 s after a Bluetooth toggle and needed a Settings tap (`docs/verification-cts.md`). | Split `pod_listen.c` into a phone-link host (kept) and the pod handler (removed). Test persistent bonds with and without ANCS solicitation. Fallbacks: a minimal advertised identity, or one Settings tap per ride, documented. | Done 2026-12-13: reconnected by itself in all three runs ([7](7-b1-reconnect-2026-12-13.md)). |
| B2 | **Internal RAM.** v2 lowest 9,092 B (boot) and 62 KB steady, but with untrimmed Wi-Fi (IRAM options on, 10 static / 64 dynamic RX buffers, Wi-Fi state internal) and no NVS. v1's Wi-Fi layers (`sdkconfig.maintenance.defaults`, `sdkconfig.coex.defaults`) already turn the IRAM options off, use 4–6 static and 12–16 dynamic buffers, and move Wi-Fi state to PSRAM. Measured v1 figures: `live-alerts` with both BLE links 107–110 KB free, lowest about 57 KB (`verification-image-cleanup.md`, `verification-imu-radar.md`); maintenance mode with the Wi-Fi AP and no BLE 109.5 KB free during a download, lowest 68.6 KB (`verification-wifi-maintenance.md`); about 155 KB with no radios. **Revised estimate:** 107 KB − ~42 KB trimmed Wi-Fi − 15.4 KB decoder ≈ 45–55 KB free steady, above the 24,576 B floor. The boot low does not subtract linearly and is unmeasured. (The first estimate of 20–30 KB, in [2](2-resources.md), started from v2's settings.) | Use v1's Wi-Fi layers, not v2's. `k1g`/`rtp` stacks in PSRAM, smaller `h264` stack. Start radios in sequence: BLE (its controller needs one 30 KB block) → Wi-Fi → decoder warm-up → other tasks. | On the full build: `int_min` over 10 cold boots with the phone streaming, then 60 min. |
| B3 | **Radio coexistence never measured in the shipped combination.** ESP-IDF marks SoftAP-with-station + BLE as "unstable (C1)". v2 proved SoftAP video + one BLE link for 35 min (0 of 63,874 packets lost); never with the iPhone link. | Phone link stays Slow (285–300 ms) now navigation is off BLE; Vgate connection interval ~100 ms; Vgate scan duty below 60 %; supervision timeout ≥ 6 s; `ESP_COEX_SW_COEXIST_ENABLE=y`; test Wi-Fi pinned to core 1 as one variable. | Real Vgate + iPhone streaming + ANCS, 60 min on the bench, then a ride. Video must be flowing during tests on non-map screens, because packets arrive on every screen. |
| B4 | **Core 1 load on Nav++.** Decoder 57–68 % of core 1 (v2, 2026-12-13) plus IMU sampler and a rotation worker; estimate 65–95 %. v1 runs code from PSRAM, which may slow the decoder. | Priorities: IMU sampler 6 > rotation 5 > decoder 4; drop pictures, never samples. Decode only while Nav++ is visible; on return, hold the last frame until a keyframe. | Per-core load line on Nav++, target < 85 %. |
| B5 | **I2C interrupt-watchdog resets** (v1 rides 2026-12-08; cause open, #165). More load on core 0 next to the BT controller. | Port v2's measured settings by hand to main's `imu_task.cpp`: core 1, priority 6, 100 ms I2C timeout, internal stack. | Reset count over ride hours. |
| B6 | **K1G data gaps.** No proximity step; no "no distance" sentinel; no explicit route-end record; no depart glyph. | Mostly settled by the app source ([6](6-app-source.md)): the whole record set is resent every 1.0 s, so staleness can be about 3 s; route end = guidance fields absent while the session is up (`Idle`), separate from `Stale`; route start = first complete step; the glyph table needs only the codes the app sends, so the v1 table conflicts (0x3C etc.) no longer apply. Compute the proximity ring from distance. Publish a step only when maneuver, distance and unit are all present. | A logged session to confirm on the board. |
| B7 | **Rider clock and day/night theme lose their time source** (the RE app's set-time). | CTS phone time (depends on B1). The K1G connect burst carries the phone's local time (06/06, HH MM SS), which the real dash adopts as its clock: a time source at every K1G connect, independent of BLE ([6](6-app-source.md)). | Check on the board against the phone clock. |
| B8 | **Recorded rules conflict** ([5](5-decisions.md)): "never start Wi-Fi while moving", Wi-Fi only in the maintenance boot, ADR-018/NAV-003 pod source, NFR-006 coex gate open, the video map never assessed against V08 glance rules, hardware-validation freeze. | One new ADR "One image, TripperDash++ navigation over Wi-Fi" with two Wi-Fi classes: maintenance Wi-Fi stays stopped-only and in its own boot with gates unchanged; navigation Wi-Fi is allowed while riding and carries no HTTP. Supersede ADR-018; rewrite NAV-003/UI-003; record a freeze exception. | Owner decisions (below). |

### What the TripperDash++ source added ([6](6-app-source.md))
- The app uses no Bluetooth, so it cannot conflict with the board's ANCS/CTS bond. It also does nothing to make iOS reconnect that bond, so B1 stands.
- 05/01 is a "N min to <next stop>" string, not a street name. ETA and time left are for the final destination.
- Keyframe every 1 s and no keyframe request path, so Nav++ shows a map within about 1 s of being swiped to, without decoding in the background.
- The app retries the K1G handshake for about 26 s after joining, and reconnect relies on iOS auto-join (`joinOnce = false`). The board should bring the access point and the K1G listener up early in start-up.
- **Licence:** TripperDash++ is PolyForm Noncommercial and better-dash is Apache-2.0. The project reads the app's source to learn what it sends and implements the protocol in its own code; no app code is copied (owner, 2026-12-13).
- **No message forwarding on iOS:** see B1 in the owner review.

### Corrections made while reconciling the reports
- Report 3's parity table calls 05/01 the street name and lists glyph conflicts as open. Report 6 corrects both: 05/01 is next-stop text, and the app never sends the conflicting codes.
- Report 1 says `link_speed_note_guidance()` should be fed from K1G records. Report 3 is right instead: navigation no longer rides BLE, so the Fast link mode, `nav_hold_ms` and `note_guidance` are removed, and the link stays Slow.
- Report 5 lists "scope of the K1G navigation content" and "partition table fixed after sealing" as open; the owner has since decided both (layout above; slots can change).
- Report 2's internal RAM estimate (20–30 KB steady, 5–15 KB worst) assumed v2's Wi-Fi settings; revised in the B2 row.
- Report 2 suggests trimming the "fast profile" for headroom; in this repository the fast profile is the OBD polling profile (#127). Its CPU cost is small; it uses BLE airtime to the Vgate, so it is a B3 (coexistence) lever, not a B4 (core load) lever.
- Report 3 notes PROJECT_STATE still lists #200 (route switch and call banner) as "PR open"; it merged as 7accc33.
- Cruise view is implemented (#136); only its thresholds are placeholders.

## Proposed work order

Small PRs on `main`, each reviewed and merged by the owner; nothing stacked on `v2/wifi-nav`. Build every capability first, then measure and optimise (owner, 2026-12-13).

1. **PR A, docs:** new ADR "One image, TripperDash++ navigation over Wi-Fi" (two Wi-Fi classes: maintenance Wi-Fi unchanged and stopped-only in its own boot; navigation Wi-Fi allowed while riding, no HTTP), ADR-018 and the Wi-Fi-while-moving rule marked superseded for navigation, NAV-003/UI-003 edits, a new issue under Epic E (#54).
2. **PR B, host only:** portable `NavState`/`NavProvider`, the K1G provider (port `k1g.hpp` and its test, glyph table for the codes the app sends, unit and staleness rules), a mock provider with explicit Missing/Stale, and an adapter to `NavigationSnapshot`. Replaying `gen3_route_test` scenarios through it must pass unchanged. Add `Mode` Nav++ before Codes in the navigator, with tests.
3. **PR C, build:** `espressif/esp_h264` (1.5.1) dependency, its third-party notices package, `sdkconfig.mapnav.defaults` (from v1's Wi-Fi layers) and `MFD_MAPNAV`, a local variant. `live` unchanged.
4. **PR D, full capability on `ota_2`:** access point, K1G and RTP tasks, decoder warm-up, Nav++ screen in `gen3_l*` fonts, K1G time and phone battery, IMU settings from B5, sequential radio start, the phone-link host split out of `pod_listen.c` with the pod handler removed, Fast link mode dropped, `NAV` log lines (no route text) and `summarize.py`'s new time anchor.
5. **Measure and optimise** on the full build: B1 reconnect (can run earlier, no code), B2 boot low and steady RAM, B3 coexistence with the real Vgate and iPhone, B4 core load, B6 logged session. Record the results in a verification record, then trim.
6. **PR E, `live` switch:** turn the option on in `live`, partition change if factory needs 4 MiB.

`ota_1` keeps the stand-alone v2 build, and the `v2/wifi-nav` branch stays, until the owner retires them.

## Owner decisions

Decided (2026-12-13):
1. Navigation Wi-Fi is allowed while riding; maintenance Wi-Fi rules unchanged.
2. App slot sizes can change as needed.
3. Auto-switch, pull-back and call banner stay on Nav; Nav++ behaviour is a later UX topic.
4. The iPhone BLE link stays, for message alerts and caller names.
5. Licensing: the app source is read for protocol facts only; no code is copied.
6. Build every capability first, then measure and optimise.

Open, none blocking (the owner considers these housekeeping; defaults in brackets):
1. Bench window for the measurements [after the full build; merged builds to `ota_2` only].
2. BLE advertised name in place of `RE_DISP`, and whether ANCS solicitation is on [decide during the B1 check].
3. PR #171 [close as superseded once the new PRs exist].
4. When `ota_1` (v2) may be retired [after the merged image has run a ride].
5. Nav++ map while moving, or arrow and text above a speed [later UX pass].
6. ETA, time left and next-stop text on Nav/Hybrid [with the label rework].
7. Comma-decimal flag [keep v1's formatting].
8. Rider clock source [whichever of K1G time and CTS arrives].
