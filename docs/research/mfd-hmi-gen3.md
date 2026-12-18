# MFD display design language, third generation

**2026-12-03 · design session under Epic A (#50), issues #3 and #7 · design record only: no firmware changed, nothing drawn by LVGL or seen on the panel**

This record is the third-generation design language. It revises the [second generation](mfd-hmi-gen2.md) after the first logged ride. It keeps the Warm minimalist palettes, the night and paper-ground day themes and the clock slot. It changes the layout of every mode, adds a Speed and RPM mode, and lists the evidence the decisions rest on.

The owner reviewed the designs on a private design canvas (artboards at the panel's 466 × 466 px). The [render gallery](mfd-hmi-gen3/gallery.html) redraws those artboards as a standalone page, and the images under [Renders](#renders) are captures of it.

## How to read this record

As in the gen2 record, statements are kept apart:

- **Owner decision**: stated by the owner on 2026-12-03 during the session.
- **Drawn, not discussed**: on the canvas for review; neither accepted nor rejected.
- **Placeholder**: a value used so a layout could be judged. It is not a validated limit.
- **Hypothesis**: a reading of protocol bytes or log data not yet confirmed.

Where this record and the gen2 record disagree, this record is current. Everything it does not mention (palettes, contrast tokens, the clock, the dash for an unavailable value, the read-only Codes rules) is unchanged.

## Evidence used

### Ride log, 2026-12-03

The owner rode with the `live` image (compiled 2026-12-03 19:15) and logged the board over USB with the on-bike session tool, 20:31:32 to 21:35:29 UTC (64 min). The owner's notes in the log: key off, battery 12.58 V at 20:32:00; key on, 12.01 V at 20:32:20; key on and ignition on, 11.94 V at 20:32:42; ride started 20:34:02. The raw log is in the repository as [evidence](../evidence/2026-12-03-ride/README.md) (owner decision, PR #98). Values below were read from it with `tools/bike/summarize.py` and per-PID decoding of the logged raw bytes.

| Use | PID | Readings on the ride | Read interval |
|---|---|---|---|
| Oil temperature | `015C` | 17 → 122 °C; median 99 | 1 s |
| Intake air temperature | `010F` | 18 → 30 °C, rising with engine heat, not ambient | 1 s |
| Battery (adapter `ATRV`) | — | raw 12.4–13.6 V with the engine running; 13.4–14.6 V displayed (`ATRV + 1.0 V`, ADR-016) | 1 s |
| Engine speed | `010C` | 0 → 5,074 rpm; median 1,951 | 1 s |
| Vehicle speed | `010D` | 0 → 102 km/h | 3 s |
| Engine load | `0104` | 0 → 63 % | 3 s |
| Throttle position | `0111` | 15.7 → 47.8 %; never below 15.7 | 3 s |
| Manifold pressure | `010B` | 32 → 101 kPa | 3 s |
| Ignition advance | `010E` | 0 → 43.5° | 3 s |
| Short-term fuel trim, banks 1 and 2 | `0106`, `0108` | −10.2 → +5.5 %; −10.9 → +8.6 % | 10 s |
| Long-term fuel trim, banks 1 and 2 | `0107`, `0109` | +0.8 % and −2.3 %, unchanged all ride | 10 s |
| Fuel system status, monitor status, distance with MIL on | `0103`, `0101`, `0121` | three status codes; MIL off; 0 | 60 s |
| Unsupported | `0105`, `011F`, `012F`, `0142` | coolant, run time, fuel level, ECU voltage | — |

Other observations from the same log:

- **Adapter link.** Up from 20:32:26 until key-off at 21:32:09, with no drop. Lowest internal-heap minimum 77,548 B; OBD task stack high-water mark 4,332 B. No crash.
- **Trouble codes.** Read every 60 s: stored and pending returned no codes; permanent returned no data. This is the first on-bike trouble-code read. It shows the reply path works; it does not exercise a reply that contains codes.
- **Oil warm-up.** Oil passed 60 °C about 7 minutes after the engine started. It rose above 120 °C only in the last minute, idling before key-off (122 °C).
- **Battery check, key on, engine off.** The meter read 12.01 V; the adapter read 10.70 V, displayed as 11.70 V (diff −0.31 V). This one point misses ±0.2 V, but it lies below the 12–14.5 V range the ADR-016 estimate covers, at a key-on transient. The ADR-016 gate, a comparison with the engine running, is still to do; ADR-016 is unchanged.
- **Gear.** RPM divided by speed clusters near 46, 64, 82 and 115 rpm per km/h. Paired samples are up to 3 s apart, so the clusters are approximate.

The ride's navigation data, used for the Navigation and Hybrid sections below:

- **Unit.** Every frame carried unit 1 (m) or 2 (km × 10); the app was set to metric.
- **Byte 6** stepped `00`, `10`, `20`, `30`, `40` at 90, 70, 50, 30 and 10 m before a turn, on each of the three approaches logged from 21:03 to 21:08, and sat at `50` or `60` further out. The [ride record](../verification/phone/tripper-pod.md#first-ride-with-the-unified-image-2026-12-03) describes the same steps; reading it as a proximity cue is this record's design use, not a confirmed meaning.
- **Byte 7** was `FF` while the turn was far and carried the following manoeuvre from about 100 m out, as the ride record also finds (the "then" icon).
- **Bytes 11–13** are the route distance remaining, per the ride record: a big-endian count, then the unit byte (`006D02` = 10.9 km). Here they fell by one count about every 100 m. After a reroute the depart step carries distance `0xFFF6`, apparently "none"; the ride record lists showing it as an open item.
- **App link.** The link dropped often; the ride record attributes most drops to radio loss with the phone and board on opposite sides of the rider's body, and one to a board race fixed by PR #93. Five short drops resumed guidance after 5.0 to 17.5 s; two long ones lasted about 9 and 22 minutes. While connected, frames arrived about every 1.3 s, with one 39 s gap (the board's navigation stale time is 3 s).
- **Not seen:** call alerts and phone warnings.

### Royal Enfield owner's manual

Interceptor 650 owner's manual, part RAM00722/A, dated 16 December 2025, and the technical specification sheet, both from royalenfield.com (read 2026-12-03). They are the current general-market documents, not the 2023 US-model manual, so a figure may differ for this motorcycle:

- No rev limit and no tachometer red zone are stated. The tachometer is described only as showing engine speed.
- Idle 1,200 ± 100 rpm. Maximum power 34.9 kW at 7,150 rpm in the manual, 7,250 rpm on the specification sheet. Maximum torque 52.3 Nm at 5,150 rpm.
- Running-in: at most 4,000 rpm to 500 km, 6,000 rpm to 2,000 km.
- Primary ratio 2.051; gears 2.615, 1.813, 1.429, 1.190, 1.040, 0.962; secondary ratio 2.533; rear tyre 130/70-18 (this motorcycle differs, below).
- 12 V, 12 Ah VRLA battery; alternator 156 W at 1,100 rpm. The stock low-voltage lamp stays lit if the battery is below 12 V and not charging once the engine runs.

The owner reports that this motorcycle runs a 140/70-18 rear tyre, not the manual's 130/70-18: a nominal diameter of 653 mm against 639 mm.

From the ratios and the nominal diameter, engine speed per road speed in gears 1 to 6 is about:

| Rear tyre | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|
| 130/70-18 (manual) | 112.8 | 78.2 | 61.6 | 51.3 | 44.8 | 41.5 |
| 140/70-18 (fitted) | 110.3 | 76.5 | 60.3 | 50.2 | 43.9 | 40.6 |

This is arithmetic, not a measurement, and it gives true road speed. The display's speed comes from the ECU (`010D`), which uses its own calibration and need not know the tyre changed. The ride's four clusters (46, 64, 82, 115 rpm per km/h of ECU speed) sit closer to the 130 row and fit gears 1, 2, 3 and 5 within about 5 %; gears 4 and 6 were not isolated. A gear indicator should therefore take its thresholds from logged rpm and ECU speed, not from the tyre size.

## Telemetry mode

Owner decisions unless marked.

| Topic | 2026-12-03 decision |
|---|---|
| Hero numeral | Removed. Every metric is treated alike: four equal tiles per page, in a 2 × 2 grid. |
| Tile | A header with the icon and the unit side by side, and the number below. |
| Icons | An icon only where an ISO or familiar symbol exists: oil temperature (the ISO oil-can-and-thermometer symbol), intake air temperature, battery, ride time. RPM and speed show only their unit. Metrics with no standard symbol use the standard abbreviation as text: `LOAD %`, `TPS %`, `MAP kPa`, `ADV °`, `STFT 1 %`, `STFT 2 %`. |
| Pages | Page 1, health: oil, intake, battery, ride time. Page 2, riding: RPM, speed, load, throttle. Page 3, tuning: MAP, ignition advance, short-term trim bank 1, short-term trim bank 2. Accepted "for the time being". |
| Left out of the rotation | Long-term trims, fuel system status, monitor status (MIL). Possibly a health view in the Codes mode later; not decided. |
| Rotation | Every 10 s per page (owner, 2026-12-13; 5 s from 2026-12-03 to 2026-12-13, and 10 s in gen2). No holds of any kind: the hot-oil, lost-link and stale-ECU holds are removed. |
| Manual paging | A horizontal swipe pages 1 ↔ 2 ↔ 3, wrapping. It pauses the rotation, which resumes after a quiet spell (30 s, placeholder) or when Telemetry is entered again. This replaces "no manual paging; the horizontal swipe does nothing". |
| Oil colour | The tile keeps blue below 60 °C, green in range and red above 120 °C. The owner accepted these edges for tile colour on 2026-12-03 ("the current limits are fine"). They drive colour only, not a warning or a hold. |
| Oil chips | All removed (`OIL HOT` and its relatives). |
| Lost engine data | `NO ADAPTER` and `ECU STALE` merge into one rider-facing state, shown by an ECU-chip icon in the alert colour. Affected tiles show a dash. The battery tile keeps its value when only the ECU is silent, because `ATRV` comes from the adapter. Rotation continues. The serial log still records which cause it was. |
| Ride time | Drawn, not discussed: it counts on the board's clock and keeps counting while engine data is lost. |

## Speed and RPM mode

A new mode on the vertical swipe. The cycle becomes Telemetry, Speed and RPM, Hybrid, Navigation, then Codes while codes exist. The position of the new mode in the cycle was drawn, not discussed.

| Topic | Decision |
|---|---|
| Layout | Owner decision: layout A. Speed in large blocky bold digits; RPM digits below it; a 30-segment RPM arc around the rim, 270° wide, open at the bottom. |
| RPM scale | 0 to 9,000 rpm, matching the stock tachometer's scale as the owner reported it. The arc's warning zone starts at 7,000 rpm (placeholder; the manual states no rev limit, and the running-in limits of 4,000 and 6,000 rpm are not reflected). Both are settings. |
| Charge meter | An old-school C/D needle meter in the lower half, its pivot below the panel edge so only the scale and the top of the needle show. |
| Meter input | Owner decision: the needle follows a moving average of the corrected battery voltage (window about 10 s, placeholder), not instantaneous readings and not current, which the adapter cannot measure. The ±0.2 V meter check is not a blocker for this meter. |
| Meter scale | Owner decision: neutral at 12.5 V. Ends at 12.0 V (D) and 14.6 V (C), placeholders. |
| Read rate | The mode wants speed and RPM about 4–5 times a second. Owner decision: settle the rate on the bike. Whether the adapter link sustains it is not measured. |
| Font | Orbitron in the drawings, a stand-in. A blocky font for the board needs its licence checked and only its digits embedded. |
| Gear indicator | Feasible from RPM and ECU speed, with thresholds calibrated from ride logs rather than the tyre size; not placed in any layout. Fifth and sixth gear are about 8 % apart, which needs speed and RPM sampled together. |

## Navigation mode

Owner decisions unless marked:

- **Turn.** A large arrow in the accent colour with no caption text; the distance in large numbers with a small unit.
- **Proximity ring.** Five segments around the rim fill as the turn nears, driven by byte 6 (see Evidence). Far from a turn the ring is empty.
- **"Then" hint.** A small icon of the following manoeuvre beside the arrow, shown when byte 7 carries one.
- **Roundabouts.** The exit number sits beside the roundabout icon, large, with a small `EXIT` label. The "then" hint then moves to its own line below the distance.
- **Bottom line.** A destination flag and the route distance remaining from bytes 11–13. A "none" distance (any count from `0xFF00` up; `0xFFF6` and `0xFFE0` seen) shows as a dash, following the unavailable-value rule. Whether the app can switch this field to time or ETA is not known. Size (owner, 2026-12-06): with the footer label gone from `live` (#137), the distance is drawn at 30 px instead of 23 px, centred on the same line. **Phone states as icons (owner, 2026-12-06).** "Phone battery low" read as too much text, and at 30 px it would not fit the circle at the Hybrid bottom line (about 298 px against 250–280 px). Phone states are now icons only, drawn in place of the flag before the distance, so the distance stays visible: phone battery low (the phone-style battery icon, unlike the vehicle battery icon of the Hybrid tile) and no mobile data in the alert colour, and reconnecting (crossed-out phone) in the secondary colour. With no distance the icon stands alone. Phone offline adds nothing to the bottom line, because the screen already shows the large crossed-out phone. The words `Phone battery low`, `No mobile data`, `Reconnecting` and `Phone offline` are gone from the face and its fonts.
- **Calls and phone warnings.** An incoming call, no mobile data (`42`) and low phone battery (`44`) briefly take over the bottom line. None was seen on the ride. `42` and `44` are from the community notes cited in the [pod record](../verification/phone/tripper-pod.md#community-icon-table-2026-12-03); the incoming-call frame is not yet documented in this repository.
- **Phone dropout.** The last instruction stays on screen, greyed, with `Reconnecting`, for a grace period, then the screen shows phone offline: a crossed-out phone, a dash and a dimmed ring. A stale instruction is never kept beyond the grace. Grace length: 20 s proposed from the ride's drops, not confirmed. Also proposed, not confirmed: apply the same grace when the app goes silent while connected, in place of `Guidance expired` after 3 s.
- **Units.** Navigation shows the unit the app sends. The owner switched the app to imperial on 2026-12-03; units 3 (mi × 10) and 4 (ft), from the community notes, have not yet been seen from this app. Whether the board's own speed and temperature units follow the app is open.

## Hybrid mode

Owner decisions:

- Navigation is primary and telemetry secondary.
- The turn sits on top, with the arrow and distance about twice the size of the tiles, and the same rim proximity ring.
- Below a thin rule, two smaller tiles: oil and battery, with their range colours.
- The bottom line is the destination flag and trip figure; calls and phone warnings take it over as in Navigation.
- The layout uses the full height of the circle.
- **Relayout (owner, 2026-12-05).** The lower band below the tiles was mostly empty. The rule, the oil and battery tiles and the bottom line move down 23 px (rule at y 282 instead of 259), and the turn row's centre moves from y 160 to 172. The row's width, not its height, had limited the arrow: with the "then" icon beside the distance, the arrow was 130 px. The hint (`THEN`, or `NEXT` in cruise) now stacks under the distance, so the arrow takes the width, up to 170 px. Roundabouts keep their one-row layout, with the following manoeuvre on the bottom line. The tiles stay at two, oil and battery (owner).

## Cruise view (owner decisions, 2026-12-05)

**Problem (owner, from riding).** The app sends the next manoeuvre as soon as the previous one is done. After a turn followed by a long straight, the face showed, for example, "right, 9.6 mi" as a large turn arrow, which reads as "turn now".

**Decision.** While the next turn is far away, Navigation and Hybrid draw a road-ahead glyph (two edges converging, dashed centre line, secondary colour) where the arrow goes. The coming turn appears in the corner slot in the accent colour, labelled `NEXT`. The distance and bottom line are unchanged. The owner chose this glyph (option A) over a dimmed straight arrow and a distance-first layout, after mockups. It is deliberately unlike the app's own straight arrow (`09`), so a real "straight on at this junction" never looks like cruising.

**Hand-over rule.** The turn arrow replaces the road glyph at whichever comes first: about 60 s to the turn at the current ECU speed, or about 1 mi (1609 m). With no fresh, valid speed, or below 5 km/h, the distance alone decides. Once a step has shown its turn arrow it keeps it until the app moves on to another step (another manoeuvre or exit, or a distance more than 400 m larger), so a change of speed never flips back. A straight instruction, a missing distance or the app's "none" distance (`0xFF00` and up) never cruises. The greyed reconnect screen keeps the last decision. Logic: `mfd::gen3::CruiseGate` in `firmware/include/mfd/gen3.hpp`, tested in `firmware/test/gen3_test.cpp`.

**Why time and distance.** Google and Apple publish nothing on when they switch to a turn prompt. Published engines all scale the lead with speed, but for the spoken cue, not a screen change: Valhalla (about 15 s alert, 5 s instruction, from a code diff), HERE SDK (default 18 s; 1300 m highway default for cars), OsmAnd, and Waze (time-based timing, spoken as a distance). FHWA-RD-98-057 chapter 5 (figure 5-2, from Ross, Vaughan and Nicolle 1997) gives, with v in km/h and distances in metres: preferred minimum 1.637v + 14.799, ideal 1.973v + 21.307, preferred maximum 2.222v + 37.144. These time the final spoken instruction for a turn onto a side road, about 9–11 s ahead. The guideline says other manoeuvres such as freeway exits "should be studied separately", and that distances for visual-only messages may need increasing. No government or standards body found publishes navigation timing for high-speed exits. The closest official figures are advance guide signs: MUTCD 2009 §2E.33 (1 mi and ½ mi, 2 mi optional) and UK motorway signs (1 mi and ½ mi). At 70 mph, 1 mi is about 51 s, which is consistent with the rule above. The owner's direction (2026-12-05): the FHWA rules apply to city riding below about 60 mph; highway figures need more research before anything beyond this hand-over is built.

**Not established.** Both thresholds are placeholders until a ride with a long straight followed by a turn. A final "turn now" emphasis based on the FHWA preferred maximum was discussed but not decided or built. The layout was checked off-board with a renderer that uses the board's own font bitmaps, icons and glyphs and copies LVGL's label placement; it has not been seen on the panel, and the day palette was not rendered.

Drawn, not discussed: the "then" hint beside the distance, with the turn shrinking to make room; at a roundabout the exit number takes that space and the "then" hint moves to the bottom line; with the phone offline the turn area shows the crossed-out phone and a dash while the tiles stay live; temperatures in °F.

## Route start and per-turn pull-back (owner decisions, 2026-12-13)

Agreed in a voice discussion on 2026-12-13 and implemented as written (`firmware/include/mfd/gen3_route.hpp`; tests `firmware/test/gen3_route_test.cpp`; verification [verification/rides/route-switch-2026-12-13.md](../verification/rides/route-switch-2026-12-13.md)). Placeholder values stay placeholders: the 1 mi / 60 s handover of the cruise view and the 20 s grace.

- **Route start.** Guidance goes `Live` after `Status` or `Offline`: a route already running at boot, or the link returning after the 20 s `Reconnecting` grace has run out. Not a start: the link returning inside the grace, the app moving to its next step, or a reroute (the `Rerouting` state between two `Live` spells does not end the route; this is how the implementation reads "a reroute").
- **On start** Telemetry, Speed and RPM and Codes switch to Navigation. Navigation and Hybrid stay.
- **Route end.** Nothing switches.
- **Per turn.** During a route, a rider on Telemetry, Speed and RPM or Codes is pulled back once per step to the last-used nav screen (Navigation or Hybrid; per route; Navigation unless the rider was on Hybrid at the start), at the cruise-to-turn-arrow handover. A step already inside that range when it arrives is pulled at once. A rider who swipes away again during the same step stays there until the next step. Navigation and Hybrid are never pulled off. Steps are told apart as `CruiseGate` does (maneuver or exit change, or a distance that grew by more than 400 m), so a distance that drops out and returns counts as a new step.
- **Calls during a route** (phone alerts build only): see [phone-alerts.md](phone-alerts.md#call-banner-during-a-route-2026-12-13).

## IMU radar (owner decisions, 2026-12-13)

A new mode, **Radar**, as the **sideways page of Speed and RPM** (owner, 2026-12-13): a Left or Right swipe on Speed and RPM goes to it, and on Radar back; the vertical cycle stays Telemetry, Speed and RPM, Hybrid, Navigation (and Codes when codes are present) and skips it, and a vertical swipe from Radar goes where one from Speed and RPM would (Up to Hybrid, Down to Telemetry). The route auto-switch treats it like Telemetry and Speed and RPM: a route start and the per-turn pull-back may leave it, and it has no call banner (host-tested in `gen3_route_test.cpp`). Design record and axis chain: [ADR-023](../adr/README.md#adr-023--imu-radar-lean-from-sensor-fusion-the-axis-chain-and-a-tilt-calibration) and [verification/board/imu-radar.md](../verification/board/imu-radar.md). Renders: `mfd-hmi-gen3/imu-radar-2026-12-13/` (synthetic motion through the real chain, not a bike).

- **One screen, a friction circle.** Horizontal: lean left and right in degrees. Vertical: acceleration up, braking down, in g. Concentric rings at 15, 30 and 45 degrees and 0.25, 0.5 and 0.75 g (one circle each, since the outer ring is 45 degrees and 0.75 g), a thin zone ring at 80 % of the outer radius (the red threshold). Ranges, ring count, the threshold, the trail time (2.5 s at one point per 100 ms) and the output smoothing are PLACEHOLDERS in one struct (`mfd::radar::Config`). No speed or GPS input.
- **A live dot with a fading trail and a peak envelope.** The envelope is the furthest the dot has been in each of 36 directions (10 degrees each), drawn as a thin outline of dots joined where neighbours are populated. The dot and the trail are the accent colour; the dot and a peak number turn the alert colour at 80 % of the range. A dot past the range stops on the outer ring.
- **Four ride peaks as numbers at the ends of the axes** (Liberation Sans Bold 28 px): top the most acceleration (g), bottom the most braking (g, positive), left and right the most lean to each side (degrees, positive). No axis labels, no centre readout. **No clock on this screen** (owner, 2026-12-14), so the rings are centred and 170 px in radius (the first version's were 120 px, offset down); the left and right peak numbers are turned a quarter turn (left reads bottom to top, right top to bottom) in a column at each edge, drawn through two small canvases because LVGL's object transform did not draw text in the host renders (3 buffers of 4.9 KB from the LVGL heap, redrawn only when a number changes; not yet seen on the panel); a phone alert over the radar still shows the clock. A small status line under the middle says `NO IMU` (no sample yet) or `NO DATA` (none for 500 ms); **uncalibrated shows nothing** (owner, 2026-12-14: it must not take screen space; `tilt` on the console says whether a calibration is in use). All wording is placeholder.
- **Lean comes from sensor fusion** (accelerometer and gyro), not from lateral g: in a steady corner the bike-frame lateral acceleration is about 0. Longitudinal g is the forward acceleration with gravity's share (from pitch) removed.
- **Rides.** A ride ends once the engine has been off for 45 s (link speed's constant `link::engine_off_hold_ms`); the next engine-running moment starts a new ride and clears the peaks. Between the two the peaks stay on the face and are not updated. With no RPM ever (no adapter) the peaks reset per boot.
- **Refresh.** The face still renders once a second; while the mode is Radar a 100 ms timer hands the newest view to the face and redraws only the dot, trail and envelope area it touches (`gen3_face_radar_tick`). On the host a tick touches 0.6 to 5.2 % of the screen (render log in the verification record); the panel's cost for those areas is not measured.
- **Placeholders the owner will set:** every range, the threshold, the trail, the status wording, whether the warning lamp should show here (it does not), and how a message alert is drawn (the takeover, as on Telemetry).

## Renders

Each tile is the 466 × 466 panel at actual pixel size; the thin ring marks the panel edge in the gallery only. All values are illustrative, chosen from the ranges of the 2026-12-03 ride. Text is Arial; the Speed and RPM digits use Arial Black in place of the canvas's stand-in blocky font.

**Night**

![Night: telemetry pages](mfd-hmi-gen3/night-telemetry.png)

![Night: Speed and RPM mode](mfd-hmi-gen3/night-speed.png)

![Night: full navigation](mfd-hmi-gen3/night-navigation.png)

![Night: hybrid](mfd-hmi-gen3/night-hybrid.png)

**Day, paper ground**

![Day: telemetry pages](mfd-hmi-gen3/day-telemetry.png)

![Day: Speed and RPM mode](mfd-hmi-gen3/day-speed.png)

![Day: full navigation](mfd-hmi-gen3/day-navigation.png)

![Day: hybrid](mfd-hmi-gen3/day-hybrid.png)

To redraw them, open `docs/research/mfd-hmi-gen3/gallery.html` in a browser; it needs no build step and no network. Add `?sheet=telemetry` (or `speed`, `navigation`, `hybrid`) for one sheet and `&theme=day` for the day palette. The images were captured on 2026-12-03 with headless Microsoft Edge on Windows at 2490 px wide and device scale 1.

In Hybrid at a roundabout, the exit number and the distance sit side by side (`2` and `400 ft`). The owner judged this clear enough as drawn (2026-12-03).

## Effect on the gen2 record and the firmware

Superseded in the [gen2 record](mfd-hmi-gen2.md): the 132 px hero and the Oil page layout; "RPM is not shown as a number" (RPM now appears on telemetry page 2 and in the Speed and RPM mode); the 10 s dwell; all rotation holds; "no manual paging"; the oil chips; the separate `NO ADAPTER` and `ECU STALE` words; the Engine and Fuel and ignition list pages; the Navigation and Hybrid layouts, including the maneuver captions; and the instruction not to ship the 60 and 120 °C edges, which now drive tile colour only.

Not decided, so unchanged from gen2: the `ENGINE OFF` state, which now has no exception slot to sit in on the tile pages. The battery check above does not change ADR-016.

## Implementation status

The owner authorized implementing gen3 on 2026-12-03, in reviewed PRs on top of the SD-card logging image.

- **Portable logic, host-tested (first PR):** `firmware/include/mfd/gen3_navigator.hpp` (mode cycle with Speed and RPM, rotation at 10 s a page since 2026-12-13 (5 s before), horizontal paging with the 30 s pause, no holds) and `firmware/include/mfd/gen3.hpp` (one "no engine data" state, ride time, the RPM arc segments, the averaged charge needle). Tests: `firmware/test/gen3_test.cpp` and an independent black-box suite, `firmware/test/gen3_independent_test.cpp`. Nothing is drawn yet; `live` still draws gen2.
- **IMU radar (2026-12-13, in a pull request, not merged):** see the section above.
- **Gen3 face in `live` (second PR):** `firmware/waveshare/main/gen3_face.cpp` draws the three Telemetry pages and the Speed and RPM mode. Hybrid, Navigation and Codes are still drawn by the gen2 face until the third PR.
  - Fonts: Liberation Sans Bold as gen2. The Speed and RPM digits use Orbitron Black (owner decision, 2026-12-03; OFL notice in `firmware/waveshare/main/font-notices.txt`). Both are generated by `tools/fonts/gen3_fonts.py` from `firmware/include/mfd/gen3_text.hpp`.
  - Icons: `tools/icons/gen3_icons.py` makes them from the gallery's SVGs.
  - The display model gains vehicle speed (`010D`) and the bank-2 short-term trim (`0108`). Speed shows in mph when miles are selected.
  - On the bench on 2026-12-03 the owner judged the flashed face to look right. That covered the Telemetry pages, paging and the Speed and RPM mode, on bench power with no adapter, so engine values were dashes.
  - Not drawn on the gen3 screens: the trouble-code count pill.
- **Navigation and Hybrid (third PR):** `gen3_face.cpp` now draws both; only Codes was still drawn by gen2 (until 2026-12-13, below).
  - Extras from each app frame: the "then" maneuver, the proximity step, the route distance remaining, units, and "no distance" (`0xFF00` and up). Extracted by `mfd::pod::extras_from`; the board keeps the latest in `pod_nav.cpp`.
  - Phone warning frames (`42`, `44`) take the bottom line for 5 s (placeholder) and leave the last guidance in place. The incoming-call frame is not documented, so calls are not shown.
  - Short phone drops keep the last instruction greyed for 20 s (placeholder), with its units, "no distance" and a dimmed ring (`mfd::gen3::GuidanceHold`). A silent but connected app gets the same grace. After the grace, or with no guidance to hold, it shows the app's headline ("Guidance expired"); only a lost link shows "Phone offline". A recent phone warning takes the bottom line in every state.
  - Navigation distances follow the units the app sends.
  - Arrows reuse the earlier faces' maneuver masks.
  - The owner judged both screens to look right with a route running in the app on the bench, 2026-12-03.
- **Choices the record left open, made in code as proposals:**
  - a swipe to the left shows the next page;
  - the pause runs 30 s from the last horizontal swipe;
  - after a pause, rotation restarts with a fresh dwell on the current page;
  - ride time starts when the engine is first seen running after boot, and shows `34:12` under an hour, `1h04` from an hour;
  - the needle averages displayable voltage readings over the last 10 s.

- **Bike status (2026-12-10, proposed in a PR, not merged).** The warning light, the fuel system loop and the trouble codes are drawn on the gen3 face: a lamp in each mode's free space, the loop on the Tuning page and a Codes page in the Telemetry rotation while codes exist. This revisits "left out of the rotation" above at the owner's request. Placement, states and off-board renders: [verification/obd/bike-status.md](../verification/obd/bike-status.md) and `mfd-hmi-gen3/bike-status/`.

- **Telemetry glance (owner, 2026-12-13, voice design session; in a pull request, not merged).** On the bike, reading four values in 5 s was too hard. Changes, each as the owner approved it from host renders:
  - the rotation dwell is a flat 10 s (`Navigator::default_dwell_ms`); the Navigator reports the time left on the page (`page_left_ms()`);
  - the time left on the page is an arc on the upper half of the rim, every Telemetry page including Codes: a track in the off colour from 180° to 360° (LVGL degrees, 0 = 3 o'clock, clockwise), radius 229, width 5, and over it the secondary colour from 180° to 180° + 180° × (time left / dwell), so it drains clockwise from its right end. The fraction is in whole seconds, so the arc changes once a second. While manual paging has paused the rotation only the track is drawn (the fill is kept in the off colour so the scene keeps its primitives); an owner decision on that is open;
  - tile values are 64 px (`gen3_l64`, Liberation Sans Bold: digits, `.`, `:`, `+`, `h`, the dash and the minus; the letters the 56 px font carried are not needed on tiles); headers stay 23 px. Tile rows are at y 168 and 313, headers 56 px above the row centre, values on a 68 px line, the bottom status row at y 390 and the ECU chip 8 px above it. The 56 px font stays for the trouble codes on the Codes page only and carries only their glyphs;
  - the loop text is 19 px (it was 23 px). When the lamp and the loop text show together (Tuning), the loop text is centred on the status row and the lamp and its count centred 26 px below it; otherwise one centred row as before. This also removes an overlap of the two in the previous layout (Tuning, lamp on, `CLOSED LOOP FAULT`);
  - renders: `docs/research/mfd-hmi-gen3/telemetry-glance-2026-12-13/` (`telemetry-*`).

- **Image cleanup (owner, 2026-12-13, in a pull request, not merged).** The gen2 face is gone: the Codes mode draws the gen3 Codes page, held as a mode of its own (no page timer, so no rim arc; the clock, the missed-call badge, the status row and the bench label stay). Every screen uses the two gen3 font families at the sizes it had; the sizes gen3 borrowed from gen2 (76, 44, 42, 14, and the 23 px glyphs) are gen3 fonts now, and the maintenance screen, the alert sender names and the badge count are Liberation Sans Bold instead of Montserrat. Measurements and renders: [verification/display/image-cleanup.md](../verification/display/image-cleanup.md), `research/mfd-hmi-gen3/image-cleanup-2026-12-13/`.

- **Night-ride changes (owner, 2026-12-12, in a pull request, not merged).** After the 69.6 min night ride: (1) the main distance and the bottom line show the unit the RE app sends (`0.4 mi`, feet rounded to 10 ft) instead of the board's conversion of metres; (2) roundabouts get a new icon ("option B": ring, entry stem and a short exit arrow, drawn from arcs and lines, exit direction guessed from the exit number until proper exit numbering exists) and Hybrid is relaid out: the icon fills the left area from under the clock to the rule, the exit number sits in the pocket left of the stem with a small EXIT label, the distance stays in a fixed place; Navigation keeps its layout with the new icon; (3) the bike's `0103` values `44`, `21` and `65` get their own short loop texts as inferences. Details, renders and the unverified list: [verification/rides/night-ride-build-2026-12-12.md](../verification/rides/night-ride-build-2026-12-12.md) and `mfd-hmi-gen3/night-ride-2026-12-12/`.

Firmware today implements the gen2 record. Implementing gen3 is a feature change, and the hardware-validation freeze applies until the owner lifts it.

## Not established

- How any of this looks on the panel, in sun or at night, and its LVGL refresh time, memory and glyph coverage.
- Every navigation byte meaning marked hypothesis, and units 3 and 4 from this app.
- The battery correction with the engine running.
- Whether the adapter link sustains the Speed and RPM read rate.
- The bank-to-cylinder mapping of the fuel trims (likely one bank per cylinder; unconfirmed).
