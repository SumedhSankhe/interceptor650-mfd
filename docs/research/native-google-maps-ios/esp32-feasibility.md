# ESP32-S3 feasibility of native ANCS acquisition (Agent D)

> **Review status (2026-11-30):** preserved as written. The [independent review](independent-review.md) checked the pinned ESP-IDF v5.5.6 (commit `880a203a`): the Kconfig dependency in §1 holds (row 3); the example memory-safety defects in finding 2 are fixed at v5.5.6 while the pairing, IRK, re-pairing, Service Changed and reassembly issues remain, and the examples auto-reject incoming calls (rows 3b, 3c); the Bluedroid `coex/gattc_gatts_coex` example lists ESP32-S3 with simultaneous roles as an API demo (row 7). The reviewer disagrees with the keepalive and PreExisting policies; see the [README](README.md#disagreements-and-open-positions).

Scope and date: desk research on 2026-11-30 for issue #7 (with #15 and #3 as context). It asks whether the Waveshare ESP32-S3-Touch-AMOLED-1.43 firmware (ESP-IDF 5.5.6 per `firmware/waveshare/dependencies.lock`, LVGL 8.3.11, single-owner `mfd::Application` reducer) can host an Apple Notification Center Service (ANCS) acquisition path next to the planned Vgate ECU central link. No hardware, phone or firmware build was used. Nothing here shows that Google Maps publishes usable guidance over ANCS; that is another domain. The in-progress independent BLE qualification on another branch is not used as evidence. No BLE measurement exists on main (`docs/verification/radio/wifi.md`).

Evidence classes: OFFICIAL, SOURCE, REPRODUCED, REPORTED, INFERRED, UNKNOWN (per the shared brief). Caveat for every SOURCE tag below: I read code and Kconfig through a fetch tool that summarizes pages with a small model, not by cloning the repositories. Treat each as "source read, verify with a local checkout or `idf.py menuconfig`" before an implementation decision.

## Key findings

1. **ESP-IDF ships a NimBLE ANCS example, so the role combination is supported by the host stack.** `examples/bluetooth/nimble/ble_ancs` exists at tag v5.5.1, targets include ESP32-S3, and a Bluedroid `ble_ancs` also exists. It advertises (connectable, undirected), never calls `ble_gap_connect`, and acts as GATT client on the iPhone. [SOURCE]
2. **The Espressif example is a demo, not a design to copy.** Reading it showed: no handling of Service Changed, no Data Source reassembly across fragments (a hard-coded 1024-byte buffer with no bounds check plus a timer shared with the host task), length-check bugs that allow out-of-bounds reads, EventFlags only logged (PreExisting not interpreted), subscription driven from the wrong event union member without an encryption-status check, legacy pairing (`sm_sc = 0`), key distribution limited to the encryption key, and "no privacy". [SOURCE; verify locally]
3. **Concurrent GAP central (ECU) and GAP peripheral (phone) on the S3 has no positive evidence yet.** Espressif's multi-connection guide counts connections of either role (9 on S3 for NimBLE and Bluedroid) but does not state mixed-role operation. The `ble_multi_conn` example excludes the S3. `ble_gattc_gatts_coex` shows both roles in sequence, not concurrently. The controller is a binary library (`esp32c3-bt-lib`), which I cannot inspect. Forum reports describe asserts and failures when scanning or connecting while connected as peripheral (on other chips and IDF versions). [OFFICIAL for the documents' content; REPORTED for the forum threads; concurrency itself UNKNOWN]
4. **NimBLE/ESP-IDF memory cost for this configuration is UNKNOWN.** Espressif publishes no footprint figure; the Kconfig gives a per-activity controller cost (828 B each) and NimBLE pool sizes, but the controller's total allocation is not documented. Board headroom is tight and fragmented: largest internal block 31,744 B, lifetime low-water 46–48 KB, and Wi-Fi forced halved DMA draw buffers. BLE memory must be measured before any integration. [OFFICIAL / SOURCE for the inputs; total UNKNOWN]
5. **Native ANCS needs a new adapter, not a domain-model change, for a first integration.** The adapter can synthesize local-session 20-byte v1 frames and feed the existing `NavigationEvent` path. The cost is that the 3000 ms freshness rule conflicts with sparse notification updates, and several useful fields have no home in v1 (road name, text fallback, parse confidence, "arrow known, distance unknown"). [INFERRED from `navigation.hpp` and `application.hpp`]
6. **A single-link, phone-only, log-only experiment is the smallest credible proof.** It tests bonding, ANCS discovery/subscription, fragment handling, memory and what Google Maps actually emits. It does not prove coexistence with the ECU link, Wi-Fi, or the display under load. [INFERRED]
7. **Security consideration the repository does not yet cover.** In the ANCS arrangement the ESP32 is the GATT client and trusts whatever ANCS server the connected central exposes. A rogue central that connects to the advertising ESP32 could present a fake ANCS and inject guidance unless pairing and bond filtering restrict who may connect. [INFERRED]

