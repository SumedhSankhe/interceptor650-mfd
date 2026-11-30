# Native Google Maps (iPhone) navigation: what reaches ordinary notifications

> **Review status (2026-11-30):** preserved as written. The [independent review](independent-review.md) downgrades finding 7: iphone-ticker.de implies, but does not state, that Live Activities replaced the notifications (row 4c). The 2017 category-10 post is one source shared with other reports (row 4a). The review also adds the Google Maps end-user terms clause (row 8). See the [evidence register](evidence-register.md).

Scope and date: desk research on 2026-11-30 (Agent B, domain "actual behavior of the native Google Maps iPhone app"). Question: does active turn-by-turn navigation in the native Google Maps iPhone app produce ORDINARY notifications (the kind iOS can deliver to an ANCS consumer) carrying maneuver, distance, street, roundabout exit, reroute state, arrival state, remaining distance and ETA? No physical testing was done by anyone for this sprint. All pages were read through a fetch tool that summarizes pages; wording of quotes was not verified verbatim except where noted. Nothing here is a measurement on the product hardware.

## Key findings

1. **No source found that records the actual text (title/message fields) of a Google Maps iOS navigation notification, or an ANCS dump of one.** The exact payload shape for every requested field is UNKNOWN. No developer-forum or GitHub post with a logged Google Maps ANCS payload was found.
2. **Google Maps on iPhone has posted navigation-related notifications that reach notification-forwarding accessories (watches).** REPORTED: Garmin forum thread (iOS 15.4.1 in thread title, 2022-era) says the watch shows only the first Google Maps turn notification until it is cleared. Older Garmin (fenix 5, about 8 to 9 years old, undated) and Fitbit reports are similar. Multiple unrelated users and vendors, but only as forum posts without payloads, so REPORTED, not REPRODUCED.
3. **The same reports suggest Google Maps edits ONE notification in place rather than posting a new one per step.** REPORTED (second-hand; the Fitbit pages themselves could not be fetched, the claim comes from a search-result snippet of the Fitbit community thread, and the Garmin thread corroborates the "first only until cleared" symptom). INFERRED consequence: over ANCS this would appear as Notification Modified events with the same notification UID, not new Added events; accessories that only act on Added events would miss updates. This is unconfirmed.
4. **A 2017 Apple Developer Forums post reports Google Maps notifications arriving over ANCS with CategoryID 10 (Location).** REPORTED (single post, May 2017, no replies, no payload; iOS version not stated). Stale (more than 9 years).
5. **A 2023 article states lock-screen navigation then used "time-sensitive notifications" for direction updates, often delivered late.** REPORTED (iDownloadBlog, 2023-02-08). Pre-dates Live Activities.
6. **Google Maps iOS adopted a lock-screen "glanceable directions" feature that is intended to use Live Activities (ActivityKit), rolled out gradually in 2024.** REPORTED by press (9to5Google 2024-02-27, 2024-04-24, 2024-07-17; iphone-ticker.de 2024-07-01; iMore 2024-02-28). No Google Help Center page confirming it was found. Live Activities are not documented as ANCS notifications; do not assume they are exposed to an ANCS consumer (INFERRED from category difference; no Apple statement found, see section 4).
7. **One source claims Live Activities "replace the local notifications Google Maps used before."** REPORTED (iphone-ticker.de, 2024-07-01, German, single source). If true, on a current iOS/Maps build with glanceable directions enabled, the older notification stream may have stopped. UNKNOWN whether it stops or continues in parallel.
8. **Google's iPhone Help Center pages fetched say nothing about navigation notifications, Live Activities or background behavior** (OFFICIAL absence of documentation). The navigation page does say turning the screen off keeps voice directions, and lists "Alert options" in Settings > Navigation for incident alerts.
9. **Apple Watch support is an app-level companion feature, not ANCS.** OFFICIAL (Google Help, "Use Google Maps on your Apple Watch", requires watchOS 5+, iOS 10+, Bluetooth; start navigation on the iPhone and tap ETA under "Current trip"). It tells us nothing about ANCS content.
10. **Android contrast.** REPORTED by 9to5Google (2024-02-27 and 2024-04-24): on Android, glanceable directions use regular system notifications; on iOS they are designed around Live Activities. Android persistent-notification parsing projects must not be transferred to iOS.
11. A GitHub project README (JANIS, Vicky26072002/JANIS, no commit date available) says iOS gives accessories no Google Maps turn data and that ANCS carries "no navigation data at all". REPORTED, README claim, unsupported by captured payloads; it contradicts findings 2 to 4 only in degree (those show notifications exist but are unstructured).

