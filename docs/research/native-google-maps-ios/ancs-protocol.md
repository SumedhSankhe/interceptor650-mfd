# Apple Notification Center Service (ANCS): protocol feasibility for native Google Maps navigation

> **Review status (2026-11-30):** preserved as written. The [independent review](independent-review.md) corrects this report: the AccessoryNotifications/AccessoryLiveActivities frameworks are released in iOS 26.5, EU-only by Apple's statement, and forward Live Activity alert text only (review rows 1, 1b); the GAP-role conflict is reconciled toward the accessory as advertising peripheral (row 2); `com.google.Maps` is SOURCE-backed (row 6c). See the [evidence register](evidence-register.md).

Scope and date: desk research on 2026-11-30 (Agent A of the native-Google-Maps-iOS sprint, issue #7). Domain is protocol feasibility only: what ANCS can carry and what it demands of an accessory. It does not establish what Google Maps actually posts (see [google-maps-ios.md](google-maps-ios.md)). No physical iPhone or board testing was done. Evidence classes: OFFICIAL, SOURCE, REPRODUCED, REPORTED, INFERRED, UNKNOWN. The ANCS specification itself is dated 2014-10-20 (footer date) and is an archive document; the wire format has been stable since, but behavior claims from forums are time-stamped below and older ones may be stale.

## Key findings

1. ANCS primary service UUID is `7905F431-B5CE-4E99-A40F-4B1E122D00D0`; three characteristics: Notification Source (`9FBF120D-6301-42D9-8C58-25E699A21DBD`, notify), Control Point (`69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9`, write with response), Data Source (`22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB`, notify). OFFICIAL.
2. Notification Source delivers only an 8-byte event header (EventID, EventFlags, CategoryID, CategoryCount, NotificationUID). All text (title, subtitle, message, app identifier, date) must be fetched via Control Point, answered on Data Source. OFFICIAL (field list); 8-byte layout SOURCE (ESP-IDF example) because the spec's byte figure is an image.
3. `CategoryIDLocation` = 10 exists. Apple defines only the ID value; the spec page captured gives no definition of which apps map to it, and says the provider makes "a best effort" at the category. OFFICIAL. Which apps use it (including Google Maps): UNKNOWN from Apple; one 2017 forum post reports Google Maps arriving as Location (10), REPORTED, stale.
4. Attributes are free-form UTF-8 strings (Title, Subtitle, Message, MessageSize, Date, action labels, AppIdentifier). There is no structured maneuver, distance or road field in the protocol. OFFICIAL.
5. The source app is identified by a UTF-8 `AppIdentifier` string attribute (bundle identifier) per notification; App Attributes offers only DisplayName. OFFICIAL for mechanism; the claim that Google Maps is `com.google.Maps` is not confirmed by any source found: UNKNOWN (a web search for it returned nothing; treat as REPORTED folklore at best).
6. ANCS is user-authorized and cannot be bypassed: an Apple DTS engineer states the accessory "is required to be authorized by the user for ANCS access" (June 2022 forum). All three characteristics "require authorization". OFFICIAL (spec + Apple staff forum). What authorization concretely is (pairing prompt vs bonding) is not specified in the spec: UNKNOWN officially; implementations pair and bond (SOURCE).
7. ANCS "is not guaranteed to always be present"; accessory must watch the GATT Service Changed characteristic. OFFICIAL. Developers report phones where ANCS content is intermittently missing (2022 to 2025 forum threads). REPORTED.
8. Spec says nothing about Show Previews, Focus, lock state, Scheduled Summary, rate limits or what attributes are redacted. OFFICIAL absence. Behavior is UNKNOWN without a physical test.
9. Whether an in-place update by the app yields Modified or Removed+Added is not documented. UNKNOWN. One 2022 forum post reports that an APNs collapse-id update was not seen as a change over ANCS (unanswered). REPORTED, single user.
10. Live Activities, Dynamic Island, widgets, CarPlay and app state are not part of the ANCS spec. Apple documents Live Activity forwarding only through the separate AccessoryLiveActivities/AccessoryNotifications frameworks (iOS 26.5 beta onward, with a companion app extension, entitlements and encrypted transport). OFFICIAL for the separate framework; "ANCS does not carry Live Activities" is INFERRED from silence in the spec (no source states it explicitly).
11. GAP arrangement is contested between sources: ESP-IDF example is GAP peripheral and GATT client (SOURCE); an Apple DTS engineer (July 2024) says the accessory must be BLE central connecting to iOS peripheral (OFFICIAL staff forum statement, simplified). Both are INFERRED compatible, because GATT roles are independent of GAP roles once connected, but no Apple document found endorses accessory-as-central for ANCS. Verification required (see open questions).
12. Verdict for this domain: Conditionally feasible. ANCS can theoretically carry maneuver text, distance text and road name if an app posts such a notification, but the accessory must parse localized free text with no structured maneuver enum.

## 1. Service and characteristics

Source: Apple, ANCS Specification, "Specification" chapter and Appendix, Apple Developer Documentation Archive (fetched 2026-11-30). OFFICIAL unless noted.

| Item | Value |
|---|---|
| Service UUID (primary, one instance) | `7905F431-B5CE-4E99-A40F-4B1E122D00D0` |
| Notification Source | `9FBF120D-6301-42D9-8C58-25E699A21DBD`, Notifiable, mandatory |
| Control Point | `69D1D8F3-45E1-49A8-9821-9BBDFDAAD9D9`, Writeable with response, optional |
| Data Source | `22EAC6E9-24D6-4BB5-BE44-B36ACE7C7BFB`, Notifiable, optional |

- Spec: "All these characteristics require authorization for access." More characteristics may exist; an NC may ignore unknown ones. (A 2025 forum poster speculates that a system-clock alarm notification on iPhone 14+ goes via an unlisted characteristic; unverified. REPORTED.)
- Numeric values are little endian and strings UTF-8 unless stated (Introduction chapter, OFFICIAL).
- Notifications may be delivered as soon as the NC subscribes, so the NC must be ready before enabling CCCDs. OFFICIAL.

## 2. Notification Source format (8 bytes)

| Byte(s) | Field |
|---|---|
| 0 | EventID |
| 1 | EventFlags (bitmask) |
| 2 | CategoryID |
| 3 | CategoryCount (active notifications in that category) |
| 4-7 | NotificationUID (32-bit, little endian) |

Field names and meaning: OFFICIAL. Byte order/offsets: SOURCE, ESP-IDF `examples/bluetooth/bluedroid/ble/ble_ancs/main/ble_ancs.c` (`esp_receive_apple_notification_source()` requires at least 8 bytes), file last touched by commit `bfc47ace485aa8ba1362047e525adb978325c3e1` (2026-05-29) per the GitHub API for `ble_ancs_demo.c`; I read master as fetched on 2026-11-30, not pinned to a tag.

EventID (Appendix Table 3-2, OFFICIAL): Added 0, Modified 1, Removed 2, reserved 3-255.

EventFlags (Table 3-3, OFFICIAL): Silent bit0, Important bit1, PreExisting bit2, PositiveAction bit3, NegativeAction bit4, reserved bits 5-7.

CategoryID (Table 3-1, OFFICIAL):

| Value | Name |
|---|---|
| 0 | Other |
| 1 | IncomingCall |
| 2 | MissedCall |
| 3 | Voicemail |
| 4 | Social |
| 5 | Schedule |
| 6 | Email |
| 7 | News |
| 8 | HealthAndFitness |
| 9 | BusinessAndFinance |
| 10 | Location |
| 11 | Entertainment |
| 12-255 | Reserved |

Apple's text on category: "best effort to provide an accurate category" (OFFICIAL). Apple gives no definition of "Location" beyond the name in the pages captured. Do not assume Google Maps (or any navigation app) uses it. A 2017 Apple Developer Forums post (thread 77981, no replies, iOS version and attributes not stated) reports Google Maps notifications arriving as category 10 while Apple Maps produced none: REPORTED, stale, single user, and it recorded no payload. A 2025 forum thread shows the clock alarm arriving as `CategoryIDOther` (0) with app id `com.apple.mobiletimer`, which shows that app-to-category mapping is not guaranteed to be intuitive: REPORTED.

Lifecycle semantics: Notification lifetime is "implicitly deduced" from the Notification Source sequence (OFFICIAL). Beyond "the modification of an iOS notification" the spec captured has no definition of when Modified fires. Apple DTS (Sept 2024) says Removed events are expected for notifications read or cleared in Notification Center (REPORTED as forum staff answer; treat as OFFICIAL-staff but informal). Nordic community guidance says attributes can be requested for Modified but not for Removed notifications (devzone Q&A, REPORTED).

## 3. Control Point commands and Data Source responses

All OFFICIAL (Specification chapter, Appendix).

- Command 0, Get Notification Attributes: CommandID(0), NotificationUID (32-bit), then list of AttributeIDs; some attributes are followed by a 16-bit max-length. Response on Data Source: CommandID(0), NotificationUID, then tuples of AttributeID, 16-bit Length, value, in the order requested. Attributes are strings, not NULL-terminated; empty or missing attribute gets length 0.
- Command 1, Get App Attributes: CommandID(1), AppIdentifier (NULL-terminated), AttributeIDs. Only AppAttributeID 0 = DisplayName is defined; 1-255 reserved.
- Command 2, Perform Notification Action: CommandID(2), NotificationUID, ActionID (Positive 0, Negative 1). No Data Source response whether it succeeds or not. Requires the Positive/Negative EventFlag bits (iOS 8.0+). Read-only diagnostic policy of this repository: this command changes phone state (e.g. answering or dismissing); an MFD must not use it (policy, not Apple requirement).
- Control Point error codes: 0xA0 unknown command, 0xA1 invalid command, 0xA2 invalid parameter, 0xA3 action failed. On error no Data Source notification is generated.

NotificationAttributeID (Table 3-5): AppIdentifier 0 (no length), Title 1 (length), Subtitle 2 (length), Message 3 (length), MessageSize 4, Date 5 (format `yyyyMMdd'T'HHmmSS`, UTS #35), PositiveActionLabel 6, NegativeActionLabel 7, reserved 8-255. Length-taking attributes carry a 2-byte max-length in the request; the spec captured does not state a cap or whether 0xFFFF is "unlimited" (the ESP-IDF example requests 0xFFFF for Title, Subtitle and Message: SOURCE).

Fragmentation: if the response exceeds the negotiated GATT MTU it is split across several Data Source notifications; the NC splices them and the response is complete when all requested tuples are complete (OFFICIAL). Spec states no explicit total length field, so completion is detected by parsing. The ESP-IDF example approximates this with a 1024-byte reassembly buffer, treating notifications of length MTU-3 as "more coming" and a 500 ms flush timer (SOURCE, `ble_ancs_demo.c`); this is an implementation heuristic, not the spec rule. The example also requests local MTU 500 and uses a 600-byte command buffer (SOURCE). Apple's spec "strongly recommend[s]" fetching attributes only as needed and caching App Attributes per app identifier (OFFICIAL). Sessions: identifiers valid only within a session, which starts when the NC subscribes to Notification Source and ends on unsubscribe or disconnect (OFFICIAL).

## 4. Identifying the source app

- Mechanism: request `NotificationAttributeIDAppIdentifier` (0) for the NotificationUID; response is the app's bundle identifier string. OFFICIAL (attribute exists and is the "app identifier"); that the string is a bundle ID is consistent with the ESP example's logging and with the 2025 `com.apple.mobiletimer` report (REPORTED).
- Google Maps identifier: not confirmed by any captured payload. Do not hard-code `com.google.Maps` without a physical capture: UNKNOWN. If another agent finds an independent capture, upgrade the claim.
- Cache DisplayName via Get App Attributes if a human-readable name is wanted; not required for filtering.

## 5. GAP and GATT roles, advertising, connection direction

- GATT: iPhone is Notification Provider (GATT server); accessory is Notification Consumer (GATT client). OFFICIAL (Introduction chapter).
- Typical accessory GAP arrangement: accessory as GAP peripheral that advertises and accepts the iPhone's connection, then acts as GATT client. SOURCE: ESP-IDF ble_ancs example (GAP peripheral, GATT client via `esp_ble_gattc_enh_open`; advertising data is a HID UUID with a scan-response name, not the ANCS UUID, so the example does not solicit). Also SOURCE: Texas Instruments `ble-sdk-210-extra` ANCS README, which solicits via a 128-bit ANCS UUID in the advertisement and cites Apple's guideline sections 3.9 and 3.11.4 (third-party summary, REPORTED for the Apple citation).
- Apple Bluetooth Accessory Design Guidelines Release R7 (dated 2013-09-18, read via a third-party mirror at readkong.com, so not first-hand; stale): section 3.1 "The accessory should implement either the Peripheral role" (or Broadcaster); section 3.11.4: iOS 7.0+ makes ANCS, Battery and Time services available, "not guaranteed to be available immediately after connection", so support Service Changed; section 3.9: accessory should not request pairing until an ATT request is rejected with Insufficient Authentication. REPORTED (mirror of old OFFICIAL doc). I could not fetch the current Apple guidelines PDF (over the 10 MB fetch limit; Apple's page lists it as dated October 30, 2026), so current-release wording is UNKNOWN to me.
- Accessory as GAP central: Apple DTS (forum answer, July 2024, to a thread about a smart watch) states the accessory must act as BLE central and connect to iOS, which advertises the service; the thread is partly confused about hashed app advertisements. Treat as OFFICIAL-staff statement of a possible arrangement, but it conflicts in detail with the peripheral-style solicitation examples. INFERRED: because GATT roles are independent of GAP roles once a link exists, an accessory that is GAP central can run GATT client toward an iPhone that is GAP peripheral/advertising, but the iPhone does not advertise ANCS publicly in a way I could confirm; whether the iPhone ever accepts or initiates in that direction for ANCS without prior bond: UNKNOWN. Needs a bench test.
- Repository relevance: the planned OBD link already makes the ESP32 a GAP central (docs/research/phase-2-waveshare.md). Concurrent peripheral role (for iPhone-initiated ANCS) plus central role (OBD) is a multi-role BLE controller question; no measurement exists on main: UNKNOWN.

## 6. Security, pairing, bonding

- Characteristics require authorization (OFFICIAL, spec). Apple DTS, June 2022: no way around user authorization (OFFICIAL staff forum). Follow-up asking if that means pairing/bonding/encryption went unanswered, so Apple has not stated it formally in what I found: UNKNOWN.
- Practical flow: accessory attempts to read/subscribe, iOS rejects with Insufficient Authentication, accessory initiates security (slave security request), user accepts the pairing prompt on iPhone (R7 guideline text via mirror; TI README description). SOURCE for ESP-IDF example: auth request `ESP_LE_AUTH_REQ_SC_MITM_BOND` (Secure Connections, MITM flag, bonding), `ESP_IO_CAP_NONE`, plus `esp_ble_set_encryption` with `ESP_BLE_SEC_ENCRYPT_MITM` after connect. That is an example configuration; it does not prove Apple mandates LE Secure Connections or MITM. Apple requirement for LESC specifically: UNKNOWN.
- Bonding persistence: Apple R7 says the accessory must keep both sets of distributed keys once paired (mirror). Behavior after the bond is removed on one side ("Forget This Device" on iPhone while accessory still holds keys, or accessory erases keys while iPhone keeps them): UNKNOWN, no source. INFERRED from standard BLE security: the side with a stale key fails encryption and ANCS stays unavailable until re-pairing; unverified for iOS.
- "Share System Notifications" per-accessory toggle (Settings, Bluetooth, device info): iOS 13 introduction is reported by a developer in search snippets; I could not fetch the Apple Community pages (they redirected), so these are search-snippet-level only. REPORTED: toggle exists since about iOS 13; users reported it missing on iOS 16.5 (2023) and notifications not arriving on iOS 26.2.1 (2026) with the toggle on. Apple documentation of this toggle: not found. UNKNOWN officially.
- Appears only after pairing? Service discovery needs a connection; the spec states characteristic access requires authorization, so content is gated until authorized. Whether the service is visible in discovery before encryption: UNKNOWN. The forum case of a bonded PineTime that could not discover ANCS at all (Dec 2024; Apple DTS Jan 2025: nothing appears missing, ANCS not always present, use Service Changed) shows discovery can fail even when bonded. REPORTED.
- Newer Apple path (not ANCS): AccessorySetupKit/AccessoryNotifications forwarding uses a per-accessory system permission prompt where the user chooses apps, with HPKE-encrypted payloads, entitlements and a companion app extension (Apple docs, copyright 2026). OFFICIAL. This is an alternative mechanism, not ANCS, and it conflicts with the owner's "no companion app" preference (ADR-011). Do not conflate.

## 7. Notification privacy and settings

Documented (OFFICIAL): iPhone User Guide (iOS 16.0 page) lists Show Previews as Always, When Unlocked, Never with per-app override; Lock Screen display Count/Stack/List; Scheduled Summary; Time Sensitive per app; Focus delays delivery. The ANCS spec says nothing about any of these. So:

- Whether ANCS Title/Message are blank or redacted under Show Previews "When Unlocked" or "Never": UNKNOWN. INFERRED risk: because the spec says empty attributes return length 0, redaction would appear as length 0, but no source confirms the iOS behavior.
- Focus / Do Not Disturb / Scheduled Summary effect on ANCS: UNKNOWN for ANCS. For the newer framework Apple documents `AlertingContext` with `shouldAlert` and `isSuppressedByFocus`, showing that iOS exposes Focus state to that path (OFFICIAL for that framework only).
- Per-app notification permission off: INFERRED that no notification exists, therefore nothing over ANCS.
- Lock-screen-only versus Notification Center: UNKNOWN. Apple DTS says Removed events follow when the user reads or clears notifications (REPORTED staff statement); consistent with ANCS mirroring the Notification Center list.
- Silent flag exists (OFFICIAL) but semantics on iOS delivery beyond that are not documented.

## 8. Locked phone, reconnection, volume and cadence

- Locked behavior: the spec is silent (OFFICIAL absence). Apple staff July 2024 notes app-level BLE complications in background; that concerns app peripheral advertising, not ANCS (REPORTED). Whether ANCS keeps flowing with the screen locked is widely assumed by accessories (watches) but I have no authoritative citation: UNKNOWN.
- Reconnect: new session each connect; the iPhone may send existing notifications flagged PreExisting. Reports conflict: April 2024 post (iPhone 13, iOS 17.3) says about 150 existing notifications flooded and exhausted accessory heap; July 2026 post (iOS 26.5.2, BR/EDR transport, iOS 26.5.2) says on first subscription existing unread notifications were not sent, but with about 30 or more unread they were sent and the link became unresponsive for about 30 s then dropped. Both REPORTED, single reporters, no Apple replies. Implication for this firmware: INFERRED that the accessory must tolerate a burst of 30 to 150+ Notification Source events on connect with bounded memory, given measured internal heap headroom of about 46 to 92 KB (repo brief) and no BLE measurement.
- Loss of notifications: a Sept 2024 thread reports normal notifications stopping while incoming-call notifications continue after prolonged connection (Apple asked for Feedback logs; unresolved), and a 2022 thread reports some phones never publishing messaging notifications. REPORTED, unresolved. Reliability of ANCS as a continuous navigation feed is therefore unproven.
- Rate/cadence limits: none documented. UNKNOWN. A navigation feed needs updates at distance-countdown cadence; ANCS has no defined rate and iOS may coalesce or suppress updates from the same app (see Modified question).
- MTU: spec relies on negotiated GATT MTU for fragmentation; ESP example requests 500 (SOURCE). iPhone-negotiated MTU value: not documented in sources read: UNKNOWN.
- Attribute truncation: governed by the 16-bit max-length you send; iOS-side truncation limits not documented: UNKNOWN.

## 9. What ANCS does not provide

- Live Activities and Dynamic Island: not part of ANCS spec (INFERRED from absence; no Apple statement either way found). Apple's separate AccessoryLiveActivities documentation exists (forwarding of Live Activities, iOS 26.5 beta per MacRumors forum report dated 2026-03-31, tied to EU DMA interoperability per the same report, REPORTED), requires a companion app extension, and states the companion app cannot read forwarded content itself (OFFICIAL). Regional availability beyond the EU: UNKNOWN.
- Widgets, CarPlay data, app state, current location, route geometry, ETA widgets: none are in ANCS (INFERRED from spec scope: only notifications).
- An app running navigation does not necessarily post any notification at all; ANCS mirrors only what iOS posts as notifications. See google-maps-ios.md for Google Maps behavior.

## 10. Can ANCS carry navigation, and the parsing burden

Theoretical capacity: INFERRED yes. If an app posted a notification titled with a maneuver or distance and a message containing road name, Title/Subtitle/Message can be requested with large max lengths (up to 65,535 bytes per attribute by the 16-bit field) and received as multi-fragment Data Source notifications. The Date attribute gives a delivery time with seconds-resolution string (OFFICIAL format).

Burden on the accessory (all INFERRED from the format):
- Everything is UTF-8 free text, localized to the user's iPhone language; no maneuver enum, no numeric distance, no units flag, no session or route identifier. The existing 20-byte v1 frame (docs/protocol/navigation-ble.md) has structured maneuver and distance_m fields that ANCS cannot supply; the accessory would have to parse strings such as distance with unit (metric or imperial) into meters and infer maneuver from text per language.
- Unknown-text tolerance is needed: maneuver wording could change by app version without notice; regex parsing is brittle.
- State inference (idle, rerouting, arrived) would rely on Added/Modified/Removed event heuristics and text patterns, because ANCS carries no state field.
- Each update requires a Control Point round trip (write, then Data Source reassembly); updates are pulled, not pushed. A Modified event would need a fresh attribute fetch.
- The stale rule (3000 ms without an active snapshot) in the existing contract may be hard to meet if iOS does not refresh the notification as distance counts down: UNKNOWN, depends on app.
- Privacy gates (Show Previews, Focus, Share System Notifications, pairing authorization) are user settings the accessory cannot override or reliably detect, except by observing empty attributes.

Domain verdict: Conditionally feasible (protocol can carry free-text guidance if posted; real navigation use depends on the app actually posting frequent, content-rich notifications and on untested iOS behaviors).

## Open questions requiring physical iPhone/board testing

1. Does an ESP32-S3 acting as GAP peripheral with the ANCS UUID in its advertisement appear in iOS Settings, pair, and expose ANCS? Does accessory-as-GAP-central work for ANCS at all?
2. Is a pairing prompt shown, is LE Secure Connections/MITM required, and what is the exact behavior after bond removal on either side?
3. Exact "Share System Notifications" behavior (default on/off, location in Settings, per-accessory persistence) on current iOS.
4. Capture a Google Maps navigation notification over ANCS: AppIdentifier string, CategoryID, Title/Subtitle/Message text, and update cadence (Added vs Modified vs Removed+Added; same or new NotificationUID).
5. Behavior with Show Previews = When Unlocked and Never, with phone locked/unlocked, under Driving/other Focus, and with Scheduled Summary.
6. Burst on connect: number and timing of PreExisting events with 0, 30 and 150 existing notifications; heap headroom on the board with BLE plus LVGL.
7. Negotiated MTU with iPhone, Data Source fragment sizes, and whether title/message are truncated by iOS.
8. Whether concurrent peripheral (ANCS) and central (OBD) roles are stable on ESP32-S3 with NimBLE and memory limits.
9. Read the current Apple Accessory Design Guidelines (ANCS, advertising, pairing sections) to replace the 2013 mirror evidence.

## Sources

Fetched successfully 2026-11-30 unless noted.

- Apple, Apple Notification Center Service Specification, Introduction (updated 2014-10-20): https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Introduction/Introduction.html
- Apple, ANCS Specification, Specification chapter: https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Specification/Specification.html
- Apple, ANCS Specification, Appendix: https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Appendix/Appendix.html
- Apple Developer Forums, ANCS support on custom designed device (June 2022, Apple staff reply): https://developer.apple.com/forums/thread/707391
- Apple Developer Forums, iOS ANCS and GATT Service Changed Characteristic (Dec 2024 / Jan 2025): https://developer.apple.com/forums/thread/771475
- Apple Developer Forums, ANCS (Sept 2024, Apple DTS on Removed events): https://developer.apple.com/forums/thread/764999
- Apple Developer Forums, ANCS Not Always Present On Phone? (Sept 2022): https://developer.apple.com/forums/thread/714382
- Apple Developer Forums, Query Regarding Background Bluetooth Notification Handling in iOS (July 2024, Apple DTS on central/peripheral): https://developer.apple.com/forums/thread/759351
- Apple Developer Forums, Curb the no. of ANCS notifications (Apr 2024): https://developer.apple.com/forums/thread/750175
- Apple Developer Forums, System clock ancs notification is not sent on iPhone >= 14 (June 2025): https://developer.apple.com/forums/thread/787123
- Apple Developer Forums, How to receive changes of push notification via ANCS (Jan 2022, unanswered): https://developer.apple.com/forums/thread/698563
- Apple Developer Forums, ANCS-Notification with apple's Maps? (May 2017, unanswered): https://developer.apple.com/forums/thread/77981
- Apple Developer Forums, iOS 26.5.2 ... after ANCS src ntf is registed (July 2026, unanswered): https://developer.apple.com/forums/thread/839692
- Apple, Receiving iOS notifications on an accessory (AccessoryTransportExtension): https://developer.apple.com/documentation/accessorytransportextension/receiving-ios-notifications-on-an-accessory.md
- Apple, Receiving Live Activity updates and alerts on an accessory: https://developer.apple.com/documentation/accessoryliveactivities/receiving-live-activities-on-an-accessory.md
- Apple, iPhone User Guide, Change notification settings (iOS 16.0): https://support.apple.com/en-tj/guide/iphone/change-notification-settings-iph7c3d96bab/16.0/ios
- Apple, Accessories page (lists Accessory Design Guidelines, dated October 30, 2026): https://developer.apple.com/accessories/ ; guidelines PDF https://developer.apple.com/accessories/Accessory-Design-Guidelines.pdf (not retrievable: exceeds the 10 MB fetch limit)
- Apple Developer, Bluetooth page: https://developer.apple.com/bluetooth/
- Bluetooth SIG-hosted Accessory Design Guidelines PDF: https://www.bluetooth.com/wp-content/uploads/attachments/BluetoothDesignGuidelines.pdf (not retrievable, size limit)
- Bluetooth Accessory Design Guidelines for Apple Products Release R7 (2013-09-18), mirror: https://www.readkong.com/page/bluetooth-accessory-design-guidelines-for-apple-products-1636580
- Espressif ESP-IDF ble_ancs example, master as fetched 2026-11-30 (ble_ancs_demo.c last commit bfc47ace485aa8ba1362047e525adb978325c3e1, 2026-05-29): https://github.com/espressif/esp-idf/tree/master/examples/bluetooth/bluedroid/ble/ble_ancs
- Texas Instruments ble-sdk-210-extra ANCS README: https://github.com/TexasInstruments/ble-sdk-210-extra/blob/master/Projects/ble/ancs/README.md
- MacRumors forum, Apple sets privacy rules for third party access to Live Activities and notifications (2026-03-31): https://forums.macrumors.com/threads/apple-sets-privacy-rules-for-third-party-access-to-live-activities-and-notifications.2480230/
- Apple Community "Share System Notifications" threads (search snippets only; pages redirected and could not be read): https://discussions.apple.com/thread/251939569 , https://discussions.apple.com/thread/254883702
- Nordic nRF Connect SDK ANCS client library/sample pages: fetch returned navigation only; no content used.
- Repository context: docs/research/native-google-maps-ios/google-maps-ios.md, docs/protocol/navigation-ble.md, docs/research/phase-2-waveshare.md.
