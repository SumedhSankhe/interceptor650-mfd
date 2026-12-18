# Native Google Maps navigation on iOS — research sprint

Desk research completed 2026-11-30 for issue [#7](https://github.com/SumedhSankhe/interceptor650-mfd/issues/7). Related: [#3](https://github.com/SumedhSankhe/interceptor650-mfd/issues/3), [#15](https://github.com/SumedhSankhe/interceptor650-mfd/issues/15), [#19](https://github.com/SumedhSankhe/interceptor650-mfd/issues/19).

**No physical testing was performed.** No iPhone, board, firmware build or vehicle was used. Every conclusion below is desk evidence classified in the [evidence register](evidence-register.md). This sprint changes no firmware, protocol, ADR or radio-qualification code.

> **Physical result (2026-12-02).** Stages B and C were run with the owner's iPhone 15 Pro on iOS 26.6.1; see the [ANCS record](../../verification/phone/ancs.md). ANCS works on the board, but Google Maps sent no turn-by-turn guidance over it: nothing in driving mode, guidance only in the Live Activity, and occasional status notifications without maneuver or distance. Stage C: FAIL. The desk verdicts below are kept as written.

## Question

Can the ESP32-S3 MFD receive reliable turn-by-turn guidance from the **native Google Maps iPhone app** through Apple Notification Center Service (ANCS), without a companion app, paid SDK or CarPlay?

## Short answer

**Not established, and not defensible as the primary navigation source today.** ANCS itself is a documented, working protocol that an ESP32-S3 can plausibly consume. What is missing is evidence that current Google Maps puts usable guidance into ordinary iOS notifications at all. Nobody has published a Google Maps ANCS payload. The last direct reports are from 2017 to 2023. In 2024 Google moved the iOS lock-screen guidance to Live Activities, which ANCS does not carry. Google's end-user terms also contain a clause on using Google Maps with other products for real-time navigation that the owner must assess. The phone-only check in [validation plan Stage A](validation-plan.md#stage-a--phone-only-observation-smallest-next-experiment) can resolve the central unknown in about half an hour without the board.

## Verdicts

| Area | Verdict | Basis |
|---|---|---|
| Protocol feasibility (ANCS to ESP32-S3) | **Conditionally feasible** | ANCS is specified by Apple (E-A1–E-A5). Unrelated consumers run it as a GAP peripheral on ESP32 and other hardware (E-C4, E-C5). Conditions: pairing and automatic reconnection on current iOS, IRK storage, and Service Changed handling are untested. |
| Google Maps information availability | **Insufficient evidence** (leaning negative) | No payload exists anywhere (E-B1, E-C1). Positive reports are single, old and pre-date Live Activities (E-B2–E-B4). No 2025–2026 evidence (E-B9). |
| Embedded feasibility | **Conditionally feasible** for the phone link alone; **insufficient evidence** for ANCS plus ECU central concurrency | NimBLE supports the needed roles (E-D1, E-D5). BLE memory cost is unmeasured against tight, fragmented headroom (E-D6, E-D7). Mixed-role stability on this controller is unshown (E-D4). |
| End-to-end product feasibility | **Insufficient evidence** | Depends on the availability gap above, free-text parsing safety, a conflict with the 3 s freshness contract, and a provider-terms question (E-B11). |

All four agents and the reviewer reached compatible verdicts. That agreement is not proof: three agents rely on the same 2017 forum post for the "Location category" claim (E-B2), and the reviewer counted it once.

## Answers to the sprint questions

### 1. Can native Google Maps guidance be obtained through ANCS?

Unknown. ANCS can carry free-text Title, Subtitle and Message of arbitrary length (E-A2, E-A3), but only for notifications that iOS delivers. Whether Google Maps posts such notifications during navigation on current iOS has no current evidence. A Garmin user around 2022 (iOS 15.4.1) saw only the first Google Maps turn notification until clearing it (E-B3), and a 2023 article says lock-screen directions then used time-sensitive notifications (E-B4). Since 2024 the lock-screen surface is reported as a Live Activity (E-B5), and one source implies, without stating, that it replaced the notifications (E-B6). Live Activities are not part of ANCS (E-A6). Apple's separate EU-only forwarding framework needs a companion app and forwards only Live Activity alert text, never the live maneuver and distance fields (E-A12).

### 2. Which navigation fields are demonstrably available?

None. No source demonstrates maneuver, distance, road name, roundabout exit, rerouting, arrival, remaining distance or ETA in a Google Maps iOS notification ([google-maps-ios.md](google-maps-ios.md#per-field-availability-via-ordinary-notifications)). Even if present, every field would be localized free text with no structured maneuver enum, units flag or state (E-A3).

### 3. Can it operate reliably while the iPhone is locked?

Unknown. Apple documents nothing about ANCS under lock, Show Previews, Focus or Scheduled Summary (E-A9). Old Garmin reports suggest Google Maps posted turn notifications only while it was in the background, not on screen (E-B8). Reliability during a ride also depends on reconnection, pre-existing notification bursts (E-A11) and possible redaction, all untested.

### 4. Can a companion application be avoided?

For the ANCS link itself, yes: the ESP32 can be the advertising GAP peripheral and the iPhone connects to it after one-time pairing (E-A13). Two projects needed a generic BLE tool such as nRF Connect for first pairing (E-C7). That is a one-time user step, not a project companion app. For Live Activity content, no: Apple's only forwarding path requires a companion app, entitlements and an EU device and account (E-A12). Every working iPhone turn-by-turn display found in prior art uses its own companion app (E-C6).

### 5. Can the ESP32-S3 support the required architecture?

Probably for one phone link; unproven for phone plus ECU. The ANCS link needs the ESP32 as GAP peripheral and GATT client; the #15 ECU link needs GAP central and GATT client ([esp32-feasibility.md §1](esp32-feasibility.md#1-gap-role-versus-gatt-role)). ESP-IDF v5.5.6 NimBLE permits that combination (E-D1). Espressif shows simultaneous roles on the S3 only as a Bluedroid API demo (E-D5). The BLE internal-RAM cost is unpublished, while the dashboard already runs at a 46–48 KB low-water mark with a 31,744 B largest internal block, and Wi-Fi alone forced halved LVGL draw buffers (E-D6–E-D8). The portable domain model needs no change for a first integration: an ANCS adapter can synthesize local-session 20-byte v1 frames into the existing reducer path (E-D9). The 3 s freshness rule conflicts with notifications that may update only at distance thresholds (E-D10).

The Espressif ANCS examples are reference material only. At the pinned v5.5.6 they still use legacy pairing, do not store the iPhone's identity key, silently re-pair, ignore Service Changed and Modified events, and **auto-reject incoming phone calls** (E-D2, E-D3). Do not copy them.

### 6. What remains physically unverified?

Everything that matters for a product decision:

- Whether Google Maps posts any ANCS-visible notification during navigation on current iOS and Maps builds, with which text, category, identifier and cadence.
- Added versus Modified versus Removed behavior across maneuvers, reroute and arrival.
- Behavior when locked, foreground versus background, with previews hidden, under Focus and with Live Activities on or off.
- iOS pairing discoverability, bond and IRK persistence, and automatic reconnection to this board.
- NimBLE memory use with the dashboard running, and pre-existing notification bursts.
- Concurrent ANCS peripheral and ECU central links on the S3 controller.

### 7. What is the smallest next experiment?

[Stage A](validation-plan.md#stage-a--phone-only-observation-smallest-next-experiment): phone only, no board. Start Google Maps navigation while stationary, lock and background the phone, and check whether Notification Center lists a Google Maps **notification** carrying guidance text, separately from the Live Activity, with the glanceable-directions setting in both states. A negative result in all configurations makes ANCS guidance very unlikely, because ANCS mirrors delivered notifications. A positive result justifies the board capture in Stages B–C. The smallest board experiment is a separate, log-only diagnostic image: single phone link, Wi-Fi off, no ECU, no reducer integration ([esp32-feasibility.md §7](esp32-feasibility.md#7-smallest-credible-proof-of-concept)).

### 8. What should our fallback approach be?

See [Fallback approach](#fallback-approach) below.

## Alternative approaches

Approach D is cross-referenced to #19 only and is not expanded here.

| Criterion | A. Native Google Maps via ANCS | B. Minimal companion with Google Navigation SDK | C. Apple Maps / MapKit companion (comparison) | D. Navigation-only CarPlay / Android Auto (#19) |
|---|---|---|---|---|
| Native Google Maps compatibility | Native app, if it posts usable notifications (unknown) | Google routing in our own app, not the native app | No (Apple Maps) | Android Auto runs native Google Maps; CarPlay Google Maps exists but receiver is MFi-gated |
| Companion app required | No (one-time generic pairing tool possibly) | Yes | Yes | No phone app, but a projection receiver |
| Paid service | No | Billing account required; free monthly allowance then per-destination charges (E-X3) | No map fee found; app signing/distribution terms apply (verify) | Not established; MFi for CarPlay |
| Policy/terms gate | Google end-user terms clause on real-time navigation with other products (E-B11) | SDK policy limits iOS SDK to commercial applications (E-X1) | Apple Maps data display terms unresolved (E-X4) | Android Auto is the feature Google's terms name (E-X5); CarPlay is MFi (E-X6) |
| Lock-screen reliability | Unknown (E-A9, E-B8) | Plausible with documented background modes; untested | Plausible with documented background modes; untested | Not the relevant constraint |
| Information completeness | Free text at best; no structure (E-A3) | Structured maneuver, step distance, road, nav state (E-X2) | Steps only; app implements progress and rerouting | Video or projection data; #19 reports guidance arrived as video in one project |
| BLE resources on ESP32 | Peripheral + GATT client; burst handling | Peripheral + GATT server, existing 20-byte contract | Same as B | Wi-Fi video, decode; far beyond current budget |
| Security and privacy | ESP32 sees category/count of every notification; rogue-central risk; needs LE Secure Connections and bond filtering | Only navigation data crosses the link; authenticated writes | Same as B | Projection exposes broader phone UI unless isolated |
| Development complexity | Medium firmware, high parser risk | High: iOS app, signing, SDK integration | High: iOS app plus own progress/reroute logic | Very high |
| Long-term maintainability | Poor: depends on undocumented, localized Google UI text | Good: documented, versioned API | Moderate | Unknown; out of scope |
| Suits 466 × 466 display | Arrow and distance only, if parsed | Yes; feed is designed for small displays | Yes | Rectangular projection on a round display; #19 |

No approach satisfies all of the owner's preferences at once: Google Maps, no companion app and no paid service. A is the only one that could, and it is unproven and carries a terms question.

## Recommendation

1. Treat native Google Maps over ANCS as an **unproven research path**, not a planned feature. Keep ADR-011's preference recorded and keep the provider-neutral 20-byte v1 contract and domain model unchanged.
2. Run validation [Stage A](validation-plan.md#stage-a--phone-only-observation-smallest-next-experiment) next. It needs no board and does not interfere with the BLE or RTC work.
3. Only if Stage A is positive or ambiguous, and after the owner approves a separate diagnostic PR and board time, run Stages B and C as a capture-only image. Do not integrate it into the reducer until captures exist.
4. The owner should assess the Google Maps end-user terms clause (E-B11) before any ANCS-based navigation is used on the bike. This research does not interpret it legally.
5. Keep telemetry independent. Phone navigation remains optional (ADR-001, NFR-001). "Navigation unavailable" is an accepted degraded mode; incorrect directions presented as current are not (requirements).

## Fallback approach

- **Default fallback: no live navigation.** The MFD already treats navigation as optional and renders `unavailable`. This costs nothing and keeps the telemetry-first proof of concept on track.
- **If Stage A or C is negative and the owner still wants live guidance**, a companion app on the existing 20-byte contract is the defensible architecture. It moves parsing and policy to the phone and keeps the ESP32 a GATT server. Provider choice needs an owner decision:
  - Google Navigation SDK fits technically and keeps Google routing, but its iOS policy is commercial-only (E-X1) and it requires billing (E-X3). Proceed only with Google's permission.
  - MapKit is first-party and has no map fee found, but the terms for external display without an Apple map are unresolved (E-X4), and it is not Google.
  - Open-source routing (MapLibre Navigation with Valhalla) remains the earlier research candidate in [navigation.md](../navigation.md); ADR-011 deprioritized it pending the owner's preference.
- **Projection (D)** stays in post-PoC #19. Android Auto is the route Google's terms name explicitly, but it requires an Android phone and is far beyond the current ESP32 budget.

## Disagreements and open positions

These are preserved, not resolved by majority.

| Topic | Positions | Status |
|---|---|---|
| Freshness with sparse updates | Agent D: an adapter keepalive can re-emit the last frame up to a measured maximum age, with owner approval. Reviewer: a keepalive would present aged distance as fresh; prefer an "arrow known, distance unknown" state, which needs a model change. | Open. Needs measured cadence (Stage C) and an owner decision. Both agree the current contract must not silently weaken. |
| Pre-existing notifications on reconnect | Agent D: do not fetch attributes for PreExisting by default. Reviewer: fetch them for the allowlisted Google Maps identifier, otherwise active guidance stays hidden after a mid-ride reconnect. | Leaning to the reviewer's rule; confirm against Stage D. |
| GAP role | Agent A: contested, citing an Apple DTS reply that the accessory must be central. Reviewer: that reply addressed an app-driven design; without a companion app the accessory must be the advertising peripheral. | Reconciled toward the reviewer (E-A13); confirm in Stage B. |
| Google Maps bundle identifier | Agent A: unknown. Agent C and reviewer: `com.google.Maps` is keyed in PebbleOS and BangleApps source. | Very likely `com.google.Maps` (E-C2); still capture before filtering on it. |
| Live Activities replacing notifications | Agent B summarized one source as stating replacement. Reviewer: the source implies, does not state, it. | Downgraded to REPORTED, implied (E-B6). |
| Espressif example defects | Agent D listed v5.5.1 defects. Reviewer: memory-safety defects are fixed at v5.5.6; security-policy defects remain, plus call auto-rejection. | Corrected to v5.5.6 (E-D2, E-D3). |

## Files

| File | Content |
|---|---|
| [ancs-protocol.md](ancs-protocol.md) | Agent A: ANCS service, attributes, roles, security, privacy, lifecycle |
| [google-maps-ios.md](google-maps-ios.md) | Agent B: Google Maps iOS notifications versus Live Activities and other surfaces |
| [prior-art.md](prior-art.md) | Agent C: open-source ANCS clients and iPhone navigation displays |
| [esp32-feasibility.md](esp32-feasibility.md) | Agent D: roles, memory, bonding, session design, model mapping, PoC |
| [independent-review.md](independent-review.md) | Opus review: verified, corrected and refuted claims; riding failure modes; minimum evidence |
| [validation-plan.md](validation-plan.md) | Proposed physical experiments with pass, partial and fail conditions |
| [evidence-register.md](evidence-register.md) | Source references and confidence classification |

Agent reports are preserved as written. Where the review corrected them, a note at the top of each report points to the relevant review rows.

## Method

Four Sonnet agents researched separate domains in parallel from a shared brief and evidence standard. An Opus agent then reviewed their reports independently. It re-checked consequential claims against primary sources, including raw ESP-IDF source at the pinned v5.5.6 tag (commit `880a203a`) and Apple DocC metadata. The orchestrator re-verified the two claims that most affect the recommendation against raw sources: the Google Maps terms clause and the call auto-rejection in the ESP-IDF NimBLE example.
