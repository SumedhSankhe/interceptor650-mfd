# Report 3: replacing the RE pod navigation source with K1G (TripperDash++)

Returned as text by the research agent (file write refused). Owner update applied: auto-switch, pull-back and call banner keep current behaviour on Nav only; Nav++ is a later UX topic. v1 = main 23b95f0; v2 = PR 171. K1G layouts come from TripperDash++ code, not verified against a real dash.

## Key findings
- Cruise view is implemented (`CruiseGate`, gen3.hpp; #136); thresholds 1 mi / 60 s are placeholders.
- #200 merged (7accc33); PROJECT_STATE still says PR open.
- Call banner is ANCS-sourced, never used RE-app call info: carries over unchanged.
- Face logic keys on `mfd::Maneuver` (static_assert gen3_face.cpp:60-62) and consumes only `NavigationSnapshot` (`GuidanceHold`, `CruiseGate`, `RouteSwitch`), so the source swap is contained in a provider.

## Inventory
Flag `MFD_POD_LISTEN`; CMake requires it for `MFD_PHONE_ALERTS`, `MFD_PHONE_BATTERY`, `MFD_LINK_SPEED` (CMakeLists ~326-363); all live/bench variants pass it (build.sh 49-75).

Delete: pod_listen.c/.h, pod_nav.cpp/.hpp, pod_frame.h, include/mfd/pod_navigation.hpp (port `AppUnit`, `app_distance_text`, `distance_is_none`), test/pod_navigation_test.cpp + host.yml lines 72/124, tools/ble/phone_link.py and order_bench.py (retarget or delete). Mark verification/phone/tripper-pod.md, ADR-018, protocol/navigation-ble.md superseded; ADR-020 stays; README "answers the RE app as a Tripper pod" changes.

Move out of pod_listen.c first:
1. `link_note_connect/disconnect`, `LINK src=phone ev=connected|disconnect` (from cts_bench.c ~855/890/1026).
2. GATT serialisation `pod_busy()`/`pod_on_phone_idle()` used by cts_bench.c, ancs_alerts.c:691, ancs_capture.c:795, phone_battery.c:71/84 -> one phone-link GATT-idle chain.
3. Advertising name `RE_DISP` + pod UUID (cts_bench.c ~273-300): new name; ANCS solicitation on/off.
4. `pod_local_time()` -> rider clock and day/night theme (gen3_clock.cpp).
5. Seam: `obd_bench_phone_link()` / `obd_bench_navigation()` (obd_bench.cpp:302-316) into `Application::set_phone`/`ingest`.

Retarget: navigation.hpp (decode/ingest are transport-shaped), application.hpp (`phone_connected` -> "K1G session up", BLE gets own flag), gen3_face.cpp `nav_extras()`, gen3_clock.cpp, link_speed.*, gen3_nav_independent_test.cpp, tools/render/gen3_render.cpp, simulator/runtime_fixture.hpp, summarize.py, session.sh, links_summary.py, docs.

Unchanged: maneuvers.inc, cruise_glyph.inc, generate_maneuvers.py, gen3.hpp, gen3_route.hpp, gen3_navigator.hpp and tests, ANCS, CTS, phone_battery.c, NimBLE host. No pod-specific sdkconfig option. ble_frames/ble_bench/ble_peripheral are synthetic bench code.

## Data parity
| Field | Pod | K1G | Status |
|---|---|---|---|
| Maneuver | byte 2 icon | `05/02` glyph 0x00-0x59 | same code space, conflicts below |
| Roundabout exit | 0x0B-0x13, 0x32-0x3A | same + 0x46-0x59 exits 10-19 | parity, gain |
| Distance + unit | bytes 3-5 | `05/04` BE16 + `05/06` unit | parity, different unit bytes |
| "No distance" (>=0xFF00) | seen at depart | not documented | GAP: capture |
| Then maneuver | byte 7 | `05/03` | parity |
| Proximity ring | byte 6 nibble (hypothesis) | none | GAP: compute from distance |
| Remaining | bytes 11-13 | `05/09` + `05/46` | parity |
| ETA | no | `05/08` HHMM | gain |
| Time left | no | `05/0B` DDHHMM | gain |
| Street name | no | `05/01` ASCII <=60 B | gain; never log |
| Rerouting | 0x1C | 0x1C | parity |
| Arrived | 0x00-0x02 at 0 | 0x00-0x02, 0x3C, 0x40 near | CONFLICT 0x3C |
| Route end | 3 s staleness | unknown resend cadence | measure |
| No signal | 0x42 | 0x42 | probable parity |
| Phone battery low | 0x44 | heartbeat `06/04` undecoded | BLE Battery Service covers % |
| Session/sequence | 32-bit, strict order | 8-bit seq + handshake | use handshake as session; no strict order |
| Link | BLE up/down | any packet in 5 s | map to Disconnected/Idle/Stale |

Code-table conflicts (v1 from wazetripper/OpenTripper/Cruizer, K1G from TripperDash++): 0x03/0x04 merge direction swapped; 0x1B, 0x1D-0x20; 0x21/0x22; 0x3C (v1 depart, captured 241 frames 2026-12-05; K1G arrived). Verified on the owner's bike: 0x14, 0x15, 0x32, 0x3C, 0x1C, 0x09, 0x00. Plan: K1G table with evidence column, host tests for conflicts, log raw glyph codes.

## Preserving auto-switch, pull-back, call banner on Nav
No face-logic change (`is_nav` = {Navigation, Hybrid}). Provider must: publish Active only when maneuver, distance and unit are all present (separate K1G records); map session down -> Disconnected, no fresh record -> Idle/Unavailable, silent route -> Stale (20 s grace), 0x1C -> Rerouting; deliver exit (incl. 10-19), distance in metres, a "no distance" marker; staleness window from measured cadence. Replay gen3_route_test scenarios through the K1G provider and mock: they must pass unchanged.

Other: Hybrid unchanged (ETA/time-left placement is owner layout); cruise view unchanged (distance_missing caveat); exits 10-19 need two-digit font coverage; comma-decimal flag `05/0A` (owner decision); link speed: remove Fast/`nav_hold_ms`/`note_guidance` — Slow covers alerts ~0.9 s; phone battery independent of pod (needs BLE link).

## Proposed interface
`mfd::nav::NavState { link_up, Availability {Missing, Fresh, Stale}, optional<Guidance>, received_ms, session }`, `Guidance` with optional fields (maneuver, exit, distance, distance_none, then, remaining, eta, time_left, road [never logged], warning, proximity, rerouting, arrived), `NavProvider::get(now_ms)` implemented by `K1gProvider` and `MockProvider`. One adapter derives `NavigationSnapshot` so existing logic and tests stay. Sockets/RSA stay in board code.

## Ride log
Remove POD lines; keep `LINK src=phone ev=connected|disconnect` and LINKSTAT phone fields (move emitters); add `src=nav` counters; new `NAV link`, `NAV state ... glyph=0xNN dist= then= total= age_ms=` (on change, <=1/s), `NAV stat`; never log road/destination. summarize.py loses its SD time anchor (`what=time detail=HH:MM`) -> new anchor needed; replace RE app section with Navigation (K1G); keep old parsers. Update links_summary.py, session.sh, test fixtures, log-download.md.

## Risks
- R1 (biggest): phone BLE link without the RE app. verification/phone/cts.md: no auto-reconnect ~90 s after Bluetooth toggle, Settings tap needed; RE app currently initiates the connection. Test first (persistent-bond image, no RE app, power-cycle/toggle, with/without `solicit ancs`); fallbacks: minimal advertised identity, or one Settings tap per ride.
- R2: memory with AP + video + both BLE roles; slot size; Wi-Fi-while-moving decision.
- R3: record cadence/staleness: measure on a ride.
- R4: clock/theme lose RE app time; CTS only (needs R1); fallback ETA minus time-left (hypothesis).
- R5: table conflicts: capture then pin.
- R6: keep joystick/call/music unparsed; road/ETA/time-left available for layouts.
- R7: TripperDash++ becomes the only routing app.
- R8: 30 ms nav link interval and RE-app Slowest stall memories moot.

## Order
1. Measure R1 and K1G cadence. 2. Portable NavState/NavProvider, K1G provider + host tests, mock, adapter. 3. Move shared phone-link duties, delete pod files. 4. Retarget face extras, link speed, logs, tools, docs. 5. Measure merged memory and coexistence.