## Per-field availability via ordinary notifications

| Field | Evidence in ordinary notifications | Class |
|---|---|---|
| Next maneuver | Watch/accessory reports say "turn" notifications appear; no text shown | REPORTED (existence), UNKNOWN (text) |
| Distance to maneuver | No source shows it | UNKNOWN |
| Street/road name | No source shows it | UNKNOWN |
| Roundabout exit number | No source shows it | UNKNOWN |
| Rerouting state | No source shows it | UNKNOWN |
| Arrival state | No source shows it | UNKNOWN |
| Remaining distance | No source shows it | UNKNOWN |
| ETA | No source shows it in notifications; Live Activity is reported to show ETA and next turn (press) | UNKNOWN (notification); REPORTED (Live Activity) |

Update cadence: UNKNOWN. Per-step versus distance-threshold versus continuous was not documented anywhere. The only cadence hint is finding 3 (in-place update of a single notification), which is itself REPORTED and second-hand.

New versus replace versus remove-and-add: REPORTED in-place update (finding 3); ANCS Modified semantics are INFERRED only.

Localization and units: UNKNOWN. Even if text exists, parsing free-form localized text (for example "Turn left onto X in 200 m") would be fragile; no sample exists to design a parser against.

## Behavior by condition (all UNKNOWN unless stated)

- **Screen locked / app backgrounded:** The Garmin fenix 5 thread (undated, about 8 to 9 years old, REPORTED) says turn notifications reached the watch while the navigation app ran in the background but not while it was open on screen. The iOS 15.4.1 Garmin thread also describes Google Maps running in the background. This suggests notifications are tied to non-foreground state; stale and unverified for current builds.
- **App foregrounded:** The same old thread suggests suppression while foregrounded. iOS itself suppresses banner display for the foreground app unless the app opts in; ANCS delivery for foreground-app notifications is not established here.
- **Notification previews disabled:** UNKNOWN. ANCS delivery behavior with previews off was not researched for this app; the ANCS spec is another agent's domain.
- **Focus / Driving Focus:** UNKNOWN for ANCS. A 2026-11-27 consumer article (NerdTechy) lists turning off Focus as a fix for Watch turn alerts; low authority, about the Watch not ANCS.
- **Voice muted:** No evidence found either way for tying step notifications to voice guidance.
- **In-app toggle:** The only reported toggle is "Glanceable directions while navigating" under Settings > Navigation (9to5Google, 2024-02-27; off by default; seen on iOS app 6.104.2). That setting is reported to control the Live Activity / lock-screen surface, not documented as controlling classic notifications.
- **iOS notification permission denied:** UNKNOWN. INFERRED: with permission denied, iOS would not post notifications from the app, hence nothing for ANCS. Live Activities have their own permission toggle (reported by some press; not verified).

## 4. Live Activities, lock-screen UI and other surfaces (do not conflate)

Timeline (REPORTED unless noted):

