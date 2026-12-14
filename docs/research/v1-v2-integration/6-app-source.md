# 6. TripperDash++ source check: what the app sends

Research pass, 2026-12-13, read-only. Sources: the public TripperDash++ repository (github.com/kolaCZek/TripperDashPlusPlus, read at commit 8eeff47) and the better-dash protocol notes (github.com/kolaCZek/better-dash). Nothing was built or run. Labels: [APP] app code, [DOC] the app's own docs, [BD] better-dash notes, [INF] inferred. Paths are in the app repository under `TripperDashPP/` unless noted.

**Licence caution.** TripperDash++ is PolyForm Noncommercial 1.0.0 (source-available, not open source). This project is Apache-2.0. This page summarises wire facts and points to file locations. It does not copy the app's code, comments or glyph catalogue. Byte values the firmware needs are to be re-derived from better-dash (Apache-2.0, cross-checked by the app's README) or from our own captures, and cited as such. See "Licences" below.

## Corrections to what v2's decoder assumes
- **05/01 is not a street name.** It is a short "N min to <next stop>" string (at most 28 characters, ASCII-folded, in a 60-byte field). It is sent only when a named next stop exists and the ETA is positive, and never for GPX track routes (`ActiveNavLoop.swift` ~438–457, ~908–930) [APP]. Treat it as optional route text and never log it.
- **06/04 is phone battery percent + 100** (a captured 0xA2 = 62 %) [APP].
- The real dash draws only the turn disc (glyph and distance) and the ETA band. The app's docs say total distance, road text and the second maneuver did not show on the dash model tested (`docs/dash-visible-area.md`) [DOC]. Our board can still show them, because they are on the wire.

## Glyphs (settles B6's table conflicts)
- Sent codes (`ManeuverIcon.swift` ~260–297) [APP]:
  - straight 0x09; slight 0x18/0x19; turn 0x14/0x15; sharp 0x16/0x17;
  - U-turn 0x3D (left) / 0x1A (right); merge 0x03/0x04; fork 0x06/0x05; fork-straight 0x1B; exit 0x28/0x27;
  - arrive 0x00, with side 0x01/0x02; recalculating 0x1C; ferry 0x3E; rail crossing 0x3F;
  - roundabout, right-hand traffic: exits 0–9 = 0x0A–0x13, exits 10–19 = 0x50–0x59. Left-hand traffic (chosen by location): 0–9 = 0x31–0x3A, 10–19 = 0x46–0x4F. Exits are clamped to 0–19.
- **Never sent as guidance:** 0x1D–0x20, 0x21/0x22, 0x3B, 0x40, 0x42, 0x44. 0x3C appears only as a placeholder in the route-card burst and is overwritten by the first navigation tick (`K1GPacket.swift` ~510).
- **No depart glyph.** At route start the first tick carries the first upcoming maneuver, or 0x09 briefly before the first position fix (`ActiveNavLoop.swift` ~311).
- 0x5A–0xFF hide the glyph; 0xFF means "no look-ahead" in the secondary slot.
- Consequence for v1's table: the conflicts in [3](3-nav-source.md) came from the RE app's code use, which is gone. The K1G table only needs the codes this app sends. v1's 0x3C-as-depart has no K1G counterpart, so route start is the first complete step.

## Distances and units
- **No "no distance" sentinel.** With no look-ahead, the secondary group is glyph 0xFF with distance 0. A wrong-way U-turn sends primary distance 0. Recalculating keeps the old route's distance. Arrival sends 0x00 with the real remaining distance (`K1GPacket.swift` ~1015–1022, `ActiveNavigator.swift` ~1256) [APP].
- Unit bytes are ASCII digits: 0x10 km in tenths, 0x20 miles in tenths, 0x30 metres, 0x50 feet [BD].
- Metric: metres below 1,000 m, then tenths of km. Imperial: feet below 160 m, then tenths of a mile. Distances are bucketed before sending:
  - metric: 1 m steps below 50 m, 25 m steps to 200 m, then 100 m steps;
  - imperial: 10 ft steps below 150 ft, 50 ft steps to 160 m, then 0.1 mi.
- Total distance is not bucketed. Values are clamped to 16 bits (`DashNavSettings.swift` ~417–546) [APP].
- 05/0A is 0xAA for comma or 0x55 for period, from the phone's locale.
- ETA 05/08 is ASCII HHMM, using hour mod 12 in 12-hour mode with no AM/PM. Time left 05/0B is ASCII DDHHMM. Both refer to the final destination, not the current leg.
- Look-ahead (secondary glyph) appears only when the next turn is within 300 m, with 30 m hysteresis.

## Cadence and lifecycle (settles B6 cadence and route end)
- **The whole navigation record set is resent every 1.0 s, changed or not** (`ActiveNavLoop.swift` ~150–163; `K1GPacket.swift` ~1007–1060) [APP]. A staleness window of about 3 s (three missed ticks) is consistent with this.
- Heartbeat: every 1.0 s, as two frames (`HeartbeatLoop.swift`) [APP].
- Route-card keep-alive: every 1 s for the whole stream, including free ride. It carries no guidance fields. The real dash tears down its navigation surface after about 15–20 s without it [BD/APP].
- A projection-frame marker accompanies each encoded video frame (4 fps).
- **No explicit end record:**
  - On arrival the app keeps sending 0x00 for about 4 s, then guidance fields stop while the keep-alive continues.
  - On stop it sends a projection-stop then a projection-off record (`BikeLink.swift` ~624–636).
  - Route end on the board is therefore "guidance fields absent while the session is up". That maps to `Idle`, separately from `Stale` (session or packets lost).
