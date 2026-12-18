# Board as a Tripper pod for the official Royal Enfield app: bench result (2026-12-02)

Scope: #7 (navigation). After native Google Maps proved unusable over ANCS ([ANCS record](ancs.md)), the owner chose a Beeline-style design: turn-by-turn from the phone, no projection. This record tests whether the board can stand in for the original Royal Enfield Tripper pod, so the official Royal Enfield app does the routing and sends directions to the board.

Bench only: the board on USB, the owner's original Tripper on bench power, the owner's iPhone 15 Pro (iOS 26.6.1) with the Royal Enfield app, stationary throughout. Times are Pacific on 2026-12-02. Raw PacketLogger traces, board logs and screenshots stay private. They contain device addresses, the pod's identifier string and routes. This record holds only protocol structure.

**Summary.**
- The official app paired with the board as a Tripper pod and sent it live navigation frames.
- It reconnects to the board without a PIN after board power cycles and after the app was force-quit and reopened.
- The board's clock now comes from the app's set-time frame.
- Since 2026-12-03 the app's navigation frames reach the gen2 face through a portable, host-tested translator ([Navigation on the face](#navigation-on-the-face-2026-12-03)). No maneuver is confirmed yet, so the face shows "no guidance", never a guessed arrow.
- Not yet done:
  - decoding navigation fields beyond the first captured maneuver (needs the [turns capture](../../HANDOFF.md#tripper-pod-stand-in-handoff-7));
  - Android.

## Method

1. **Desk study** of public Tripper-pod projects (wazetripper and Tripper-Plus, Apache-2.0; Cruizer, GPL-3.0; others unlicensed). Facts only, no code copied. Every project drives the real pod from its own app; none tested a stand-in pod against the official app.
2. **Original pod, nRF Connect** (no writes):
   - name `RE_DISP`;
   - advertised service `01FF0100-BA5E-F4EE-5CA1-EB1E5E4B1CE0`;
   - GATT: 0x1800, 0x1801 and that service, with one characteristic `01FF0101-…`, Write Without Response only, no Notify.
3. **PacketLogger traces** (Apple Bluetooth logging profile, live iOS trace) of the official app with the original pod: a resume session, then a fresh pairing.
4. **`pod` bench image** (`live` + ANCS capture + `MFD_POD_LISTEN`), iterated on the bench until the app completed pairing. The final image was built from `a49df0f` plus the changes this commit adds (manifest `dirty=true`): app 2,095,872 B, SHA-256 `ec2d3aa1fcec0a2ebb07a2b459bad4b71f1b28451144e85f04f795e3bcb31743`, flashed at 0x10000 with `nvs` kept. See [firmware/waveshare/README.md](../../../firmware/waveshare/README.md#tripper-pod-in-live).

## Protocol as observed (official app ↔ owner's pod and board)

- **Link.** No SMP pairing and no encryption on any pod link.
- **Pod replies.** The phone hosts a mirror service with the same UUIDs (characteristic properties 0x84). The pod discovers it as a GATT client and writes its replies there with Write Command.
- **Frames.**
  - Every frame is 20 bytes: 18 payload bytes plus CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over bytes 0–17, big-endian in bytes 18–19.
  - All captured frames in both directions verify.
- **Fresh pairing** (captured with the original pod, then reproduced by the board):
  1. app `21 01`: the pod shows a 6-digit PIN;
  2. app `20` + 6 ASCII digits: the pod replies `20 01`;
  3. app `50 hh mm` (set time; hour byte bits 7–6 the half of the day, `10` PM and `01` AM, bits 5–0 the 12-hour hour; see [Time frame](#time-frame));
  4. app `03 00`: the pod replies `03 12 10 01`;
  5. app `30 00`: the pod replies `30` + a 9-character ASCII identifier.
- **Resume** (app already paired): `21 00`, `50 hh mm`, `30 00` (identifier reply).
- **Navigation.**
  - First frames: `10 45 3C 00 00 01 40 15 00 00 12 00 C8 01 …`, then the same with `00 96 01` in bytes 11–13. That is the depart icon `3C`, unit 1 (metres), and next icon `15` (right).
  - Resent every 1.3–1.4 s while stationary.
  - Byte 1 is `45` here, against `11` in the public projects; its meaning is unknown.
  - The link stayed up 49 s with no frames before navigation began.
- **After link loss.** After the phone's Bluetooth was turned off and on, the original pod was not seen advertising again, and the app could not reconnect until the pod was power-cycled.

## Board results

| Test | Result |
|---|---|
| App lists the board in its Tripper Pod screen | PASS (`RE_DISP`) |
| PIN pairing | PASS: `21 01` → PIN on the board → `20` + PIN → `20 01` |
| Pairing completes, app shows paired | PASS, once the board answered `03 00` as captured. Before that, the app dropped the link 33–40 s after `03` (three tries) |
| Navigation frames reach the board | PASS: frames at 1.3–1.4 s intervals, all CRC-valid |
| Reconnect after board reflash or replug, app running | PASS: resume with no PIN, 4.4–4.5 s after board power-up |
| App force-quit, board power-cycled, app reopened | PASS: no link while the app was closed; reconnected with no PIN about 8 s after the app opened |
| App force-quit, board powered | The link ended at once (reason 0x213); the board kept advertising and kept showing the time |
| Clock from the app's `50` frame | PASS: the face showed the app's time after reconnects (owner-confirmed on screen); log `22:56`, `22:57`, `22:59` matched the PC clock |

### Defects found and fixed

1. **Advertising stopped while the iPhone was linked** (system-level link for CTS), so the app could not discover the board. The board now keeps advertising while linked.
2. **iOS system pairing prompt.**
   - The board's CTS client started Bluetooth pairing after an encryption rejection. iOS showed a system PIN prompt alongside the app's own PIN, and the SMP timeout ended the link.
   - In this variant the board never initiates security. A system-level bond also made the app report "Already connected", so the iPhone must forget the board in Settings > Bluetooth first.
3. **Missing version reply.** The app needs `03 12 10 01` after the PIN; this was taken from the real pod's pairing capture.
4. **No clock in pod mode.**
   - Without encryption, CTS cannot be read.
   - Owner decision (option 1): show the app's local time while no trusted time exists. It is not written to the RTC: no date, seconds or zone.
   - It may lag up to 59 s, and it is lost at power-off until the app reconnects.

## Navigation on the face (2026-12-03)

Bench, stationary, same phone and app; board on USB with no Vgate (so the face also shows its no-adapter exception). Times Pacific, 2026-12-02 23:50 to 2026-12-03 00:16.

**Design.**
- `firmware/include/mfd/pod_navigation.hpp` validates the CRC, splits a `10 …` frame into raw fields and translates it to the project's v1 navigation frame ([protocol](../../protocol/navigation-ble.md)).
- At the time of this run, a maneuver was shown only when its icon and unit were listed in `confirmed_interpretation`, which was empty, so every navigation frame became "unavailable". Superseded on 2026-12-03, see [Community icon table](#community-icon-table-2026-12-03).
- The pod link is the application's phone link, opened with every-state freshness: whatever the app last sent goes stale 3000 ms after the last frame, and a disconnect shows the phone as offline at once.
- `live` and `ancs` do not compile the pod path. Their apps grew by 32 B and 48 B against `99f9bc2` (2,077,824 → 2,077,856 B; 2,089,760 → 2,089,808 B), from the freshness option in the shared `Navigation` class; their default behaviour is unchanged (host test).

**Image.** `firmware/build.sh pod` from `99f9bc2` plus the changes this commit adds (manifest `dirty=true`): app 2,098,096 B, SHA-256 `0a9f258c86141b6cf6153d36ba25da5cc8f157ffebc9c2706cbf9220d7c01a51`, ELF `d82d44e03d0a015cf374eca51c26e9e559d592c071820516d53db730c6d4e8da`, flashed at 0x10000 with `nvs` kept. The first two runs used earlier builds of the same change without the overlay and time fixes below.

**Host tests.** `g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include` (13.3.0, in the ESP-IDF container): `pod_navigation_test` (CRC, field split, translation with test-only meanings, unknown icon and unit give unavailable, application end-to-end with staleness and disconnect, set-time hour byte), `navigation_test` and `application_test` passed.

| Case | Face (owner) | Log |
|---|---|---|
| App linked, no route | "No guidance / Route unavailable" | link up, time set |
| Route started, stationary | "No guidance / Route unavailable" | 61 navigation frames, all CRC-valid, each `applied=unavailable` |
| Route ended in the app | "No guidance / Guidance expired" | no frame after the last navigation frame |
| App force-quit | "Phone offline / Navigation unavailable" | link ended, reason 531 (0x213); advertising resumed |
| App relinked after midnight, fixed image | current time, footer clear | `time detail=00:15` |

**Observations.**
- Ending a route sends no idle, arrived or other frame: the app stops writing. Staleness is therefore what clears the face.
- Navigation frames to a second destination kept the depart icon `3C`, distance 0, unit 1, next icon `15` and `b10` `12`; bytes 11–13 were `00 1F 02` (the first capture had `00 C8 01` then `00 96 01`). Their meaning is still a hypothesis.

### Time frame

The board refused `50 4C 08`, sent at 00:08 local, so the face showed no clock. Hour bytes seen so far: 0x89 at 9:52 PM, 0x8A at 10:3x PM, 0x8B at 11:51 PM and 0x4C at 12:08 AM. They fit bits 7–6 = half of the day (`10` PM, `01` AM) and bits 5–0 = the 12-hour hour, with midnight sent as 12 AM; `pod_time_hour24` in `pod_frame.h` now decodes that and refuses any other half code or hour. 12 PM (expected 0x8C) and morning hours are not yet captured.

### Display fixes

- The "POD connected" and "POD linked" overlay covered the face's footer label. The overlay now shows only the pairing PIN; the Navigation screen already shows the link state.

## Open

- **Navigation fields.** Only the depart icon and one right-turn next icon were captured, stationary. A capture with real turns, roundabouts, a reroute and arrival is needed to decode bytes 1, 3–4, 6, 8–13.
- **12 PM** and morning hours in the time frame (12 AM captured).
- **Pairing lifetime.** Whether the app or iOS ever expires the remembered pod. The board stores no pairing state; the app recognises its static identity address.
- **The owner's original pod** must be paired again in the app to be used with it.
- **Android** (OnePlus 6), and the official app's terms on interoperability. Nothing was found; no conclusion is drawn.
- **Board state.** The board is left on the `pod` image of [Navigation on the face](#navigation-on-the-face-2026-12-03) (app SHA-256 `0a9f258c…`).

## Community icon table (2026-12-03)

Owner decision: use the community-documented table as the working default and correct only what a ride or capture contradicts, without proving each icon first.

- **Sources.**
  - wazetripper `docs/PROTOCOL.md` (Apache-2.0): the navigation frame layout and section 6 icon codes.
  - OpenTripper: left-hand roundabout exit codes `0B`–`13`, photographed.
  - Cruizer: units 3 (mi × 10) and 4 (feet).
  - Facts only; no code copied.
- **Mapping** (`community_interpretation` in `firmware/include/mfd/pod_navigation.hpp`):
  - Straight `09` and depart `3C` → straight; left `14`; right `15`; slight left `18`, slight right `19`.
  - Roundabout base `0A` (clockwise) and `31` (counter-clockwise), with exits 1–9 as `0B`–`13` (clockwise, left-hand traffic) and `32`–`3A` (counter-clockwise, right-hand traffic).
  - Extended values (ADR-020, proposed; host-tested only): sharp `16` → sharp left and `17` → sharp right; U-turn `1A` → clockwise and `3D` → counter-clockwise; merge `03` → merge right and `04` → merge left; off-ramp `07` and slight off-ramp `2D` → exit right, off-ramp `08` and slight off-ramp `2E` → exit left.
  - Still on the nearest v1 arrow: forks `05`/`06` and keep icons `27`/`28`/`2F`/`30` → keep; on-ramps `1D`–`22` → right, left or slight; merge `1B` → straight.
  - **Status of the meanings.** Every meaning in this list is a community-documented hypothesis from the table above. The codes are not checked on the bike or against a capture, and the roundabout direction follows the table's left-hand and right-hand grouping. Nothing here is a board-verified result.
  - `1C` → Rerouting. Destination `00`/`01`/`02` → an arrow while far, Arrived at 0.
  - Units: 1 m, 2 km × 10, 3 mi × 10, 4 ft.
  - Not mapped, so "unavailable": ferry `3E`/`3F`, no mobile data `42`, low battery `44`, blank `FF` and any unlisted code.
- **Disagreements** carried as documented: `1C`, `1E` and `1F` (re-routing, lane closed, keep or on-ramp, depending on source); byte 1 (`45` from the owner's app, `11` in the projects); the 12 AM/PM coding now follows `pod_time_hour24`.
- **Host tests.** `pod_navigation_test`, `navigation_test` and `application_test` pass with the CI flags (`-std=c++17 -Wall -Wextra -Werror -pedantic`) in the ESP-IDF container. They cover the captured depart frame (straight, 0 m), each arrow family, roundabout exits, all four units, rerouting, arrival, and unlisted icons and units giving "unavailable".
- **Board check (2026-12-03, about 00:36 Pacific, stationary).**
  - Image: `firmware/build.sh pod` from this branch, app 2,098,432 B, SHA-256 `1c4de6d363fc13e14ae165e258b0c403c94ac435b6716d244d8c34f25aa05aee`, flashed at 0x10000 with `nvs` kept.
  - The app reconnected without a PIN and set the time to 00:34, the first 12 AM frame decoded on the board.
  - With a route started, the app showed its depart step (straight arrow, then a right). The owner confirmed the face showed a straight arrow, `0 m` and "Straight ahead", with the clock at 00:36 matching the phone.
  - All 42 navigation frames in that run (`10 45 3C 00 00 01 …`) were applied as active guidance.
  - The v1 frame has no next-maneuver field, so the app's "then right" is not shown.

## One image: the pod stand-in in `live` (2026-12-03)

- **Image.** `firmware/build.sh live` (`MFD_POD_LISTEN` now part of `live`, ADR-018; the `pod` variant is retired). Built from `169d6d5` plus the changes this commit adds (manifest `dirty=true`): app 2,086,400 B, SHA-256 `1a3c719f2fe75cdf7b16fa9d1136d9bc2b7af7371c969ceb15c0f42e3a7166c7`. Flashed at 0x10000 with `nvs` kept.
- **Bench check, about 09:13–09:15 Pacific, board on USB, no Vgate.**
  - The board advertised as `RE_DISP`.
  - When the RE app came up, it reconnected without a PIN and set the time to 09:15, matching the PC clock.
  - No route was run in this check; the decoder is unchanged from PR #87.
- **Not yet tested:** the Vgate link and the app link together on one board. The Vgate is permanently on the motorcycle, so that is the logged on-bike stationary session.

## Day/night theme follows the app's time (2026-12-03)

- **Regression.** In the unified `live` image, the theme stayed Night all day. `theme_for` used only trusted UTC; the app's time is shown but not trusted, so the theme treated the time as unknown.
- **Fix.**
  - New `hmi::theme_for_minute`, with host tests for 06:59/07:00/16:59/17:00, a window across midnight and an invalid schedule.
  - In the pod path, the face derives the theme from the same app time the clock shows whenever no trusted time exists. Trusted time still takes precedence.
- **Board.** `firmware/build.sh live`, app 2,086,384 B, SHA-256 `e07a1906b4ba80d80a2866f7346346896fa7ad776a29fffcad5913a85fb6c6b5`. At 11:17 Pacific, the owner confirmed the face switched to the Day theme after the app reconnected.

## First ride with the unified image (2026-12-03)

The board ran `live` (`e07a1906…`), powered and logged by a MacBook with `tools/bike/session.sh`. Both were in a backpack with the lid closed. The phone was on the rider's chest, also connected to an audio headset. The ride was about 57 min of engine running, 20:32:44–21:31:46 UTC. The raw log is in [evidence/2026-12-03-ride](../../evidence/2026-12-03-ride/README.md) (owner decision to keep it raw).

**Telemetry (Vgate)**
- The OBD link stayed up from 20:32:27 to key-off (21:32:11): one timeout, no reconnect.
- Values about 1/s, all valid: 3,579 each for oil, intake and voltage, and 3,580 for RPM, plus 21 other parameters (18,435 values).
- Oil reached 113 °C during the ride and 122 °C at the end; intake 18–30 °C.
- Trouble codes: none stored or pending; the permanent-codes request returned no data.
- The internal-heap minimum held at 77,548 B throughout.
- Battery: at key-on the adapter read 10.7 V raw (11.7 V displayed) against a meter reading of 12.01 / 11.94 V, so the ADR-016 gate fails there (−0.31 / −0.24 V). Running: 13.1 V raw median, with no meter reading. The owner deprioritised the correction (key-on load from other accessories).

**Navigation**
- 1,510 frames, all CRC-valid.
- Icons seen: left `14`, right `15`, roundabout exit 1 `32` (right-hand traffic), depart `3C`, and two reroutes `1C` (byte 1 `11` on those).
- Bottom line `[11-13]` is the route distance remaining: count big-endian, then the unit (for example `006D02` = 10.9 km, `022601` = 550 m).
- Next icon `[7]` appears within about 100 m of the current maneuver; otherwise `FF`.
- Byte `[6]` steps `60`/`50` (far) → `00` (90 m) → `10` → `20` → `30` → `40` (10 m). Byte `[10]` is `11` far and `12` within about 60 m.
- Distances arrive in steps (700, 650, 450, 300, 250, 150, 100, 90, 70, 60, 50, 30, 10 m; km × 10 beyond).
- After each reroute, depart `3C` carries distance `0xFFF6`, apparently "none". The face would show about 65.5 km. Closed by the [2026-12-05 walk](#walk-with-imperial-units-2026-12-05): every count from `0xFF00` up is now "none".

**Phone link**
- 10 connections.
- 8 ended by radio loss (supervision timeout, iOS 720 ms) with the phone and board on opposite sides of the rider's body.
- The app did not reconnect after the first drop until the phone was handled (a 22-minute gap).
- **Connection 9 hit a board race:** a GATT callback of the just-dropped link arrived after a reconnect about 1 s later. It started a read with cleared handles; its failure cleared `busy` during the new link's CTS discovery; the pod's discovery then overlapped it and the responses crossed. The ID reply was never sent, the app ended the link, and it stayed down 9 minutes.

**Fix (this change)**
- Every CTS and pod GATT request carries its link generation. Callbacks of an earlier link are ignored and logged (`CTS stale-callback`, `POD state what=stale-callback`). Disconnect lines carry `gen=`.
- `tools/bike/summarize.py` now prints one line per phone connection: gap, ID-reply and first-directions delay, frames, how it ended, stale callbacks, errors.
- Bench: the image boots and the app reconnects with the ID reply. The race itself was not reproduced on the bench (shielding the phone at close range did not drop the link); the next ride will show it in the per-connection report.

## Walk with imperial units (2026-12-05)

The owner walked a short route in a city (about 0.3 mi on the app's route, 19:04–19:20 Pacific) with `live` (ELF `29cb1e5c`, built 2026-12-06 02:35 UTC) and the RE app set to imperial, on foot, so the Vgate was absent (21 failed adapter scans, as expected). The owner left the suggested route about three times and saw a large distance on the Navigation screen for a moment. Raw log: SD card `LOG00317.TXT`, private, not committed.

**Log facts**
- One boot, no error or warning lines, internal-heap minimum 41,180 B. One phone connection, ID reply after 1.1 s, still up at the end of the log.
- 568 navigation frames, all CRC-valid, median spacing 1.02 s, longest gap 3.09 s (at 412 s, longer than the 3 s stale limit; the Telemetry page was showing).
- Units: feet (`4`) up to 492, then mi × 10 (`3`) at 1–2; remaining distance in mi × 10 (`3`) at 1–5, feet at 0. The 2026-12-03 ride (metric) switched from metres (`1`, largest 950) to km × 10 (`2`). Real counts stayed small in both.
- Icons: depart `3C` 241, right `15` 258, left `14` 43, straight `09` 24, destination `00` 1, rerouting `1C` 1.
- Depart `3C` carried distance **`0xFFE0` in feet** on 19 frames, in four runs of 1.8, 2.8, 9 and 7 s, each right after the app started or restarted a route (proximity byte `00`, all other depart frames `41`). The firmware treated only `0xFFF6` as "none", so it converted 65,504 ft to 19,966 m and the face drew 12.4 mi (derived from the code; the owner recalls about 65). This was the large distance.
- The app restarted guidance twice without a `1C` frame (depart `0xFFE0`, then depart `0`), and sent one explicit `1C` reroute.
- Once, 11 s after "right in 0.2 mi, nothing after", the app sent destination `00`, distance 0, remaining 0 ft, next icon `3C`, then a new route with 0.5 mi left. The board applied it as "Arrived" for about 1 s. The owner had not arrived. Treating a destination frame whose next icon is depart as a route restart is a hypothesis from this one frame.
- The last navigation frame came at 893.6 s with 0.5 mi left; the log ran to 961.9 s with the phone still linked. No arrival frame. Why the app stopped sending is not known.

**Route check (not GPS).** The frames carry no position. The app's route was rebuilt from them against OpenStreetMap: every maneuver and distance matched one route (right turn after 42 ft, left turn after 210 ft against "left in 196 ft", 0.17 mi against "right in 0.2 mi", 0.32 mi in all against 0.3–0.4 mi remaining). The places where the owner left the route are known only approximately, from distance-to-turn values that grew or from restarts.

**Fix (this change)**
- `mfd::pod::distance_is_none`: every main-distance count from `0xFF00` up is "none", in any unit, and draws a dash. Real counts stay far below because the app changes unit first; `0xFF00` in mi × 10 or km × 10 would be about 6,500 mi or km.
- `tools/bike/summarize.py` labels the app clock of an SD card log as board time, not UTC: the app sets the phone's local time.
- Tests: `pod_navigation_test` (the walk's `0xFFE0` depart frame is "none"; a real 124 × 0.1 mi turn is a distance, 19,956 m, shown as "12.4 mi"), `gen3_nav_independent_test` (the `0xFF00` boundary in units 1–4), `test_summarize.py`.

**Open**
- The false "Arrived" on a destination frame that starts a new route.
- A long imperial distance (several miles) has not been captured; unit 3 is expected from the switching pattern, not yet seen.
- The 3 s stale limit sits close to the app's longest frame gap (3.09 s).