- 2023-02-08: Google announces glanceable directions with Live Activities, iOS 16.1+, Dynamic Island on iPhone 14 Pro (iMore, MacRumors, iDownloadBlog). At that time lock-screen directions were said to use time-sensitive notifications.
- 2023-08-28/29: reports of preparation (MacRumors, 9to5Google). 2024-01-10: MacRumors says still not shipped.
- 2024-02-27/28: glanceable directions option appears for some users (9to5Google: iOS 6.104.2; setting off by default; Live Activity not yet visible. iMore 2024-02-28: requires latest app, iOS 16.1+, account-by-account).
- 2024-04-24: 9to5Google reports Live Activity testing on lock screen and Dynamic Island.
- 2024-07-01: iphone-ticker.de reports wide rollout in Germany, saying Live Activities replace earlier local notifications. 2024-07-17: 9to5Google describes ETA and upcoming turns on lock screen or Dynamic Island.
- Later status (2025 to 2026): not confirmed. A search found no official full-rollout announcement. Current availability on iOS 26 is UNKNOWN.

Apple facts relevant to separation:

- ActivityKit is the framework for Live Activities on iPhone, iPad, Apple Watch and Mac; from iOS 18 / watchOS 11 Live Activities appear in the Smart Stack automatically (found via search results to Apple WWDC24 session 10068 and ActivityKit docs; the Apple documentation page body itself could not be retrieved). This is separate propagation to Apple Watch and does not show ANCS involvement.
- No Apple or Google source found stating that Live Activity content is forwarded through ANCS. UNKNOWN; treat as not exposed until a physical test shows otherwise.

Other surfaces (not notifications): Dynamic Island, lock-screen widget (older Today-view Directions widget, iOS 15 and earlier, removed per press), CarPlay, Apple Watch companion app, in-app guidance and audio. Background operation relies on the location background mode; these are not notification channels.

## Android contrast

Android Google Maps posts a persistent navigation notification that accessory projects parse (JANIS README claims a Chronos app forwards Google Maps turns on Android; REPORTED). 9to5Google confirms Android glanceable directions are ordinary notifications (REPORTED). iOS differs: the iOS equivalent is documented only as a Live Activity. Do not infer iOS notification contents from Android.

## Verdict for this domain

**Insufficient evidence**, leaning **not feasible to rely on**. There is weak, stale evidence that Google Maps on iPhone has posted a single in-place-updated navigation notification (ANCS category Location) that watches pick up inconsistently, but no payload shows maneuver, distance, street, roundabout exit, reroute, arrival or ETA text, no cadence, and 2024 reporting indicates the visible lock-screen surface moved to Live Activities, which are not documented as ANCS-visible. Even if text exists it is free-form, localized and unversioned.

## Open questions requiring physical iPhone/board testing

Use a current iPhone on current iOS, record iOS and Google Maps versions and the "Glanceable directions while navigating" setting state, and log with a generic ANCS consumer (for example the ESP32 board or any ANCS logging tool) all of: NotificationUID, EventID (Added/Modified/Removed), EventFlags, CategoryID, bundle identifier, Title, Subtitle, Message, MessageSize, Date, timestamp of receipt.

1. Does an active drive (or simulated location drive) generate any ANCS event with Google Maps' bundle identifier? Repeat with glanceable directions on and off.
2. If yes: raw Title/Subtitle/Message for each of: straight, left, right, U-turn, roundabout (exit number), keep left/right, reroute, arrival, destination reached. Include metric and imperial and a second language.
3. Cadence: events per step; at which distance thresholds; Added vs Modified vs Removed; whether the NotificationUID is stable across a route.
4. Foreground versus background versus locked: same drive with Maps foreground, background, screen locked.
5. Notification previews (Always/When Unlocked/Never), Driving Focus and other Focus, silent/muted voice, and notification permission denied: which of these change or stop ANCS delivery. Check ANCS "positive/negative action" flags and whether data is withheld while locked or when pairing without encryption.
6. Whether the Live Activity ever produces an ANCS event.
7. Longevity: BLE connection duration, notification count over a multi-hour ride, and notification being cleared by the user versus app.
8. Whether any information leaks only through Apple Watch / CarPlay and not to a third-party accessory.

## Sources

Fetch outcome noted for each. Google Help pages gave no notification details.