- The app declares the dash silent after 10 s without replies (the dash acknowledges about 5 packets/s). It then retries every 5 s for up to 30 min.
- Backgrounded or locked: the loops keep running through location and audio background modes. There is no pause state.

## Phone status in the heartbeat (`K1GPacket.swift` ~1090–1190) [APP]
- Battery percent + 100 (06/04), charging (06/0F), GPS on (06/03), mobile signal present (06/01), a cellular level byte (06/08), a fixed temperature (06/10).
- **Clock:** packet 3 of the initial burst is 06/06 with binary HH MM SS. The real dash adopts it as its clock. **This gives the board a phone-provided local time at every K1G connect**, a better fallback for the rider clock than ETA minus time left (B7). It is untested on our board.

## Call, music, joystick
- Call state 05/21: incoming, active, outgoing, idle. There is no caller name (that field is encrypted and not implemented). Only the idle state has been captured [APP]. ANCS remains the call source for the banner.
- Music records (source, play state, short title/album/artist) are unverified on a bike. Not used.
- Joystick records are dash-to-phone. The Interceptor has no Tripper joystick, so the board sends none. The app's left/right zoom bias therefore never applies.

## Bluetooth (affects B1)
- **The app uses no Bluetooth:** no CoreBluetooth references, no Bluetooth usage keys, and background modes are location and audio only [APP].
- So it cannot conflict with the board's BLE bond for ANCS, CTS and battery. It also does nothing to make iOS reconnect that bond, so B1 stands.

## Wi-Fi joining
- `NEHotspotConfiguration` with the exact SSID, WPA2 passphrase `12345678`, and `joinOnce = false`. It is registered when the bike is added, so iOS auto-joins afterwards (`WiFiJoiner.swift`, `AddBikeSheet.swift` ~42–52) [APP].
- The user types the SSID. It must match `RE_` + 4 + `_` + 6 upper-case letters or digits. The gateway is fixed at 192.168.1.1.
- Reconnect never forces a join (to avoid a system dialog while riding). It waits for iOS auto-join and a 192.168.1.x address.
- Connect retries 4 times (5 s handshake timeout, 2 s gap, about 26 s). The app's notes say a real dash's K1G task comes up about 28 s after its access point. Our board can be faster.
- The Connect button means "retry now".

## Handshake
- The phone sends a 9-packet burst (60 ms gaps) that starts with a public-key request. The dash replies with a 128-byte RSA-1024 modulus and its exponent.
- The phone checks only the modulus length and an auth-OK record. It then sends RSA-PKCS#1 v1.5 of (SSID bytes + 32 random bytes). That AES key is never used afterwards.
- There is no serial or VIN check. The SSID is the only identity (`RsaHandshake.swift`, `BikeLink.swift` ~1340–1480) [APP].
- Ports: phone → dash UDP 2000; the phone receives on 2002; RTP → dash UDP 5000.

## Video
- 526x300, 4 fps, H.264 Baseline, 512 kbps average with a hard cap, no B-frames. **Keyframe every 1 s.** Frames are about 16 KB.
- SPS and PPS are sent as separate RTP packets before every IDR. RTP uses payload type 96, a 90 kHz clock, FU-A fragmentation, at most 1,200 bytes per packet, and a marker bit on the last packet of each frame (`H264Encoder.swift`, `RtpPacketizer.swift`) [APP].
- **The board cannot request a keyframe:** there is no RTCP and no request path. Returning to Nav++ without decoding in the background costs at most about 1 s until the next IDR [INF]. That is acceptable, so B4's "decode only while visible" holds.
- Autozoom is speed-based with a boost approaching a turn (from about 200 m down to 40 m) and eased transitions (`MapViewSource.swift` ~2376–2430) [APP]. This matches the owner's "app autozoom, no manual zoom".
- Visible area on a real dash: a circle on the frame, and the dash's own turn disc overlays the lower left (`docs/dash-visible-area.md`) [DOC]. The map is composed for a round view, which suits the 466x466 round panel.
- Speed limit, weather, notices and the app's turn arrow are drawn into the video, not sent as records. There are no lane, traffic or speed-limit records.

## Licences
- TripperDash++: PolyForm Noncommercial 1.0.0 with a required copyright notice. Commercial use needs a separate licence.
- better-dash: Apache-2.0 (the copyright-holder line in its licence file is not filled in).
- For this repository (not legal advice):
  - don't copy TripperDash++ source, comments or its glyph catalogue;
  - take byte values from better-dash with attribution, or from our own captures;
  - keep the TripperDash++ references as interoperability citations.
- Owner action: review whether v2's `k1g.hpp` comments or tables were transcribed from the app's code ("protocol layouts are read from the TripperDash++ code", v2 README), and re-source them before they land on `main`.
