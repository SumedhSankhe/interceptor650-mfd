# Navigation provider research

Desk review: 2026-11-26. No SDK integrated or real-device experiment performed. Target: personal iOS companion driving a small external ESP32 display, with core telemetry independent of phone/network.

## 2026-11-28 owner preference and OEM observation

Original Tripper displayed navigation from the Royal Enfield iPhone app on the bench without the ECU. Starting navigation in the standalone Google Maps iPhone app did not automatically forward guidance to the OEM Tripper. This is evidence about the tested OEM setup only, not proof that native Google Maps cannot drive another accessory.

Owner prefers Google Maps exclusively if feasible, ideally with no separate companion app. Prioritize a bounded native-app feasibility spike using Apple Notification Center Service (ANCS) after board bring-up; no ANCS integration or real-device experiment has been performed. Check whether Google Maps publishes actionable notifications accessible over ANCS, including maneuver and distance, update cadence, screen-lock/background behavior, rerouting, arrival, disconnect/reconnect and stale guidance. ANCS does not imply access to arbitrary app state or Live Activities. Do not expose unrelated notifications or persist notification content; use synthetic test fixtures. See [Apple ANCS specification](https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Introduction/Introduction.html).

If insufficient, investigate Google Navigation SDK eligibility and permission before any companion app or paid dependency. Existing commercial-use restriction remains a gate. Non-Google alternatives remain historical research, not selected fallbacks; revisit only with owner agreement. The 20-byte provider-neutral host contract remains unchanged; direct ANCS may require a separate accessory adapter and transport design, not the proposed custom GATT sender. Preserve phone-independent telemetry. No implementation sprint authorized during the hardware-validation freeze.

## 2026-11-30 native Google Maps / ANCS desk sprint

