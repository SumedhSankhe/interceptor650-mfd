# Physical validation plan — native Google Maps guidance over ANCS

Status: proposed 2026-11-30. **Nothing in this plan has been run.** It is the reproducible experiment that the desk research in this directory could not replace. Running any stage that flashes the board needs owner approval and a separate, reviewed diagnostic PR. Stage A needs no board.

Scope: issue #7. Stationary bench and pedestrian-only scenarios. **No road testing, no riding, no phone interaction while moving on a vehicle.** No ECU writes. The ordinary interactive firmware is never modified; every board stage uses a separate diagnostic image and configuration in the style of the [Wi-Fi bench](../../verification/radio/wifi.md), with the recovery procedure in the [target README](../../../firmware/waveshare/README.md).

Do not run board stages while the independent BLE qualification or RTC work holds the Waveshare. Coordinate board access with the owner.

## Why this order

The desk research found no captured Google Maps ANCS payload anywhere ([evidence register](evidence-register.md), E-B1, E-C1). The most important unknown is therefore whether Google Maps posts an ordinary notification during navigation at all. Stage A answers most of that with the phone alone. Board stages B–D answer the protocol and embedded questions. Stage E is the coexistence gate and belongs after #15.

| Stage | Question | Needs board | Proves | Does not prove |
|---|---|---|---|---|
| A | Does Google Maps place navigation text in Notification Center? | No | Whether an ANCS-visible notification plausibly exists | ANCS delivery, text over BLE, cadence on an accessory |
| B | Can the board bond, discover ANCS and receive a known notification? | Yes | Protocol and pairing path on this hardware | Google Maps content |
| C | What exactly does Google Maps emit over ANCS? | Yes | Field availability, cadence, lifecycle | Riding reliability, coexistence |
| D | Does it survive lock, privacy settings, reconnects and bursts? | Yes | Lifecycle robustness, stale handling | Coexistence with the ECU link |
| E | Does it coexist with a simulated ECU central link? | Yes | Dual-role stability and resource budget | On-bike RF, road readiness |

## Record for every run

- Date and local time; iPhone model; exact iOS version and build; Google Maps app version (Settings → General → iPhone Storage → Google Maps, or the App Store page); Google Maps **Settings → Navigation** toggle states, including "glanceable directions" if present; system language, region and unit system; Google Maps distance-unit setting.
- iOS notification settings for Google Maps: Allow Notifications, Time Sensitive, Lock Screen/Notification Center/Banners, Show Previews (system and per-app), Scheduled Summary, active Focus; Live Activities permission for Google Maps.
- Board stages: firmware commit, diagnostic configuration name, ESP-IDF version, NimBLE configuration (roles, `MAX_CONNECTIONS`, `BT_CTRL_BLE_MAX_ACT`, `MAX_BONDS`, Secure Connections, key distribution), bond store state before the run.
- Raw logs stay private and outside the repository. The repository receives only sanitized, allowlisted fields (event type, category, flags, timing, attribute lengths and **synthetic or redacted** fixtures written by hand from the observed shape). Never commit notification text from other apps, contact names, addresses, device addresses, IRKs or bundle identifiers of unrelated apps.

## Stage A — phone-only observation (smallest next experiment)

No board, no firmware, about 30 minutes. Pedestrian or stationary only.

1. Enable Google Maps notifications. Record all settings listed above.
2. Pick a destination about 300–800 m away reachable on foot. Start Google Maps navigation in **walking** mode while stationary. Note what appears.
3. Lock the phone. After 30 s, wake the screen without unlocking. Record whether guidance appears as (a) a notification row, (b) a Live Activity card, (c) both, (d) nothing. Swipe up to open Notification Center and record whether a Google Maps **notification** (not the Live Activity) is listed, and its visible title/body.
4. Unlock and send Google Maps to the background (open another app). Pull down Notification Center and record the same.
5. Repeat steps 2–4 with the glanceable-directions/Live Activity setting toggled to the opposite state, and with Live Activities disabled for Google Maps in iOS Settings if that control exists.
6. Optional, owner-approved, pedestrian only: walk the route so that at least two maneuvers are passed. Before each maneuver and without interacting while walking near traffic, stop in a safe place and record whether the notification text changed, was replaced or was removed. Record arrival behavior at the destination.
7. Repeat steps 2–4 in **driving** or **two-wheeler** mode while stationary only. Do not drive.

Screenshots may be kept privately; publish only redacted crops without addresses or account details.

**Stage A outcomes**

