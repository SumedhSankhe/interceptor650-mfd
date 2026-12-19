# Native Google Maps over ANCS: bench result (2026-12-02)

Scope: #7, stages B and C of the [validation plan](../../research/native-google-maps-ios/validation-plan.md), with Stage A observed in the same session. Bench only: the board on USB, the owner's iPhone 15 Pro (iOS 26.6.1) beside it, stationary throughout. No motorcycle, no riding, no ECU traffic (the Vgate was not linked).

**Summary.**
- ANCS itself works on this board and iPhone (Stage B core criteria met).
- Native Google Maps does **not** deliver turn-by-turn guidance over ANCS:
  - In driving mode it posted nothing.
  - With its Live Activity on, guidance appeared only in the Live Activity card.
  - Walking and transit produced occasional status notifications without maneuver or distance.
- End-to-end verdict for ANCS guidance from native Google Maps: **infeasible** for the use case (validation-plan decision rule: Stage C FAIL). The owner's Beeline-style concept, a companion app that does the routing and sends maneuvers to the board, is the remaining path ([fallback](../../research/native-google-maps-ios/README.md#fallback-approach)).

**Later result (2026-12-19 ride).** On a city ride, Google Maps posted one category 10 notification per maneuver (title `Navigation Guidance`, the instruction in the message, no distance) and skipped some maneuvers; settings not recorded. See the [ride record](../rides/ride-2026-12-19.md#google-maps-over-ancs-measured).

Times are Pacific on 2026-12-02 (UTC 2026-12-03). Raw logs, screenshots and decoded text stay private and outside the repository. This record and the [sanitized summary](../../evidence/2026-12-02-ancs/stage-b4-summary.md) contain only shapes, lengths, categories, timing and allowlisted bundle IDs.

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

Stage C scorecard (`tools/ancs/analyze.py`, [sanitized summary](../../evidence/2026-12-02-ancs/stage-b4-summary.md)): **FAIL**. Next maneuver, distance, distance update on maneuver change, road name, roundabout exit, rerouting, arrival and remaining distance were all NOT-OBSERVED. Stage D is not applicable after a Stage C FAIL.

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

# Phone alerts, Stage 0 bench capture (2026-12-11)

Scope: the open facts behind the V1 phone-alert design (message and call alerts from ANCS), measured on the bench with no firmware source changes. Same iPhone 15 Pro (iOS 26.6.1), board on USB, stationary, no Vgate. Times are Pacific on 2026-12-11 (UTC 2026-12-11, 18:45 to 19:03). Raw logs hold real names and message text and stay private, outside the repository; this section holds only shapes, lengths, categories, flags, bundle IDs and timing. Text lengths are UTF-8 byte counts.

## Image and procedure

- Variant `ancs` (`firmware/build.sh ancs`), built from `269e61c` (`dirty=false`, `v0.1.1-12-g269e61c5aabb`). App 2,292,368 B, SHA-256 `2ef223455e264badf84387eae91bfa1de84097282b1a5a7363f5c463f71bc7f8`; ELF SHA-256 `7d9b5c2135529b9c3f5db06c88a8bba4e8cff5c6033e2b6144fb98111d1b373c`; `app_desc.sha256_excluding_build_time` `b266779a91bd8a6ca739c85dae171384d82435da6b87fd48066d82fa9c838ac0`; ESP-IDF v5.5.6, container context `a6b15973…dfe19d2`. The boot log of the run printed ELF `7d9b5c213…`.
- Before flashing: `nvs`, `otadata` (0x310000), the factory slot (0x10000, 3 MiB) and `ota_2` (0xC00000, 4 MiB) were backed up privately.
- **The board was booting `ota_2`, not the factory slot.** `otadata` held one valid entry (sequence 3, state valid), which selects `ota_2`; the slot held `v0.1.1-12-g269e61c5aabb` (ELF `f47add505f41…`, compiled 2026-12-11 03:07:54), the image the owner was running. The factory slot held an older `v0.1.1` (ELF `7ea6218de928…`, compiled 2026-12-10 06:05:54). An app-only flash at 0x10000 would not have run, so for the capture the `ancs` app was flashed at 0x10000 (verified by `verify-flash`) and `otadata` was erased (8 KiB at 0x310000) so the bootloader chose factory. `nvs` was not written by the tool, so the phone bond carried over (link secured and bonded on the first connection, `enc=1 auth=1 bonded=1`).
- The allowlist has 5 slots and slot 0 is fixed to `com.google.Maps`, so only four apps can fetch text at once. It was changed at runtime with `ancs allow` and `ancs clear` between phases (marks `allowlist-swap-*` in the log). A bundle that is not on the list yields its AppIdentifier only.
- Capture was a no-reset serial log (`tools/ancs/capture.py`'s console class, driven from a command file so marks and board commands could be sent while the owner worked) with `mark` labels per step. A second log covers the reboot.
- The reboot used an esptool RTS reset over USB, which the owner treats as unrepresentative for boot-time questions; the phone and bond were unchanged.

## Observed

All message notifications carried `EventFlags 0x10` (NegativeAction) on arrival. AppIdentifier replies took about 60 ms and attribute replies about 60 ms after each request (one fragment each).

| Case | Bundle ID | Category | Title | Subtitle | Message |
|---|---|---|---|---|---|
| WhatsApp, one-to-one, phone unlocked | `net.whatsapp.WhatsApp` | 4 | len 7, sender | len 0 | len 14 |
| WhatsApp, one-to-one, phone locked | `net.whatsapp.WhatsApp` | 4 | len 7, sender | len 0 | len 2 |
| iMessage, one-to-one, unlocked | `com.apple.MobileSMS` | 4 | len 15, sender | len 0 | len 2 |
| iMessage, one-to-one, locked | `com.apple.MobileSMS` | 4 | len 15, sender | len 0 | len 5 |
| WhatsApp Business, one-to-one, unlocked | `net.whatsapp.WhatsAppSMB` | 9 | not fetched (not allowlisted at the time) | | |
| Regular call, ringing, phone locked | `com.apple.mobilephone` | 1 (IncomingCall), flags `0x1a` | len 15, caller | len 4, number label (`home`) | len 13, `Incoming Call` |
| Same call after the caller hung up | `com.apple.mobilephone` | 2 (MissedCall), flags `0x18` | len 15, caller | len 4, number label | len 11, `Missed Call` |

Findings:
1. **Bundle IDs.** `com.apple.MobileSMS`, `net.whatsapp.WhatsApp` and `com.apple.mobilephone` match the expectation. The phone also has WhatsApp Business installed, which posts as `net.whatsapp.WhatsAppSMB` in category 9; the owner has both apps. Microsoft Teams was not observed (see below).
2. **Sender field.** In every one-to-one message the sender is the **title** and the subtitle is empty. The WhatsApp title begins with an invisible U+200E (left-to-right mark, 3 bytes: its length 7 is 3 plus the 4-byte name), which must be stripped; the iMessage title has no such mark.
3. **Locked.** With the phone locked, WhatsApp and iMessage notifications arrived with the same shape as unlocked: title and message non-empty. The owner's Show Previews setting was **not recorded**: the owner was asked more than once and did not give it, so this result is not tied to a setting.
4. **Calls.** A regular call rings as category 1 with the caller in the title, an ordinary phone label in the subtitle and the fixed string `Incoming Call` in the message. When the caller hung up (19.05 s after the call appeared), the incoming notification was **Removed** and a **new category 2 (MissedCall) notification was Added 30 ms later** with a new UID, caller in the title and `Missed Call` in the message. The call is attributed to `com.apple.mobilephone`, not to the missed-call state of the same notification.
5. **Reboot.** After the board was reset, the phone connected on its own (link secured 4.5 s after boot with the stored bond; no prompt was asked of the owner, whether the owner tapped Settings is unknown). 8 s later, after `ancs on`, ANCS delivered **100 Added events in a burst, 99 of them with the PreExisting bit (`0x04`) set** (flags seen: `0x15` ×81, `0x35` ×17, `0x1d` ×1, the missed call, category 2; and one with `0x10` only, category 0, no PreExisting bit). The outstanding allowlisted items (two iMessages and the missed call) were among them, flagged PreExisting. Notification Source events for the burst arrived faster than the 16-entry bench request queue drained, so the queue dropped 84 requests (drop-oldest, as designed); no timeouts, overflows or malformed responses.

## Not observed

- **Microsoft Teams** (bundle ID, sender field, one-to-one or channel, call): Teams notifications are not set up on the phone; the owner chose to skip it.
- **Group chats**, WhatsApp or Teams: skipped by owner decision. Where the sender sits in a group notification is an assumption, not a measurement.
- **Answering or declining** a call, and the Removed timing for them: skipped by owner decision (the rider will not answer or decline on the bike). Only the caller-hangs-up case was measured, with the phone locked.
- **WhatsApp calls and Teams calls**: the bundle ID, category and title of their notifications were not measured; skipped by owner decision.
- A **regular call with the phone unlocked**.
- The **Show Previews** setting (above), so nothing here says how the sender or text behaves under Never or When Unlocked.
- The one non-PreExisting notification in the reboot burst was not identified, so whether iOS can send a live event during the burst is open.
- Whether the owner tapped in Settings > Bluetooth before the board reconnected after the reset.

## Implications for the design (not measurements)

- Ignoring PreExisting events before fetching anything would also avoid the burst that overflowed the bench queue.
- The missed-call badge needs the MissedCall event, which arrives as a new notification, not a modification of the ringing one.
- The 84 dropped requests mean the bench queue is not a model for production behaviour on reconnect.

## Board state after the session

Restored per the project manager's plan, not by building a new `live`:
- the factory slot was written back from its pre-session backup and verified (`verify-flash`, digest matched);
- `otadata` was written back from its backup and verified;
- `ota_2` was never written; read back against its backup, the digest matched;
- `nvs` was not restored: it differs from the pre-session backup because the firmware writes to it at runtime, and restoring an older copy risks the phone bond.

The board boots the slot at 0xC00000 (`ota_2`): `v0.1.1-12-g269e61c5aabb`, ELF SHA-256 `f47add505f412ff0026a06f6b523f74f3def095602f4365cf33edad2cb289ffa` (boot log prefix `f47add505…`, compiled 2026-12-11 03:07:54). The factory slot again holds the older `v0.1.1` image.