The bounded ANCS desk study is in [native-google-maps-ios/](native-google-maps-ios/README.md). Verdicts: ANCS protocol conditionally feasible; Google Maps information availability insufficient evidence (no published payload, last reports pre-date Google's 2024 Live Activity rollout); embedded conditionally feasible for one phone link, insufficient evidence alongside the ECU central; end-to-end insufficient evidence. New gate: Google Maps end-user terms (last modified 2026-01-27) restrict using Google Maps with other products for real-time navigation except through Google-provided features such as Android Auto; owner assessment required. Next step is a phone-only Notification Center check before any board experiment. No physical test has been performed.

## 2026-12-02 physical ANCS result

The bench run in the [ANCS record](../verification/phone/ancs.md) settled the central unknown on iOS 26.6.1: Google Maps posts no turn-by-turn guidance to ordinary notifications, so ANCS cannot carry it. The owner described the target as Beeline-style: turn-by-turn from the phone, no projection, iPhone or Android. That points to a companion app on the existing 20-byte contract; the provider choice (Google Navigation SDK, MapKit, MapLibre/Valhalla) is open, and Android notification access is untested.

## Findings and decision (2026-11-26 baseline; priority superseded above)

| Candidate | Guidance capability | Constraints | Disposition |
|---|---|---|---|
| Apple MapKit | MKDirections returns route/steps; app must implement progression, maneuver normalization, off-route detection and rerouting | Apple Maps terms restrict displaying Map Data without corresponding Apple map and reuse/storage. External arrow-only display permission not established | Hold pending terms review/permission |
| Google Navigation SDK for iOS | Dedicated small-display maneuver feed and navigation-state events; matches UI technically | Published policy limits SDK to commercial applications; billing/API key required; restrictions on persisted content and UI/attribution | Not default for personal project; hold unless permitted |
| MapLibre Navigation iOS + Valhalla | Open-source iOS navigation and OSM-based routing service; potential provider-independent path | Evaluate current iOS SDK maintenance, buildability, routing accuracy, server or permitted hosted service, map/data attribution and licenses | Preferred research spike, not dependency selection |
| GPX route/waypoint guidance | Own/prepared route and phone location; limited off-route behavior | No automatic general routing without engine; clarify GPX maneuver source | Later fallback/enhancement |
| Android notification forwarding | Android-specific mechanisms demonstrated by projects | Not equivalent to iOS notification access; outside current platform scope | Reference only |

Google's technical fit does not override its commercial-use restriction. Apple MapKit is not automatically permitted for a standalone external arrow display. Do not create cloud accounts, buy an SDK, copy provider data, or select a paid dependency in Phase 0. Open-source routing still has operating costs and attribution/data obligations. Review licenses of exact pinned revisions and map data separately. No mandatory cloud for telemetry.

## Sources checked

- [Apple MKDirections](https://developer.apple.com/documentation/mapkit/mkdirections) describes server-generated route directions. [Apple Developer Program License Agreement, Attachment 6](https://developer.apple.com/support/terms/apple-developer-program-license-agreement/) §§2.2–2.5 constrain extraction, display and storage; determine applicability to external accessory before using it.
- [Google turn-by-turn data feed](https://developers.google.com/maps/documentation/navigation/ios-sdk/nav-only-feed) exposes maneuver, distance, state and street information for compact displays, including two-wheel use. [Google policies](https://developers.google.com/maps/documentation/navigation/ios-sdk/policies) states commercial-use-only and restricts storage of street/speed-limit content outside session. [Billing](https://developers.google.com/maps/documentation/navigation/ios-sdk/pricing) bills route generation by requested destination/waypoint, with guidance/reroutes to existing destinations not separately charged; live rates/quotas must be checked if eligible. No cost commitment.
- [MapLibre Navigation iOS](https://github.com/maplibre/maplibre-navigation-ios) describes customizable routing endpoints; [Valhalla](https://github.com/valhalla/valhalla) is MIT-licensed routing software, with [route API](https://valhalla.github.io/valhalla/api/route/api-reference/) providing maneuver data. Verify exact revision, licenses, OSM obligations, hosting limits and update cadence. Do not depend on a public demo endpoint as production infrastructure.
- [Apple Core Bluetooth background processing](https://developer.apple.com/library/archive/documentation/NetworkingInternetWeb/Conceptual/CoreBluetooth_concepts/CoreBluetoothBackgroundProcessingForIOSApps/PerformingTasksWhileYourAppIsInTheBackground.html) and [Core Location background updates](https://developer.apple.com/documentation/corelocation/handling-location-updates-in-the-background) describe background capabilities; neither guarantees continuous arbitrary execution. Real locked-phone test required.
- [ESP32-S3 RF coexistence](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-guides/coexist.html): Wi-Fi and BLE share radio time, so concurrent reliability must be measured.
- [Waveshare board wiki](https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.43) and [ESP-IDF examples](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43/ESP-IDF): candidate display/peripherals and bring-up examples, not verification of delivered revision.
- [LVGL simulator repository](https://github.com/lvgl/lv_port_pc_vscode): candidate host workflow; verify LVGL major version and SDL/toolchain compatibility.

## Prior art (README-level review)

| Project | Evidence / useful pattern | Limitation |
|---|---|---|
| [SteedPilot](https://github.com/deanthecoder/SteedPilot) | MIT listed; circular display, BLE state fixtures, heartbeat and simulator | Documentation is not evidence of validated full iOS navigation; check pinned code and license |
| [Motor_Display](https://github.com/annguyenkhanh/Motor_Display) | README declares MIT; MapKit route compression and display | External MapKit use terms and real-world route reliability unresolved |
| [NavDisplay](https://github.com/nandushajahan/NavDisplay) | README declares MIT; Android accessibility/notification forwarding | Android-specific; not portable to iOS |
| [RoyalEnfieldObd](https://github.com/moca-owner-dev/RoyalEnfieldObd) | MIT listed; Wi-Fi ELM327, mock telemetry and PID decoding | README contradicts itself on CAN/K-line; target ECU compatibility unverified |

No third-party source, asset or protocol copied. Validate LICENSE and third-party dependencies at pinned commit before reuse; retain notices.

## Research experiment

1. Build a provider-free synthetic maneuver stream first. Compare open-source iOS SDK build/install on supported macOS/Xcode and a physical iPhone; personal signing and distribution need owner decision.
2. Evaluate permitted routing endpoint/tiles and OSM attribution; document costs and availability, including loss of mobile data. No live API credentials in repository.
3. Test route progress, missed turns, reroute, GPS degradation, tunnel/screen lock, background permission changes, Bluetooth toggle, app termination, restart and phone absent. A forced-quit app is not guaranteed to restart automatically.
4. Simultaneously run ECU-like Wi-Fi traffic and BLE guidance; record sample age, rejected frames, disconnects, reconnect times and display behavior.
5. Prototype 466 × 466 circular viewport on desktop with mock states. Check arrow, distance and data-loss presentation; no moving interaction required.
6. Record outcome, licensing clearance, platform/toolchain versions, limitations and recommended provider in ADR-002. Issue #7 stays open until review and experiments are complete.