**Domain verdict: Conditionally feasible.** Architecture, roles, and the data path are plausible and low-risk for the domain model. Feasibility is conditional on three unmeasured things: internal-RAM headroom with BLE enabled, concurrent central+peripheral stability on this controller, and what Google Maps notifications contain and how often they update.

## 1. GAP role versus GATT role

These are independent layers (Bluetooth Core Specification concepts; ESP-IDF exposes them as separate Kconfig switches).

| Layer | Question it answers | Values |
|---|---|---|
| GAP connection role | Who advertises and accepts the connection, and who scans and initiates it? | Peripheral (advertises, accepts), Central (scans, initiates), plus Broadcaster/Observer for connectionless |
| GATT role | Who hosts the attribute database, and who reads/writes/subscribes? | Server (hosts services), Client (discovers, reads, writes, subscribes) |

Any GATT role can ride on either GAP role. In ANCS the iPhone is the notification provider and hosts the ANCS service (GATT server); the accessory is the notification consumer (GATT client) [OFFICIAL, Apple ANCS specification: ANCS is a primary service with Notification Source (notify), Control Point (write with response) and Data Source (notify), all requiring authorization]. The specification text I retrieved does not discuss who advertises. Espressif's example makes the accessory GAP peripheral, so iOS connects as central [SOURCE]. Whether a given iOS release connects to and keeps reconnecting to such an accessory is a physical test (Apple's Accessory Design Guidelines were not read in this sprint) [UNKNOWN].

