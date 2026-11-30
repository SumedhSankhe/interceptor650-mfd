# Prior art: iPhone navigation guidance on external hardware (ANCS and alternatives)

> **Review status (2026-11-30):** preserved as written. The [independent review](independent-review.md) downgrades finding 7 to REPORTED: two projects use nRF Connect for first pairing, but the cause is a single uncited narrative (row 6a). ZSWatch now recommends its own companion app (contradiction 6). Both Espressif ANCS examples auto-reject incoming calls (row 3c). See the [evidence register](evidence-register.md).

Scope: open-source implementations and published reports that obtain turn guidance from an iPhone and show it on external hardware, with emphasis on ANCS clients (ESP32, smartwatch firmware) and anything that handles Google Maps (`com.google.Maps`) specially. Desk research only, performed 2026-11-30 with `gh` (read-only API) and web search/fetch. Nothing was cloned, built or run; nobody tested anything on a phone or board. Extends, does not repeat, `docs/research/navigation.md` (SteedPilot, Motor_Display, NavDisplay, RoyalEnfieldObd) and `docs/research/phase-2-ble-diagnostics.md`. Evidence tags: OFFICIAL / SOURCE / REPRODUCED / REPORTED / INFERRED / UNKNOWN.

## Key findings

1. **No credible prior art was found that shows native Google Maps iOS turn guidance (maneuver, distance) reaching external hardware, with or without a companion app.** Searches of GitHub repos, code, issues and the web found no code, test fixture, issue, log, photo or video of an ANCS payload from Google Maps during navigation. [UNKNOWN: absence of evidence in public search, not proof of absence; GitHub code search was rate-limited and returned empty for several dotted-identifier queries.]
2. **`com.google.Maps` is verified as the bundle id handled in third-party ANCS clients, but only as an icon/name mapping.** Pebble OS maps it to a Google Maps icon (`ancs_known_apps.h`), Bangle.js maps it to the display name "Google Maps" (`apps/ios/boot.js`). Neither parses navigation content. [SOURCE]
3. **One documented, but weak, report that Google Maps emits ANCS notifications of CategoryID 10 (Location).** An Apple Developer Forums post from May 2017 (no iOS version, no replies) says Google Maps notifications arrive as "location (10)" while Apple Maps sent none. No title/message text was given, and it is unknown whether this was navigation or location-sharing. Older than 2 years: possibly stale. [REPORTED]
4. **The esphome-ancs reference lists Google Maps as category `location` (10), "Location-sharing alerts only".** This is project documentation, not captured payloads; no iOS version or date is given. The statement is consistent with, but does not prove, that navigation does not post ANCS notifications. [REPORTED]
5. **Several projects assert iOS offers no navigation data over ANCS** (JANIS README: "no navigation data at all"; its premise is that apps cannot read other apps' notifications). These are the authors' claims, not tests of Google Maps. [REPORTED]
6. **ANCS clients that work with no companion app on an ESP32-S3 exist and are credible for ordinary notifications**: Espressif's own ESP-IDF example (both Bluedroid and NimBLE; ESP32-S3 listed) and the ZSWatch smartwatch ("No companion app is required"). [OFFICIAL for IDF example support matrix; SOURCE for ZSWatch code and docs]
7. **Pairing with iOS requires a generic BLE tool (nRF Connect) per two unrelated projects** (esphome-ancs `docs/pairing.md`, ZSWatch `phone_setup.md`): custom accessories no longer appear in Settings > Bluetooth on recent iOS. Two independent project docs agree; iOS versions are described loosely ("iOS 15-16 ... consistent by 17-18"). Not independently reproduced by us. [REPORTED by two parties; close to REPRODUCED but without logs]
8. **Every working iPhone turn-by-turn display found uses a companion app that does the routing itself** (Sygic BLE HUD, JANIS, esp32-ios-nav) or Android notification parsing (GMapsParser, Chronos). None uses Google Maps on iOS. [SOURCE/REPORTED, see below]
9. **Google Maps on iOS now has Live Activities / glanceable directions** (press coverage 2023-2024). Live Activities are not delivered over ANCS. Whether native navigation additionally posts a notification visible to ANCS in 2026 is UNKNOWN. [REPORTED for press; INFERRED for the ANCS conclusion]

## Domain verdict

**Insufficient evidence, leaning negative.** No prior art demonstrates native Google Maps iOS guidance on external hardware without a companion app; the only (weak, 2017/undated) indications suggest Google Maps notifications seen over ANCS are location-category items, with no confirmed guidance text. Only a physical ANCS capture on a current iPhone/Google Maps build can settle it.

## A. Verified implementations of ANCS clients (code inspected; real-world navigation evidence: none)

These establish that the ANCS plumbing is reproducible on ESP32-class hardware. None demonstrates navigation.

| Project | License (LICENSE file) | Commit inspected | Stack | Status |
|---|---|---|---|---|
| [espressif/esp-idf `examples/bluetooth/nimble/ble_ancs`](https://github.com/espressif/esp-idf/tree/master/examples/bluetooth/nimble/ble_ancs) and `examples/bluetooth/bluedroid/ble/ble_ancs` | Apache-2.0 (repo) | repo HEAD `63cfb033de58` (2026-11-28); NimBLE example last changed `8c194a826c62` (2026-08-12) | ESP-IDF master; README target table lists ESP32-S3 for both stacks | Actively maintained |
| [wonderslug/esphome-ancs](https://github.com/wonderslug/esphome-ancs) | MIT | `a04a826edc8c` (2026-10-11) | ESPHome external component on native NimBLE over ESP-IDF; README says tested with `esp32dev` (not S3) | Active; 3 open issues |
| [Smartphone-Companions/ESP32-ANCS-Notifications](https://github.com/Smartphone-Companions/ESP32-ANCS-Notifications) | GPL-3.0 | `c71030e7f5ab` (2025-10-22) | Arduino ESP32 core, Bluedroid-style `BLEDevice` API | Slow; 28 open issues |
| [ZSWatch/ZSWatch](https://github.com/ZSWatch/ZSWatch) | GPL-3.0 | `9ae70dfa0d62` (2026-11-24) | nRF Connect SDK / Zephyr `bt_ancs_client` (`app/src/ble/ble_ancs.c`) | Active |

Details:

- **ESP-IDF NimBLE example (`main/ble_ancs.c`)**: decodes the 8-byte Notification Source event (EventID, EventFlags, CategoryID, CategoryCount, NotificationUID), maps CategoryID to strings including `CategoryIDLocation`, and parses Get Notification Attributes responses (AppIdentifier, Title, Subtitle, Message, MessageSize, Date, action labels) by `attrs[0]`/16-bit length. It only logs; no app filter or maneuver parsing. [SOURCE] Its README states all three ANCS characteristics require authorization and that ANCS may be unpublished at any time (Service Changed). [OFFICIAL, Espressif doc]
- **esphome-ancs**: exposes `category`, `app_id`, `title`, `message` to automations; `docs/app-id-reference.md` and `docs/categories/location.md` list `com.google.Maps` as location category 10 with the note "Location-sharing alerts only". The documentation is hand-written reference material, not a capture log. [SOURCE for the doc text; REPORTED for its truth] README: "No app to install", yet requires nRF Connect to pair; cannot coexist with Bluedroid features (`bluetooth_proxy`, `ble_client`). This coexistence note is relevant because #15 plans a GATT central link to the OBD adapter alongside ANCS (NimBLE would need to host both roles; not demonstrated here). [SOURCE, INFERRED relevance]
- **Smartphone-Companions library (`src/ancs_ble_client.cpp`)**: requests AppIdentifier, Title, Message, Date; Title/Message requested with the length bytes `0x00,0x10`, which as a little-endian 16-bit value would be 4096 (INFERRED from ANCS framing; the code comments are not authoritative). Subscribes to Notification Source (UUID `9FBF120D-...`) and Data Source; sets `ESP_LE_AUTH_REQ_SC_BOND`. No navigation handling. [SOURCE]
- **ZSWatch**: subscribes to Notification Source and Data Source via the Nordic `bt_ancs_client`, keeps buffers for AppId, title, subtitle, message, etc. Docs: "No companion app is required" on iOS, nRF Connect needed for pairing, with a stated plan to remove that need. No Google Maps special-casing was found in `ble_ancs.c`; the only nav issue ([#66](https://github.com/ZSWatch/ZSWatch/issues/66)) concerns Gadgetbridge (Android). [SOURCE]

Reproducibility: the pairing and notification-forwarding steps are reproducible by documentation. Whether they work on iOS 18/19/26 is not shown by dated logs in these repos. [UNKNOWN]

## B. Smartwatch firmware: ANCS present, navigation absent for iOS

| Project | ANCS? | Google Maps special-casing | Evidence |
|---|---|---|---|
| [coredevices/PebbleOS](https://github.com/coredevices/PebbleOS) (Apache-2.0, `94e3d98daa0d`, 2026-11-27) | Yes, full ANCS client (`subsys/bluetooth/clients/ancs/ancs.c`, `pebble/services/notifications/ancs/`) | Icon only: `ancs_known_apps.h` has `APP("com.google.Maps", TIMELINE_RESOURCE_NOTIFICATION_GOOGLE_MAPS, ...)` | SOURCE. Presentation mapping, not parsing. |
| [espruino/BangleApps `apps/ios`](https://github.com/espruino/BangleApps/tree/master/apps/ios) (MIT, `26131c2ecf40`, 2026-11-28) with Espruino `bluetooth_ancs.c` | Yes | Display-name table only: `"com.google.Maps": "Google Maps"` in `boot.js` | SOURCE. README describes notifications and Shortcuts-based weather/calendar/location injection via notifications; no navigation. |
| [InfiniTimeOrg/InfiniTime](https://github.com/InfiniTimeOrg/InfiniTime) (GPL-3.0, `840348c7541c`, 2026-11-24) | **No ANCS** (only a `sdk_config.h` hit); uses Alert Notification Service and a custom Navigation Service (`00010000-78fc-48fe-8e23-433b3a1942d0`) fed by companion apps; iOS app is InfiniLink | n/a | SOURCE (docs `doc/ble.md`, README link to InfiniLink iOS). |

Observation: Gadgetbridge's navigation support for InfiniTime and Bangle.js (release 0.75.0 per web search snippet; page not fetched) and BangleApps issue [#4364](https://github.com/espruino/BangleApps/issues/4364) (CoMaps navigation instructions) are Android notification-listener based. Contrast only. [REPORTED]

## C. Demonstrations and companion-app approaches for contrast

| Project | What it demonstrates | License | Commit | Notes |
|---|---|---|---|---|
| [alexanderlavrushko/BLE-HUD-navigation-ESP32](https://github.com/alexanderlavrushko/BLE-HUD-navigation-ESP32) | Sygic iOS (unofficial hidden BLE HUD feature) writes instruction/distance/speed-limit to an ESP32 GATT peripheral; example payload `0x01320A3335306D` = 50 km/h, right turn, 350 m | Not stated in fetched README; not verified from a LICENSE file | not recorded | Sygic app in foreground to connect, screen may then lock; feature resets on app restart. Per README. Not Google Maps. [REPORTED/SOURCE for protocol] |
| [Vicky26072002/JANIS](https://github.com/Vicky26072002/JANIS) | ESP32-S3 consumes ANCS/AMS/CTS and a custom service; iOS app (SwiftUI, MapKit/OpenRouteService) does the routing and streams ≤95-byte NAV packets | No license file (API 404) | `4f292db0e15e` (2026-11-26) | README photos only; very recent, 0 stars. States ANCS has "no navigation data at all". [REPORTED] |
| [ysiduc/esp32-ios-nav](https://github.com/ysiduc/esp32-ios-nav) | Flutter iOS app with OSM/OSRM routing; ESP32 gets nav over GATT plus ANCS for calls/messages | No license file | `78965caaca9a` (2026-11-24) | Companion-app routing. [REPORTED] |
| [pourooshhota/Navigation-Assistant](https://github.com/pourooshhota/Navigation-Assistant) | ESP32-C3 OLED + Flutter BLE app | No license file | `9d7f6ae4f8fb` (2026-05-20) | Not inspected beyond metadata. |
| [alexanderlavrushko/BLE-bike-navigation](https://github.com/alexanderlavrushko/BLE-bike-navigation) | Same author, bike variant | not verified | n/a | Last push 2024-03-10; not inspected. |

Not code-inspected beyond README level; photos or video were not viewed. None of these is native Google Maps.

## D. Android notification-listener projects (contrast only)

- [3v1n0/GMapsParser](https://github.com/3v1n0/GMapsParser): Kotlin library that parses Google Maps Android turn-by-turn notifications (`NavigationData.kt`, `NavigationListener`); LICENSE.md (SPDX header LGPL-3.0-or-later in source), HEAD `93daa72323e5`, last commit 2022-08-24, abandoned/stale. Demonstrates that Android exposes structured guidance via a notification listener. [SOURCE]. There is no iOS equivalent API. [INFERRED from OFFICIAL iOS sandboxing; consistent with JANIS claim]
- Chronos / ChronosESP32 (fbiego): navigation feature tied to the Chronos Android app per web-search snippets; repo could not be resolved with `gh` under the name tried. [REPORTED; not verified]
- Existing repo entry NavDisplay (Android accessibility forwarding) already covered in `docs/research/navigation.md`.

## E. Abandoned or low-signal ANCS repositories (not inspected in depth)

[S-March/esp32_ANCS](https://github.com/S-March/esp32_ANCS) (no license, last commit 2018-05-22, "Initial commit"); [ddlsmurf/WatchyBLEClient](https://github.com/ddlsmurf/WatchyBLEClient) (no license, 2021-03-04); [paweb88/CarWatch](https://github.com/paweb88/CarWatch) (iPhone notifications on a car display over BLE, no license, 2018-10-02); [toastmod/GooglePixelWatch-for-iPhone](https://github.com/toastmod/GooglePixelWatch-for-iPhone) (POC ANCS client for Pixel Watch, no license, last commit 2026-11-04 "Group notifications by app identifier"; no Maps/navigation issues); [k97/WearBridge](https://github.com/k97/WearBridge) (MIT, 2026-11-25, iPhone to Wear OS via ANCS). Hackaday logs on an ESP32 ANCS HUD (2020-01-18, 2020-07-12) mention ANCS only and no navigation, with 2024 comments reporting bonding difficulty. [REPORTED] None found to filter or parse Google Maps.

## F. Speculative or unverified claims

- Apple Developer Forums thread "ANCS-Notification with apple's Maps?" (May 2017; [link](https://developer.apple.com/forums/thread/77981)): reports Google Maps arrives as category "location" (10) and Apple Maps not at all. Zero replies, no iOS version. [REPORTED, possibly stale]
- Apple Developer Forums thread (Aug 2017; [link](https://developer.apple.com/forums/thread/85149)): asks how to read Apple Maps turn-by-turn into a BLE OLED; unanswered; does not mention ANCS. [REPORTED]
- Medium article "Turn by turn Navigation on small displays": appeared in search results but returned HTTP 403; not read.
- Press on Google Maps Live Activities (MacRumors 2023-02-08, 2024-01-10, 2024-02-28; 9to5Google 2024-07-17): describes the lock-screen Live Activity and glanceable directions, not ANCS. Press coverage is 2+ years old. [REPORTED]

## Reproducibility assessment for this project

- Reproducible: an ESP32-S3 ANCS client using the Espressif NimBLE example as a reference (SOURCE for APIs, OFFICIAL for support). Reference code may be studied but not copied; the three ANCS UUIDs are public.
- Not demonstrated by anyone found: a Google Maps navigation notification over ANCS with parseable maneuver/distance, its update cadence, behavior when locked, reroute and arrival.
- Pairing UX on current iOS (nRF Connect needed per two projects) is a product concern: a one-time generic BLE tool is not a companion app of ours, but is a user step.
- Because ANCS can carry only what the notification contains (Title, Subtitle, Message, MessageSize, category), a Google Maps notification would at best yield free text to be parsed. [INFERRED from OFFICIAL ANCS attribute list]

## Open questions requiring physical iPhone/board testing

1. Does native Google Maps post any notification (appearing in Notification Source) during active navigation on a current iOS and Google Maps build? With the phone locked? With Live Activities on/off?
2. If so: CategoryID, AppIdentifier, Title/Subtitle/Message text, localized formats, update behavior (new UID vs modify event), cadence, and whether distance/maneuver text is present.
3. Do reroute, arrival, and navigation-end generate distinct, detectable events (EventID removed)?
4. Does a bonded accessory without a companion app reconnect reliably after screen lock and iOS updates?
5. Can NimBLE on ESP32-S3 host the ANCS client (peripheral advertising, solicitation UUID) and the Vgate GATT central link (#15) concurrently, and what is the internal-RAM cost?
6. Do the Notification Source categories and "location" classification of Google Maps from 2017 still hold? Capture and archive with synthetic/sanitized fixtures only.

## Sources

- [Espressif ESP-IDF NimBLE ANCS example](https://github.com/espressif/esp-idf/tree/master/examples/bluetooth/nimble/ble_ancs); [Bluedroid ANCS example](https://github.com/espressif/esp-idf/tree/master/examples/bluetooth/bluedroid/ble/ble_ancs)
- [wonderslug/esphome-ancs](https://github.com/wonderslug/esphome-ancs), `docs/app-id-reference.md`, `docs/categories/location.md`, `docs/pairing.md`
- [Smartphone-Companions/ESP32-ANCS-Notifications](https://github.com/Smartphone-Companions/ESP32-ANCS-Notifications), `src/ancs_ble_client.cpp`
- [ZSWatch/ZSWatch](https://github.com/ZSWatch/ZSWatch), `app/src/ble/ble_ancs.c`, `website/docs/getting-started/phone_setup.md`
- [coredevices/PebbleOS](https://github.com/coredevices/PebbleOS), `include/pbl/services/notifications/ancs/ancs_known_apps.h`
- [espruino/BangleApps](https://github.com/espruino/BangleApps), `apps/ios/boot.js`, `apps/ios/README.md`
- [InfiniTimeOrg/InfiniTime](https://github.com/InfiniTimeOrg/InfiniTime), `doc/ble.md`
- [3v1n0/GMapsParser](https://github.com/3v1n0/GMapsParser)
- [BLE-HUD-navigation-ESP32](https://www.github.com/alexanderlavrushko/BLE-HUD-navigation-ESP32); [JANIS](https://github.com/Vicky26072002/JANIS); [esp32-ios-nav](https://github.com/ysiduc/esp32-ios-nav)
- Apple Developer Forums [77981](https://developer.apple.com/forums/thread/77981), [85149](https://developer.apple.com/forums/thread/85149)
- Hackaday.io logs [159352/173080](https://hackaday.io/project/159352/log/173080), [169103/180691](https://hackaday.io/project/169103/log/180691)
- [Apple ANCS specification](https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Specification/Specification.html) (cited by search result; not re-fetched in this pass)
- MacRumors Live Activities coverage: [2024-01-10](https://www.macrumors.com/2024/01/10/google-maps-live-activities-support-continues/), [2024-02-28](https://macrumors.com/2024/02/28/google-maps-rolls-out-glanceable-directions); web search only, pages not fetched
- Not fetched / failed: Medium article (HTTP 403); GitHub code search (rate-limited for several queries)
