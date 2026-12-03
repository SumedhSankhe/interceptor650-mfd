# Native Google Maps over ANCS: bench result (2026-12-02)

Scope: #7, stages B and C of the [validation plan](research/native-google-maps-ios/validation-plan.md), with Stage A observed in the same session. Bench only: the board on USB, the owner's iPhone 15 Pro (iOS 26.6.1) beside it, stationary throughout. No motorcycle, no riding, no ECU traffic (the Vgate was not linked).

**Summary.**
- ANCS itself works on this board and iPhone (Stage B core criteria met).
- Native Google Maps does **not** deliver turn-by-turn guidance over ANCS:
  - In driving mode it posted nothing.
  - With its Live Activity on, guidance appeared only in the Live Activity card.
  - Walking and transit produced occasional status notifications without maneuver or distance.
- End-to-end verdict for ANCS guidance from native Google Maps: **infeasible** for the use case (validation-plan decision rule: Stage C FAIL). The owner's Beeline-style concept, a companion app that does the routing and sends maneuvers to the board, is the remaining path ([fallback](research/native-google-maps-ios/README.md#fallback-approach)).

Times are Pacific on 2026-12-02 (UTC 2026-12-03). Raw logs, screenshots and decoded text stay private and outside the repository. This record and the [sanitized summary](evidence/2026-12-02-ancs/stage-b4-summary.md) contain only shapes, lengths, categories, timing and allowlisted bundle IDs.

## Image

- Variant `ancs` (`firmware/build.sh ancs`): the `live` image plus `-DMFD_ANCS_CAPTURE=ON` (`ancs_capture.c`). Capture is off at boot; `ancs on` and `ancs allow <bundle-id>` enable it for the session.
- The run's image was built from `d3430f4` plus the uncommitted changes that this PR commits, so its manifest reports `dirty=true`.
  - App: 2,089,760 B, SHA-256 `a194f1278b13976ffa39f9477c44d6bbb1a2852668c1c9ffca3d612ce0573030`.
  - `app_desc.sha256_excluding_build_time`: `803479fd235a9dd3979e34e2f61d3b47f35f94984e083afef20ca281c4095244`.
  - ESP-IDF v5.5.6, container context `a6b15973…dfe19d2`.
- Flashed at 0x10000 only; `nvs` kept, so the existing phone bond carried over. Before flashing, the app slot (3 MiB) and `nvs` were backed up privately. The board was running a valid `live` image compiled 2026-12-03 01:57 UTC.
- Allowlist for text: `com.google.Maps` (default) and `com.apple.reminders` (added for the known-notification test). Every other app was fetched for AppIdentifier only.

## Stage B: protocol on this board and iPhone

| Criterion | Result | Evidence |
|---|---|---|
| Bond reused, link encrypted and authenticated | PASS | `secured=1 … enc=1 auth=1 bonded=1 keysize=16`, no passkey, after a tap in Settings > Bluetooth |
| ANCS discovered by UUID | PASS (after fixes below) | Service at handles 67–76: Control Point 69, Notification Source 72, Data Source 75, CCCDs found |
| Both CCCDs written (Data Source first) | PASS | `ANCS state what=subscribed detail=ds+ns` |
| iOS notification-sharing prompt | **Observed** | Appeared only once the board subscribed; on earlier runs that never subscribed, no prompt appeared |
| Known notification reassembled | PASS (1 of 1) | Reminder: title len 11, message len 16, date present; one fragment each; AppIdentifier reply 90 ms, attribute reply 61 ms after the request |
| Non-allowlisted apps get AppIdentifier only | PASS | 3 other-app notifications (Social, Other); 0 text attributes fetched for them |
| Removed events | PASS | Removals logged for both allowlisted and other apps; nothing fetched on removal |
| Drops, overflow, malformed | PASS | 0 of each |
| Memory | Recorded | Internal free 127,871 B before `ancs on`, 123,927 B after, unchanged through the session; minimum 81,632 B; largest block 40,960 B; 61 samples |

Not run in this session (Stage B items still open):
- 10 synthetic notifications;
- reconnection after a board reboot and after ≥ 15 min idle;
- MTU and connection-interval measurement;
- the behaviour after tapping Don't Allow.

Notification Source events arrived with flag `0x10` (NegativeAction) in every case observed.

