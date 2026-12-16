# V1 phone alerts

**Design record and verification · started 2026-12-11 · Stage 1 (message alerts) merged (#187); Stage 2 (calls) merged (#188); Stage 3 (missed-call badge) merged (#189), not yet bench-tested; Stage 4 (WhatsApp logo) in a pull request, not merged, not bench-tested**

This record holds the owner's V1 phone-alert decisions, the stage plan, the freeze exception for Stage 1, and what is and is not verified. The bench facts behind the design are in [verification-ancs.md](../verification-ancs.md#phone-alerts-stage-0-bench-capture-2026-12-11) (Stage 0). Statements are kept apart: **owner decision**, **measured** (with date), **inferred**, **not done**.

## Owner decisions (2026-12-11)

**Sources**
- Messages from WhatsApp (`net.whatsapp.WhatsApp`), iMessage (`com.apple.MobileSMS`) and Microsoft Teams (expected `com.microsoft.skype.teams`, not yet observed).
- Calls: regular, WhatsApp and Teams.
- WhatsApp Business (`net.whatsapp.WhatsAppSMB`) is excluded.

**What is shown.** The app, as an icon, and the sender. Never the message text. The icon is the app's official logo, scaled proportionally, with a NOTICE entry, where an official file could be used (Stage 4: WhatsApp). iMessage and Teams use Flaticon icons (Stage 4b), not official files.

**Message alerts, by gen3 mode**

| Mode | Layout |
|---|---|
| Navigation | replaces the bottom line (destination distance); the turn arrow and the distance stay |
| Hybrid | covers the whole lower half (rule, oil and battery tiles, bottom line); the turn row stays visible |
| Speed and RPM | fills the interior, hiding the speed and RPM digits; the rim RPM arc and the C/D charge needle stay live |
| Telemetry | full-screen takeover |

Duration: **6 s, a placeholder**, tuned after a ride. A new message restarts the timer and shows "+N more".

**The bike warning lamp (#185) stays visible during a message alert in every mode** (owner, 2026-12-11). The alert layouts leave its place free; none covers it.

Calls are full screen in every mode (Stage 2, below). A missed call gets a small handset badge with a count beside the clock (Stage 3, below).

## Stage plan

| Stage | Content | State |
|---|---|---|
| 0 | Bench capture of ANCS traffic, no firmware change | done 2026-12-11 (#186) |
| 1 | Message alerts: production ANCS client, alert model, drawing in the four modes, stand-in icons | merged (#187), bench-tested 2026-12-11 |
| 2 | Calls (regular, WhatsApp, Teams), full screen in every mode | **pull request open; bench-tested 2026-12-11 (regular and WhatsApp calls)** |
| 3 | Missed-call badge with a count beside the clock | **pull request open; host-tested and rendered; bench test not done** |
| 4 | Official app logos with NOTICE entries | **WhatsApp** (owner, 2026-12-11); iMessage and Teams as Flaticon icons (owner, 2026-12-15; Stage 4b). Host-tested and rendered, not bench-tested |

Each stage after 1 needs its own owner go-ahead. The alerts are in `live` from the owner's decision of 2026-12-13 (`-DMFD_PHONE_ALERTS=ON`, enabled together with display rotation, phone battery logging and link speed); `live-alerts` carries the same options.

## Freeze exception for Stage 1

The project is in a hardware-validation freeze (no new features while the unit waits to be mounted). **Owner, 2026-12-11: Stage 1 is authorized as an exception.** It is code, host tests and renders plus a bench variant, `live-alerts`. Nothing in `live` changes in behaviour: the option `MFD_PHONE_ALERTS` is off there, the alert drawing is compiled out of the face, and `live` built from this branch is 64 B smaller than from `main` (see "Image sizes and memory"). Bench testing needs the owner present.

## What Stage 1 builds

**Production ANCS client**, `firmware/waveshare/main/ancs_alerts.c`, behind `-DMFD_PHONE_ALERTS=ON` (variant `live-alerts` = `live` plus the option; refused beside `MFD_ANCS_CAPTURE`, and without `MFD_OBD_PHONE` and `MFD_POD_LISTEN`). It takes the bench capture's place on the phone link and is hooked in the same way (`cts_bench.c`, `pod_listen.c`).
- Starts by itself when the link is encrypted and authenticated. No console command, nothing to switch on.
- Discovery and subscription are the capture's (Data Source before Notification Source). GATT is serialized with CTS and the Tripper pod exactly as the capture does it: discovery waits for `cts_client_busy()` and `pod_busy()`, `ancs_setup_busy()` holds CTS reads, `cts_on_ancs_idle()` hands the link back.
- Notification Source events go through `mfd_ancs_event_action()` (`firmware/include/mfd/phone_alert_text.h`): an **Added** event that is not **PreExisting** (`0x04`) and not a call category (incoming, missed, voicemail) is fetched; PreExisting events are skipped before any request; Modified is ignored; Removed clears.
- Two requests per new notification, one in flight at a time: the AppIdentifier, then, only for an allowlisted app, the **Title** with a 64-byte limit. Subtitle and Message are never requested. Responses are parsed as a stream.
- The Title is cleaned (`mfd_alert_clean_title`): U+200E and other directional and zero-width marks, variation selectors, combining marks, emoji and symbols removed; accented Latin letters become base letters; other scripts become `?`; whitespace collapsed; invalid or cut-off UTF-8 skipped.
- **Quiet window** (owner, 2026-12-11): for `MFD_ANCS_QUIET_MS` (3000 ms, named constant, `phone_alert_text.h`) after each completed subscription the client posts no alerts. A new notification inside the window is dropped before any attribute request and counted (`quiet_dropped` in the link-lost line). The window is host-tested (inside, at the edge, just after, restart by a new subscription, Removed unaffected). **Accepted trade-off: a real message that arrives inside the window is lost.** It answers the stale alert found on the bench (below). The window is a fixed time, not a date check.
- Every Notification Source event that is not PreExisting is logged as `ALERTS ns ev= flags= cat= uid= action=` (event id, EventFlags and CategoryID; no names or text), so the next bench run shows what marks the stray notification. PreExisting events are only counted.
- A notification removed while its request is queued or in flight is dropped from the queue or marked cancelled; its alert is not posted.
- Bounded: request queue of 8 (drop-oldest, counted), inbox to the face of 4 (drop-oldest, counted), 3 s response timeout with a resynchronization quiet period. About 0.6 KB of static internal RAM; no heap, no PSRAM, no extra task, no log buffer.
- Log lines: `ALERTS state/mem/msg` with the app code, UID, byte lengths and heap figures. **The sender is never printed.** No capture of titles, subtitles or messages.

**Portable model**, `firmware/include/mfd/phone_alert.hpp`: the active message alert (app, sender, time), `message_duration_ms = 6000` as a named constant, restart on a new message, `more` ("+N more", counting earlier messages of the run, capped at 99), clear on removal of the notification on show, `MockAlertSource` for scripted events. `Kind` and the view carry the type of alert so Stage 2 can add calls without touching the message path.

**Drawing**, `gen3_face.cpp`. The face owns the model; the render task (`mock_dashboard.cpp`, `render()`) takes finished events from the ANCS inbox and passes them in before each render. An alert on show is drawn by the plain path (the retained scenes are dropped and rebuilt when it ends). Sender names are cut with "..." to the width the circle allows at their height. Layouts are listed under "Renders" below.

**Stand-in icons**, `tools/icons/gen3_icons.py`: a speech bubble (iMessage), a bubble with a handset (WhatsApp) and a square with a T (Teams), each at 40, 64 and 96 px (the WhatsApp one was replaced by the official logo in Stage 4). They are plain line drawings made for this project and are not the apps' logos; they carry no third-party rights. The existing 15 icons regenerated byte for byte.

## Where the design did not fit the face as it is

- **Fonts.** The gen3 fonts hold only the glyphs of the face's fixed texts, so sender names cannot be drawn in them. Sender names use LVGL's stock Montserrat 28 and 32 (enabled in `sdkconfig.defaults`; Montserrat 28 is already used by the earlier faces). Printable ASCII only, hence the cleaning above. A name that cleans to nothing (only emoji or another script) shows "New message". New fonts in the gen3 family would need the Liberation Sans Bold source file, which is not in the repository.
- **Warning lamp** (owner, 2026-12-11: always visible). Navigation and Speed and RPM already left its slot free. Hybrid: the lamp keeps its place on the rule's row and the alert stack starts below it (icon 64 at y 302, sender 368, count 410; the rule itself is not drawn). Telemetry and Codes: the status row (the lamp, or the ECU chip when engine data is lost, as on the Telemetry face) is drawn under the takeover. Cost: the Hybrid sender line has slightly less width than before.
- **Navigation, roundabout.** The "THEN" hint of a roundabout sits where the two-row alert needs room, so it gives way while an alert is on show.
- **Codes mode** (drawn by the gen2 face) gets the Telemetry takeover. The brief names four layouts; this is the fifth case.
- **Render cadence.** The face renders once a second. An alert appears up to 1 s after it arrives and ends 6 to 7 s after it appears. The timer starts when the render task takes the event, not when the phone sent it.

## Renders

`tools/render/render.sh docs/research/mfd-hmi-gen3/phone-alerts` compiles the real `gen3_face.cpp`, fonts and icons against the vendor LVGL 8.3.11 on the host (a mock-up, not a photograph of the panel). Names are SYNTHETIC. Night palette only. Every scene reports `layout_conflicts=0`.

| File | Shows |
|---|---|
| [alert-navigation.png](mfd-hmi-gen3/phone-alerts/alert-navigation.png) | Navigation, one message |
| [alert-navigation-more.png](mfd-hmi-gen3/phone-alerts/alert-navigation-more.png) | Navigation, "+1 MORE" |
| [alert-navigation-long-name.png](mfd-hmi-gen3/phone-alerts/alert-navigation-long-name.png) | Navigation, a 40-character name cut with "..." |
| [alert-hybrid.png](mfd-hmi-gen3/phone-alerts/alert-hybrid.png), [alert-hybrid-more.png](mfd-hmi-gen3/phone-alerts/alert-hybrid-more.png) | Hybrid, one message and "+1 MORE" |
| [alert-speed.png](mfd-hmi-gen3/phone-alerts/alert-speed.png), [alert-speed-more.png](mfd-hmi-gen3/phone-alerts/alert-speed-more.png) | Speed and RPM, one message and "+1 MORE" |
| [alert-speed-no-name.png](mfd-hmi-gen3/phone-alerts/alert-speed-no-name.png) | Speed and RPM, a name that cleaned to nothing |
| [alert-telemetry.png](mfd-hmi-gen3/phone-alerts/alert-telemetry.png) | Telemetry takeover |
| [alert-speed-lamp-on.png](mfd-hmi-gen3/phone-alerts/alert-speed-lamp-on.png), [alert-hybrid-lamp-on.png](mfd-hmi-gen3/phone-alerts/alert-hybrid-lamp-on.png), [alert-navigation-lamp-on.png](mfd-hmi-gen3/phone-alerts/alert-navigation-lamp-on.png), [alert-codes-lamp-on.png](mfd-hmi-gen3/phone-alerts/alert-codes-lamp-on.png), [alert-telemetry-lamp-on.png](mfd-hmi-gen3/phone-alerts/alert-telemetry-lamp-on.png) | the warning light on (two stored codes) during an alert, in each mode |
| [alert-telemetry-ecu-lost.png](mfd-hmi-gen3/phone-alerts/alert-telemetry-ecu-lost.png) | Telemetry takeover with engine data lost: the ECU chip stays |
| [hybrid-after-alert.png](mfd-hmi-gen3/phone-alerts/hybrid-after-alert.png), [speed-after-alert.png](mfd-hmi-gen3/phone-alerts/speed-after-alert.png) | the ordinary faces back after the alert ran out |

## Verified and not verified

### Run on 2026-12-11 (agent, no board)

Commands, from the repository root in Git Bash, Docker Desktop on Windows:

```
# C++ host suites: every test of the "Build and test C++17 and SVG renderer" step of .github/workflows/host.yml,
# including the two new ones, extracted verbatim and run in the build image (espressif/idf:v5.5.6, image id bf72fe7a15c2)
docker run --rm -v "$PWD:/repo" -w /repo espressif/idf:v5.5.6 bash .host-tests.tmp.sh
python -m unittest discover -s firmware -p "test_*.py"
python -m unittest discover -s tools/fonts -p "test_*.py"
tools/render/render.sh docs/research/mfd-hmi-gen3/phone-alerts
firmware/build.sh live-alerts
firmware/build.sh live
```

| Check | Result |
|---|---|
| C++ host suites (`-std=c++17 -Wall -Wextra -Werror -pedantic`), 37 test binaries plus `obd_replay`, `fixture`, `tools/obd/test_replay.py`, `simulator/test_render.py` | all passed (exit 0), including `phone_alert_text_test` and `phone_alert_test` |
| `phone_alert_text.h` as C11 (`gcc -std=c11 -Wall -Wextra -Werror -pedantic`) | compiled |
| `python -m unittest` in `firmware` and `tools/fonts` | 42 and 41 tests, OK |
| Off-board render | 15 alert scenes and 2 after-alert scenes, `layout_conflicts=0` in every one; the ordinary Hybrid and Speed and RPM faces come back after the alert (`hybrid-after-alert`, `speed-after-alert`) |
| `firmware/build.sh live-alerts` | built, exit 0; no warning from the new files |
| `firmware/build.sh live` | built, exit 0; the same four warnings as `main` (`TAG` twice, `hold_end`, `draw_speed`) |

What the new host tests cover: the allowlist (WhatsApp Business excluded, near-misses refused); the event decision (PreExisting, Modified, unknown ids and call categories skipped, Removed); the 100-event reconnect burst with 99 flagged, which queues one request; the bounded queue (overflow, wrap, removal by UID); the sender cleaning (U+200E and the other marks, accents, emoji, other scripts, curly punctuation, spaces, invalid and cut-off UTF-8, capacity limits, every code point to U+3000 and a spread above it comes out printable ASCII); the model (6 s expiry at exactly the duration, restart, "+N more" and its cap, removal, sender bounds, a time that runs backwards, the mock source).

### Image sizes and memory (from the builds above, rebuilt after the warning-lamp change; the tree was committed except this record; static RAM and section figures are from the build before that change, which touched drawing code only)

| | `live` from `main` (`356c46c`, clean) | `live` from this branch | `live-alerts` |
|---|---|---|---|
| App image | 2,972,544 B | 2,972,480 B | **3,111,568 B** |
| `.dram0.data` + `.dram0.bss` (static internal RAM) | not measured | 69,940 B | 70,660 B (**+720 B**) |
| `.flash.rodata` | not measured | 1,615,748 B | 1,744,964 B (+129,216 B) |
| `.flash.text` | not measured | 1,193,864 B | 1,203,020 B (+9,156 B) |

`live-alerts` is 139,088 B larger than `live`: 44,736 B of icons (nine masks), the stock Montserrat 32 data, and the code. It fits the 3 MiB factory slot (3,145,728 B) with **34,160 B to spare** and the 4 MiB `ota_2` easily; any later growth of `live` needs this margin in mind. `live` from this branch is 64 B smaller than from `main`: the alert drawing is compiled out, and the one change in it is the split of `draw_speed` into its dials and its digits (same drawing calls).

**Heap.** The only internal RAM the alerts add is +720 B of static data (measured from the ELF). The client allocates nothing at run time: queue, inbox and buffers are static, and there is no task and no log buffer. The run-time figures from the bench are in "Bench test, 2026-12-11": the minimum free internal heap stayed at its start-up value of 32,764 B through every alert and reconnect; it cannot be compared like for like with the 55,400 B `live` figure.

### Not verified

- **Board run: see "Bench test, 2026-12-11" below.** The streaming parser has no host test, because it sits on NimBLE; it ran on the board for WhatsApp.
- Title responses for Teams on the board; the Teams bundle identifier (expected `com.microsoft.skype.teams`, never observed); group chats; WhatsApp and Teams calls (skipped by the Stage 1 code, not measured).
- GATT serialization against the Vgate link, CTS and the pod in the `live-alerts` image (the hooks are the capture's, extended to the new client; `pod_listen.c` was changed to wait for it).
- The alerts on the panel were seen by the owner on the bench; the renders are a mock-up. Day palette alerts were not rendered. The 1 s render cadence and the 6 s duration against a real ride.
- Memory at run time (above), the `live` image's behaviour with `MFD_PHONE_ALERTS` off beyond "it builds and is 64 B smaller" (nothing was flashed).
- The icons are stand-ins and were judged only in the render.

### Bench test, 2026-12-11 (owner present, afternoon Pacific)

**Image.** `live-alerts` built clean from `311c3b2` (the PR head; `dirty=false`, `v0.1.1-18-g311c3b2f0916`): app 3,111,056 B, SHA-256 `2bce175e0e02…aa95f`, ELF SHA-256 `89843ab4d53e…bca7e`. The boot log printed `ELF file SHA256: 89843ab4d…` and `elf=89843ab4`. Board on COM3 (ESP32-S3), the owner's paired iPhone, no Vgate and no simulator: **engine data was absent** (the OBD link never connected; `acq=connecting/waiting`).

**Procedure.** Backed up `nvs`, `otadata`, the factory slot and `ota_2` first (private folder, outside any repository; the board booted `ota_2`, `live` from `269e61c`, ELF `f47add50…`). Flashed the app at 0x10000 (digest verified), erased `otadata` (0x310000, 0x2000) so the factory slot booted, `nvs` untouched. Console captured over USB. At the end the factory slot and `otadata` were written back and verified (digest matched), `ota_2` was read back and its SHA-256 equals its backup (`7a13a87c…5b413b46`), `nvs` was not restored (it changes at run time; the bond was kept), and the board boots `ota_2` with ELF `f47add505…` (`elf=f47add50 compiled=Dec 11 2026_03:07:54`).

**Console (raw, no names or text in these lines).** Every boot: `CTS secured=1 … enc=1 auth=1 bonded=1` about 1.3 s after boot, then `ALERTS state what=discovered` at 2.56 s and `subscribed` at 2.68 s (`ALERTS mem … free_int=52479 largest_int=31744 min_int=32764`). Message lines have the form `ALERTS msg app=1 uid=… title_bytes=4|7 shown_len=4 free_int=64003..69375 min_int=32764`. Counters printed when the phone link dropped (Bluetooth switched off on the phone):

| Link | events | PreExisting or call category | fetched | other app (dropped after the AppIdentifier) | posted | removed | timeouts | malformed | queue dropped | inbox dropped |
|---|---|---|---|---|---|---|---|---|---|---|
| first (boot at t=0, link lost at 64 s) | 118 | 117 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |
| second (95 s) | 237 (cumulative) | 234 | 3 | 2 | 1 | 0 | 0 | 0 | 0 | 0 |

**Results (owner observations unless a log line is cited; no times were stated, so delay and duration are not measured).**

| Test | Result |
|---|---|
| 1. Message in each mode | A WhatsApp message in Telemetry gave the full-screen takeover with icon and sender, no text: "looked right". A message in Speed and RPM, Hybrid and Navigation each showed the expected layout: "looked right". Delay from send to display and duration were **not measured** (the owner gave none). Phone to board: the first Title was parsed 1.2 s after subscribing at boot, i.e. well under the 1 s render cadence plus request time. Navigation was reported right; whether a route was running in the RE app was not recorded. |
| 2. "+N more" | Three quick messages: the alert restarted and counted up ("both worked", with 3). |
| 3. Removal | Dismissing or reading a message on the phone while its alert showed cleared it promptly (owner). It was done in the first boot session, whose counters were not printed (they print only when the link drops), so no `removed` count backs it; in the second session no removal was made (`removed=0`). |
| 4. Reboot with notifications on the phone | Board rebooted by RTS with unread notifications: no alert appeared. The log shows the burst skipped before any request (117 of 118 events), no timeout, no malformed response, no queue or inbox drop. |
| 5. Excluded apps | WhatsApp Business and one other app: no alert. |
| 6. Lamp | **Not tested**: no Vgate simulator, so the warning light could not be set. Renders only. |
| 7. Memory | Internal heap over the whole session: `free_int` 52,479 B right after subscribing, 64,003 to 69,375 B afterwards; `min_int` **32,764 B from boot and never lower**, through every alert, burst and reconnect. The `live` low point of 55,400 B is not the same measure (the log's `min_int` is the lowest ever, set during start-up; the `live` boot low-water was 29,604 to 31,108 B on 2026-12-09), so no like-for-like comparison with 55,400 B can be made from this session. Alerts did not lower the minimum. |
| 8. Accented or non-Latin name | Not tested (no such contact). |

**Finding.** After every reconnect iOS sent one notification of an allowlisted app (WhatsApp, 4-byte title) **without the PreExisting flag**, and the client posted it about 1.2 s after subscribing. The owner confirmed on a watched reconnect that the alert shows on the panel. So an old WhatsApp notification re-alerts after each link loss (and once at boot in the first session). It is the one the Stage 0 capture saw as "one non-PreExisting event in the burst". The client does not log the flags or category of an event, so what distinguishes it is not known. **Owner decision, 2026-12-11: fix it with the quiet window above, not a date check.** The window is 3 s against the 1.2 s observed. Not yet confirmed on the board: that the stray notification is dropped, and that 3 s is enough on every reconnect (it was seen once per reconnect, 4 times).

**Not observed:** delay and duration in numbers; the lamp; non-Latin names; calls; a Teams message (Teams is not set up on the phone); a route running in Navigation (not recorded).

## Stage 2: incoming calls

**Owner brief, 2026-12-11.** Calls take over the full screen in every mode and show the caller's name, or the number when the caller is not a contact. The call clears when it ends. The owner will not answer or decline on the bike, so there is no answer or decline path. Everything is in `live-alerts` only; `live` is unchanged.

**Basis (measured, Stage 0, `docs/verification-ancs.md`, regular call, phone locked).** While ringing: category 1 (IncomingCall) from `com.apple.mobilephone`, flags `0x1a`, title = caller, subtitle = a number label (`home`), message `Incoming Call`. When the caller hung up about 19 s later: that notification was Removed, and 30 ms later a category 2 (MissedCall) notification was Added. **Not observed:** WhatsApp and Teams calls (bundle and category unknown; they ring through CallKit), answering or declining, a call with the phone unlocked.

**Decisions made in this stage (agent, from the brief; owner to confirm).**

| Decision | Value |
|---|---|
| Which events start a call | An **Added** event of category 1 that is not PreExisting and not inside the quiet window (`mfd_ancs_event_action()` returns `MFD_ANCS_FETCH_CALL`). The quiet window applies to calls like messages: a call that rings inside the 3 s after a (re)subscription is lost. |
| Which apps | WhatsApp, Teams and the regular phone app by name, **and any other app** (the fallback below). WhatsApp Business (`net.whatsapp.WhatsAppSMB`) stays excluded as a source, for calls too, whatever the fallback says; the brief did not mention it, so this follows the Stage 1 owner decision. |
| **The fallback** | One named decision in the portable code: `MFD_ALERT_CALL_ACCEPT_ANY_APP` (1) and `mfd_alert_call_app_from_bundle()` in `firmware/include/mfd/phone_alert_text.h`. A category 1 notification from an app not named above is accepted and drawn with the plain handset. Set it to 0 and only the three named apps raise a call alert. It is a placeholder until WhatsApp and Teams calls are observed; the bundle of every call is logged (`ALERTS call-app ... bundle=`; an app identifier, no personal data) so the bench settles it. |
| What is fetched | The AppIdentifier, then the **Title only** (64-byte limit, cleaned as Stage 1 does). The Subtitle (the number label) and Message are never requested. An empty title shows no text, only the icon. |
| Icon | WhatsApp and Teams: their stand-in icons at 96 px. Phone app and fallback: a plain handset (`gen3_icon_call_handset_l`, 96 px, stored as a 4-bit alpha mask, 4,608 B, a line drawing made for this project). Stand-ins until Stage 4. |
| When it clears | On the **Removed** event for that UID; on **phone link loss** (the client posts `ANCS_ALERT_LINK_LOST` from `clear_session()`: disconnect, reconnect, Service Changed); and after `call_max_ms` = **90 s, a placeholder**, in case a Removed never arrives. A Removed that arrives while the title is still being fetched cancels the request, so nothing is shown. |
| Priority | A call beats any message alert. A message on show when a call starts is dropped. A message that arrives during a call is kept (the newest, with the "+N more" count of the ones before it) and drawn after the call clears, with a fresh 6 s timer starting then, however the call ended. A second call replaces the first and restarts the cap; the first call's Removed (another UID) changes nothing. |
| Missed call (category 2) | Not drawn as an alert. Stage 2 logged and ignored it; Stage 3 (below) counts it for the badge. |

**Layout.** One layout for every gen3 mode, Codes included (`draw_alert_call` in `gen3_face.cpp`): the clock at the top, the 96 px icon above the caller in Montserrat 32 (the largest stock font already in the image), the status row under it. The warning lamp, or the ECU chip when engine data is lost, stays visible, as in Stage 1 (this extends the owner's lamp decision to calls). A name that does not fit one line goes on two (the second cut with "..."); no name shows the icon alone, centred. The caller is drawn in the same plain full-screen path as the Stage 1 takeover (the retained scenes are dropped and rebuilt when the call ends). The rim RPM arc and charge needle are not drawn during a call: it is full screen, unlike the Speed and RPM message layout.

**Not drawn in a larger font.** A bigger caller name than Montserrat 32 would need another stock font or the gen3 font family (the Liberation Sans Bold source is not in the repository); neither was done, because the margin under the slot (below) is small.

**Render cadence.** As Stage 1: the face renders once a second, so a call appears up to 1 s after it arrives and clears up to 1 s after its Removed.

### Call renders

Same tool as above. Names and numbers are SYNTHETIC (the number is a reserved fictional-range style number). Every scene reports `layout_conflicts=0`.

| File | Shows |
|---|---|
| [call-telemetry-lamp-on.png](mfd-hmi-gen3/phone-alerts/call-telemetry-lamp-on.png), [call-speed-lamp-on.png](mfd-hmi-gen3/phone-alerts/call-speed-lamp-on.png), [call-hybrid-lamp-on.png](mfd-hmi-gen3/phone-alerts/call-hybrid-lamp-on.png), [call-navigation-lamp-on.png](mfd-hmi-gen3/phone-alerts/call-navigation-lamp-on.png), [call-codes-lamp-on.png](mfd-hmi-gen3/phone-alerts/call-codes-lamp-on.png) | the call in each mode, warning light on (two stored codes) |
| [call-telemetry-ecu-lost.png](mfd-hmi-gen3/phone-alerts/call-telemetry-ecu-lost.png) | engine data lost: the ECU chip stays |
| [call-speed-whatsapp.png](mfd-hmi-gen3/phone-alerts/call-speed-whatsapp.png) | the WhatsApp stand-in icon |
| [call-speed-long-name.png](mfd-hmi-gen3/phone-alerts/call-speed-long-name.png) | a very long name, on two lines, the second cut with "..." (Teams icon) |
| [call-speed-number-only.png](mfd-hmi-gen3/phone-alerts/call-speed-number-only.png) | a caller that is only a number |
| [call-speed-no-title.png](mfd-hmi-gen3/phone-alerts/call-speed-no-title.png) | no title: the icon alone |
| [message-after-call.png](mfd-hmi-gen3/phone-alerts/message-after-call.png), [speed-after-call.png](mfd-hmi-gen3/phone-alerts/speed-after-call.png) | the message that arrived during a call, 1 s after the call cleared; then the ordinary face 10 s later |

### Stage 2 checks, run on 2026-12-11 (agent, no board)

Same commands as the Stage 1 run above (host suites extracted verbatim from `host.yml` and run in `espressif/idf:v5.5.6`; the two `unittest discover` runs; `tools/render/render.sh docs/research/mfd-hmi-gen3/phone-alerts`; `firmware/build.sh live-alerts`; `firmware/build.sh live`). The tree was uncommitted when built.

| Check | Result |
|---|---|
| C++ host suites (`-std=c++17 -Wall -Wextra -Werror -pedantic`), all of the "Build and test C++17 and SVG renderer" step | exit 0, including `phone_alert_text_test`, `phone_alert_test` |
| `phone_alert_text.h` as C11 (`gcc -std=c11 -Wall -Wextra -Werror -pedantic`) | compiled |
| `python -m unittest` in `firmware` and `tools/fonts` | 42 and 41 tests, OK |
| Render | 12 new scenes, `layout_conflicts=0`; the 17 earlier renders are byte for byte unchanged |
| Icons | `tools/icons/gen3_icons.py` regenerated: the diff of `gen3_icons.c` only adds the handset (existing 24 icons unchanged) |
| `firmware/build.sh live-alerts` | built, exit 0; no warning from the changed files |
| `firmware/build.sh live` | built, exit 0; the same four warnings as before; app 2,972,480 B, identical to the Stage 1 figure |

What the new host tests cover: the event decision (category 1 fetched as a call, PreExisting calls, Modified, missed and voicemail ignored, Removed); the call-app rule (the three named apps, the fallback for others and for an empty identifier, WhatsApp Business excluded); the queue's call kind; the quiet window with calls (inside, at the edge, just after); and in the model: start, clear by UID (and another UID changes nothing), clear on link loss, the 90 s cap (to the millisecond, and a late Removed does nothing), call beats message (the message on show is dropped), a message during a call shown after it with a fresh 6 s whether the call ended by Removed, by the cap or by link loss, "+N more" through a call, a second call replacing the first (and the first's Removed ignored), an empty title, bounds, and the scripted source.

### Image sizes, Stage 2

| | `live` | `live-alerts` Stage 1 (#187 merged) | `live-alerts` Stage 2 |
|---|---|---|---|
| App image | 2,972,480 B | 3,111,568 B | **3,118,608 B** (+7,040 B) |
| Free in the 3 MiB factory slot (3,145,728 B) | 173,248 B | 34,160 B | **27,120 B** |

The handset is stored as a 4-bit alpha mask (`DEPTH` in `tools/icons/gen3_icons.py`; LVGL `LV_IMG_CF_ALPHA_4BIT`), which saved 4,608 B against the first Stage 2 build (3,123,216 B, margin 22,512 B). In the renders the only pixels that change are inside the handset, by at most 9 of 255 per channel, which is not visible. A 2-bit mask would save another 2,304 B but shows stepped edges (largest difference 42 of 255), so it was not used. The Stage 1 icons stay at 8 bits (their renders are byte-stable); moving the six 96 px message icons to 4 bits would save about 13.8 KB more and would change their renders slightly. **The margin is above the 20 KB stop line but small: Stage 3 and above all Stage 4 (official logos) will not fit the factory slot at this rate.** The 4 MiB `ota_2` slot has room; whether `live-alerts` features are meant to ship from the factory slot or only from `ota_2` is an owner decision before Stage 4. Section and RAM figures were not measured for Stage 2; the client adds two static words and a bool.

### Stage 2 bench procedure (owner rule, 2026-12-11; replaces the Stage 0 and Stage 1 flashing procedure)

Bench and dev builds go in **`ota_2`** (0xC00000, 4 MiB). The factory slot holds only a release-tagged build: never write it, and never erase `otadata` to boot it for a test. **`ota_1` (0x800000) holds the owner's v2 build: never write, erase or read-modify it.** The Wi-Fi maintenance upload is not used for this: while `ota_2` runs, it writes into `ota_1`.

1. Back up `ota_2`, `otadata` and `nvs` privately (outside any repository).
2. Flash `live-alerts` app-only to 0xC00000.
3. Leave `otadata` as it is (the board already boots `ota_2`). Confirm the ELF of the new image in the boot log.
4. Test (below). At the end write `ota_2` back from its backup and verify the digest. Restore `otadata` only if it changed. Confirm the board boots `ota_2` with ELF `f47add505f41…`.

Tests, owner present, without a second person to call: WhatsApp Desktop on the PC linked to the WhatsApp Business account calling the regular WhatsApp account (this also exercises the Business exclusion, since the call lands in regular WhatsApp); or a PC calling service calling the iPhone's number for a regular call; or Teams on the PC calling the phone's Teams account, if set up. For each call record the bundle ID (`ALERTS call-app`), category and flags (`ALERTS ns`), and that the screen cleared when the call ended (`ALERTS call-removed`). Then the quiet-window check left from Stage 1: toggle phone Bluetooth a few times, confirm the stray old message no longer alerts and `quiet_dropped` rises, then send a message about 10 s after a reconnect and confirm it still alerts.

Size against both slots: `live-alerts` is 3,118,608 B, which leaves 27,120 B under the 3 MiB factory slot (3,145,728 B) and **1,075,696 B under the 4 MiB `ota_2` slot (4,194,304 B)**. With `ota_2` as the bench slot, the 3 MiB margin no longer limits `live-alerts`; the question of where Stage 4 ships from is then one of release builds only.

### Stage 2 bench test, 2026-12-11 (owner present)

**Image and procedure.** `live-alerts` built from the Stage 2 tree (app 3,118,608 B, SHA-256 `df66c731…c1e5`, ELF `0e4709d4…`; the tree was committed except this record). Backed up `ota_2`, `otadata` and `nvs` (private folder, outside any repository; `ota_2` SHA-256 `7a13a87c…5b413b46`, equal to the Stage 1 backup). Flashed the app only to 0xC00000 (`ota_2`), digest verified; `otadata`, the factory slot and `ota_1` were not touched. The boot log printed `elf=0e4709d4`. At the end `ota_2` was written back from the backup and read back (SHA-256 equal), `otadata` was read back before and after and was unchanged (so not rewritten), and the board boots `ota_2` with ELF `f47add50…` (`elf=f47add50 compiled=Dec 11 2026_03:07:54`). `nvs` was not restored (it changes at run time).

**Console (raw; no names, numbers or text appear in these lines).**

| Call | Bundle (`ALERTS call-app`) | Category and flags (`ALERTS ns`) | Title | Cleared |
|---|---|---|---|---|
| Regular call, a real person calling | `com.apple.mobilephone` | 1, `0x1a` | 6 bytes, shown | Removed 19.5 s after it arrived (`ALERTS call-removed`) |
| WhatsApp call, a real person calling | `net.whatsapp.WhatsApp` | 1, `0x1a` | 6 bytes, shown | Removed 23.3 s after it arrived (`ALERTS call-removed`) |

**Owner observation:** both calls took over the screen with the caller and the right icon, and the screen cleared when each call ended. The answer-on-the-bike and decline cases were not tried. The calls were placed in whichever gen3 mode the board was in; the mode was not recorded.

**Findings.**
- A WhatsApp call raises a category 1 notification from `net.whatsapp.WhatsApp` with the same flags as the regular call, so no fallback was needed for it. The any-app fallback was not exercised.
- After each hang-up a category 2 (MissedCall) notification was Added and ignored, as designed. The WhatsApp missed-call notification was removed and re-Added with a new UID about every 1.5 s for at least 11 s (UIDs 130 to 134 in this run), each time replacing the previous one. **Stage 3 must count missed calls by call, not by Added event.**
- On this boot the stray old message that Stage 1 found arrived 0.12 s after the subscription and was dropped by the quiet window (`action=quiet`).
- Memory: `min_int` stayed at 32,620 B (the start-up low) through both calls.

**Not tested, by the owner's choice:** the Bluetooth-toggle quiet-window check (toggle several times, confirm `quiet_dropped` rises, then a message about 10 s after a reconnect still alerts). The one boot-time drop above is the only quiet-window evidence from this run. Teams was not tested.

### Stage 2 not verified

- **Board run:** see the bench test above. Link loss clearing a call was not exercised on the board.
- **Teams calls:** bundle, category and flags still unknown (WhatsApp was observed, above).
- Whether a call alert clears when the call is answered or declined on the phone, a call with the phone unlocked, and a call from an unknown number. A call the caller hung up was observed.
- A call that arrives within 3 s after a reconnect is dropped by the quiet window (accepted trade-off).
- The 90 s cap against a real ring (a regular call rang about 19 s on the bench).
- The caller's name as drawn: accented and non-Latin names (cleaned as in Stage 1: base letters and `?`).

## Stage 3: the missed-call badge

**Owner decisions, 2026-12-11.** No missed-call popup. A small, discreet handset badge with the missed-call count beside the clock, in the same place on every screen and in every mode, in the accent colour rather than the alert red. Only calls missed while the board is connected count; missed calls resent on reconnect (flagged PreExisting) never count. The count clears when the phone removes the missed-call notification, or when the board powers off, whichever comes first. No missed-messages indicator.

### Evidence: the Stage 2 bench log (measured, 2026-12-11)

Read from the raw console log of the Stage 2 bench (private; it held no names, numbers or text in these lines; a copy is in the private folder `alerts-stage2-bench`). Times are from the board's clock; UIDs are the phone's. Flags `0x1a` = important + positive and negative action, `0x18` = positive and negative action.

| Time | Event | Category | UID |
|---|---|---|---|
| 156.657 s | Removed (regular call hung up) | 1 | A |
| 156.686 s | **Added**, 30 ms later | 2 | B |
| 188.309 s | Removed (WhatsApp call hung up) | 1 | C |
| 188.428 s | Removed (the regular call's missed notification B, 32 s after it appeared, 119 ms after the WhatsApp call ended) | 2 | B |
| 188.429 s | **Added**, 120 ms after the call ended | 2 | D |
| 194.338 s / 194.339 s | Removed D, **Added E 1 ms later** | 2 | D, E |
| 195.838 s / .839 s, 197.338 s / .339 s, 198.838 s / .839 s | the same swap again, every 1.5 s | 2 | E to F to G to H |
| 207.749 s | Removed H, **not re-added** | 2 | H |

What this shows. (1) The category 2 Added event follows the category 1 Removed event within 30 to 120 ms, for the regular app and for WhatsApp. (2) WhatsApp re-adds its missed-call notification under a new UID every 1.5 s, always with the Removed and the Added within 1 ms of each other, so counting Added events would count one call about thirteen times in 20 s. (3) The churn ends in a Removed with no Added (207.7 s): the notification went away. (4) A regular call's missed notification was removed, apparently by the phone when the WhatsApp call ended; that is a genuine removal and must lower the count. The log does not say what ended the churn or removed the notification at 188.4 s (the owner's action or iOS), and the category 2 events were never fetched, so **their app is not in the log.**

### The counting rule (`mfd_missed_*` in `phone_alert_text.h`)

The owner's suggested rule held against the log, with one change: the "same app" condition is dropped, because a Notification Source event carries no app (it would need an extra request per category 2 event) and nothing in the log needs it. Named constants: `MFD_MISSED_MATCH_MS` 2000, `MFD_MISSED_SETTLE_MS` 2000.

1. **Follow ringing calls.** A category 1 Added event that is not PreExisting and not inside the quiet window puts its UID on a list of up to 4 ringing calls. A call that rings inside the quiet window, or is PreExisting, is never followed, so its miss never counts.
2. **A call ends.** A category 1 Removed event for a followed UID starts a wait of `MFD_MISSED_MATCH_MS` for its miss.
3. **Count once.** A category 2 Added event (not PreExisting, not in the quiet window) inside that wait counts one missed call and takes the wait. Observed gaps are 30 and 120 ms; 2 s leaves room. A call that ends with no category 2 after it (answered or declined on the phone) counts nothing.
4. **The churn adds nothing.** A category 2 Added event with no wait open, right after the Removed event of a counted notification, is the phone replacing it: it takes over the entry (new UID) and adds nothing. If both a wait and a recent removal are open, the new call wins (this is the 188.4 s case above: B removed, D added, D is the new call).
5. **Clearing.** A counted notification that is Removed and not replaced within `MFD_MISSED_SETTLE_MS` leaves the count. The observed gap in the churn is 1 ms, so 2 s cannot confuse a replacement with a removal. **Consequence: the badge lags the phone's clearing by about 2 s, plus up to 1 s for the render.** The count is in RAM only: power-off clears it.
6. **Capacity.** 16 calls are tracked; beyond that they are still counted but can only clear at power-off. The badge shows the count up to 9 and "9+" above that (`MFD_MISSED_BADGE_CAP`, `missed_badge()`).

### Link loss: the count resets (owner decision, 2026-12-11)

**Owner decision, 2026-12-11: a lost link (or a Service Changed resubscription) resets the count to 0.** The first version of this stage kept the count; the owner chose the reset. Reason: after a reconnect the phone resends its notifications as PreExisting, and a new connection numbers UIDs from 0 again (the Stage 0 capture shows uid 0, 1, 2 after a reconnect), so a kept call could never be matched to its removal and would sit on the badge until power-off. **Trade-off the owner accepted: a dropout wipes missed calls the rider has not yet seen on the board**, even though the phone still lists them. Calls missed after the reconnect count again. A ringing call and a pending miss are dropped too. A related limit: a call that ends in the 2 s before the link drops is lost. The change is `mfd_missed_link_lost()` calling `mfd_missed_reset()`.

### Where it runs

The ANCS client feeds every Notification Source event to the tracker in the host task, with the event time to the millisecond (a render at 1 Hz could not tell a 1 ms replacement from a removal). The tracker lives under the same spin lock as the inbox; the render task reads the count (`ancs_alerts_missed_count()`, which also settles expired removals) once per render and gives it to the face (`gen3_face_set_missed()`). About 0.5 KB of static RAM, no heap, no task. A change of the count is logged as `ALERTS missed t_us= count=` (no names or text).

### Drawing

`draw_missed_badge()` in `gen3_face.cpp`, called after the clock on every gen3 screen (Telemetry, Speed and RPM, Hybrid, Navigation, Codes), also during message and call takeovers, wherever the clock shows. A handset (`gen3_icon_call_handset_s`, 18 px, a 4-bit alpha mask of 162 B, the same line drawing as Stage 2) and the count in Montserrat 16 (already enabled for other faces), in the accent colour. The place is fixed, just right of the clock: the clock is 78 px wide for every HH:MM (tabular digits, measured with the gen3 font), so the badge starts at x = 282, sits on the clock's baseline, and ends at about x = 321 for "9+", inside the rim ring (inner radius 199 px) and clear of the warning lamp (status row), the RPM arc and every live value. No count, no badge; no layout of any mode changes for it. In Speed and RPM a change of the count rebuilds the retained scene (it is rare). **Not fitted: the 12-hour clock** ("12:42 PM" is 130 px wide and would push the badge into the ring). The product never selects it (nothing sets `HourFormat::H12`); if it ever does, the badge needs another place.

### Stage 3 renders

Same tool as above (`tools/render/render.sh docs/research/mfd-hmi-gen3/phone-alerts`). Night palette. Every scene reports `layout_conflicts=0`; the 29 earlier renders in the folder are byte for byte unchanged. The Codes scenes show only the badge on the host (the gen2 face that draws the rest is stubbed in the renderer; the ring seen there is left over from the previous scene).

| File | Shows |
|---|---|
| `badge-telemetry-1.png`, `-2.png` (warning light on), `-9plus.png` | Telemetry, counts 1, 2 and 9+ |
| `badge-speed-1.png`, `-2.png`, `-9plus.png`, `badge-speed-0000-9plus.png` | Speed and RPM, and the widest clock (00:00) with 9+ |
| `badge-hybrid-1.png`, `-2.png`, `-9plus.png` | Hybrid |
| `badge-navigation-1.png`, `-2.png`, `-9plus.png` | Navigation |
| `badge-codes-1.png`, `-2.png`, `-9plus.png` | Codes |
| `badge-message-speed.png`, `badge-message-telemetry.png` | during a message takeover (Speed and RPM, Telemetry) |
| `badge-call-telemetry.png`, `badge-call-telemetry-9plus.png` | during a call takeover |
| `badge-none-after-call.png` | count 0: no badge |

### Stage 3 checks, run on 2026-12-11 (agent, no board)

Commands from the repository root in Git Bash, Docker Desktop on Windows, as for Stage 1: the "Build and test C++17 and SVG renderer" step of `.github/workflows/host.yml` extracted verbatim and run in `espressif/idf:v5.5.6`; `python -m unittest discover -s firmware -p "test_*.py"` and `-s tools/fonts`; `tools/render/render.sh docs/research/mfd-hmi-gen3/phone-alerts`; `python tools/icons/gen3_icons.py`; `firmware/build.sh live-alerts`; `firmware/build.sh live`. The tree was uncommitted when built.

| Check | Result |
|---|---|
| C++ host suites (`-std=c++17 -Wall -Wextra -Werror -pedantic`), the whole step | exit 0, including `phone_alert_text_test` and `phone_alert_test` |
| `phone_alert_text.h` as C11 | compiled |
| `python -m unittest` in `firmware` and `tools/fonts` | 42 and 41 tests, OK |
| Render | 21 new scenes, `layout_conflicts=0`; earlier renders unchanged |
| Icons | `gen3_icons.py` regenerated: the diff of `gen3_icons.c` only adds the 18 px handset (the existing 26 icons unchanged) |
| `firmware/build.sh live-alerts` | built, exit 0; no warning from the changed files (the `draw_speed` unused-function warning is the one `live` also has) |
| `firmware/build.sh live` | built, exit 0; app **2,972,480 B, identical to Stage 2**; the same four warnings |

What the new host tests cover (`phone_alert_text_test.cpp`, `phone_alert_test.cpp`): one count for a regular missed call at the bench timing (30 ms); one for a WhatsApp missed call through ten 1.5 s Removed-and-re-Added swaps (120 ms first); two separate calls make two, including two churning notifications at once; PreExisting calls and misses never count, a call that rings inside the quiet window does not count, a category 2 inside the quiet window does not count, and a miss with no ringing call before it does not count; an answered call (Removed with no category 2) counts nothing, and the match window is half open (one millisecond inside counts, exactly 2 s does not); clear on removal at exactly the settle time, a double removal and an unknown UID change nothing, the count comes back for a later call; link loss resets the count to 0, a new connection's UID 2 changes nothing, calls missed after the reconnect count again (and a second drop wipes them), a removal in progress, a ringing call and a pending end are dropped, power-off clears everything; more calls than entries are still counted; the badge text for 0, 1, 2, 9, 10 and a huge count ("9+"); and the badge is independent of the alert model.

### Image sizes, Stage 3

| | `live` | `live-alerts` Stage 2 | `live-alerts` Stage 3 |
|---|---|---|---|
| App image | 2,972,480 B | 3,118,608 B | **3,119,696 B** (+1,088 B) |
| Free in the 3 MiB factory slot (3,145,728 B) | 173,248 B | 27,120 B | 26,032 B |
| Free in the 4 MiB `ota_2` slot (4,194,304 B) | | 1,075,696 B | **1,074,608 B** |

### Stage 3 not verified

- **Board run: not done.** The bench test needs the owner present (procedure above: `ota_2`, restore at the end, boot ELF `f47add505f41…`). To run: missed calls from WhatsApp Desktop (Business account) to the regular WhatsApp account, and a regular call if possible. Check the count is right for each (one per call, not one per re-add), that it clears about 2 s after the missed call is cleared on the phone, that two calls count two, that a reboot with missed calls still on the phone does not bring the badge back, and what a call answered or declined on the phone does (expected: nothing counted).
- Whether the phone removes a missed-call notification when the call history is viewed, and when iOS removes it by itself (the 188.4 s removal is unexplained).
- Teams missed calls (not observed), declined calls (the notification sequence is not known), and a missed call while the phone is locked versus unlocked.
- Link loss: the reset, and counting again after the reconnect, on the board.
- The badge on the panel: judged in the render only; its visibility against the real panel and in daylight is not known.

### Open questions, Stage 3

- **The 2 s lag** between the phone clearing a missed call and the badge clearing (owner has not objected).
- **Badge size and place** after seeing it on the panel; the 12-hour clock has no place.

## Stage 4: official logos (WhatsApp only)

**Owner decision, 2026-12-11.** The brief was the official logos of WhatsApp, iMessage and Teams. Research found official files only for WhatsApp, so the owner decided **WhatsApp only**: iMessage and Teams keep their stand-in icons; the plain handset stays for regular calls, unknown apps and the badge. WhatsApp Business stays excluded.

### Sources (read 2026-12-11; pages as fetched that day, not re-verified)

| Brand | Official source | Finding | Used |
|---|---|---|---|
| WhatsApp | The official WhatsApp logo pack, supplied by the owner's download | The pack holds Glyph, Inline and Stacked logos in green, black and white, as AI, SVG and PNG. The glyph is used. | yes |
| Microsoft Teams | [Microsoft trademark and brand guidelines](https://www.microsoft.com/legal/intellectualproperty/trademarks). The Teams branding page (`microsoft.com/en-us/microsoft-teams/branding-guidelines`) timed out twice and was **not read**. | No downloadable Teams logo found. Logos and app or product icons "can never be used without an express license"; no use on tangible goods or packaging (the example is a Teams-branded headset); no alteration; no implied affiliation; licence requests to trademarks@microsoft.com. No minimum size or clear space found. | no |
| Apple Messages (iMessage) | [Apple design resources](https://developer.apple.com/design/resources/), [marketing guidelines](https://developer.apple.com/app-store/marketing/guidelines/), [trademark guidelines](https://www.apple.com/legal/intellectual-property/guidelinesfor3rdparties.html) | Apple publishes **no Messages app-icon file** (the design resources hold a Messages UI template, not the icon; the App Store marketing artwork licence covers the App Store icon for Developer Program members' App Store marketing only). The trademark guidelines bar third parties from Apple-owned icons and logos without an express written licence, with no non-commercial exception. | no |

**Download.** The owner approved the download on 2026-12-11 and the logo pack was kept in a private folder outside the repository. It was handled as untrusted data: its listing was read, and one file was extracted and read before use. Nothing from it was run.

**File used.** `01_Glyph/01_Digital RGB/03_SVG/Digital_Glyph_Green_RGB_2026.svg`: 1,181 B, SHA-256 `f7b1311db718533e671645f57cd94b92f0e006e61d7e6581a80675fc5a478fc4`; two paths, one fill `#25d366`, `viewBox` 720 by 720. It is the bare glyph (speech bubble and handset), not an app-icon tile. Committed unaltered as `tools/icons/logos/Digital_Glyph_Green_RGB_2026.svg`, with a NOTICE entry.

**Notes.** The 32 px use (Navigation bottom line) is the smallest drawn. On the Speed and RPM and Telemetry takeovers and on the call screen the logo is the largest element, by design of the alert.

### Conversion

`tools/icons/gen3_icons.py` has a logo path next to the alpha masks. The source file is rendered by the same headless browser on a black and on a white page at each size, fitted in a square box with `object-fit: contain` (proportional, nothing cropped or reshaped), and colour and alpha are recovered from the two renders (a = 1 - mean(white - black) / 255, colour = black / a).

**Shared data (owner, 2026-12-11: "share data or files where it allows for better space usage").** The WhatsApp glyph is one flat colour, so it is not stored as a colour image. Each size is an 8-bit alpha mask (`gen3_icon_logo_whatsapp_s|m|l`) and all three share **one colour constant**, `gen3_icon_logo_whatsapp_rgb = 0x25D366`, which the script reads back from the render and which equals the file's `#25d366` exactly (no RGB565 rounding). The face draws the mask in that colour instead of the palette accent (`alert_icon_colour()`). The script stops if a logo has more than one colour (it would need a true-colour format, which this version does not have). A first version stored RGB565 with alpha, 3 bytes a pixel; it cost 25,536 B at the sizes below, against 8,512 B now. Every other icon, and the stand-ins, are byte for byte as before; `create_icon()` is unchanged.

**Sizes (owner, 2026-12-11: smaller is fine, "the important bit is who it is").** 32 px in the Navigation bottom line, 48 px in the Hybrid lower half, 72 px on Speed and RPM, the Telemetry takeover and the call screen (the stand-ins are 40, 64 and 96). Each logo is centred in the slot of the stand-in size, so the sender text, the lamp and every other position did not move.

The generator writes `Logo: <file>` lines in the header of `gen3_icons.c`; `firmware/third_party_notices.py` has a package "Official app logos embedded in the gen3 icons" matched by those lines, so every image's `THIRD_PARTY_NOTICES.txt` lists them, and a logo file no package names fails the notices step (new test). The WhatsApp stand-in masks are removed (unused).

### Renders

`tools/render/render.sh docs/research/mfd-hmi-gen3/phone-alerts`; 66 scenes, `layout_conflicts=0` in each. Night palette: the existing WhatsApp scenes (`alert-navigation`, `alert-speed`, `alert-hybrid-more`, `alert-speed-lamp-on`, `alert-codes-lamp-on`, `call-speed-whatsapp`, and the badge scenes that show it) now show the logo, at the sizes above. New, **day palette**: `day-alert-0.png` to `day-alert-4.png` (a WhatsApp message after each swipe: five modes, the file number is the order) and `day-call-whatsapp.png` (the call screen). The renderer got a `render_day` switch for these. By eye: the logo is not distorted or clipped at 32, 48 or 72 px; on the night palette it is a clean green on black; on the warm day palette (cream `#F2E8D5`) the green reads clearly, with less contrast than the dark text beside it, and nothing about the surrounding warm palette was changed to suit it. iMessage and Teams scenes are unchanged. Not seen: the panel itself.

### Checks, 2026-12-11 (agent, no board; the tree was committed except this record)

| Check | Result |
|---|---|
| Host C++ suites (the "Build and test C++17 and SVG renderer" step of `host.yml`, extracted verbatim, `espressif/idf:v5.5.6`) | exit 0 |
| `python -m unittest discover -s firmware -p "test_*.py"`, `-s tools/fonts` | 43 and 41 tests, OK (one new notices test) |
| Render | 66 scenes, `layout_conflicts=0`; only scenes that show a WhatsApp alert were committed as changed (one other scene re-encoded to different PNG bytes with no visible change and was left as it was) |
| `firmware/build.sh live-alerts` | built, exit 0; no new warning (the `draw_speed` one `live` also has) |
| `firmware/build.sh live` | built, exit 0; same four warnings |

### Image sizes, Stage 4

| | `live` | `live-alerts` Stage 3 | `live-alerts` Stage 4 |
|---|---|---|---|
| App image | 2,972,480 B (**identical to Stage 3**) | 3,119,696 B | **3,113,456 B** (-6,240 B) |
| Free in the 3 MiB factory slot (3,145,728 B) | 173,248 B | 26,032 B | **32,272 B** |
| Free in the 4 MiB `ota_2` slot (4,194,304 B) | | 1,074,608 B | **1,080,848 B** |

Flash cost of the logo: masks 5,184 + 2,304 + 1,024 = 8,512 B and the 4-byte colour, less the 14,912 B of the removed WhatsApp stand-in masks: net -6,396 B of data; the image is 6,240 B smaller than at Stage 3 (the drawing code grew by 156 B), so `live-alerts` fits the factory slot again. (An earlier build of this branch, RGB565 with alpha at 40, 64 and 96 px, was 3,149,520 B and 3,792 B over the factory slot; the shared-colour mask and the smaller sizes replaced it.)

### Stage 4b: iMessage and Teams from Flaticon (owner, 2026-12-15)

**Decision.** The owner chose Flaticon icons for iMessage and Teams, so every app has a recognisable icon. This does not license the Apple or Microsoft marks: the two icons are third-party artwork imitating those marks, used on the owner's decision. The Flaticon free licence needs attribution to the author; each file has a NOTICE entry (Teams: Enamo Studios; the iMessage author is still to be filled in as `<AUTHOR TO CONFIRM>`).

**Sources.** `tools/icons/logos/Flaticon_iMessage_128.png` and `Flaticon_Teams_128.png`: 128 px RGBA PNGs supplied by the owner. The stand-ins (`msg_imessage_*`, `msg_teams_*`) are removed.

**Storage.** Both have several colours, so they cannot use the one-colour mask path. `tools/icons/gen3_icons.py` now detects that and stores each size as an LVGL `LV_IMG_CF_INDEXED_8BIT` image: a 256-entry palette of B, G, R, A (median cut over the colours of the browser's scaled render, entry 0 fully transparent) followed by one index byte a pixel. Alpha is in the palette. RGB565 with alpha was rejected: the board builds with `LV_COLOR_16_SWAP=y` and the host render without, so a true-colour array would be right on only one of them; an indexed palette does not depend on the byte order. `create_icon()` recolours only the 4-bit and 8-bit alpha masks; a colour image is drawn as it is. Sizes are those of the WhatsApp logo (32, 48, 72 px), each centred in the stand-in slot.

**Cost.** 1,024 + n² B per size, 11,584 B per icon, 23,168 B for both, against 14,912 B for the six stand-in masks removed: net +8,256 B of data. Builds, 2026-12-15 (`firmware/build.sh`): `live` app 2,554,720 B and `live-nav` app 2,540,960 B, both inside the 3 MiB factory slot (3,145,728 B). The earlier `live-alerts` margin figures above are older and were not re-measured.

**Checked.** `python tools/icons/gen3_icons.py` regenerates `gen3_icons.c` with every earlier array unchanged (the diff only removes the six stand-ins and adds six images). `python -m unittest discover -s firmware -p "test_*.py"`: 45 tests passed (the notices package now lists the two files). `tools/render/render.sh`: the iMessage icon on the takeover, Teams on Hybrid and on the call screen, WhatsApp on Navigation and Speed and RPM, looked right in the renders (host LVGL 8.3.11, a mock-up).

**Not verified.** Not seen on the panel (colour, 32 px legibility, daylight). The palette path was only exercised in the host render, not on the board. The Teams and iMessage author names are not recorded.

### Stage 4 not verified

- Not seen on the panel: the logo's colour on the real SH8601, at 32 px, and in daylight. Bench check needs the owner and the `ota_2` procedure above.
- Teams and iMessage: no official file or licence route was found; see Stage 4b for the Flaticon icons used instead (a Teams licence would come from trademarks@microsoft.com; iMessage has no route).
- The brand-page text above is as fetched by a reading agent on 2026-12-11.

## `live-alerts` flashed as the everyday image (2026-12-11)

Owner decision, 2026-12-11: `live-alerts` goes into `ota_2` and stays there as the everyday image.

**Image identity.** Built with `firmware/build.sh live-alerts` from `main` at `02117d6` (#190), clean tree (`dirty=false`), version `v0.1.1-18-g02117d636a35`. App 3,113,456 B, SHA-256 `2e71339ade2ef8b39f1c1e800e24632bdcb1f0be0e4d609fc31b914214ea4035`. ELF 21,531,720 B, SHA-256 `9088ad96e182dca832226f37d3de414ed30abdce959073f0ef8bd27bc1ab8891` (the boot log prints `elf=9088ad96`, compiled `Dec 12 2026_00:47:31` UTC). Keep this ELF for decoding any core dump it writes.

**Procedure and results (board on USB, COM3, owner confirmed).**
1. Read back `ota_2` (0xC00000, 4 MiB), `otadata` (0x310000, 0x2000) and `nvs` (0x9000, 0x6000) into a private folder, outside any repository. SHA-256: `ota_2` `7a13a87c4b1876b4c3414e209772072fc6f84b8a9819baba644aeef85b413b46` (equal to the earlier backups of `live` `269e61c`, ELF `f47add505f41…`; this is the way back), `otadata` `01169fe2…9b4f`, `nvs` `f5ff66ce…66b7`.
2. Wrote the app only to 0xC00000 (esptool `write-flash`, 3,113,456 B); the write hash check passed and `verify-flash` reported "digest matched". `factory`, `otadata`, `ota_1` and `nvs` were not written.
3. `otadata` was read back after the flash: SHA-256 equal to the backup, so unchanged.
4. Reset over USB and captured 45 s of the boot log (private). Measured: the bootloader loaded the app from 0xc00000; `MAINT boot=normal slot=ota_2`; `elf=9088ad96`; the stored phone bond was used (`CTS identity=stored bonds=1`), the link came up encrypted and authenticated within 1.05 s, time was read over CTS; `ALERTS state what=discovered`, then `what=subscribed detail=ds+ns` at 2.45 s (ANCS subscribed). The first notification after the subscription was dropped as quiet-window (`action=quiet`), as designed. No panic or reset in the capture. OBD stayed at `acq=connecting` because the Vgate adapter was not powered, as expected on the bench.
5. Not done: a WhatsApp message to see the logo on the panel (optional, left for the owner), and the missed-call and call bench checks listed above.

**Slot state after this flash.** `factory`: release `v0.1.1`, not written. `ota_0`: `live-coredump-test` (older build; recorded 2026-12-10 and not touched here). `ota_1`: the owner's v2 build, not touched. `ota_2`: `live-alerts` from `02117d6`, ELF `9088ad96…`. `otadata` selects `ota_2` (unchanged). `nvs` holds the phone bond and was not written by the flash.

**Rollback.** Write the private `ota_2` backup back to 0xC00000 and verify; `otadata` needs no change; `live` `269e61c` (ELF `f47add50…`) then boots again.

## Call banner during a route (2026-12-13)

**Owner decision, 2026-12-13 (voice discussion), changing the 2026-12-11 brief.** The brief said a call is full screen in every mode. With a route running, a call is full screen only while the next turn is far away (the cruise view). At the handover to the turn arrow (`CruiseGate::turn_shown`, about 1 mi or 60 s, placeholders) it becomes a compact banner that reuses the message layouts: on Navigation the bottom line (icon 40 plus caller), on Hybrid the lower half under the turn row (icon 64 plus caller, no oil and battery tiles). The turn arrow and the distance stay visible. With no route, calls stay full screen in every mode. Message alerts are unchanged.

Decisions the implementation took where the spec was silent (to confirm):
- The banner exists on Navigation and Hybrid only. A rider who has swiped to Telemetry, Speed and RPM or Codes inside a turn step sees the full-screen call there (no banner layout, and the per-turn pull-back has already been used for that step).
- A straight instruction is not a turn: no banner, the call stays full screen.
- The banner stays for the rest of the step once the arrow shows, including the greyed Reconnecting screen; it ends with the route.
- If the pull-back comes due during a call, the screen underneath switches to the nav screen and the banner is drawn there.
- Call icons: the handset at 40 and 64 px (new `call_handset_nav`, `call_handset_hyb`; 4-bit alpha), the WhatsApp logo at its 32 and 48 px sizes, the Teams stand-in at 40 and 64 px. A call with no name shows the icon alone.

Renders: `docs/research/mfd-hmi-gen3/route-switch-2026-12-13/` (`route-call-*`, and the two earlier `call-hybrid-lamp-on` and `call-navigation-lamp-on` scenes, which now show the banner because the render's default route is at 400 m). Logic: `firmware/include/mfd/gen3_route.hpp` (`RouteSwitch::call_banner`).

## Open questions for the owner

- **Silent notifications.** ANCS flags a notification delivered silently (`0x01`, for example a muted chat or a Focus mode). Stage 1 shows them like any other; whether a muted chat should alert on the bike is undecided. The flag is available to the client.
- **Group chats.** For a group the sender may be in the Subtitle and the group name in the Title; Stage 1 reads only the Title, as decided, so a group message would show the group name. Not observed.
- **Show Previews.** The setting was not recorded on the bench; it is not known whether it changes the Title under Never or When Unlocked.
- **Duration** (6 s) and **render cadence** (1 s) after a ride.
- **Call fallback and cap** (`MFD_ALERT_CALL_ACCEPT_ANY_APP`, `call_max_ms` 90 s): confirm after WhatsApp and Teams calls are observed.
- **Factory slot margin** (27,120 B): only matters if `live-alerts` is ever a release build; bench builds go in `ota_2` (1,075,696 B free).
