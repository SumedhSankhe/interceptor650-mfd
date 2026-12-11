# V1 phone alerts

**Design record and Stage 1 verification · started 2026-12-11 · Stage 1 (message alerts) implemented in a pull request, not merged, not flashed**

This record holds the owner's V1 phone-alert decisions, the stage plan, the freeze exception for Stage 1, and what is and is not verified. The bench facts behind the design are in [verification-ancs.md](../verification-ancs.md#phone-alerts-stage-0-bench-capture-2026-12-11) (Stage 0). Statements are kept apart: **owner decision**, **measured** (with date), **inferred**, **not done**.

## Owner decisions (2026-12-11)

**Sources**
- Messages from WhatsApp (`net.whatsapp.WhatsApp`), iMessage (`com.apple.MobileSMS`) and Microsoft Teams (expected `com.microsoft.skype.teams`, not yet observed).
- Calls: regular, WhatsApp and Teams.
- WhatsApp Business (`net.whatsapp.WhatsAppSMB`) is excluded.

**What is shown.** The app, as an icon, and the sender. Never the message text. The final icons are the official app logos, scaled proportionally, each with a NOTICE entry (Stage 4). Until then the face draws plain stand-in icons made for this project.

**Message alerts, by gen3 mode**

| Mode | Layout |
|---|---|
| Navigation | replaces the bottom line (destination distance); the turn arrow and the distance stay |
| Hybrid | covers the whole lower half (rule, oil and battery tiles, bottom line); the turn row stays visible |
| Speed and RPM | fills the interior, hiding the speed and RPM digits; the rim RPM arc and the C/D charge needle stay live |
| Telemetry | full-screen takeover |

Duration: **6 s, a placeholder**, tuned after a ride. A new message restarts the timer and shows "+N more".