### Defects found and fixed during the run

1. **Concurrent discovery crossed responses.** ANCS discovery started on encryption while the CTS client was discovering on the same link. CTS received the ANCS handle range (`service=1805 start=67 end=76`), and ANCS concluded the service was absent. Fix: ANCS discovery starts only when the CTS client is idle (`ancs_on_phone_idle()` from `finish_busy()`).
2. **CTS reads during ANCS setup.** The CTS client now holds a read while ANCS discovery or subscription is in flight, and resumes it afterwards (`cts_on_ancs_idle()`).
3. **Descriptor discovery started one handle late.** NimBLE's `ble_gattc_disc_all_dscs()` takes the characteristic *value* handle and starts after it. Passing value + 1 searched an empty range, so no CCCD was found (`inc72.69.75.0.0`). Fix: pass the value handle.

## Stage A and C: Google Maps

| Configuration (stationary) | What the phone showed | What reached the board over ANCS |
|---|---|---|
| Walking, Live Activity **on** (default), locked | Live Activity card: arrow and "Turn right onto `<street>`"; no app name or timestamp | **Nothing** from Google Maps |
| Walking, Live Activity **off** (iPhone Settings and Maps setting), restarted | Notification | One notification, category Location: title `Google Maps`; message `<place> closes at <time> · Open today <hours> · Estimated arrival at <time>.` (len 128). No maneuver, no distance. Dismissed by the owner after 38 s; no Modified events |
| Transit step (same session) | Notification | One notification, category Location: title `Walk to <street> & <street>` (len 26); message `<route> (<stop>) departs at <time> & <time>` (len 52). Removed when a new destination was set; no Modified events |
| **Driving**, Live Activity off, locked ~60 s then backgrounded ~60 s | Nothing | **Nothing** from Google Maps |
| After navigation (not a navigation event) | Notification | Category Location: `<place> · Know this place?` / `<count> people are asking questions and need your help`: a contribution prompt |

Findings:
- The Google Maps bundle identifier is `com.google.Maps`, confirming the expectation recorded as E-C2.
- Google Maps on iOS 26.6.1 does post ordinary notifications (category Location) that ANCS delivers, with title and message text.
- None carried a relative maneuver with a distance to it. None were updated in place. Driving mode, the case that matters, posted nothing.
- With the Live Activity on, guidance went only to the Live Activity, which ANCS does not carry (E-A6).

Stage C scorecard (`tools/ancs/analyze.py`, [sanitized summary](evidence/2026-12-02-ancs/stage-b4-summary.md)): **FAIL**. Next maneuver, distance, distance update on maneuver change, road name, roundabout exit, rerouting, arrival and remaining distance were all NOT-OBSERVED. Stage D is not applicable after a Stage C FAIL.

Not covered:
- other Google Maps versions (the Maps version was not recorded);
- other iOS versions, languages or units;
- a two-wheeler mode;
- moving with the phone.

The driving-mode negative was observed with the phone stationary for about two minutes. A moving vehicle might trigger notifications at maneuvers that a stationary phone never reaches, but the walking and Live Activity results give no sign of turn-by-turn notification text.

## Host tools

- `tools/ancs/` holds:
  - the no-reset capture;
  - the parser, analyzer and scorecard;
  - the sanitizer (refuses output that leaks text, hex, raw UIDs or non-allowlisted bundle IDs);
  - synthetic fixtures;
  - a PC stand-in for the iPhone's ANCS server, never run over radio.
- `python -m unittest discover -s tools/ancs`: 60 tests OK (2026-12-02): 37 for capture, parsing, analysis and sanitizing, and 23 for the stand-in.
- The analyzer reported the real Google Maps texts as unrecognised, which is correct: none is turn guidance. Its classifier remains unvalidated against real guidance text, because none exists over ANCS.
- An analyzer bug found on the real log (per-app counts merged across two allowlisted apps) is fixed.

## Board state after the session

At the owner's request (2026-12-02), the board **stays on the `ancs` image**, with the phone bond in `nvs`. Capture is off after every power-on until `ancs on`. Restore `live` the usual way: build `live` and flash the app at 0x10000, keeping `nvs`. The private backup of the previous app slot and `nvs` is kept with the raw logs.
