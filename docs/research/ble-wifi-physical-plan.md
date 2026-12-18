# Physical concurrent BLE + Wi-Fi qualification plan (DRAFT, not executed)

Status: draft for owner review, prepared 2026-11-30 (Pacific). Documentation only. No physical test, build, serial port, USB, Bluetooth, Wi-Fi adapter or phone was used to write it. All thresholds are **proposals for owner approval**; none is approved. After approval they are frozen before the first run, as in the [concurrent BLE record](../verification/radio/ble-concurrent.md) and the [#34 plan](psram-display-buffers.md).

## Scope and non-claims

Production topology under study, all on one ESP32-S3 2.4 GHz radio:

1. BLE central and GATT client toward the OBD adapter (Vgate iCar Pro BLE 4.0, ECU-facing). Read-only diagnostics only. No ECU writes, actuator commands, adaptations or safety-system changes.
2. BLE peripheral and GATT server toward the owner's iPhone (also GATT client of phone time, #28).
3. Wi-Fi station toward the iPhone Personal Hotspot.
4. LVGL dashboard rendering continuously; RTC PCF85063A on I2C at 400 kHz.

Non-claims:
- **Virtual (emulator) results never substitute for any criterion below.** esp-emu and host tests show allocation and driver behaviour only, not RF coexistence, timing, throughput or iOS behaviour.
- Independent Wi-Fi ([record](../verification/radio/wifi.md)), independent BLE ([record](../verification/radio/ble.md)), concurrent BLE roles against Windows stand-ins ([record](../verification/radio/ble-concurrent.md)) and phone time ([record](../verification/phone/cts.md)) do not imply concurrent BLE + Wi-Fi. The combined diagnostic image (`MFD_COEX_BENCH`, [virtual record](../verification/radio/virtual-coex.md)) has run only in esp-emu and has never been flashed; gate G1 covers what it still needs.
- Nothing here is a motorcycle, vibration, thermal or ignition-power qualification (see [Remaining for motorcycle integration](#remaining-for-motorcycle-integration)).
- No reliability figure is claimed from small counts. 0 failures in 20 cycles bounds the per-cycle failure probability only below about 14 % at 95 % confidence.

## Prerequisites and gates

A run is BLOCKED, not FAIL, if a gate is unmet. Record which gate.

| Gate | Requirement | Status at drafting |
|---|---|---|
| G1 Combined image | A bench-only image with NimBLE (two links, ADR-015 rules) and Wi-Fi station in one build, defined and reviewed in a PR, built from one commit with the pinned container. Ordinary firmware unchanged. Hotspot credentials provisioned into NVS over USB for the session, never committed. The adapter-facing GATT client matched to the delivered adapter (G5). | `MFD_COEX_BENCH` defined and run virtually (PR for this study); never flashed; its OBD client speaks only the synthetic stand-in protocol |
| G2 Display buffers | The physically qualified display-buffer configuration from #34, **whichever the owner selects** (candidates: F58x1, PSRAM direct, or the 58-row internal x2 baseline). Do not assume. Record the selection, its #34 evidence and build options. Radio images currently require 58-row buffers; a 116-row radio image needs an owner decision relaxing the CMake guards. | Selected 2026-12-01: F58x1, now the combined image's default ([draw-buffer record](../verification/display/draw-buffers.md#owner-decision)); thresholds above still need approval |
| G3 ADR-015 rules | Per-connection access checks; a bond-store policy that never evicts a connected peer; pacing or `BLE_HS_ENOMEM` handling on both links; bounded per-link buffer use. | Proposed ADR, not product code |
| G4 Bond persistence | Owner decision on persistent bonds (NVS) for the phone and adapter links and on NVS write cadence. Without persistence, restart cases (T6d, T6e) are judged against "re-pairing expected". | Open owner decision |
| G5 Adapter identity | Delivered Vgate SKU, BLE variant, GATT layout, pairing model and timing documented from the delivered unit. | Unverified (#2/#15) |
| G6 Pinout | #2 pinout verification gates complete for the RE six-pin to OBD-II cable: cavity mapping measured, nothing assumed, adapter not connected to the bike before they pass. | Open |
| G7 Power | **USB power only** to the board (bench PC port or independent power bank). Never motorcycle 12 V directly. | Rule |
| G8 Owner | Owner present for every run involving the phone, hotspot or adapter. | Rule |
| G9 Tooling | Timestamped board-log capture (DTR/RTS deasserted, as in existing tools); a board-side traffic probe that is read-only toward the ECU; a phone-side observation method that records no identifiers (owner notes; screenshots reviewed before storage). | To write |

### Adapter and bike configuration (owner decision O1)

The adapter needs a power source. Options; none is assumed:

- **A. Adapter powered by the bike OBD port.** Requires G6 passed and ignition on. The only configuration with real ECU-facing traffic. Bike stationary on a stand, ignition only, no road use, owner-approved read-only request list only.
- **B. Adapter powered without the ECU (stationary bench).** Whether the Vgate can be powered and can advertise on a bench (for example from a current-limited supply on the OBD power pin) is **not assumed**. It needs a verified pinout, a current-limited supply and owner approval of the method. If feasible, the adapter accepts the board's connection and returns "no data" paths. If not feasible, use A or C.
- **C. Stand-in adapter** (Windows or a second board). Counts only for cases marked "stand-in OK", labelled STAND-IN, never counted as the Vgate.

Record per run: A, B or C; ignition state; whether any request reached the ECU.

### Privacy and evidence hygiene

- Record **iOS version only** (for example "26.6.1") in the public repository.
- Do not record device names, Bluetooth or MAC addresses, BSSIDs, phone numbers, serial numbers, IMEI, carrier account details, **SSIDs or hotspot passwords**. Use a session-specific hotspot password, never reused, never committed; provision over USB into volatile storage as in the [Wi-Fi record](../verification/radio/wifi.md). The board must not log peer addresses, passkeys or SSIDs; grep every log before it is shared (C16).
- Cellular data usage is logged as bytes only, from board counters.
- No VINs, plates or ECU identifiers in any record.

## Evidence retention

- One **unique evidence directory per run**, outside the checkout: `PRIVATE/coex/<YYYYMMDD>/<run-id>/`, run-id = `<case>-<seq>` (for example `T7-02`). Never reuse or overwrite a directory.
- Per run: raw board serial log (unmodified, host-UTC timestamped), parsed CSV, firmware commit and image SHA-256, build options, container digest, host time-sync status (`w32tm /query /status`), iOS version, configuration (A/B/C), buffer configuration (G2), hotspot settings observed (for example Maximize Compatibility on or off), RF placement notes, owner observations (typed, timestamped), commands issued, and a `manifest.txt` with the SHA-256 of every raw file.
- **Failed, aborted and invalid runs are kept** and listed in the results table with their cause. A rerun is a new run and does not replace a failure. Thresholds are not changed after a run; a missed threshold is FAIL.
- The public record receives sanitized CSV and summaries only (as `dual_export.py` does). Raw logs stay private; their hashes go in the public record.

## Pre-registered acceptance criteria (proposals)

Comparisons use a baseline measured **in the same session**: the same combined image with Wi-Fi idle and no traffic, and the #34 radio baselines (P-RA, P-R) for the selected buffer configuration.

| ID | Criterion | Proposed pass threshold |
|---|---|---|
| C1 | Three links up and maintained | Adapter link (central) and phone link (peripheral) up with distinct connection handles and opposite roles, and Wi-Fi associated with an IPv4 address from the hotspot, concurrently, for the whole of each connected phase. No unplanned disconnection of any link. |
| C2 | Establishment | All six orderings of {adapter, phone, Wi-Fi} (T1) reach C1 within 60 s of the last start, with no manual step beyond the one-time pairing. Report median and maximum time per step. |
| C3 | Hotspot discovery | Directed join of the provisioned hotspot succeeds in each state of T2 the owner declares supported: at least 9 of 10 joins within 3 attempts (each preceded by a directed scan). States where it is not visible are recorded as characterization, not omitted. |
| C4 | Cellular reachability | In T5, DNS resolution and one HTTPS GET to the neutral endpoint succeed through the hotspot in at least 9 of 10 probes (each <= 10 s), body verified by length and SHA-256, certificate validation enabled. Total cellular data for the whole plan <= 5 MB; per probe <= 4 KB. |
| C5 | BLE cadence with Wi-Fi traffic | At the representative 1 Hz and 5 Hz workloads with Wi-Fi traffic running: zero missed slots; receiver-verified rate >= 0.99 x requested; zero missing, duplicate, reordered or corrupt frames outside injected faults; p95 start lateness < half a period (the M2 rule). |
| C6 | Wi-Fi traffic | 96-byte verified exchanges at 1 Hz and 5 Hz, plus one HTTPS probe per 60 s, complete >= 99 % within 2 s; every response byte-verified. |
| C7 | Endurance | 30 min and 60 min runs (T7) hold C1, C5, C6, C8 to C12 throughout; no reset, assert, watchdog or unplanned disconnect. |
| C8 | Memory | Over each endurance run (first 5 min excluded): least-squares drift of the per-minute minimum of free internal, free DMA-capable, largest internal and largest DMA-capable block <= 512 B over 25 min. No monotonic trend across radio cycles. Lifetime low-water marks and largest blocks reported against the same-session baseline. Absolute floors, proposed: largest DMA-capable block >= 16,384 B and free internal >= 24,576 B at every sample. (The dual-role BLE record measured 31,744 B largest block and 39,828 B internal low-water without Wi-Fi; the combined image's figures come only from physical runs and the owner may tighten the floors.) |
| C9 | Allocation failures | Zero heap allocation failures, zero `BLE_HS_ENOMEM`, zero lwIP `ERR_MEM` at idle and representative load. During bounded bursts (T10): failures counted per link; a failure on one link never fails operations on another; every failure is a handled error; zero resets; counts return to zero within 5 s after the burst. |
| C10 | Dashboard continuity | Every tick yields exactly one complete 466 x 466 refresh, none skipped. Refresh median <= 10 %, p95 <= 15 %, maximum <= 20 % above the same-session radio-idle baseline (the #34 thresholds reused). Device clock advances one tick per second; displayed minute changes once per 60 s (+-1). |
| C11 | Independent failure | T8: for each single-link fault the faulted link reaches its bounded recovery or a defined retry state within 30 s of the cause ending, while the other two links keep C5/C6 with zero missed slots and no disconnection. |
| C12 | Recovery cases | T3, T4, T6, T9 each recover to C1 within the stated bound with no user action, unless declared "user action expected" (for example re-pairing after a RAM-bond restart, or the one-tap iOS Settings reconnection seen in #28). |
| C13 | CPU | Idle time per core in the busy phase no more than 5 percentage points below the combined-image radio-idle baseline, comparing total busy time (the per-core split is unreliable, per the BLE record). |
| C14 | Read-only diagnostics | With the adapter on a bike (config A): every byte sent to the adapter is logged and belongs to the owner-approved read-only list; zero writes, actuator commands or unlisted requests. Any other ECU-facing byte is an immediate FAIL and stops the run. |
| C15 | Cross-link isolation | Zero frames of the other link's kinds; zero events on the wrong handler (detector first shown to fire on an injected case); zero phone-service accesses from the adapter link; zero bond evictions of a connected peer. |
| C16 | Privacy | Zero SSIDs, addresses, passwords or passkeys in any log committed or shared (grep result recorded). |

## Test cases

Each case runs from a fresh boot unless stated. "Bound" values are proposals. iOS behaviour statements are labelled **reported** (third-party or earlier bench observation), **observed** (on the owner's iPhone with the iOS version recorded) or **to verify**. No Apple support URL was fetched for this draft, so none is cited; before approval, fetch and cite Apple's Personal Hotspot documentation or leave each claim "to verify".

### T0 Baselines (same session)

- T0a Combined image, radio idle (no links, Wi-Fi off), 5 min: refresh, heap, CPU.
- T0b Two BLE links only at 5 Hz, Wi-Fi never started, 10 min.
- T0c Wi-Fi only (joined, 1 Hz verified exchange), BLE not started, 10 min.
- T0d The #34 P-RA and P-R baselines for the selected buffer configuration.

### T1 Establishment-order permutations (C1, C2)

Six orderings of A = adapter link, P = phone link, W = Wi-Fi join: APW, AWP, PAW, PWA, WAP, WPA. Three repetitions each (18 runs), fresh boot each, retained bonds; then one set with fresh pairing.
- Record per-step time, link parameters (interval, PHY, MTU), connection handles, hotspot channel number and RSSI (dBm); no addresses.
- The stand-in bench saw the ESP32 controller refuse a second connection to one identity (HCI 0x0B). With distinct physical peers this is expected not to occur; that expectation is untested and T1 is where it is tested.
- Scan, advertise, connect and Wi-Fi scan overlapping is the highest-stress phase; log every failure.

### T2 Personal Hotspot discoverability (C3)

iOS behaviours below are **reported / to verify**; the owner records what this iPhone does.

| Step | State of the iPhone | Observe |
|---|---|---|
| 2a | Settings Personal Hotspot screen open, Allow Others to Join on | Directed scan and join success; time to find |
| 2b | Hotspot screen closed, no device joined, phone locked | Reported: the network may not be visible. Record the board scan result; assume nothing |
| 2c | Hotspot screen closed, a second owner device already joined (optional) | Reported: network stays visible while a device is joined. To verify |
| 2d | Maximize Compatibility on versus off | Reported: on keeps the hotspot on 2.4 GHz; off may allow 5 GHz, which the ESP32-S3 does not support. To verify. Record the setting, observed channel number (no BSSID) and join success |
| 2e | After one successful join, hotspot screen closed, phone unlocked | Does the board rejoin unaided? |
| 2f | After one successful join, phone locked | Join and rejoin behaviour |

Owner decision after T2: whether the rider must open the hotspot screen, enable Maximize Compatibility, or both. If the hotspot is invisible in the riding state, C3 fails for that state; the finding goes to the architecture review (ADR-015, #7) and is not hidden.

### T3 Hotspot idle shutdown with no client (C12)

Reported: iOS may switch the hotspot off after a period with no client. To verify.
1. Hotspot on, board off, no client: owner stopwatch time until the network disappears (cap 10 min).
2. Board joined, then the board leaves Wi-Fi by command: time until the hotspot shuts off.
3. Board in a retry loop: record whether its retry cadence keeps the hotspot alive (not assumed), and the retry cost on the board (CPU, heap).
4. Proposed board policy: bounded retry with backoff (for example 5 s doubling to a 60 s cap) that never blocks BLE or rendering. Pass: C5 and C10 hold through the whole outage.

### T4 Locked-screen behaviour (C1, C5, C12)

Phone locked for N = 2, 10 and 30 min (proposals), BLE phone link and hotspot both active, board traffic at 1 Hz.
- Pass: phone link stays up (observed for the CTS link at about 2 min locked in #28) or recovers within the C12 bound; Wi-Fi stays joined or rejoins within 60 s of unlock if the owner accepts that; adapter link unaffected.
- Record iOS connection-parameter update requests, ATT timeouts, Wi-Fi disassociation reason codes and DHCP lease renewals.
- Repeat with auto-lock set to Never to separate screen state from idle time. Low Power Mode and Low Data Mode on and off: characterization only (reported to affect hotspot and background BLE; to verify).

### T5 Cellular connectivity through the hotspot (C4)

- Board-initiated probe: DNS lookup, TCP connect, TLS handshake, HTTPS GET of a small neutral static resource (<= 4 KB) from an endpoint the owner selects before the run. Record status, byte count, body SHA-256 and phase timings. Do not commit the hostname if it identifies the owner.
- 10 probes 60 s apart, then 30 min at one per 60 s concurrent with the full BLE workload; in good and poor coverage if the owner can arrange both (record only "good" or "poor" and the phone's reported bars, if any).
- The board enforces a cumulative byte cap per run (total plan <= 5 MB, C4), counted from board counters in both directions. Do not read the carrier account.
- Failures must be distinguishable in the log, not a hang: joined with no IP; IP but no DNS; DNS but no TCP; TCP but TLS failure; HTTP error; cellular absent.
- TLS needs a time source: record how it was set (trusted RTC or not). Certificate validation is not disabled for the test.

### T6 Reconnection cases (C12)

Record time to restore each link and whether the other links were disturbed. Bounds are proposals.

| Case | Action | Expected / bound |
|---|---|---|
| 6a Hotspot off then on | Personal Hotspot off 30 s, then on | Wi-Fi rejoin within 60 s of the hotspot being visible (subject to T2); BLE unaffected |
| 6b Phone Bluetooth toggle | Settings Bluetooth off 30 s, on | Observed in #28 (CTS bench): no automatic reconnection within about 90 s; one tap in Settings reconnected with stored keys. Judged "user action expected" unless advertising changes this. Wi-Fi and adapter unaffected. Whether the hotspot drops (it may rely on Bluetooth) is to verify |
| 6c Phone airplane mode | On 30 s, off | Record each link |
| 6d Board software restart | Console restart | RAM bonds: re-pairing needed (as designed). Persistent bonds (G4): record automatic or one-tap reconnection. Dashboard back within the existing boot time |
| 6e Board power cycle | USB unplug 10 s | As 6d, plus RTC lost without a J2 cell (`--:--` until trusted); record the TLS time dependency |
| 6f Adapter power loss | Remove adapter power 30 s, restore | Adapter link drops; board retries with backoff and reconnects within 60 s of the adapter advertising; phone link and Wi-Fi at zero missed slots; no bond eviction of the phone peer |
| 6g Phone out of range | Phone more than 10 m away for 60 s, return | Loss detected within the supervision timeout; recovery on return |
| 6h Adapter silent but still advertising | Stand-in only | As M10 in the BLE record (7.7-8.1 s recovery observed there) |
| 6i Adapter stops advertising, returns and requests pairing | Stand-in or adapter | Board refuses unattended pairing (as in the BLE record); record the user-action path |

### T7 Sustained coexistence endurance (C5 to C10, C13)

Runs of **30 min** and **60 min** (60 min only after 30 min passes). Fixed load:
- adapter link: metric request and reply at 5 Hz plus keepalive 1 Hz on stand-ins. In configuration A only owner-approved read-only requests at the rate the adapter sustains; synthetic rates apply to stand-ins only;
- phone link: status notifications 5 Hz, navigation writes 1 Hz, distance updates 5 Hz, time read every 10 s;
- Wi-Fi: 96-byte verified exchange at 5 Hz plus one HTTPS probe per 60 s;
- dashboard: all faces and modes cycling, with the #34 partial-update workload if the selected candidate needs it, and touch polling;
- one NVS write per minute during display activity (flash-write window probe from #34).

Sample once per second: internal and DMA-capable free, lifetime minimum and largest blocks; PSRAM free; per-core CPU; stack high-water marks; lwIP and NimBLE mbuf counters; refresh duration; Wi-Fi RSSI (dBm) and retry counts; touch poll count. In the 60 min run keep the phone unlocked for the first 30 min and locked for the second 30 min. Note any phone thermal warning (owner note, no identifiers).

### T8 Independent transport failure (C11, C15)

With the T7 workload running, inject one failure at a time. The other two links must keep zero missed slots.

| Failed link | Fault | Required |
|---|---|---|
| Wi-Fi | Hotspot off; hotspot out of range; DHCP failure; hotspot on with no cellular upstream | BLE unaffected; retry bounded; no heap growth |
| Phone BLE | Disconnect; Bluetooth toggle; out of range | Adapter link and Wi-Fi unaffected; advertising resumes |
| Adapter BLE | Power loss; silent adapter; bad, delayed or truncated reply (stand-in) | Phone link and Wi-Fi unaffected; stale reply never assembled against the next request |
| Two at once | Wi-Fi + phone; Wi-Fi + adapter; phone + adapter | Third link continues; recovery in any order |

### T9 Recovery after stress and persistence (C12)

After T10 and T7: links, Wi-Fi and dashboard recover without restart. With persistent bonds (G4), repeat 6d and 6e five times and record time to a trusted state.

### T10 Bounded bursts (C9)

Paced, bounded bursts only; no burst toward an adapter connected to a bike (C14). Proposals: 100 frames of 244 B at 100 Hz on the phone link; 256 KB in at most 10 s over Wi-Fi; adapter-link bursts on a stand-in only. Observe `BLE_HS_ENOMEM`, lwIP allocation, mbuf counts and effects on the other links. The BLE record found unpaced floods starve the other link through shared NimBLE pools; this re-checks the ADR-015 pacing under Wi-Fi load. Report counts per link; FAIL rules are in C9. Include a bounded adapter-to-board notification burst on a stand-in: in esp-emu a 200-frame burst aborted the firmware with a FreeRTOS scheduler assert in 5 of 6 runs, cause not established ([virtual record](../verification/radio/virtual-coex.md#fault-injection-phase-5)). An abort or reset here is a FAIL of C9.

### T11 Heap and largest-block monitoring (C8)

Cross-cutting. Radio cycles: 10 cycles of start, connect, 30 s traffic, stop; post-shutdown free internal within 256 B of cycle 2 (BLE M7 rule), with dashboard face changes disabled or attributed. Heap integrity check (`heap_caps_check_integrity`) at start and end of each endurance run. The NimBLE (37,044 B) and Wi-Fi (about 47 kB) internal costs were measured separately; the combined cost is measured, not assumed additive.

### T12 Allocation-failure handling (C9, optional)

With a bench-only fault-injection option, force `malloc` failures (internal DMA, NimBLE mbuf, lwIP pbuf) one at a time. Pass: handled errors, no reset, no cross-link damage. BLOCKED if the option does not exist.

### T13 RF environment notes (characterization)

Per run, without identifiers: board-to-phone and board-to-adapter distance (cm); phone placement (desk, jacket pocket, bag, body between); board orientation; enclosure state (bare PCB or Tripper enclosure); nearby 2.4 GHz activity (owner notes, no SSIDs); Wi-Fi channel number; hotspot band; RSSI (dBm) at the board; BLE RSSI if available. Suggested spread: 0.3 m, 1 m, 3 m line of sight, and 1 m with the phone in a pocket and the rider body between. Results outside the nominal bench are characterization unless the owner approves limits.

## Procedure outline

1. Owner approves criteria and thresholds; commit the approval before any run. Choose O1 and G2.
2. Verify G1 to G9; record unmet gates.
3. Verify the ordinary application on the board as in the existing recovery procedure; keep the factory backup private.
4. Build the combined image from one commit; record its SHA-256.
5. Order: T0, T1, T2, T3, T4, T5, T6, T8, T10, T7 (30 then 60 min), T9, T11 to T13. Let the phone idle between runs.
6. After every session flash and verify the ordinary dashboard; record the commands.
7. Fill the table below; do not edit the criteria.

## Results table template

Allowed: PASS, FAIL, UNTESTED, BLOCKED (state the gate). A FAIL is never relabelled.

| ID | Criterion / case | Result | Run IDs | Evidence directory | Notes (cause, gate; iOS version only) |
|---|---|---|---|---|---|
| C1 | Three links maintained | UNTESTED | | | |
| C2 | Establishment orderings (T1) | UNTESTED | | | |
| C3 | Hotspot discovery (T2) | UNTESTED | | | |
| C4 | Cellular reachability (T5) | UNTESTED | | | |
| C5 | BLE cadence with Wi-Fi traffic | UNTESTED | | | |
| C6 | Wi-Fi traffic | UNTESTED | | | |
| C7 | 30 min and 60 min endurance | UNTESTED | | | |
| C8 | Memory and largest blocks | UNTESTED | | | |
| C9 | Allocation failures, ENOMEM | UNTESTED | | | |
| C10 | Dashboard continuity | UNTESTED | | | |
| C11 | Independent transport failure | UNTESTED | | | |
| C12 | Recovery cases (T3, T4, T6, T9) | UNTESTED | | | |
| C13 | CPU | UNTESTED | | | |
| C14 | Read-only diagnostics | UNTESTED | | | |
| C15 | Cross-link isolation | UNTESTED | | | |
| C16 | Privacy | UNTESTED | | | |

Run log (every run, including aborted and failed):

| Run ID | Date | Case | Image commit and SHA-256 prefix | Config (A/B/C, buffers) | Result | Evidence directory | Cause if not PASS |
|---|---|---|---|---|---|---|---|

## Physical session 1: approved subset

Status: drafted and approved by the owner 2026-12-01 (Pacific), before the first run (see the decisions below). Board on USB power only (G7); no ECU, no adapter on the bike; adapter side is a stand-in only (O1 = C), labelled STAND-IN and never counted as the Vgate. Display buffers: F58x1 (G2, owner decision 2026-12-01). Image: `MFD_COEX_BENCH` in the production layout (`sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.coex.defaults`, no virtual overlay), identified per run by the ELF SHA-256 logged at boot. Frozen image (2026-12-01; flashed for session 1, results in the [physical record](../verification/radio/coex-physical.md)): this branch with the decision 3 adapter-UUID match and the decision 5 fixes, `espressif/idf:v5.5.6` (`bf72fe7a15c2`), Waveshare checkout `39154b69`, options `-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_COEX_BENCH=ON` (resolved `MFD_SINGLE_DRAW_BUFFER=1`); resolved sdkconfig checked for `CONFIG_BT_ENABLED=y`, `CONFIG_BT_NIMBLE_MAX_CONNECTIONS=2`, `CONFIG_ESP_WIFI_ENABLED=y`, `CONFIG_ESP_COEX_SW_COEXIST_ENABLE=y`, extended advertising, SoftAP and Wi-Fi NVS off; app 1,867,616 B, app SHA-256 `31636c04…c4ccf8d2`, **ELF SHA-256 `4002003b0951ed1e35af9bebc33b4c09d7584bd382d93609848c115e3598260e`** (the boot log must show this). Four earlier candidate builds (ELF `065ecd81…`, `74f265a4…`, `dec14888…` and one without the final guard) are superseded and were never flashed. Any further source change voids the freeze. Raw evidence stays private, one directory per run (`PRIVATE/coex/<YYYYMMDD>/<run-id>/`).

Stages run in order; a FAIL stops the session for an owner report.

| Stage | What | Criteria used today | Proposed thresholds (owner to approve or change) |
|---|---|---|---|
| S1 Memory at boot | One fresh boot each: NVS `mode` 0 (radio-free baseline), 6 (BLE only), 1 (Wi-Fi only), 7 (all). No peers and no hotspot; Wi-Fi modes measure initialisation and scanning, not association | C8 floors, C9 (boot and idle) | Free internal >= 24,576 B and largest DMA-capable block >= 16,384 B at every `COEX mem` sample in the first 120 s; zero `COEX alloc_fail`; zero resets. Reported, not judged: BLE cost with controller (mode 6 minus mode 0) against the virtual host-only 6,532 B and the ~30 kB inference; mode 7 low-water and largest block against virtual F (68,408 B / 36,864 B) |
| S2 Burst | Adapter stand-in sends a bounded 200-frame notification burst; at least 5 repetitions, fresh boot each | C9 (burst rule) | Zero aborts, asserts or resets in every repetition; any abort is FAIL with the full backtrace kept |
| S3 Endurance | 30 min, mode 7, adapter and phone stand-ins on separate hosts or devices, hotspot plus TCP 7777 echo, dashboard running | C1 (stand-in), C5 and C6 (adapted, below), C7 (30 min only), C8, C9, C10 (continuity only), C15 | C1 as written; C5: zero missing, duplicate, reordered or corrupt `B`/`S`/`N` frames, `m_timeout` + `m_bad` = 0, board-to-peer counts reconciled within 2 at run edges; C6: >= 99 % of 48-byte echoes verified, zero corrupt (the image's timeout is 3 s, not C6's 2 s); C8 drift <= 512 B over 25 min (first 5 min excluded) plus the S1 floors; C9 zero `alloc_fail`, zero `BLE_HS_ENOMEM`, zero resets; C10: one `bench:` tick per second with none skipped (refresh-time thresholds not judged today) |
| S4 Faults | `f_wcyc` Wi-Fi cycling, `f_rst` restart, adapter stand-in disappearance and return, wrong Wi-Fi password, `f_exh` phone-link flood | C11, C12 (subset), C9 (burst rule) | Faulted link back to ready within 30 s of the cause ending; other links keep zero frame errors; zero aborts. Flood: `BLE_HS_ENOMEM` on the adapter link is **expected** (reproduces #32) and recorded with the flood size at onset; owner to decide before the run whether that is judged FAIL of C9's cross-link rule (as written) or recorded as a known pre-existing FAIL |
| S5 iPhone | Only if S1-S4 pass and the owner continues: T2 (Maximize Compatibility), T4, T6, one bounded T5 probe | per the test cases above | per the criteria above; iOS version only |

UNTESTED today: C2, C3 and C4 (unless S5 runs), C13, C14 (no adapter on a bike), C16 (deferred by the owner).

Decisions needed before the first run:

1. Approve or change the stages, criteria and thresholds above.
2. Owner presence: whether the owner reachable in the remote session counts as present (G8) for runs that need no hands on the hardware (S1, and S2 if the adapter stand-in runs on this PC).
3. Adapter stand-in: this image matches the adapter only by the advertised name `VOBD-SIM`, which a Windows GATT server cannot set. Options: (a) a bench-only firmware change to also accept the adapter service UUID (as the dual image does), reviewed and frozen before any run; (b) a second ESP32 as the stand-in; (c) a Linux host with Bumble and a USB Bluetooth adapter. The phone stand-in must be on a different host or device from the adapter stand-in (#32).
4. NVS: writing the session image replaces the whole `nvs` partition (0x9000, 0x6000), including other namespaces (CTS bonds, `drawbufq`). Proposed: read the partition back to a private file first and write it back at the end, with the ordinary dashboard restore.
5. Known residuals (`ph_advertise` state race, `exh_active` on failed task creation): fix both before freezing the image, rather than only if hit mid-session.
6. Privacy and log redaction (C16): deferred by the owner on 2026-12-01 until the owner raises it; not a gate for this session.

Owner answers so far:

- Decision 2 (2026-12-01): the owner reachable in the remote session is present for approvals and for runs that need no physical handling. Remote presence is not availability to handle the board, cables, peers or phone; any step that needs physical handling (re-cabling, a manual BOOT/RESET, a second device, the iPhone) waits until the owner is at the bench.
- Decision 6 (2026-12-01): security and privacy handling is out of scope for now and will be taken up when the owner asks; C16 is not judged in this session.
- Decision 3 (2026-12-01): there is no second ESP32; the bench has one board. The owner chose option (a): the image also accepts the adapter service UUID, and this PC runs the adapter stand-in (`tools/ble/coex_adapter.py`). The phone side must then be a different device, the iPhone with a generic BLE app; such an app does not write the board's framed `N` messages, so phone-to-board traffic is not judged unless another host is used.
- Decision 4 (2026-12-01): all backups are mandatory and approved. Before the first write, read back and keep privately the `nvs` partition (0x9000, 0x6000) and the application region; restore both at the end and flash-verify the ordinary dashboard.

- Decision 5 (2026-12-01): the owner approved fixing the known residuals before the freeze. Fixed: `ph_advertise` sets the phone state before `ble_gap_adv_start` and resets it on failure only if unchanged; `exh_active` is cleared when the flood task cannot be created; and, from the independent review, a failed connect event no longer demotes a connected phone link. Reviewed independently; not yet exercised on hardware.

- Decision 1 (2026-12-01): the owner approved the stages, criteria and thresholds above as proposed, before any run. They are frozen; a missed threshold is FAIL.

Owner approval: **complete for decisions 1-6** (2026-12-01, before the first run).

Session 2 (2026-12-01 Pacific, 2026-12-02 UTC; owner at the bench):

- Decision 7 (2026-12-01, before Stage 4): the flood case is judged as the owner chose before any Stage 4 run. `BLE_HS_ENOMEM` on the adapter link during the `f_exh` flood is recorded as the **known pre-existing FAIL** of C9's cross-link rule (#32), with the flood size at onset, and does not stop the session. Any abort, assert, reset, or link that does not recover within 30 s of the flood ending is still a FAIL.
- Decision 8 (2026-12-01, after S3-01): S3-01 missed the C8 drift threshold as written (least-squares drift of the per-minute minimum of free internal and free DMA-capable memory −1,057 B over 25 min against <= 512 B; largest blocks 0 B). Every other Stage 3 threshold was met except C5's edge reconciliation, which was not shown (clock alignment too coarse); both were reported to the owner before this decision. (Wording corrected after the second review; it first read "every other threshold was met".) The owner judged the drift a measurement artifact of the per-minute-minimum method: the per-minute minimum dips by about 11 kB in some minutes (inferred: a short allocation that some samples catch), while per-minute maxima and largest blocks are flat. The owner then classified Stage 3 as **PASS by owner decision**, and authorised Stage 4. The C8 drift method itself is not amended; the record keeps the miss as written.
- Stage 4 runs, fixed before the first one (fresh boot and NVS image per run, mode 7, session hotspot and echo, adapter stand-in at 5 Hz, phone subscribed from nRF Connect before the first fault): S4-01 `f_wcyc=120` (5 s Wi-Fi hold every 120 s), 600 s; S4-02 `f_rst=180` (one restart), 420 s, phone reconnection after the restart is user action expected (RAM bonds, nRF Connect does not reconnect on its own); S4-03 wrong Wi-Fi password, 180 s, judged on the other two links and handled retries, recovery shown by S4-04; S4-04 correct password, adapter stand-in stopped at about 150 s and restarted 60 s later, 420 s; S4-05 `f_exh=150` (floods at 150, 300 and 450 s), 540 s. "Back to ready within 30 s" is measured from the end of the cause (hold end, restart, stand-in return, flood end) to the link's `ready`/`ip`+`tcp_connected` line.
- Decision 9 (2026-12-01, after S4-02): in S4-02's first boot the adapter link stayed in `connecting` from 1.8 s until the planned restart at 181 s, with no connect-complete event and no retry; a FAIL of C1/C12 outside the injected faults. The owner chose to record it, fix it and retry. The fix (a stuck-connect watchdog in `coex_bench.c`: cancel once after 8 s in `connecting`, release to the retry path if no event follows) voids the session 1 freeze. A new image is built, reviewed and frozen, and Stage 4 is rerun in full (S4-01 to S4-05, same schedule and thresholds) on it. S4-01 and S4-02 on the old image stay in the record as run. Stages 1-3 are not rerun; they stand on the old image, which differs only by the watchdog.
- Session 2 frozen image (2026-12-02 UTC, before the Stage 4 rerun): source commit `07d06bc` (watchdog reviewed independently twice; the review's residual release-branch race fixed before the freeze), same container, Waveshare checkout, options and resolved sdkconfig checks as session 1; app 1,868,640 B, app SHA-256 `83feaed1…8cb146b63`, **ELF SHA-256 `5aac9362b0979fdd8ee24d306d7c762662fe1ad01ecf4fbb0b29538e5d17dd22`**. Two earlier candidates of this fix (ELF `0ef4aae2…` and one from before the review) were never flashed.

## Remaining for motorcycle integration

Not covered here; plan separately after this plan passes:
- Vibration and shock on the board, antenna, USB and ribbon connections; effect on link stability and touch.
- Temperature: cold start, sun load, enclosure heat; the ESP32-S3, and a phone in a pocket or mount in sun that may throttle the hotspot.
- Ignition power: switched protected 5 V (#5), key-off loss and cold boot, brownout behaviour, charger noise on radio and RTC, adapter power on the bike over key cycles, crank-time dips.
- RF in the real enclosure (metal tank, enclosure, rider body, helmet), and placement of phone, board and adapter on the actual bike.
- Moving-vehicle phone sleep behaviour over hours; cellular handover and hotspot behaviour over a ride.
- Real ECU protocol, PID support and timing (#2, #15); the adapter's behaviour under repeated reconnects.
- Sealing, water ingress and endurance beyond 60 min.

## Statement on virtual results

Virtual (emulator, esp-emu, host and simulator) results never substitute for any criterion, case or gate in this plan. They may be used only to find defects before a physical session and are recorded separately. A criterion is PASS only with raw physical evidence from the real board, the real phone (iOS version recorded) and, for adapter-facing criteria, the real Vgate adapter (otherwise marked STAND-IN and not counted).