**The bike warning lamp (#185) stays visible during a message alert in every mode** (owner, 2026-12-11). The alert layouts leave its place free; none covers it.

Calls are full screen in every mode (Stage 2). A missed call gets a small handset badge with a count beside the clock (Stage 3).

## Stage plan

| Stage | Content | State |
|---|---|---|
| 0 | Bench capture of ANCS traffic, no firmware change | done 2026-12-11 (#186) |
| 1 | Message alerts: production ANCS client, alert model, drawing in the four modes, stand-in icons | **this record; pull request open** |
| 2 | Calls (regular, WhatsApp, Teams), full screen in every mode | not started |
| 3 | Missed-call badge with a count beside the clock | not started |
| 4 | Official app logos with NOTICE entries | not started |

Each stage after 1 needs its own owner go-ahead. The alerts are not in `live`; enabling them there is a separate owner decision after the bench test (below).

## Freeze exception for Stage 1

The project is in a hardware-validation freeze (no new features while the unit waits to be mounted). **Owner, 2026-12-11: Stage 1 is authorized as an exception.** It is code, host tests and renders plus a bench variant, `live-alerts`. Nothing in `live` changes in behaviour: the option `MFD_PHONE_ALERTS` is off there, the alert drawing is compiled out of the face, and `live` built from this branch is 64 B smaller than from `main` (see "Image sizes and memory"). Bench testing needs the owner present.

## What Stage 1 builds

**Production ANCS client**, `firmware/waveshare/main/ancs_alerts.c`, behind `-DMFD_PHONE_ALERTS=ON` (variant `live-alerts` = `live` plus the option; refused beside `MFD_ANCS_CAPTURE`, and without `MFD_OBD_PHONE` and `MFD_POD_LISTEN`). It takes the bench capture's place on the phone link and is hooked in the same way (`cts_bench.c`, `pod_listen.c`).
- Starts by itself when the link is encrypted and authenticated. No console command, nothing to switch on.
- Discovery and subscription are the capture's (Data Source before Notification Source). GATT is serialized with CTS and the Tripper pod exactly as the capture does it: discovery waits for `cts_client_busy()` and `pod_busy()`, `ancs_setup_busy()` holds CTS reads, `cts_on_ancs_idle()` hands the link back.
- Notification Source events go through `mfd_ancs_event_action()` (`firmware/include/mfd/phone_alert_text.h`): an **Added** event that is not **PreExisting** (`0x04`) and not a call category (incoming, missed, voicemail) is fetched; PreExisting events are skipped before any request; Modified is ignored; Removed clears.
- Two requests per new notification, one in flight at a time: the AppIdentifier, then, only for an allowlisted app, the **Title** with a 64-byte limit. Subtitle and Message are never requested. Responses are parsed as a stream.
- The Title is cleaned (`mfd_alert_clean_title`): U+200E and other directional and zero-width marks, variation selectors, combining marks, emoji and symbols removed; accented Latin letters become base letters; other scripts become `?`; whitespace collapsed; invalid or cut-off UTF-8 skipped.
- A notification removed while its request is queued or in flight is dropped from the queue or marked cancelled; its alert is not posted.
- Bounded: request queue of 8 (drop-oldest, counted), inbox to the face of 4 (drop-oldest, counted), 3 s response timeout with a resynchronization quiet period. About 0.6 KB of static internal RAM; no heap, no PSRAM, no extra task, no log buffer.
- Log lines: `ALERTS state/mem/msg` with the app code, UID, byte lengths and heap figures. **The sender is never printed.** No capture of titles, subtitles or messages.

**Portable model**, `firmware/include/mfd/phone_alert.hpp`: the active message alert (app, sender, time), `message_duration_ms = 6000` as a named constant, restart on a new message, `more` ("+N more", counting earlier messages of the run, capped at 99), clear on removal of the notification on show, `MockAlertSource` for scripted events. `Kind` and the view carry the type of alert so Stage 2 can add calls without touching the message path.

**Drawing**, `gen3_face.cpp`. The face owns the model; the render task (`mock_dashboard.cpp`, `render()`) takes finished events from the ANCS inbox and passes them in before each render. An alert on show is drawn by the plain path (the retained scenes are dropped and rebuilt when it ends). Sender names are cut with "..." to the width the circle allows at their height. Layouts are listed under "Renders" below.

**Stand-in icons**, `tools/icons/gen3_icons.py`: a speech bubble (iMessage), a bubble with a handset (WhatsApp) and a square with a T (Teams), each at 40, 64 and 96 px. They are plain line drawings made for this project and are not the apps' logos; they carry no third-party rights. The existing 15 icons regenerated byte for byte.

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
| App image | 2,972,544 B | 2,972,480 B | **3,111,056 B** |
| `.dram0.data` + `.dram0.bss` (static internal RAM) | not measured | 69,940 B | 70,660 B (**+720 B**) |
| `.flash.rodata` | not measured | 1,615,748 B | 1,744,964 B (+129,216 B) |
| `.flash.text` | not measured | 1,193,864 B | 1,203,020 B (+9,156 B) |

`live-alerts` is 138,576 B larger than `live`: 44,736 B of icons (nine masks), the stock Montserrat 32 data, and the code. It fits the 3 MiB factory slot (3,145,728 B) with **34,672 B to spare** and the 4 MiB `ota_2` easily; any later growth of `live` needs this margin in mind. `live` from this branch is 64 B smaller than from `main`: the alert drawing is compiled out, and the one change in it is the split of `draw_speed` into its dials and its digits (same drawing calls).

**Heap.** The only internal RAM the alerts add is +720 B of static data (measured from the ELF). The client allocates nothing at run time: queue, inbox and buffers are static, and there is no task and no log buffer. **Run-time heap use, and the internal-heap low point against the `live` bench figure of 55,400 B, could not be measured without a board.** Expected cost beyond the static bytes (NimBLE GATT client buffers while ANCS traffic flows, LVGL objects on alert frames) is not known; that is what the bench test must measure, from the `ALERTS mem` lines.

### Not verified

- **Nothing has run on the board.** The ANCS client is compiled and linked only. Its discovery, subscription, request, response parsing, queue and inbox logic have not run against an iPhone, and the streaming parser (adapted from the capture's, which was bench-proven) has no host test, because it sits on NimBLE.
- That PreExisting events are skipped on a real reconnect, and that the board stays responsive through the burst.
- Title responses for WhatsApp, iMessage and Teams on the board; the Teams bundle identifier (expected `com.microsoft.skype.teams`, never observed); group chats; WhatsApp and Teams calls (skipped by the Stage 1 code, not measured).
- GATT serialization against the Vgate link, CTS and the pod in the `live-alerts` image (the hooks are the capture's, extended to the new client; `pod_listen.c` was changed to wait for it).
- The alerts on the panel: the renders are a mock-up. Day palette alerts were not rendered. The 1 s render cadence and the 6 s duration against a real ride.
- Memory at run time (above), the `live` image's behaviour with `MFD_PHONE_ALERTS` off beyond "it builds and is 64 B smaller" (nothing was flashed).
- The icons are stand-ins and were judged only in the render.

### Bench test (not done)

The owner was not present for this work, so nothing was flashed. When the owner is present and agrees: back up as Stage 0 did (the board boots `ota_2`; keep `nvs`, `otadata`, the factory slot and `ota_2`), flash the `live-alerts` app, erase `otadata` so the factory slot boots, have the owner send messages from WhatsApp, iMessage and Teams in each of the four modes, reboot the phone link to see the PreExisting burst, and restore `otadata` and the slots at the end. Record the `ALERTS mem` lines (free and minimum internal heap, which the capture logged the same way) and the results here.

## Open questions for the owner

- **Silent notifications.** ANCS flags a notification delivered silently (`0x01`, for example a muted chat or a Focus mode). Stage 1 shows them like any other; whether a muted chat should alert on the bike is undecided. The flag is available to the client.
- **Group chats.** For a group the sender may be in the Subtitle and the group name in the Title; Stage 1 reads only the Title, as decided, so a group message would show the group name. Not observed.
- **Show Previews.** The setting was not recorded on the bench; it is not known whether it changes the Title under Never or When Unlocked.
- **Duration** (6 s) and **render cadence** (1 s) after a ride.