- Google Maps Help, Use navigation in Google Maps (iPhone): https://support.google.com/maps/answer/3273406?hl=en&co=GENIE.Platform%3DiOS (fetched; OFFICIAL, no dated content)
- Google Maps Help, Use Google Maps on your Apple Watch: https://support.google.com/maps/answer/9773173?hl=en (fetched; OFFICIAL, undated)
- Google Maps Help offline maps iPhone: https://support.google.com/maps/answer/6291838?co=GENIE.Platform%3DiOS&hl=en (fetched; irrelevant)
- iDownloadBlog 2023-02-08: https://www.idownloadblog.com/2023/02/08/google-maps-live-activities-support-coming/ (fetched)
- iMore 2023-02-08: https://www.imore.com/ios/google-maps-is-bringing-glanceable-navigation-to-the-iphones-lock-screen (fetched)
- iMore 2024-02-28: https://imore.com/apps/navigation-apps/google-maps-just-got-way-more-useful-as-glanceable-directions-come-to-iphone-lock-screens-everywhere (fetched)
- 9to5Google 2024-02-27: https://9to5google.com/2024/02/27/google-maps-glanceable-directions-2/ (fetched)
- 9to5Google 2024-04-24: https://9to5google.com/2024/04/24/google-maps-live-activity-iphone-testing/ (fetched)
- 9to5Google 2024-07-17: https://9to5google.com/2024/07/17/google-maps-live-activities-iphone/ (fetched)
- iphone-ticker.de 2024-07-01: https://www.iphone-ticker.de/google-maps-live-aktivitaeten-fuer-routen-werden-ausgerollt-237431 (fetched)
- MacRumors 2023-02-08, 2023-08-28, 2024-01-10: https://www.macrumors.com/2023/02/08/google-maps-to-support-live-activities , https://www.macrumors.com/2023/08/28/google-maps-preparing-live-activities , https://www.macrumors.com/2024/01/10/google-maps-live-activities-support-continues/ (search snippets only, not fetched)
- TechRadar (undated in fetch, body not retrievable): https://techradar.com/computing/software/dont-panic-iphone-users-google-maps-is-still-bringing-live-activities-to-your-lock-screen
- Apple Developer Forums, ANCS-Notification with apple's Maps? (May 2017): https://developer.apple.com/forums/thread/77981 (fetched)
- Garmin Forums, iOS 15.4.1 Google Map turn by turn notification (about 2022): https://forums.garmin.com/outdoor-recreation/outdoor-recreation/f/epix-2/293351/ios-15-4-1-google-map-turn-by-turn-notification (fetched)
- Garmin Forums, Navigation Direction with Google, fenix 5 (about 2017 to 2018): https://forums.garmin.com/outdoor-recreation/outdoor-recreation-archive/f/fenix-5-series/130422/navigation-direction-with-google (fetched)
- Fitbit community threads (in-place update claim, snippet only; pages redirected, not fetched): https://community.fitbit.com/t5/Sense/Notifications-for-Google-Maps-do-not-update-correctly-with-an-iPhone/td-p/4526529
- MacRumors forum, Apple Watch notifications from Google Maps (2023-11-13 to 2024-01-09): https://forums.macrumors.com/threads/apple-watch-notifications-from-google-maps.2410877/ (fetched)
- NerdTechy 2026-11-27 (low authority): https://nerdtechy.com/why-google-maps-isnt-vibrating-for-turns-on-your-apple-watch (fetched)
- JANIS README (no commit SHA available): https://github.com/Vicky26072002/JANIS (fetched)
- Apple WWDC24 session 10068 and ActivityKit docs (search results only; documentation body not retrievable): https://developer.apple.com/videos/play/wwdc2024/10068/ , https://developer.apple.com/documentation/activitykit
- Not reached: Apple Discussions thread 250423827 (redirected), MacRumors forum "maps missing notifications" (HTTP 403), App Store release notes for Google Maps (not located; bundle id com.google.Maps not verified from an authoritative source).