- **Positive:** a Google Maps notification with maneuver and/or distance text appears in Notification Center during active navigation in at least one configuration. Proceed to Stage B/C.
- **Ambiguous:** only a Live Activity appears, or a notification appears with no guidance text (for example "Navigation in progress" or location-sharing text). Proceed to Stage C only to confirm what ANCS sees; expect a partial or fail result.
- **Negative:** no Google Maps notification appears in Notification Center in any configuration. ANCS is very unlikely to carry guidance, because ANCS mirrors delivered notifications (E-A6, E-A10). Record it in #7 and move to the fallback decision in [README](README.md#fallback-approach). Stage C can still confirm on the board if the owner wants direct evidence.

Stage A is evidence about Notification Center, not about ANCS. It cannot pass ANCS feasibility by itself.

## Stage B — ANCS protocol bring-up on the Waveshare

Separate diagnostic image, USB power, Wi-Fi off, no ECU adapter, no display integration in B0; B1 adds the existing mock dashboard to observe memory under load.

1. Configure NimBLE with central and peripheral roles enabled (see [ESP32 feasibility §1](esp32-feasibility.md#1-gap-role-versus-gatt-role)); advertise connectable with the ANCS service solicitation; LE Secure Connections with passkey shown on the serial log (B0) or the AMOLED (B1); ENC + ID key distribution so the iPhone IRK is stored; bond persistence in NVS; maximum one phone bond; explicit stationary bond-erase command.
2. Pair from the iPhone. Record whether the device appears in Settings → Bluetooth or a generic BLE tool is needed (E-C7), whether a pairing prompt and a notification-sharing permission appear, and the "Share System Notifications" toggle state.
3. After an encryption-change success event, discover ANCS by UUID, subscribe Data Source then Notification Source, and subscribe to Service Changed.
4. Two-stage fetch: for every Notification Source event request **AppIdentifier only**. Request Title, Subtitle, Message and MessageSize only for an allowlist (initially the identifier observed for Google Maps in Stage C, plus one synthetic test source such as a Reminders or Clock notification the tester creates).
5. Trigger 10 synthetic notifications from the test source. Measure time from creation to Notification Source event and to complete Data Source reassembly; fragment count; negotiated MTU and connection interval.
6. Reboot the board, wait longer than 15 minutes with the phone locked, and confirm automatic re-encryption with the stored bond.

Instrument: internal free heap, largest internal block, low-water mark and PSRAM after display init, after controller enable, after host sync, after advertising, after connection, after subscription, during a burst and after disconnect; host and worker stack high-water; queue depth and drops; ATT errors.

| Result | Condition |
|---|---|
| PASS | Bond with IRK present; ANCS discovered and both CCCDs written on 10 of 10 connections; all 10 synthetic notifications reassembled without overflow; reconnection after reboot and after ≥ 15 min idle without re-pairing; no allocation failure; B1 dashboard refresh cadence unchanged within the PR #21 baseline range. |
| PARTIAL | Pairing and receipt work but need a generic BLE tool for pairing, or reconnection needs manual action, or memory requires reduced LVGL buffers. Record the workaround and its cost. |
| FAIL | ANCS cannot be authorized or discovered on this board/iOS combination, or the board resets, asserts or exhausts memory. |

## Stage C — Google Maps content capture

Same image as Stage B. Stationary or pedestrian only, as in Stage A.

1. With the board connected and subscribed, start Google Maps navigation. Log every Notification Source event (EventID, EventFlags, CategoryID, CategoryCount, NotificationUID, local monotonic receive time) for **all** apps, and AppIdentifier for all apps. Fetch text only for the Google Maps identifier.
2. Exercise, wherever achievable without driving: navigation start; first maneuver displayed; maneuver change (pedestrian walk of at least two turns, owner-approved); a reroute (choose an alternative route in the app, or walk off-route on foot); arrival (destination within a few metres of the start point or reached on foot); ending navigation manually; app force-quit during navigation.
3. For each event record the raw Title/Subtitle/Message under a private log, then produce a sanitized shape description for the repository (for example `<distance> <unit> · <maneuver phrase> <road>`), the UID stability, and Added/Modified/Removed sequence.
4. Repeat with metric and imperial units and, if practical, a second system language, to measure parsing fragility.
5. Repeat with glanceable directions/Live Activities on and off.

| Field | PASS evidence required |
|---|---|
| Next maneuver | Text maps unambiguously to the v1 maneuver enum for left, right, straight, slight, keep, U-turn and roundabout cases observed |
| Distance to maneuver | Numeric distance with unit present and updated at least on each maneuver change |
| Road name | Present in a stable field |
| Roundabout exit | Exit number present in text when a roundabout is next |
| Rerouting | Distinguishable event or text |
| Arrival | Distinguishable event or text, or Removed on arrival |
| Remaining distance / ETA | Present (optional for v1) |

| Result | Condition |
|---|---|
| PASS | Google Maps notifications carry maneuver and distance for every observed maneuver, update at least on each maneuver change, and signal arrival or end with a Removed event, in at least one documented default-like configuration. |
| PARTIAL | Notifications exist but only some fields are present, distance updates only at sparse thresholds, only the first maneuver is delivered, or delivery depends on a non-default setting. Record which, because it drives the freshness decision in [ESP32 feasibility §6](esp32-feasibility.md#6-mapping-to-the-portable-model). |
| FAIL | No Google Maps navigation notification reaches ANCS in any tested configuration, or only non-guidance text (for example location sharing) arrives. |

## Stage D — lifecycle, privacy and stale-data handling

Run only after Stage C is PASS or PARTIAL.

| Scenario | Observe | Expected safe behavior |
|---|---|---|
| Phone locked vs unlocked; Maps foreground vs background | Event cadence and text in each state | Guidance continues or clears; never freezes as current |
| Show Previews: Always, When Unlocked, Never | Attribute lengths (0 = redacted?) | Empty text yields `unavailable`, not a guessed arrow |
| Driving Focus, another Focus, Scheduled Summary | Delivery delay or suppression | Delay beyond the freshness limit yields stale/unavailable |
| Voice guidance muted / sound off | Whether notifications change | Recorded only |
| Google Maps notifications disabled; Live Activities disabled | Whether ANCS events stop | Recorded only |
| iPhone Bluetooth toggle, walk out of range, board reboot | Reconnect time, PreExisting events, stale UID | Disconnect clears guidance immediately; reconnect requires a fresh notification; PreExisting events are not displayed as current without a policy decision |
| Burst: 0, 30 and 100+ unread notifications from synthetic sources at connect | Event count, memory, link stability | Bounded queues, no reset, guidance unaffected |
| Navigation ended in the app | Removed event | Guidance clears to idle/arrived |
| Unrelated notification arrives mid-route | Attribution | Never parsed as guidance (allowlist by identifier) |
| Service Changed / ANCS unpublished | Recovery | Treated as phone link loss for navigation |
| Bond deleted on iPhone only; on board only | Failure mode and recovery | Clear user-visible re-pair path, no silent replacement |

| Result | Condition |
|---|---|
| PASS | Every scenario produces the safe behavior column, with guidance never shown as current beyond the agreed freshness limit, and locked-phone delivery works with default notification privacy settings or a documented one-time setting. |
| PARTIAL | Works only unlocked, only with Show Previews = Always, or only with a manual reconnect step. |
| FAIL | Locked-phone delivery stops, guidance freezes, or unrelated notifications can be misattributed. |

## Stage E — simultaneous simulated ECU BLE traffic (later integration gate)

Only after #15 has a verified, read-only ECU central provider or a project-owned BLE peripheral that simulates the Vgate GATT profile, and after Stages B–D. Follows [phase-2 BLE coexistence plan](../phase-2-waveshare.md#ble-roles).

1. Both connection orders: phone first then ECU simulator; ECU simulator first then phone.
2. ECU simulator at the #15 cadence (start at 1 Hz per priority signal) while Stage C navigation scenarios and a synthetic notification burst run, with the mock dashboard rendering.
3. Drop and restore each peer independently.

| Result | Condition |
|---|---|
| PASS | No reset or assert; ECU sample age and nav-notification latency within limits set from the single-link baselines; losing either peer never stalls the other, rendering or recording; memory low-water stays above an owner-agreed margin. |
| PARTIAL | Works only with reduced connection count, extended intervals, reduced display buffers or a fixed connection order. |
| FAIL | Mixed-role operation is unstable or memory cannot accommodate both links with the dashboard. |

Wi-Fi plus BLE remains out of scope for this plan.

## End-to-end decision rule

| End-to-end verdict | Required stage results |
|---|---|
| Feasible | A positive; B, C, D PASS; E PASS |
| Conditionally feasible | A positive; B PASS; C and D at least PARTIAL with an owner-accepted limitation (for example arrow-only, or unlocked-only); E pending or PARTIAL |
| Infeasible | A negative and C FAIL, or B FAIL with no viable configuration |
| Insufficient evidence | Any required stage not run |

Record results in issue #7 and a new dated verification record. Do not close #7 on Stage A alone.