| Link | ESP32 GAP role | ESP32 GATT role | Notes |
|---|---|---|---|
| ECU, Vgate iCar Pro BLE (#15) | Central | Client | Per `docs/research/phase-2-ble-diagnostics.md`. |
| Native ANCS (phone) | Peripheral | Client of the iPhone's ANCS | Also needs a minimal local GATT server (Generic Access and Generic Attribute) for discovery and Service Changed to function. |
| Existing companion protocol (`docs/protocol/navigation-ble.md`) | Peripheral | Server | Needed only if a companion app exists. ADR-011 prefers none, so the native path replaces this link rather than adding to it. |

Build flags: in ESP-IDF v5.5.1 `Kconfig.in`, `BT_NIMBLE_ROLE_CENTRAL`, `_PERIPHERAL`, `_BROADCASTER`, `_OBSERVER` default to y, and `BT_NIMBLE_GATT_CLIENT` depends on `ROLE_CENTRAL` while `BT_NIMBLE_GATT_SERVER` depends on `ROLE_PERIPHERAL` [SOURCE; verify in menuconfig]. Consequence: an ANCS-only (peripheral + GATT client) build cannot drop the central role to save RAM if this dependency holds, so the PoC must keep `ROLE_CENTRAL` enabled even though it never scans. Planned configuration: CENTRAL and PERIPHERAL both on, Observer on (scan for the ECU), Broadcaster on.

## 2. Two simultaneous links: ECU central and phone peripheral

What is documented [OFFICIAL, ESP-IDF v5.5.3 multi-connection guide; the "stable" URL renders v6.1.1 and the v5.5.1 URL returned 404]:

- Up to 9 simultaneous connections for NimBLE and Bluedroid on ESP32-S3, regardless of GAP role.
- Connection interval should grow as connection count grows. Peripheral-role stability depends on the central and negotiated parameters.
- NimBLE limit option: `BT_NIMBLE_MAX_CONNECTIONS` (default 3, range 1–9 on this target, help says match `BT_CTRL_BLE_MAX_ACT` on C3/S3).
- Controller option: `BT_CTRL_BLE_MAX_ACT` (range 1–10, default 6, 828 bytes per instance). The Kconfig help says it counts connections, scanning, sync and advertising instances [SOURCE, `components/bt/controller/esp32c3/Kconfig.in`; the S3 Kconfig includes that file]. The v6.1.1 guide gives a formula (connections + advertising + scanning + periodic sync); the v5.5.3 guide does not state it.

What is not documented: any statement that the S3 controller schedules a central connection, a peripheral connection, an advertiser and a scanner concurrently at stated reliability. The ESP-IDF `ble_multi_conn` example lists C5/C6/C61/H2 only; `ble_gattc_gatts_coex` runs central then peripheral in sequence and states it demonstrates API usage, not stability [SOURCE, README]. A search for field reports returned forum leads, including a thread about an assert in `sch_arb` when scanning while connected on an ESP32-C3 with IDF 5.1.6 ([REPORTED](https://esp32.com/viewtopic.php?p=152840), read via search snippet only) and an older thread advising to stop scanning while connecting ([REPORTED](https://esp32.com/viewtopic.php?p=84289), snippet only). They are different chips and releases, so they are risk indicators, not evidence about this build.

Design conclusions [INFERRED]:

- Sizing: `BT_NIMBLE_MAX_CONNECTIONS = 2`, `BT_CTRL_BLE_MAX_ACT = 4` (two connections, one advertiser, one scanner) matches the existing `phase-2-waveshare.md` budget. Relative to the default 6 that is 2 × 828 B = 1,656 B less controller memory (arithmetic from the Kconfig help).
- Never scan while the ECU is connected. The ECU scan is only needed to reconnect. Stop advertising only when the phone is connected and bonded; re-enable on disconnect. `BT_NIMBLE_HOST_ALLOW_CONNECT_WITH_SCAN` exists (default not listed, so treat as off); decide whether to enable it only from a bench result [SOURCE].
- Traffic is light (ELM327 at 1–2 Hz per `docs/runtime.md`; ANCS bursts). The risk is not throughput; it is controller scheduling anomalies, host asserts and memory.
- Connection intervals: the iPhone chooses or constrains them as central, the ESP32 chooses them as central to the ECU. I have no verified iOS interval limits in this sprint [UNKNOWN]. Record negotiated intervals during the PoC.
- Pin policy: BT controller and NimBLE host default to core 0 (`BT_CTRL_PINNED_TO_CORE`, `BT_NIMBLE_PINNED_TO_CORE`; no no-affinity option) [SOURCE]. The LVGL task is created unpinned with `xTaskCreate` in `firmware/waveshare/main/panel.c`. A pinning decision should follow measured display and BLE latencies.

Wi-Fi: the ordinary firmware has Wi-Fi off, and the Wi-Fi bench build explicitly requires `CONFIG_BT_ENABLED` off (`firmware/waveshare/main/CMakeLists.txt`, `sdkconfig.wifi.defaults`). Espressif's coexistence guide says BLE and Wi-Fi share one 2.4 GHz radio and time-slice it; BLE scan, advertising and connected states are listed as supported together with Wi-Fi station states, with a fixed-slice arbitration; it gives no BLE interval guidance [OFFICIAL, v5.5.1 coexist guide]. Wi-Fi plus BLE is out of scope for the PoC and untested on this board [UNKNOWN].

## 3. Bonding, IRK and bond recovery

- ANCS characteristics require authorization [OFFICIAL]; Apple DTS states bonding is a stack/Link-Layer matter independent of ANCS and that ANCS availability is not guaranteed ([REPORTED](https://developer.apple.com/forums/thread/759435), DTS reply July 2024). The user-visible iOS permission step is for the iPhone-side agents; unverified here.
- NVS persistence: `CONFIG_BT_NIMBLE_NVS_PERSIST` defaults to n and the example enables it [SOURCE]. The repository `partitions.csv` has a 0x6000 (24 KiB) `nvs` partition, which also holds anything else using NVS; it is unreferenced by BLE today.
- Capacity: `BT_NIMBLE_MAX_BONDS` default 3, `BT_NIMBLE_MAX_CCCDS` default 8 [SOURCE]. The NimBLE config store keeps fixed arrays and returns `BLE_HS_ESTORE_CAP` (0x1b) when a new bond does not fit; updating an existing entry does not need a new slot [SOURCE, esp-nimble `ble_store_config.c` on the default branch; commit not obtained; Apache Mynewt return-code table for the value]. Recommended policy for a single-phone product: keep capacity small, reserve it for one phone, and implement an explicit stationary "erase bonds" action to recover from `BLE_HS_ESTORE_CAP` or a stale iPhone-side pairing. The ECU adapter may also consume a slot if it requires bonding; this is unknown [UNKNOWN].
- IRK and resolvable private addresses: iPhones use resolvable private addresses (RPAs) [REPORTED widely; not verified against an Apple source in this sprint]. To recognise a bonded phone after its address rotates, the stored peer record must contain the IRK and the controller or host must resolve it. The NimBLE store record has an `irk_present` flag [SOURCE]. ESP32-S3 lists Link Layer Privacy as supported by controller, Bluedroid and NimBLE [OFFICIAL, v5.5.3 feature-support page]. The Espressif ANCS example distributes only the encryption key from both sides (`sm_our_key_dist` and `sm_their_key_dist` set to ENC) and comments "no privacy for now" [SOURCE]. Risk: copying the example as-is may bond without storing the iPhone's IRK, producing failed re-encryption after address rotation or reboot [INFERRED]. Production configuration should request ENC and ID key distribution, enable privacy, and the PoC must assert `irk_present` and test reconnection across a reboot and an idle period longer than the RPA rotation interval (`BT_NIMBLE_RPA_TIMEOUT` default 900 s controls the device's own rotation, not the iPhone's) [UNKNOWN until tested].
- Repeat pairing: the example deletes the stored peer and retries on `BLE_GAP_EVENT_REPEAT_PAIRING`, noting it "sacrifices security for convenience" [SOURCE]. Silent bond replacement is unacceptable for guidance input; require the stationary pairing window.
- Pairing method: the example uses legacy pairing (`sm_sc = 0`) with hard-coded passkey 123456 [SOURCE]. NimBLE Kconfig supports Secure Connections (default y) and SC-only [SOURCE]. Recommend LE Secure Connections with passkey display on the AMOLED, a stationary-only pairing window and rejecting unbonded centrals; see finding 7.
- Reports of repeated-pairing/bond-loss problems on ESP32 exist but concern other libraries ([REPORTED](https://esp32.com/viewtopic.php?p=141951), Arduino BLEDevice, read via search snippet) and Nordic's equivalents ([REPORTED](https://devzone.nordicsemi.com/f/nordic-q-a/76624/repeated-pairing-of-ancs-service-fails-to-pop-up-allow-device-to-display-your-iphone-notifications), older than two years, possibly stale). They are risk flags.

## 4. Memory

Board facts (measured, `docs/verification/display/physical-mfd.md`, `docs/verification/radio/wifi.md`): dashboard running, internal free heap about 74–92 KB, lifetime low-water 46–48 KB, smallest largest-internal-block 31,744 B, PSRAM free about 7.4 MB. Wi-Fi initialization on the diagnostic image took 47,016 B of internal heap, and the diagnostic had to halve both LVGL DMA draw buffers (116 to 58 rows; 108,112 to 54,056 B each) because earlier builds hit an assertion at the second internal DMA allocation. Largest internal block did not recover after Wi-Fi stopped (37,888 B versus 73,728 B). These numbers are measured on that board; the BLE equivalents do not exist.

What the sources give:

| Item | Value | Class |
|---|---|---|
| Controller memory per BLE activity | 828 B each; `BT_CTRL_BLE_MAX_ACT` default 6, range 1–10 | SOURCE (esp32c3 Kconfig, v5.5.1) |
| Controller static ACL TX buffers | `BT_CTRL_BLE_STATIC_ACL_TX_BUF_NB` default 0 (allocate per transmission) | SOURCE |
| Run controller from flash only | Saves "over 20K bytes" of ROM/IRAM at a performance cost; not a heap figure | SOURCE (Kconfig help) |
| NimBLE host task stack | `BT_NIMBLE_HOST_TASK_STACK_SIZE` default 4096 B | SOURCE |
| NimBLE msys pools | Block 1: 24 × 128 B = 3,072 B; block 2: 24 × 320 B = 7,680 B; total 10,752 B if allocated from heap (`BT_NIMBLE_MSYS_BUF_FROM_HEAP` default y) | SOURCE for counts and sizes; INFERRED for the sum |
| Preferred ATT MTU | `BT_NIMBLE_ATT_PREFERRED_MTU` default 256 | SOURCE |
| Heap placement of host | `BT_NIMBLE_MEM_ALLOC_MODE` choice INTERNAL (default), EXTERNAL (SPIRAM, needs PSRAM malloc/caps), DEFAULT, IRAM_8BIT | SOURCE |
| Controller buffers | Allocated from heap once at feature init and freed on deinit, per the RAM guide | OFFICIAL |
| Total NimBLE + controller internal RAM | No Espressif figure; an Espressif maintainer is reported to say no such document exists ([REPORTED](https://github.com/espressif/esp-idf/issues/7385), search snippet; I did not read the issue). Forum measurements range from slightly more heap than Bluedroid to about 8.5 KB less, depending on tuning | UNKNOWN / REPORTED |
| Controller's own allocations and whether any must be internal/DMA-capable | The controller is a closed binary library; `BT_NIMBLE_MEM_ALLOC_MODE` governs only the host | UNKNOWN |

Risk assessment [INFERRED]: the known pieces (a few KB of pools, a 4 KB host stack, 828 B × activities, per-connection structures) are small against 46–48 KB of low-water, but the controller's unknown block and the fragmented largest-block limit of 31,744 B are what matter. Any single contiguous allocation above 31,744 B would fail once the display and LVGL have their buffers. The sensitivity to boot-time allocation order was already visible in the Wi-Fi work. BLE static data (BSS and data) also reduces heap before boot.

What to measure (PoC stage 0 and 1): internal free, largest internal block and low-water, and PSRAM, at these points: after display and LVGL init (baseline), after `nimble_port_init`/controller enable, after host sync, after advertising starts, after connection, after ANCS subscription, during a 30-notification replay, and after disconnect. Also record application and IRAM/DRAM static sizes from the linker map.

Mitigation options, in order of invasiveness [INFERRED]:
1. Right-size: `MAX_CONNECTIONS = 2`, `BT_CTRL_BLE_MAX_ACT = 4`, drop periodic/extended features, reduce msys pools only with soak testing (a forum report says reducing blocks until the application stopped working).
2. Place the NimBLE host in PSRAM (`BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL`). Check effects on latency, and on NVS flash writes (bond saves) while display DMA runs; the repository already sets `SPIRAM_FETCH_INSTRUCTIONS` and `SPIRAM_RODATA`.
3. Move reassembly buffers, queues and parser state to PSRAM or static PSRAM (they are not DMA targets).
4. Reduce LVGL draw buffers as the Wi-Fi diagnostic did (58 rows), accepting its rendering cost, which `verification/radio/wifi.md` measured only in combination with the radio and other changes.
5. Allocate BLE first at boot to claim contiguous internal memory, then size the display buffers.
6. `BT_CTRL_RUN_IN_FLASH_ONLY` for IRAM/DRAM relief only, not a heap fix.

## 5. ANCS session design on NimBLE

Data path, bounded and off the host task [INFERRED design, consistent with `docs/runtime.md`]:

```
iPhone (ANCS server) -- GATT notify --> NimBLE host task callback
   copy bytes + link generation + kind into fixed-size pool item (no parsing)
   --> bounded queue --> ANCS worker task: reassembly, parse, allowlist, policy
   --> NavigationEvent (20-byte v1 frame + phone_link generation)
   --> bounded queue --> reducer owner (mfd::Application::ingest)
```

Rules:

- The host callback copies and returns. A full queue drops the new item and increments a counter (same convention as the recording queue in `docs/runtime.md`). A dropped Data Source fragment aborts that transaction. A dropped Notification Source item marks the session "resync required".
- Subscription sequence (all steps keyed to the current connection handle and generation):
  1. Link up. Initiate security as the peripheral if the central has not. Proceed only on a successful encryption-change event. The Espressif example proceeds without checking status [SOURCE]. NimBLE ATT errors for missing security are `BLE_ATT_ERR_INSUFFICIENT_AUTHEN` (0x05) and `_ENC` (0x0f) [OFFICIAL, Apache Mynewt return-code page].
  2. Discover the ANCS service by UUID `7905F431-B5CE-4E99-A40F-4B1E122D00D0`, then its characteristics and the two CCCDs, and subscribe to Service Changed (GATT service) [OFFICIAL for UUID and the Service Changed requirement].
  3. Write the Data Source CCCD first, then the Notification Source CCCD. Apple states notifications can arrive immediately after subscribing to Notification Source, so the Data Source must already be live [OFFICIAL for the statement; ordering is my inference].
  4. Treat the ANCS session as starting at the Notification Source subscription; all UIDs are valid only within it, and cached data and identifiers must be discarded when it ends [OFFICIAL].
- Discovery caching: NimBLE keeps no persistent GATT cache that I found. Rediscover by UUID on every connection (a short procedure) and again on Service Changed. The Espressif example does neither Service Changed handling nor re-discovery [SOURCE]. Apple DTS confirms Service Changed is the availability signal and ANCS may be absent; an accessory vendor's report of never receiving it was attributed to the accessory implementation ([REPORTED](https://developer.apple.com/forums/thread/771475), Dec 2024/Jan 2025).
- Reconnection: the phone link is controlled by iOS. On disconnect, clear ANCS state and call `Application::set_phone(false)` immediately (matches "phone loss clears guidance", `docs/runtime.md`), restart advertising, and on the new link repeat the sequence. Link-up callbacks must carry the physical connection identity so stale callbacks cannot affect a later link.
- Pre-existing replay and bursts: at session start the provider reports existing notifications on a best-effort basis [OFFICIAL]. A forum report on iOS 26.5.2 (July 2026) describes a Notification Source burst when about 30 or more unread notifications exist, followed by an unanswered Control Point write and a disconnect; that thread is about GATT over BR/EDR, not LE, with no answer ([REPORTED](https://developer.apple.com/forums/thread/839692)). Another thread attributes disconnects to bursts of notifications ([REPORTED](https://developer.apple.com/forums/thread/715532), September 2022, possibly stale). Design for bursts: do not issue Control Point requests for PreExisting notifications by default, one outstanding request at a time, a request timeout that discards the partial response, and a bounded UID table.
- Two-stage fetch for privacy [INFERRED]: Notification Source gives category and UID only. First request AppIdentifier alone; fetch Title, Subtitle and Message only for allowlisted application identifiers. Do not log or persist content for other applications (repository privacy rules). The Google Maps identifier must be observed, not assumed [UNKNOWN].
- Data Source reassembly: Apple states responses larger than the MTU are fragmented and complete when every requested attribute tuple has arrived (tuples are attribute id, 16-bit length, value, in request order) [OFFICIAL]. Bound the buffer from the request: 5 header bytes plus 3 bytes per attribute plus the maximum lengths requested for Title, Subtitle, Message, plus the AppIdentifier string, which has no length parameter. Cap total size (for example a few hundred bytes, to be tuned from observation), abort and count on overflow, and cap AppIdentifier length. Request attributes with explicit 16-bit maximum lengths. Truncation strategy: request limits bounded by what the display or parser needs; never rely on unbounded provider output.
- Message staleness: Notification Source EventFlags bit values are Silent 1<<0, Important 1<<1, PreExisting 1<<2, PositiveAction 1<<3, NegativeAction 1<<4; EventIDs are Added 0, Modified 1, Removed 2 [OFFICIAL, Apple appendix]. Removed for the active UID produces an explicit unavailable/idle frame. Freshness uses a local monotonic receive time, never a phone time. Date attributes are strings in a stated pattern whose text appears to contain a typo, so do not depend on them [OFFICIAL, with the typo noted from the page].
- Parsing runs on the worker, never in the host task. The parser should be a portable, host-testable module with fixtures (pure function from bytes to a result), consistent with the existing host-first approach.

## 6. Mapping to the portable model

What exists (`firmware/include/mfd/navigation.hpp`, `application.hpp`):

- `Application::set_phone(connected, now)` increments a phone generation and calls `Navigation::connect()`. `Application::ingest(NavigationEvent{bytes[20], size, phone_link}, now)` rejects frames if the phone is not connected, the generation differs, or `Navigation::ingest` rejects them.
- `Navigation::ingest` requires, after a connect, sequence 1 first and a session id different from the immediately previous accepted session; thereafter the same session and strictly increasing sequence. `decode_navigation` accepts a state `Active` only with a known maneuver and a distance-valid flag; exit number only with a roundabout; non-active states with all fields zero. `get()` turns an `Active` snapshot older than 3000 ms into `Stale` with guidance cleared.
- The reducer already isolates sources behind a value-owned event and a generation tag, so a second source needs only an adapter that obeys those contracts.

**Options for the adapter** [INFERRED]:

| Option | Description | Impact |
|---|---|---|
| A. Synthesize v1 frames (recommended first) | The ANCS worker maps parsed attributes to `state/maneuver/distance/exit`, chooses a local `session_id` (new per ANCS session, never equal to the previous one), counts `sequence` from 1, and emits the 20-byte frame through the existing `NavigationEvent`. | No change to the domain model, the reducer, the decoder or the test vectors. Existing `rejected_navigation` and generation checks work unchanged. |
| B. Parallel ingest path | A new `AncsEvent` type with richer fields and a second snapshot member. | Touches `ApplicationSnapshot`, publication, display and the host simulator; justified only when richer fields are required. |
| C. New wire version | A "v2" frame with extra metadata. | Changes a published protocol and recording expectations; not warranted for a source that is not a wire. |

Recommendation: A, with the adapter owning ANCS session state, phone-link semantics and freshness policy. Define "phone connected" as encrypted link plus ANCS subscribed, so the footer does not say PHONE ON while guidance cannot arrive (the dashboard footer prints `s.phone_connected`, `firmware/waveshare/main/dashboard.cpp`). Because `Navigation` bumps generation only through `set_phone`, an ANCS-unpublish (Service Changed) should be treated as phone-lost for navigation.

**Model gaps and issues:**

1. **Freshness versus sparse updates (the main issue).** The 3 s rule suits a companion sending about 1 Hz. If Google Maps updates its notification only at distance thresholds or on maneuver change, with no change in between, the reducer blanks guidance 3 s after each update. Whether Google Maps updates sparsely or continuously is UNKNOWN here (another domain). Three policies:
   - No keepalive: guidance blinks off almost continuously if updates are sparse. Honest but unusable.
   - Adapter keepalive: re-emit the last frame with a new sequence number at about 1 Hz while the ANCS session is healthy and the notification not removed, up to a measured maximum age, then emit an `unavailable` frame. This preserves the reducer contract in code but weakens its stated intent: the protocol says a new sequence alone must not refresh stale provider data, and the companion must send unavailable when stale; here the adapter takes that responsibility. Risk: stale distance shown as current. For scale, at 100 km/h (27.8 m/s) the bike covers 83 m in 3 s and about 280 m in 10 s [arithmetic], so a distance displayed from a threshold-sparse update could be wrong by the full step size. This policy needs an owner decision and a measured maximum age.
   - Add "arrow valid, distance unknown/aged" to the model: needs a flag or state not expressible in v1 (an `Active` frame requires distance valid). This is a domain/protocol change and should wait for real update-cadence data.
   - Dead-reckoning distance from ECU speed would couple independent sources and depends on unverified speed availability; not recommended now.
2. **Parse confidence.** Text-derived maneuver and distance are heuristic, locale- and unit-dependent (metres, feet, miles), and the exact Google Maps text format is UNKNOWN to me. v1 has no confidence field. The existing rule (unknown maneuver means send explicit unavailable, never guess) must be preserved: parse failure produces `unavailable`, not straight.
3. **Road name, text fallback, ETA, remaining distance.** v1 explicitly defers them (`navigation-ble.md`, "Deferred fields"). If the notification text is the only useful content and cannot be parsed, a bounded text field is the missing capability; that requires option B or C and a provider-terms and privacy review before persistence.
4. **Distance semantics.** ANCS text gives rounded, localized distance strings (conversion to `distance_m` introduces rounding); no exit number unless the text names one; Roundabout exit mapping is unverified.
5. **State coverage.** Idle and arrived map from Removed or text; rerouting requires recognizable text or a modified notification. Mapping is UNKNOWN until real captures exist.
6. **Session semantics.** Synthesized session/sequence values are local and not authentication. Distinguish them in logs from companion-provided sessions.

## 7. Smallest credible proof-of-concept

Purpose: answer "can this board bond with an iPhone, maintain an ANCS session, and capture what Google Maps emits?" with the minimum surface. Make it a separate diagnostic image/config in the style of the Wi-Fi bench (own `sdkconfig` defaults, never altering the ordinary firmware), outputting to the USB serial log, using a disposable bond store.

Setup: ESP32-S3 board on USB power; Wi-Fi off; no ECU adapter present; BLE roles enabled as in section 1 but only advertising used; no reducer or `Application` integration; log-only. Run in two stages: stage 0 headless (no display) to isolate BLE; stage 1 with the existing mock dashboard running to observe memory and timing under its load. Use a test iPhone profile with only synthetic notifications for non-navigation tests; keep raw serial logs outside the repository and do not commit notification text, device addresses or identifiers.

Procedure and measurements:

| Area | Record | Acceptance (proposed, to be fixed from baseline before the run) |
|---|---|---|
| Memory | Free/largest/low-water internal and PSRAM at the points in section 4; static sizes | No allocation failure; deltas documented; compare against the recorded dashboard baseline |
| Pairing | Pairing method, time to encrypted link, `irk_present`, bond persistence across ESP reboot and iPhone lock/idle | Bond restores N of N times with IRK present (N chosen by owner) |
| ANCS | Discovery time, both CCCD writes succeeding, MTU, fragment counts, notification latency from phone event to serial log | Subscription succeeds on every attempt; Data Source reassembled without overflow |
| Content | AppIdentifier observed for Google Maps (if present), category ID, event flags, Added/Modified/Removed cadence while navigating, locked and unlocked, reroute, arrival, GPS loss | Raw observation, no pass/fail; this decides whether the project can continue |
| Lifecycle | Disconnect, reconnect, Service Changed, bond erase/re-pair, iOS Bluetooth toggle | Session state rebuilds without reboot or stuck subscription |
| Robustness | Notification burst with many unread notifications, malformed/short packet fixtures against the parser on host | No crash, bounded queue counters |
| Soak | Duration set by owner, with heap trend | No heap trend beyond fragmentation baseline |

Instrumentation: queue depth and drops, host-task and worker stack high-water marks, connection parameters, ATT errors, pairing events.

What it does not prove: concurrent central-plus-peripheral operation with the ECU link; ECU command timing under ANCS bursts; Wi-Fi coexistence; display/SD/NVS interaction beyond the mock dashboard; behavior with the real Vgate adapter; integration with `Application`, the 3 s freshness policy or the display; riding conditions, thermal, vibration, power cycling on bike power; resilience across iOS updates; or Google Maps behavior on other iPhones, app versions or settings. A follow-on dual-link stage (ECU central plus phone peripheral, both orders, with active rendering and recording, as outlined in `docs/research/phase-2-waveshare.md`) is the proof for coexistence.

## Open questions requiring physical iPhone/board testing

1. Does a Google Maps navigation session create an ANCS notification at all, with which category and AppIdentifier, with what attributes, at what cadence, and while locked? (Primary gate for the whole approach.)
2. Does the iPhone connect to and re-establish a connection with an ESP32-S3 acting as peripheral across lock, Bluetooth toggles and long idle; what advertising content and parameters does it require?
3. Is the IRK stored with ENC+ID key distribution; does re-encryption work after address rotation and reboot?
4. Internal and contiguous RAM deltas for NimBLE host plus controller on this build; whether any block over 31,744 B is requested.
5. Is concurrent central (ECU) and peripheral (phone) with advertising and scanning stable on the S3 controller in this IDF version (5.5.6; I read 5.5.1 documentation and tag only)?
6. Behavior at Service Changed and when ANCS is absent; unread-notification bursts; PreExisting handling when navigation started before the accessory connected (a PreExisting-skip rule would hide the existing navigation notification until a Modified event arrives; decide policy from observed cadence).
7. NimBLE host API thread safety for issuing Control Point writes from the worker; otherwise post to a host-task queue (verify in source before coding).
8. Whether `BT_NIMBLE_GATT_CLIENT` can be built without `ROLE_CENTRAL` on 5.5.6 (menuconfig).
9. Owner decision on freshness policy for sparse updates and on whether `unavailable` should replace stale distance.
10. `sdkconfig.defaults` states "ESP-IDF 5.2.0 Project Minimal Configuration" in a generated comment while `dependencies.lock` resolves IDF 5.5.6; confirm the pinned toolchain before comparing Kconfig behavior (documentation inconsistency, not a finding about the product).

## Sources

All accessed 2026-11-30.

Repository (worktree of `SumedhSankhe/interceptor650-mfd`, HEAD `a35d090`): `firmware/include/mfd/navigation.hpp`, `firmware/include/mfd/application.hpp`, `docs/runtime.md`, `docs/architecture.md` (not needed beyond runtime.md), `docs/protocol/navigation-ble.md`, `docs/research/phase-2-waveshare.md`, `docs/research/phase-2-ble-diagnostics.md`, `docs/research/navigation.md`, `docs/adr/README.md` (ADR-002, 011, 012), `docs/verification/display/physical-mfd.md`, `docs/verification/radio/wifi.md`, `firmware/waveshare/sdkconfig.defaults`, `sdkconfig.wifi.defaults`, `partitions.csv`, `dependencies.lock`, `main/CMakeLists.txt`, `main/panel.c`, `main/dashboard.cpp`.

Espressif (OFFICIAL / SOURCE). The ESP-IDF tag v5.5.1 resolves to commit `fcae32885b0296b32044cb99ecbdc50d98dddb83`; the project pins 5.5.6, which I did not inspect:
- https://github.com/espressif/esp-idf/tree/v5.5.1/examples/bluetooth/nimble/ble_ancs (README, `main/main.c`, `main/ble_ancs.c`, `main/Kconfig.projbuild`, `sdkconfig.defaults`)
- https://github.com/espressif/esp-idf/tree/v5.5.1/examples/bluetooth/bluedroid/ble (Bluedroid `ble_ancs` listing)
- https://github.com/espressif/esp-idf/tree/v5.5.1/examples/bluetooth/nimble/ble_gattc_gatts_coex and `ble_multi_conn` (directory listing; README of `ble_multi_conn_prph`)
- https://github.com/espressif/esp-idf/blob/v5.5.1/components/bt/host/nimble/Kconfig.in
- https://github.com/espressif/esp-idf/blob/v5.5.1/components/bt/controller/esp32c3/Kconfig.in (and `esp32s3/Kconfig.in`, which includes it)
- https://github.com/espressif/esp-nimble/blob/master/nimble/host/store/config/src/ble_store_config.c (default branch, commit not obtained)
- https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/api-guides/ble/ble-multiconnection-guide.html and the stable URL (renders v6.1.1)
- https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/api-guides/ble/ble-feature-support-status.html
- https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/api-guides/ble/overview.html
- https://docs.espressif.com/projects/esp-idf/en/v5.5.1/esp32s3/api-guides/coexist.html
- https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/api-guides/performance/ram-usage.html (surfaced via search; general RAM model)
- https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/api-reference/kconfig-reference.html (fetched; Bluetooth section beyond the truncation was not read)
- https://github.com/espressif/esp32c3-bt-lib (controller binary; referenced, not read)

Apple and Apache (OFFICIAL / REPORTED):
- https://developer.apple.com/library/archive/documentation/CoreBluetooth/Reference/AppleNotificationCenterServiceSpecification/Specification/Specification.html and `.../Appendix/Appendix.html`
- https://developer.apple.com/forums/thread/759435 (DTS, July 2024), https://developer.apple.com/forums/thread/771475 (Dec 2024/Jan 2025), https://developer.apple.com/forums/thread/715532 (Sept 2022), https://developer.apple.com/forums/thread/839692 (July 2026, BR/EDR)
- https://mynewt.apache.org/latest/network/ble_hs/ble_hs_return_codes.html and https://mynewt.apache.org/latest/network/index.html

Forum leads read only through search snippets (REPORTED, unverified): https://esp32.com/viewtopic.php?p=152840, https://esp32.com/viewtopic.php?p=84289, https://esp32.com/viewtopic.php?p=141951, https://github.com/espressif/esp-idf/issues/7385, https://devzone.nordicsemi.com/f/nordic-q-a/76624/repeated-pairing-of-ancs-service-fails-to-pop-up-allow-device-to-display-your-iphone-notifications.

Not fetched (404 or not read): the v5.5.1 multi-connection guide URL (404), the Mynewt `ble_hs_cfg` page (404), the Apple Accessory Design Guidelines (not read), and any Espressif NimBLE footprint document (none found).
