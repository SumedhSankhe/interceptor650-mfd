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

## Reports

| # | Topic | File |
|---|---|---|
| 1 | Firmware architecture, screen slot, LVGL, build, tasks, staged path | [1-architecture.md](1-architecture.md) |
| 2 | Internal RAM, PSRAM, CPU, radio coexistence | [2-resources.md](2-resources.md) |
| 3 | Removing the pod path; K1G data parity; carrying Nav/Hybrid/auto-switch over | [3-nav-source.md](3-nav-source.md) |
| 4 | Phone side: TripperDash++, iOS on a no-internet access point, BLE + Wi-Fi from one iPhone | [4-phone.md](4-phone.md) |
| 5 | Recorded rules, ADRs, licensing and PR sequencing | [5-decisions.md](5-decisions.md) |
| 6 | TripperDash++ source check: what the app actually sends | [6-app-source.md](6-app-source.md) |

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
| B1 | **The iPhone's BLE link may not reconnect without the RE app.** The RE app is what opens the BLE link today; ANCS alerts, phone time, phone battery and the call banner all ride on it. With no app, iOS did not reconnect for about 90 s after a Bluetooth toggle and needed a Settings tap (`docs/verification-cts.md`). | Split `pod_listen.c` into a phone-link host (kept) and the pod handler (removed). Test persistent bonds with and without ANCS solicitation. Fallbacks: a minimal advertised identity, or one Settings tap per ride, documented. | Bench test with no RE app: power-cycle and Bluetooth toggle. No code needed. |
| B2 | **Internal RAM.** v1 `live-alerts` lowest 57–58 KB; v2 lowest 9,092 B with one BLE link and no NVS. The merged image adds NVS (~24 KB), a second BLE link, ANCS/CTS and rotation strips. Estimate: 20–30 KB free steady, 5–15 KB worst, under the project's 24,576 B floor. | Wi-Fi IRAM options off (`ESP_WIFI_RX_IRAM_OPT=n` ~17 KB), fewer static RX buffers (10 → 4–6), dynamic buffers 64 → 16, `k1g`/`rtp` stacks in PSRAM, smaller `h264` stack, boot order BT → Wi-Fi → decoder warm-up → tasks. | `int_min` on a merged build: 10 cold boots with the phone streaming, then 60 min. |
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
- **Licence:** TripperDash++ is PolyForm Noncommercial. Don't copy its code, comments or glyph catalogue into this Apache-2.0 repository. Take byte values from better-dash (Apache-2.0) or from our own captures. v2's `k1g.hpp` needs a check for transcribed material before it lands on `main`.

### Corrections made while reconciling the reports
- Report 3's parity table calls 05/01 the street name and lists glyph conflicts as open. Report 6 corrects both: 05/01 is next-stop text, and the app never sends the conflicting codes.
- Report 1 says `link_speed_note_guidance()` should be fed from K1G records. Report 3 is right instead: navigation no longer rides BLE, so the Fast link mode, `nav_hold_ms` and `note_guidance` are removed, and the link stays Slow.
- Report 5 lists "scope of the K1G navigation content" and "partition table fixed after sealing" as open; the owner has since decided both (layout above; slots can change).
- Report 3 notes PROJECT_STATE still lists #200 (route switch and call banner) as "PR open"; it merged as 7accc33.
- Cruise view is implemented (#136); only its thresholds are placeholders.

## Proposed work order

Small PRs on `main`, each reviewed and merged by the owner; nothing stacked on `v2/wifi-nav`.

1. **Measure first, no code** (needs a bench window): iOS reconnection without the RE app (B1). The app source answers cadence and codes ([6](6-app-source.md)); a short logged session confirms them.
2. **PR A, docs:** new ADR, NAV-003/UI-003/NAV-006 edits, scope and roadmap rows, freeze exception, a new issue under Epic E (#54).
3. **PR B, host only:** portable `NavState`/`NavProvider`, the K1G provider (port `k1g.hpp` and its test, glyph table with evidence column, unit and staleness rules), a mock provider with explicit Missing/Stale, and an adapter to `NavigationSnapshot`. Replaying `gen3_route_test` scenarios through it must pass unchanged. Add `Mode` Nav++ before Codes in the navigator, with tests.
4. **PR C, build:** `espressif/esp_h264` (1.5.1) dependency, its third-party notices package, `sdkconfig.mapnav.defaults` and `MFD_MAPNAV`, a local variant. `live` unchanged.
5. **PR D, board on `ota_2`:** access point, K1G and RTP tasks, decoder warm-up, Nav++ screen in `gen3_l*` fonts, IMU settings from B5, Wi-Fi memory levers from B2; a verification record for B2–B5.
6. **PR E, pod removal and `live` switch:** move shared phone-link duties out of `pod_listen.c`, delete the pod files, tests and CI lines, drop the Fast link mode, rework the log lines (`NAV link`/`NAV state`; no road or destination text) and `summarize.py`'s time anchor, partition change if factory needs 4 MiB, then turn the option on in `live`.

`ota_1` keeps the stand-alone v2 build, and the `v2/wifi-nav` branch stays, until the owner retires them.

## Owner decisions needed
1. Wi-Fi rule split: navigation Wi-Fi allowed while riding, maintenance Wi-Fi unchanged.
2. A freeze exception and a board-test window against the bench pause.
3. Whether Nav++ shows the video map while moving, or falls back to arrow and text above a speed (V08 glance rules).
4. Rider clock source after pod removal (CTS; ETA-minus-time-left fallback).
5. New BLE advertised name in place of `RE_DISP`, and whether ANCS solicitation is on.
6. ETA, time left and next-stop text on Nav/Hybrid: whether and where (layout).
7. Comma-decimal distance flag: honour it or keep v1's formatting.
8. Licences: `esp_h264`/tinyH264 still to be read; TripperDash++ is PolyForm Noncommercial (re-source v2's protocol tables from better-dash or captures); NOTICE wording.
9. Fate of PR #171: close as superseded once the new PRs exist, or keep as a draft reference.
10. When `ota_1` (v2) may be retired.
