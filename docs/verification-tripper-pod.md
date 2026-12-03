# Board as a Tripper pod for the official Royal Enfield app: bench result (2026-12-02)

Scope: #7 (navigation). After native Google Maps proved unusable over ANCS ([ANCS record](verification-ancs.md)), the owner chose a Beeline-style design: turn-by-turn from the phone, no projection. This record tests whether the board can stand in for the original Royal Enfield Tripper pod, so the official Royal Enfield app does the routing and sends directions to the board.

Bench only: the board on USB, the owner's original Tripper on bench power, the owner's iPhone 15 Pro (iOS 26.6.1) with the Royal Enfield app, stationary throughout. Times are Pacific on 2026-12-02. Raw PacketLogger traces, board logs and screenshots stay private. They contain device addresses, the pod's identifier string and routes. This record holds only protocol structure.

**Summary.**
- The official app paired with the board as a Tripper pod and sent it live navigation frames.
- It reconnects to the board without a PIN after board power cycles and after the app was force-quit and reopened.
- The board's clock now comes from the app's set-time frame.
- Not yet done:
  - rendering directions on the face;
  - decoding navigation fields beyond the first captured maneuver;
  - Android.

## Method

1. **Desk study** of public Tripper-pod projects (wazetripper and Tripper-Plus, Apache-2.0; Cruizer, GPL-3.0; others unlicensed). Facts only, no code copied. Every project drives the real pod from its own app; none tested a stand-in pod against the official app.
2. **Original pod, nRF Connect** (no writes):
   - name `RE_DISP`;
   - advertised service `01FF0100-BA5E-F4EE-5CA1-EB1E5E4B1CE0`;
   - GATT: 0x1800, 0x1801 and that service, with one characteristic `01FF0101-…`, Write Without Response only, no Notify.
3. **PacketLogger traces** (Apple Bluetooth logging profile, live iOS trace) of the official app with the original pod: a resume session, then a fresh pairing.
4. **`pod` bench image** (`live` + ANCS capture + `MFD_POD_LISTEN`), iterated on the bench until the app completed pairing. The final image was built from `a49df0f` plus the changes this commit adds (manifest `dirty=true`): app 2,095,872 B, SHA-256 `ec2d3aa1fcec0a2ebb07a2b459bad4b71f1b28451144e85f04f795e3bcb31743`, flashed at 0x10000 with `nvs` kept. See [firmware/waveshare/README.md](../firmware/waveshare/README.md#tripper-pod-listen-bench).

## Protocol as observed (official app ↔ owner's pod and board)

- **Link.** No SMP pairing and no encryption on any pod link.
- **Pod replies.** The phone hosts a mirror service with the same UUIDs (characteristic properties 0x84). The pod discovers it as a GATT client and writes its replies there with Write Command.
- **Frames.**
  - Every frame is 20 bytes: 18 payload bytes plus CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) over bytes 0–17, big-endian in bytes 18–19.
  - All captured frames in both directions verify.
- **Fresh pairing** (captured with the original pod, then reproduced by the board):
  1. app `21 01`: the pod shows a 6-digit PIN;
  2. app `20` + 6 ASCII digits: the pod replies `20 01`;
  3. app `50 hh mm` (set time; bit 7 of the hour byte = PM, low bits the 12-hour hour);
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

## Open

- **Rendering.** Navigation is logged only; nothing is drawn on the face yet.
- **Navigation fields.** Only the depart icon and one right-turn next icon were captured, stationary. A capture with real turns, roundabouts, a reroute and arrival is needed to decode bytes 1, 3–4, 6, 8–13.
- **12 AM and 12 PM** coding of the time frame.
- **Pairing lifetime.** Whether the app or iOS ever expires the remembered pod. The board stores no pairing state; the app recognises its static identity address.
- **The owner's original pod** must be paired again in the app to be used with it.
- **Android** (OnePlus 6), and the official app's terms on interoperability. Nothing was found; no conclusion is drawn.
- **Board state.** The board is left on the `pod` image.
