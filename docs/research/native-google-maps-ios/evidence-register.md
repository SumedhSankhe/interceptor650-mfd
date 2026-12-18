# Evidence register — native Google Maps on iOS

Compiled 2026-11-30 from the four agent reports and the [independent review](independent-review.md). Classes:

- **OFFICIAL**: officially documented by Apple, Bluetooth SIG, Espressif, Google or Garmin.
- **SOURCE**: demonstrated in inspectable source code that was read.
- **REPRODUCED**: independently reproduced with concrete detail. In this register it is used only for repeated measurements in this repository's own bench records.
- **REPORTED**: reported but unverified (forum, press, README or documentation claim).
- **INFERRED**: reasoning from other evidence; the basis is stated.
- **UNKNOWN**: no adequate source.

"Checked by" names who examined the primary source: agent letter, **R** for the reviewer, **O** for the orchestrator. Most web pages were read through a summarizing fetch tool, so quotations from them are near-verbatim. Raw retrieval is noted where used. No entry rests on a physical test performed for this sprint.

## Protocol (ANCS)

| ID | Claim | Class | Source and version | Checked by |
|---|---|---|---|---|
| E-A1 | ANCS service `7905F431-B5CE-4E99-A40F-4B1E122D00D0`; Notification Source `9FBF120D-…` (notify), Control Point `69D1D8F3-…` (write with response), Data Source `22EAC6E9-…` (notify). | OFFICIAL | [Apple ANCS specification](https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Specification/Specification.html), archive, updated 2014-10-20 | A |
| E-A2 | Notification Source carries an 8-byte header (EventID, EventFlags, CategoryID, CategoryCount, NotificationUID); all text is fetched through Control Point and returned, possibly fragmented, on Data Source. | OFFICIAL (fields); SOURCE (byte layout) | ANCS specification and appendix; ESP-IDF `ble_ancs` examples | A, D |
| E-A3 | Attributes are free-form UTF-8 strings (AppIdentifier, Title, Subtitle, Message, MessageSize, Date, action labels). No structured maneuver, distance, units or state field exists. | OFFICIAL | ANCS appendix, Table 3-5 | A |
| E-A4 | CategoryID 10 = Location; the provider assigns categories on a best-effort basis. No definition of which apps use it. | OFFICIAL | ANCS appendix, Table 3-1 | A |
| E-A5 | ANCS characteristics require authorization, and there is no way around user authorization. The concrete pairing requirement is not specified by Apple. | OFFICIAL (spec); OFFICIAL-staff, informal | ANCS specification; [Apple forum 707391](https://developer.apple.com/forums/thread/707391), June 2022 | A |
| E-A6 | ANCS exposes iOS notifications only. Live Activities, Dynamic Island, widgets, app state and CarPlay data are outside its scope. | INFERRED | Specification scope; no Apple statement either way; Apple built a separate forwarding framework for Live Activities (E-A12) | A, R |
| E-A7 | ANCS is not guaranteed to be present; the accessory must watch GATT Service Changed. | OFFICIAL | ANCS specification; [Apple forum 771475](https://developer.apple.com/forums/thread/771475), Dec 2024–Jan 2025 | A, D |
| E-A8 | Whether an in-place app update yields Modified or Removed plus Added is not documented. | UNKNOWN | ANCS specification silent; [forum 698563](https://developer.apple.com/forums/thread/698563), Jan 2022, unanswered | A |
| E-A9 | Effects of lock state, Show Previews, Focus and Scheduled Summary on ANCS are not documented. | UNKNOWN | ANCS specification silent; [iPhone User Guide](https://support.apple.com/en-tj/guide/iphone/change-notification-settings-iph7c3d96bab/16.0/ios) documents the settings, not ANCS | A |
| E-A10 | Removed events follow notifications read or cleared in Notification Center. | REPORTED (Apple staff, informal) | [Apple forum 764999](https://developer.apple.com/forums/thread/764999), Sept 2024 | A |
| E-A11 | On connection, iOS can send a burst of 30 to 150+ pre-existing notifications, which has stalled or disconnected accessories. | REPORTED (single reporters, no Apple answer) | [forum 750175](https://developer.apple.com/forums/thread/750175), Apr 2024, iOS 17.3; [forum 839692](https://developer.apple.com/forums/thread/839692), July 2026, iOS 26.5.2, BR/EDR | A, D |
| E-A12 | AccessoryNotifications and AccessoryLiveActivities (iOS 26.5) forward notifications and Live Activity updates to third-party accessories only on EU-located devices with EU accounts, require a companion app with entitlements and HPKE encryption, and forward Live Activity alert title and body only, not the live content state. | OFFICIAL | Apple DocC: [AccessoryNotifications](https://developer.apple.com/documentation/accessorynotifications), [AccessoryLiveActivities](https://developer.apple.com/documentation/accessoryliveactivities), [AccessoryLiveActivity](https://developer.apple.com/documentation/accessoryliveactivities/accessoryliveactivity), `introducedAt: 26.5` | A (partly), R (corrected) |
| E-A13 | Without a companion app, the accessory must be a connectable GAP peripheral that the iPhone connects to. The Apple DTS "accessory must be central" reply addressed an app-driven design. | SOURCE (several unrelated implementations) + INFERRED | ESP-IDF v5.5.6 NimBLE and Bluedroid `ble_ancs`; esphome-ancs @ `a04a826e`; ZSWatch @ `9ae70dfa`; [forum 759351](https://developer.apple.com/forums/thread/759351), July 2024; [forum 77981](https://developer.apple.com/forums/thread/77981), May 2017 | A, R |
| E-A14 | No Apple deprecation notice for ANCS was found. The specification is an archive document, and Apple staff described ANCS as current in 2024 and 2025. | OFFICIAL (status); UNKNOWN (future) | ANCS specification; forums 759351, 771475 | R |
| E-A15 | "Share System Notifications" per-accessory toggle exists since about iOS 13. Default state and current location are unknown. | REPORTED | Apple Community threads 251939569, 254883702 (search snippets only); vendor guides | A, R |

## Google Maps on iOS

| ID | Claim | Class | Source and version | Checked by |
|---|---|---|---|---|
| E-B1 | No published capture shows the text of a Google Maps iOS navigation notification or its ANCS payload. | UNKNOWN (absence after search; not proof of absence) | Searches of Google Help, Apple and Garmin forums, GitHub code and issues, press | B, C, R |
| E-B2 | Google Maps notifications arrived over ANCS as category 10 (Location). No payload, no iOS version, no indication that navigation was active. Three agents cite this one post. | REPORTED (single, stale, about 9.5 years old) | [Apple forum 77981](https://developer.apple.com/forums/thread/77981), May 2017 | A, B, C, R |
| E-B3 | A Garmin watch showed only the first Google Maps turn notification from a backgrounded Google Maps until it was cleared. Consistent with in-place updates that the consumer ignored. | REPORTED (single user, about 4 years old) | [Garmin forum 293351](https://forums.garmin.com/outdoor-recreation/outdoor-recreation/f/epix-2/293351/ios-15-4-1-google-map-turn-by-turn-notification), iOS 15.4.1 era | B, R |
| E-B4 | In 2023, Google Maps lock-screen navigation used time-sensitive notifications for direction updates. | REPORTED (press) | [iDownloadBlog](https://www.idownloadblog.com/2023/02/08/google-maps-live-activities-support-coming/), 2023-02-08 | B, R |
| E-B5 | Google Maps iOS rolled out "glanceable directions" and Live Activities for navigation in 2024 (setting reported off by default, app 6.104.2). | REPORTED (press) | [9to5Google](https://9to5google.com/2024/02/27/google-maps-glanceable-directions-2/) 2024-02-27; [9to5Google](https://9to5google.com/2024/07/17/google-maps-live-activities-iphone/) 2024-07-17; iMore 2024-02-28 | B |
| E-B6 | Live Activities replaced the earlier local notifications. The source implies the contrast but does not state that notifications stopped. | REPORTED (implied, single source) | [iphone-ticker.de](https://www.iphone-ticker.de/google-maps-live-aktivitaeten-fuer-routen-werden-ausgerollt-237431), 2024-07-01 | B, R (downgraded) |
| E-B7 | Google's iPhone Help pages do not document navigation notifications, Live Activities or ANCS. | OFFICIAL (absence) | [Use navigation in Google Maps (iPhone)](https://support.google.com/maps/answer/3273406?hl=en&co=GENIE.Platform%3DiOS); [Google Maps on Apple Watch](https://support.google.com/maps/answer/9773173) | B |
| E-B8 | Google Maps turn notifications reached a watch while Maps was in the background but not while it was on screen. | REPORTED (stale, about 2017–2018) | [Garmin forum 130422](https://forums.garmin.com/outdoor-recreation/outdoor-recreation-archive/f/fenix-5-series/130422/navigation-direction-with-google) | B |
| E-B9 | No 2025–2026 evidence of Google Maps iOS notification behavior was found. Garmin's official Google Maps watch integration (2025) requires an Android phone. | UNKNOWN; OFFICIAL (Garmin scope) | [Garmin newsroom](https://www.garmin.com/en-US/newsroom/?p=5762), 2025-07-08 | R |
| E-B10 | Android glanceable directions use ordinary notifications. This does not transfer to iOS. | REPORTED (press) | 9to5Google, 2024-02-27 and 2024-04-24 | B |
| E-B11 | Google Maps End User Additional Terms, §2: users may not "use any part of Google Maps with other people's products or services for or in connection with real-time navigation", except through a Google-provided feature such as Android Auto. Applicability to a personal MFD is an owner and legal question. | OFFICIAL | [Google Maps End User Additional Terms of Service](https://www.google.com/help/terms_maps/), Last Modified January 27, 2026; raw HTML retrieved | R, O |
| E-B12 | Google Maps bundle identifier is `com.google.Maps`. | SOURCE (two unrelated mappings) | PebbleOS `include/pbl/services/notifications/ancs/ancs_known_apps.h` @ `94e3d98d`; BangleApps `apps/ios/boot.js` @ `26131c2e` | C, R |

## Prior art

| ID | Claim | Class | Source and version | Checked by |
|---|---|---|---|---|
| E-C1 | No project demonstrates native Google Maps iOS guidance on external hardware, with or without a companion app. | UNKNOWN (absence in search; GitHub code search partly rate-limited) | [prior-art.md](prior-art.md) | C |
| E-C2 | PebbleOS and BangleApps key on `com.google.Maps` for icon or display name only; neither parses navigation. | SOURCE | as E-B12 | C, R |
| E-C3 | esphome-ancs documents Google Maps as Location category, "Location-sharing alerts only". Hand-written reference, not a capture. | REPORTED | [esphome-ancs](https://github.com/wonderslug/esphome-ancs) @ `a04a826e`, `docs/app-id-reference.md`, `docs/categories/location.md` (MIT) | C, R |
| E-C4 | ESP-IDF ships NimBLE and Bluedroid `ble_ancs` examples that list ESP32-S3; they log notifications only. | OFFICIAL (target list); SOURCE | [ESP-IDF v5.5.6](https://github.com/espressif/esp-idf/tree/v5.5.6/examples/bluetooth/nimble/ble_ancs), commit `880a203a` (Apache-2.0) | C, D, R |
| E-C5 | ZSWatch consumes ANCS on nRF/Zephyr without a companion app; its current docs now recommend its own companion app. | SOURCE (docs and code) | [ZSWatch](https://github.com/ZSWatch/ZSWatch) @ `9ae70dfa`, `app/src/ble/ble_ancs.c` (GPL-3.0) | C, R |
| E-C6 | Every working iPhone turn-by-turn accessory found uses a companion app that does its own routing (Sygic hidden HUD feature, JANIS, esp32-ios-nav). | SOURCE / REPORTED | [prior-art.md §C](prior-art.md#c-demonstrations-and-companion-app-approaches-for-contrast) | C |
| E-C7 | Two unrelated projects use nRF Connect for first pairing because the accessory did not appear in iOS Settings. The cause is uncited. | REPORTED | esphome-ancs `docs/pairing.md` @ `a04a826e`; ZSWatch `phone_setup.md` @ `9ae70dfa` | C, R (downgraded) |
| E-C8 | GMapsParser parses Google Maps **Android** notifications; last commit 2022-08-24. | SOURCE | [3v1n0/GMapsParser](https://github.com/3v1n0/GMapsParser) @ `93daa723` (LGPL-3.0) | C |
| E-C9 | Licenses: ZSWatch and Smartphone-Companions GPL-3.0; GMapsParser LGPL-3.0; esphome-ancs and BangleApps MIT; ESP-IDF and PebbleOS Apache-2.0; JANIS, esp32-ios-nav, Navigation-Assistant and S-March/esp32_ANCS have no license file. Read only; copy nothing. | SOURCE (LICENSE files) | as cited in [prior-art.md](prior-art.md) | C, R |

## Embedded (ESP32-S3)

| ID | Claim | Class | Source and version | Checked by |
|---|---|---|---|---|
| E-D1 | In ESP-IDF v5.5.6 NimBLE Kconfig, `BT_NIMBLE_GATT_CLIENT` depends on `BT_NIMBLE_ROLE_CENTRAL`, and `GATT_SERVER` on `ROLE_PERIPHERAL`. No cost here, because #15 needs the central role. | SOURCE | `components/bt/host/nimble/Kconfig.in` @ v5.5.6, lines 106–118 | D, R |
| E-D2 | The NimBLE `ble_ancs` example at v5.5.6 uses legacy pairing (`sm_sc = 0`), ENC-only key distribution (no IRK), a hard-coded passkey, silent re-pairing, no Service Changed handling, heuristic timer-based reassembly, and fetches attributes only on Added events. Memory-safety defects present at v5.5.1 are fixed at v5.5.6. | SOURCE | `examples/bluetooth/nimble/ble_ancs/main/main.c` and `ble_ancs.c` @ v5.5.1 and v5.5.6; fixes in `ba1360ba`, `4f54e0e1`, `39676ac8` | D, R; O verified `sm_sc` and key distribution (raw, `main.c:776–778`) |
| E-D3 | Both Espressif ANCS examples send Perform Notification Action Negative on every new incoming-call notification, rejecting the call. | SOURCE | NimBLE `main.c:579–582` @ v5.5.6 (raw, verified by O); Bluedroid `ble_ancs_demo.c` @ v5.5.6 | R, O |
| E-D4 | Espressif documents up to 9 BLE connections on ESP32-S3 (NimBLE and Bluedroid) but makes no statement about mixed central and peripheral stability. | OFFICIAL (scope); UNKNOWN (stability) | [Multi-connection guide v5.5.3](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/api-guides/ble/ble-multiconnection-guide.html) | D, R |
| E-D5 | The Bluedroid `coex/gattc_gatts_coex` example lists ESP32-S3 and runs advertising server and scanning client at the same time. API demonstration only. | OFFICIAL (example scope) | ESP-IDF v5.5.6 `examples/bluetooth/bluedroid/coex/gattc_gatts_coex` | R |
| E-D6 | Espressif publishes no total NimBLE plus controller RAM figure. Kconfig gives 828 B per controller activity and default msys pools of about 10.7 KB. | UNKNOWN (total); SOURCE (components) | ESP-IDF `components/bt/controller/esp32c3/Kconfig.in` and NimBLE `Kconfig.in` @ v5.5.1 | D, R |
| E-D7 | With the dashboard running, internal free heap was about 74–92 KB, lifetime low-water 46,564–48,384 B, largest internal block 31,744 B, PSRAM about 7.4 MB free. | REPRODUCED (repository bench, separate runs) | [verification/display/physical-mfd.md](../../verification/display/physical-mfd.md); [verification/radio/wifi.md](../../verification/radio/wifi.md) | D |
| E-D8 | Wi-Fi initialization consumed 47,016 B internal; the Wi-Fi diagnostic had to halve LVGL DMA draw buffers to start. No BLE measurement exists on main. | REPRODUCED (repository bench) | [verification/radio/wifi.md](../../verification/radio/wifi.md) | D |
| E-D9 | An ANCS adapter can synthesize local-session 20-byte v1 frames into the existing `NavigationEvent` path with no domain-model change. | INFERRED | `firmware/include/mfd/navigation.hpp`, `application.hpp` | D |
| E-D10 | The 3000 ms freshness rule blanks guidance if notifications update only at thresholds; a keepalive would present aged distance as current. | INFERRED | `docs/protocol/navigation-ble.md`; arithmetic in [esp32-feasibility.md §6](esp32-feasibility.md#6-mapping-to-the-portable-model) | D, R |
| E-D11 | Any central connecting to the advertising ESP32 could present a fake ANCS service and inject guidance unless pairing and bond filtering restrict it. | INFERRED | GATT role analysis | D, R |

## Alternatives

| ID | Claim | Class | Source and version | Checked by |
|---|---|---|---|---|
| E-X1 | The Navigation SDK for iOS may be used only for commercial applications. | OFFICIAL | [Navigation SDK for iOS policies](https://developers.google.com/maps/documentation/navigation/ios-sdk/policies), undated, fetched 2026-11-30 | R; matches [navigation.md](../navigation.md) |
| E-X2 | The turn-by-turn feed targets devices not designed for map guidance, names two-wheeled riders, and exposes navigation state, maneuver, road name and step distance. | OFFICIAL | [Turn-by-turn data feed](https://developers.google.com/maps/documentation/navigation/ios-sdk/nav-only-feed), undated | R |
| E-X3 | Billing requires an enabled billing account; per-destination charges after a monthly free allowance (reported as 1,000 events). Localized snapshots differed; re-check before any decision. | OFFICIAL (re-verify figures) | [Pricing](https://developers.google.com/maps/billing-and-pricing/pricing), [usage and billing](https://developers.google.com/maps/documentation/navigation/ios-sdk/usage-and-billing), fetched 2026-11-30 | R |
| E-X4 | Apple Maps data may be displayed only on an Apple map (DPLA Attachment 6 as quoted in a forum post); external-display permission unresolved. PDF not read. | REPORTED | [Apple forum 845191](https://developer.apple.com/forums/thread/845191), Sept 2026, no reply; [navigation.md](../navigation.md) | R |
| E-X5 | Google's end-user terms name Android Auto as a permitted Google-provided feature for real-time navigation with other products. | OFFICIAL | as E-B11 | R, O |
| E-X6 | CarPlay vehicle-system integration is an MFi technology. | OFFICIAL (as recorded in #19) | [#19](https://github.com/SumedhSankhe/interceptor650-mfd/issues/19); [Apple CarPlay](https://developer.apple.com/carplay/) | #19 desk notes |

## Not read

The current Apple Accessory Design Guidelines PDF (larger than the fetch limit; only a 2013 R7 mirror was read, labelled stale), the Apple Developer Program License Agreement PDF, App Store release notes for Google Maps, and a Medium article that returned HTTP 403.
