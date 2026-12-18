# Concurrent Bluetooth LE qualification

Status: test plan pre-registered on 2026-11-30 (Pacific) before any qualification run; feasibility probes and qualification runs completed the same day. Both links held at 1 Hz and 5 Hz representative load for 30 minutes with the dashboard and clock unaffected. M4, M8, M9 and M11 PASS; M1, M2, M3, M5, M6, M7 and M10 FAIL as pre-registered, for the reasons in [acceptance results](#acceptance-results). Bench-only; Windows stand-ins, not the real adapter or phone.

## Pre-registered acceptance thresholds

These thresholds were committed before the qualification runs. They follow an independent test design. They are not changed after testing; a missed threshold is recorded as FAIL.

| ID | Criterion | Pass threshold |
|---|---|---|
| M1 | Two simultaneous connections established and maintained | Board reports two links with distinct connection handles and opposite roles (one central, one peripheral) for the whole of each connected phase. No unplanned disconnection. |
| M2 | Representative 1 Hz and 5 Hz workloads keep their cadence, on both links at once | Zero missed slots. Achieved and receiver-verified rate ≥ 0.99 × requested. Zero missing, duplicate or reordered frames. p95 start lateness < half a period. |
| M3 | 10 Hz characterized | All cadence, latency and delivery fields reported, solo and concurrent. Judged by the M2 rule and recorded PASS or FAIL; never relabelled. |
| M4 | Zero unexplained payload corruption | Zero corrupt frames or replies outside deliberate fault injection. |
| M5 | Zero cross-connection state contamination | Zero frames of the other link's kinds, zero events on the wrong link handler, zero accesses to the phone service from the adapter link (outside deliberate injection). Each detector must first be shown to fire on an injected case. |
| M6 | Zero unexpected resets, watchdog events or allocation failures | Zero outside commanded restarts. |
| M7 | No unbounded memory degradation | Over the ≥ 30 min endurance (first 5 min excluded): least-squares drift of the per-minute minimum of free internal, free DMA-capable and largest internal and DMA blocks ≤ 512 B over 25 min. Matched-position deltas: median 0. Radio on/off cycles: post-shutdown free internal within 256 B of the second cycle with no monotonic trend. |
| M8 | Dashboard rendering continues | Every tick produces exactly one complete 466 × 466 refresh; none skipped. Refresh duration reported against the radio-free baseline. |
| M9 | Clock advances correctly while radios operate | Device clock strictly advancing one tick per second; the displayed rider clock matches host UTC in the configured zone to within one minute and changes minute exactly once per 60 ticks (±1). |
| M10 | Either connection recovers independently | For each fault on one link, that link recovers within its bounded policy and the other link keeps its 1 Hz workload with zero missed slots and stays connected. |
| M11 | Internal and DMA-capable headroom quantified | Free, lifetime minimum and largest block of internal and DMA-capable heap reported per configuration. |

Reconnection counts are small: 0 failures in 20 cycles bounds the per-cycle failure probability only below about 14 % at 95 % confidence. No reliability figure is claimed.

Cadence definitions. Requested rate is 1/T. Achieved rate is (N − 1)/(last start − first start) on the sender's clock. Receiver-verified rate counts only byte-verified, in-sequence frames on the receiver's clock. Lateness is start minus scheduled slot. Jitter is the distribution of |gap − T| of receiver arrival gaps on one clock; clocks of the board and the PC are never subtracted.

## Bench

One USB-powered Waveshare ESP32-S3-Touch-AMOLED-1.43 runs the deterministic endurance dashboard with the 58-row draw buffers, Wi-Fi never initialized. One NimBLE host in the dual image (`MFD_BLE_BENCH=dual`) carries two links:

- **Adapter link.** The board is GAP central and GATT client toward a Windows GATT server standing in for the OBD adapter.
- **Phone link.** The board is GAP peripheral and GATT server toward a Windows GATT client standing in for the phone. Over the same link the board is also a GATT client of a Windows time service shaped like the Current Time characteristic (#28).

One Windows 11 PC with one Intel radio provides both peers. Payloads are synthetic. Nothing here verifies the Vgate adapter, an ECU, an iPhone or Google Maps.

## Feasibility probes (2026-11-30)

| Probe | Board configuration | Result |
|---|---|---|
| 1 | One static random address for both roles | Adapter link up; Windows then treated the board's advertiser as the already-paired device (`ALREADY_PAIRED`, same Windows device) and its GATT client tried the phone service over the adapter link, which the board refused. No second link. |
| 2, 4 | Advertiser on its own address (extended-advertising instance, legacy PDUs); board distributes its identity key | Second link connected (2M PHY) while the adapter link stayed up, but Windows failed the pairing with "unspecified reason" (twice, 5.6–6.2 s). |
| 3 | As 2, board identity key not distributed | Adapter-first order: both links authenticated, distinct handles, opposite roles. Phone-first order: the ESP32 controller refused the adapter connection with HCI 0x0B, Connection Already Exists (replicated in probe 4). |
| 5 | As 3, peer identity key not requested either | Both orders: two authenticated links, distinct handles, opposite roles. |

Interpretation. Probe 1 and probes 2/4 are limits of using one PC as both peers. Windows keys a device by the board's address and rejects a second identity that presents the same IRK. The HCI 0x0B refusal comes from the ESP32 controller. After bonding it resolves Windows' advertising private address to the same identity as Windows' phone-link address, and it will not create a second connection to one device, as the Core specification requires. A real adapter and phone are different devices, so none of these occurs with distinct peers; that is an expectation, not tested here. The qualification therefore uses the probe 5 configuration. It is bench-only and does not change ordinary firmware.

## Diagnostic image and harness

| Item | Selection | Reason |
|---|---|---|
| Image | `MFD_BLE_BENCH=dual` with `sdkconfig.ble-dual.defaults` on top of the PR #26 BLE defaults | One host, both GAP roles, both GATT roles |
| Connections and activities | `MAX_CONNECTIONS=2`, controller `BLE_MAX_ACT=4` | Two links plus one advertiser and one scanner or initiator |
| Advertiser address | Extended-advertising instance 0 sending legacy PDUs from its own static random address | Probe 1 |
| Identity keys | Not distributed by the board (`iddist 0`) and not requested from the peer (`theirdist 0`), set by the harness after every radio start | Probes 2–5. Bench-only; the firmware defaults stay as in PR #26 |
| Bonds | RAM only, at most four. On a full store, only a bond whose peer is not connected is evicted | See [findings](#findings) |
| Draw buffers | 58 rows | PR #26: BLE images cannot use the 116-row buffers |
| CPU use | FreeRTOS run-time statistics; per-core busy share from the idle tasks' run time, sampled each second | Diagnostic image only |
| Wi-Fi | Never initialized | Excluded from this qualification |

The board runs three link workers: one for the adapter link, one for the phone link's GATT server traffic, and one for the phone link's GATT client (time reads). It also runs a console task and a resource monitor. Each link has its own connection handle, event group, receive trackers and GATT-procedure state. Every console command carries an id that its reply repeats, so the host runs commands on both links at once. The monitor logs, once per second:

- internal and DMA-capable heap: free, lifetime minimum and largest block;
- PSRAM;
- per-core CPU use;
- stack high-water marks of the LVGL, NimBLE host, controller, worker, console, monitor and timer tasks;
- touch-controller polling count and the longest poll.

Frame kinds are disjoint per link:

| Direction | Adapter link | Phone link |
|---|---|---|
| Into the board | B telemetry, K keepalive, c echo reply, S stress | N navigation instruction, D distance update, M state transition, P keepalive, C echo request, T stress, W acknowledged write |
| Out of the board | C echo, W, U uplink, metric and text requests | c echo reply, V status, Y stress |

A received frame of the other link's kinds counts as `foreign`. A GAP or GATT event delivered to the other link's handler counts as `wrong_conn`. An attempt from the adapter link to use the phone service is refused and counted as `wrong_link_access`.

The adapter stand-in answers bench-defined metric requests (`M<seq><id>`) for battery voltage, oil temperature, intake air temperature and RPM (a candidate metric only), plus "unsupported" and "unavailable" replies. Replies are chunked over notifications and can be fragmented, delayed, truncated or damaged on command. These encodings are synthetic and are not OBD-II PIDs or ELM327 commands.

The phone stand-in writes navigation instructions, distance updates, state transitions and keepalives. Over the phone link the board reads a Windows time service with the Current Time characteristic layout, only after authentication, as in #28. It is a session-specific service, not the Bluetooth SIG CTS, and serves the PC's UTC clock.

`tools/ble/dual.py` drives each section from a fresh boot. `dual_summary.py` computes the cadence, delivery, resource and dashboard statistics, and `dual_export.py` writes the sanitized CSV evidence.

The qualification image (`dual-q`, built from b4f5668; the firmware tree is identical to the pre-rebase commit it was built from) ran configurations B–G, the workloads, the endurance and stress phases, the reconnection cycles and the faults. The review fixes below were then built into a second image (`dual-r`, firmware source as committed in 2ce3406), which reran stress, the reconnection cycles, the faults, the radio cycles and the restart. Both images share the same radio, link and memory configuration. Results name the image they come from.

| Change in `dual-r` | Reason |
|---|---|
| A late adapter reply whose sequence differs from the outstanding request is logged `stale_reply=1` and discarded | In `dual-q` a reply arriving after its request timed out was assembled against the next request and counted as corrupt |
| The phone link's GATT client commands (discovery, time reads) run only in the time worker | Removes a path where the phone server worker could also run them |
| Radio shutdown waits, bounded at 500 ms, until the host task has exited | No stale task handle can be inspected after shutdown |
| Batch summaries carry the host status of the last failed operation (`last_status`) | Stress failures were otherwise unattributed |
| `tasks` command: per-task run time, core affinity and stack high-water mark | CPU attribution |

## Findings

1. **Two simultaneous links work on this hardware.** One NimBLE host held the board as central and GATT client toward the adapter stand-in and as peripheral and GATT server (and GATT client for time) toward the phone stand-in. Every configuration and section established both links with distinct connection handles and opposite roles. The ESP32-S3 imposed no connection-count, role or scheduling limit at representative load.
2. **Representative load runs cleanly for 30 minutes.** At 5 Hz on both links for 1,831 s, every board-timed stream kept its cadence and every frame was byte-verified in sequence at the receiver. The dashboard refreshed 1,832 times in that phase with none skipped, and the clock held. Free internal heap drifted 316 B over 25 minutes; the largest internal block did not move.
3. **The two links share one buffer pool, and an unpaced flood on either link starves the other.** During notification and write floods, operations on both links failed with `BLE_HS_ENOMEM` (status 6), including immediate failures of acknowledged requests on the other link. This is a board-side resource coupling. It is consistent with NimBLE's shared mbuf pools (MSYS_1 12 × 256 B and MSYS_2 24 × 320 B in the built configuration), which serve both connections; which pool ran out first was not isolated. A product needs pacing, flow control or a reserved pool per link.
4. **NimBLE's default bond-store overflow policy drops the other link.** `ble_store_util_status_rr` evicts the oldest bond with `ble_gap_unpair`, which terminates that peer's connection. A new bond on one link disconnected the other in development. The diagnostic replaces the policy: evict only a bond whose peer is not connected, otherwise refuse the new bond. Product firmware needs the same.
5. **One GATT database serves both links.** The Windows peer read the phone service over the adapter link 65 times in the first-pass runs, always just after the adapter link paired. The board refused every attempt because its access callbacks check the connection. Per-connection access control is necessary because NimBLE exposes every registered service on every connection.
6. **Acknowledged 10 Hz exchanges do not fit the connection intervals used.** An adapter request and its reply took a median 119.5 ms at a 30 ms interval, solo or concurrent, so 10 Hz achieved 8.2 Hz either way. Concurrency did not change it. Board notifications at 10 Hz kept cadence on both links.
7. **Several failures are limits of the single-PC bench, not of the board.** Windows keys peers by address, rotates its own private address, and appears to serialize GATT requests across the two stand-ins. The bench therefore uses a separate advertising address and no identity-key exchange, and some recoveries needed a fresh pairing from the PC. These are recorded per test and not counted as autonomous recovery.

## Acceptance results

Each criterion is judged as pre-registered. Where a criterion passes in some conditions and fails in others, it is FAIL, and the table says where it passed.

| ID | Result | Evidence |
|---|---|---|
| M1 Two links maintained | **FAIL** | Two links with distinct handles and opposite roles in every section and configuration. No unplanned disconnection at idle or representative load: B–F, workloads, the 30 min endurance and 80 reconnection cycles. Unplanned disconnections: the adapter link after stress in 3 of 4 stress blocks (both links in `dual-r`); the adapter link when a phone-link time read was held for 5 s (both runs, likely Windows serialization) |
| M2 1 Hz and 5 Hz cadence and delivery | **FAIL** | Outside two fault cases, every board-timed stream at 1 and 5 Hz passed, including 9,150 of 9,150 per stream over 30 min, and every receiver was at or above 0.99 × the requested rate. Every PC frame was delivered and verified. Failures: PC-timed writes started at least one period late in 16 of 9,150 endurance slots and 13 of 150 slots in a `dual-r` 5 Hz window. The 1 Hz adapter stream failed in both runs during the phone-link flood (6 of 10) and the held time read (6 of 7); see M10 |
| M3 10 Hz characterized | **FAIL** (characterized) | Board notifications 9.994–9.997 Hz with 0 missed, solo and concurrent. Adapter request and reply 8.21 Hz solo and 8.18 Hz concurrent (round trip 120 ms at a 30 ms interval). PC acknowledged writes 7.97–8.01 Hz |
| M4 No unexplained corruption | **PASS** | No corrupt frame or reply outside fault injection in any capture, including stress. Inside the deliberate delay-and-truncation fault, replies mismatched by an injected late or truncated reply were detected and rejected: two in `dual-q`, one in `dual-r`, which discards the plain stale case. This exclusion follows the pre-registered wording (deliberate fault injection) and was applied after the runs. It is broader than the summary script's rule, which excludes only the malformed-frame segments and therefore flags these |
| M5 No cross-connection contamination | **FAIL** (as worded); part UNTESTED | No frame of the other link's kinds outside injection; the `foreign` detector fired on every injected case. The phone service was read over the adapter link 115 times (65 `dual-q`, 50 `dual-r`), always by the Windows peer just after pairing; every read was refused and none granted. The wrong-handler detector was never shown firing on an injection (UNTESTED); it fired once in `dual-r` on a disconnect during an adapter connection attempt, analysed under [reconnection cycles](#reconnection-cycles) |
| M6 No resets, watchdog or allocation failures | **FAIL** (as worded) | No reset, watchdog event or heap allocation failure in 13 captures; one commanded restart. NimBLE buffer allocations failed (`BLE_HS_ENOMEM`) during every stress block and the phone-link flood fault; none at idle or representative load |
| M7 No unbounded memory degradation | **FAIL** (radio cycles as worded); endurance PASS | Endurance drift +316 B over 25 min, largest block 0 B, matched median 0. Radio cycles: deviation from cycle 2 of 11,196 B and 23,424 B. All but one step coincide with dashboard face or mode changes (attribution not proven); per-cycle return within −360 to +444 B and no trend |
| M8 Rendering continues | **PASS** | Every tick produced one complete refresh in every capture (4,701 in the first pass), including during stress, faults and a 15 s radio stop. Median refresh equal to the radio-free image (50 / 50 / 74 ms, telemetry mode) |
| M9 Clock correct | **PASS** | Device time one tick per second; displayed hour and minute differ from host UTC in US Pacific time by at most one minute (compared at minute resolution); minute changes 59.97–60.04 s apart. Unknown-time display not exercised |
| M10 Independent recovery | **FAIL** | 40 of 40 reconnection cycles (`dual-r`) with the other link at 0 missed slots. A silent adapter stand-in that kept advertising was recovered autonomously in 7.7–8.1 s. Failures: the other link's requests failed during a phone-link flood (`BLE_HS_ENOMEM`, board-side); the adapter link was dropped when a phone time read was held (likely Windows-side coupling, not isolated); autonomous recovery failed when the stand-in stopped advertising and, on return, requested pairing, which the board refuses without the user |
| M11 Headroom quantified | **PASS** | [Results by configuration](#results-by-configuration) and [memory](#memory-and-comparison-with-single-role-ble) |

## Connection establishment

Each section started from a fresh boot. Every section's set-up connected the adapter link first and then the phone link; both orders were shown in probe 5 and the phone-first order again after the software restart (below). The link check after setup passed every time with a 60 ms interval on both links, 1M PHY on the adapter link, 2M PHY on the phone link and an ATT MTU of 247. The adapter link later ran at a 30 ms interval after its parameter update.

| Step (host clock, includes pairing) | Count | Median | Maximum |
|---|---:|---:|---:|
| Adapter link with a fresh pairing | 50 | 4.61 s | 6.51 s |
| Adapter link with a retained bond | 27 | 2.08 s | 3.39 s |
| Phone link with a fresh pairing | 15 | 9.96 s | 11.10 s |
| Phone link with a retained bond | 60 | 3.84 s | 8.16 s |

Counts are every link set-up in the 13 qualification captures of both images.

A development image (`dual-6`, before the bond-store policy) completed 19 of 20 fresh pairings with the other link connected: 10 on the adapter link (6.7–7.0 s each) and 10 on the phone link (14.8–16.9 s). In the failure, Windows dropped the link 1 ms after it connected, about 2 s after its previous bond had been removed.

## Results by configuration

Board heap values are the minimum of the one-second samples in each phase; "min" is the allocator's lifetime low-water mark. CPU is the busy share of each core from the idle tasks' run time (see [CPU](#cpu-use) for why the split between cores is not reliable). Refresh is milliseconds per complete 466 × 466 refresh for each face, pooled over the telemetry, navigation and hybrid modes.

| Config | Phase | Free internal | Low-water internal | Largest internal | Free DMA-capable | Low-water DMA | Largest DMA | CPU core 0 / core 1, median % | Refresh median / max ms: Cool, Warm, Instrument |
|---|---|---:|---:|---:|---:|---:|---:|---|---|
| A | radio-free image, 5 min | 182,163 | 130,632 | 100,352 | not sampled | not sampled | not sampled | not sampled | 49/58, 48/56, 73/78 |
| B | radio off | 103,463 | 62,428 | 31,744 | 96,643 | 54,640 | 31,744 | 2.1 / 7.1 | 49/52, 48/50, 72/74 |
| B | radio start-up | 65,979 | 39,828 | 31,744 | 57,535 | 32,040 | 31,744 | 5.1 / 12.0 | —, —, 70/72 |
| B | central only, connected, idle | 66,063 | 39,828 | 31,744 | 57,635 | 32,040 | 31,744 | 2.3 / 7.1 | 44/56, 44/56, 68/78 |
| B | central only, 5 Hz | 65,935 | 39,828 | 31,744 | 57,491 | 32,040 | 31,744 | 2.8 / 7.5 | 48/54, 48/54, 74/80 |
| C | peripheral only, connected, idle | 66,643 | 39,828 | 31,744 | 58,855 | 32,040 | 31,744 | 2.3 / 7.1 | 44/56, 44/56, 68/78 |
| C | peripheral only, 5 Hz | 65,863 | 39,828 | 31,744 | 57,967 | 32,040 | 31,744 | 3.0 / 7.25 | 48/54, 48/54, 72/78 |
| D | both roles, scanning and advertising, no links | 65,571 | 39,828 | 31,744 | 57,131 | 32,040 | 31,744 | 2.3 / 7.4 | 46/56, 48/56, 71/78 |
| E | both links, idle | 65,887 | 39,828 | 31,744 | 57,443 | 32,040 | 31,744 | 2.5 / 7.5 | 48/56, 48/56, 72/80 |
| F | both links, idle | 65,887 | 39,828 | 31,744 | 57,459 | 32,040 | 31,744 | 2.5 / 7.4 | 48/56, 48/56, 72/80 |
| F | both links, 5 Hz | 65,807 | 39,828 | 31,744 | 57,427 | 32,040 | 31,744 | 3.5 / 7.5 | 48/56, 48/56, 74/78 |
| G | both links, idle | 65,887 | 39,828 | 31,744 | 57,443 | 32,040 | 31,744 | 2.5 / 7.5 | 48/56, 48/56, 72/80 |
| G | both links, stress | 62,439 | 39,828 | 31,744 | 54,339 | 32,040 | 31,744 | 4.2 / 7.55 | 50/56, 48/56, 74/78 |
| Endurance | both links, 5 Hz, 30 min | 65,731 | 39,828 | 31,744 | 57,851 | 32,040 | 31,744 | 3.5 / 7.7 | 48/58, 48/58, 72/80 |

Configuration A is the radio-free 58-row endurance image built from this branch (no Bluetooth linked, no diagnostic tasks), captured for 310 s with 310 complete refreshes; its heap figures are the dashboard's own samples. All other rows are the dual image's one-second monitor samples.

Configurations B to G all passed M1, M4, M5 (frames and events), M6, M8 and M9 within their dwell, except the stress phase of G (see [stress](#stress)). B, C and F also passed M2. The lifetime low-water mark was 39,828 B internal and 32,040 B DMA-capable in every capture. It was reached at whichever came second: NimBLE initialization or the first render of the Instrument face (about 45 s after boot). In the configurations the face came first; in the sections, which start the radio within seconds, the face render during load set it. Neither connections, workloads, endurance nor stress ever took it lower. The largest free internal and DMA-capable block was 31,744 B at every sample once the diagnostic's tasks had started, including with the radio off.

## Workloads and cadence

Board-timed streams are scheduled on the board and their lateness is measured on the board's clock; PC-timed streams are scheduled and measured on the PC. Receivers verify every frame's bytes and sequence. Rates are achieved over the whole segment; "missed" counts slots started at least one period late.

| Segment | Stream | Requested | Achieved | Delivered | Missed slots | Round trip median / p95 / max |
|---|---|---:|---:|---|---:|---|
| Both links, 1 Hz, 60 s | Adapter metric request and reply | 1 Hz | 0.999 Hz | 60/60 | 0 | 91 / 119 / 131 ms |
| | Phone status notification | 1 Hz | 0.999 Hz | 60/60 | 0 | — |
| | PC acknowledged navigation write, unacknowledged distance and keepalive writes | 1 Hz each | 1.000 Hz | 60/60 each | 0 | 48 / 115 / 128 ms |
| | Time read on the phone link | 0.2 Hz | 0.200 Hz | 12/12 | 0 | 93 / 175 / 175 ms |
| Both links, 5 Hz, 60 s | Adapter metric | 5 Hz | 4.997 Hz | 300/300 | 0 | 93 / 122 / 180 ms |
| | Phone notification | 5 Hz | 4.998 Hz | 300/300 | 0 | — |
| | PC navigation and distance writes | 5 Hz | 5.000 Hz | 300/300 | 0 | 48 / 120 / 213 ms |
| Both links, 10 Hz, 60 s | Adapter metric | 10 Hz | 8.177 Hz | 600/600 | 676 | 120 / 121 / 180 ms |
| | Phone notification | 10 Hz | 9.994 Hz | 600/600 | 0 | — |
| | PC navigation and distance writes | 10 Hz | 8.010 Hz | 481 of 600 planned | 475 | 120 / 180 / 301 ms |
| Adapter alone, 10 Hz, 30 s | Adapter metric | 10 Hz | 8.214 Hz | 300/300 | 324 | 120 / 120 / 180 ms |
| Phone alone, 10 Hz, 30 s | Phone notification | 10 Hz | 9.997 Hz | 300/300 | 0 | — |
| | PC navigation and distance writes | 10 Hz | 7.971 Hz | 240 of 300 planned | 234 | 120 / 180 / 240 ms |

Each adapter metric (battery voltage, oil temperature, intake air temperature, RPM as a candidate metric, "unsupported", "unavailable") completed 20 of 20 exchanges at 1 Hz with the phone link active. Replies split into 3-byte chunks 20 ms apart completed 30 of 30 (round trip median 210 ms), and replies delayed by 300 ms completed 30 of 30 (median 388 ms), with the phone link's 1 Hz streams unaffected. Navigation state transitions (0.2 Hz) and keepalives (1 Hz) were delivered in every segment. Time reads decoded the 10-byte Current Time layout in every case.

The 10 Hz failures are round-trip limits. An acknowledged exchange needs about four connection events, 120 ms at the 30 ms adapter interval and two 60 ms events for a PC write; both exceed the 100 ms period whether or not the other link is busy. PC write rates are a property of the Windows sender as much as the board. Shorter intervals were not requested (the same limit as the single-role [PR #26 result](ble.md#latency-and-throughput)).

## Dashboard and clock

Every dashboard tick in every capture was followed by exactly one complete 466 × 466 refresh. Across the first-pass captures that is 1,867 refreshes in the endurance capture and 4,701 in total, with the telemetry, navigation and hybrid modes and all three faces cycling. Stale, missing, unsupported and disconnected labels appeared as the mock timeline drove them. No refresh was skipped, including during the 15 s radio stop described below. Median refresh in endurance, with both links at 5 Hz, was 50 / 50 / 74 ms for the Cool, Warm and Instrument faces in telemetry mode. That is identical to the radio-free image built from the same sources (configuration A). The longest refresh was 80 ms in the configurations, workloads and endurance. It reached 88 ms during first-pass faults, 84 ms during `dual-r` stress and 106 ms once during `dual-r` radio cycles.

The device clock advanced one tick per second throughout. The displayed rider clock matched host UTC converted to US Pacific time to the minute. Minute changes were 59.97–60.04 s apart (30 intervals in endurance). No unknown-time display occurred because the RTC was trusted at boot; unknown-time display was not exercised in these runs.

Touch was polled throughout: at least 28 polls per second in every capture, with the longest poll 1,975 µs (endurance). Touch input and mode switching by hand were not exercised; that check is UNTESTED here.

## CPU use

The monitor derives each core's busy share from the FreeRTOS idle tasks' run-time counters once per second. In `dual-q` it read about 2–3.5 % on core 0 and 7–7.5 % on core 1 at load. In `dual-r` it read 10.7 % and 0.4 % over the same kind of window. The LVGL task is created without a core affinity, so it runs on either core, and the per-core split is not reproducible. The sum, 10–11 % of one core, is consistent across both images.

A per-task snapshot over a 32 s window with both links at 5 Hz (`dual-r`) attributes it as follows:

| Task | Share of one core |
|---|---:|
| LVGL rendering | 7.63 % |
| Diagnostic console (log formatting) | 1.04 % |
| `esp_timer` | 0.85 % |
| Bluetooth controller | 0.56 % |
| NimBLE host | 0.46 % |
| Adapter-link worker | 0.32 % |
| Phone-link worker | 0.22 % |
| Resource monitor | 0.21 % |
| Time-read worker | 0.02 % |

Both links together cost about 1.6 % of one core at representative load, excluding the diagnostic's own logging. Stack high-water marks in every capture left at least 580 B free (monitor) and 1,508 B for the NimBLE host; no stack ran close to overflow.

## Endurance (`dual-q`)

Both links carried the representative 5 Hz load for 1,831 s:
- adapter metric polling (9,150 of 9,150 exchanges, 4.997 Hz);
- adapter telemetry and keepalive streams;
- phone status notifications (9,150, 4.997 Hz);
- PC navigation, distance, keepalive and state writes;
- time reads every 10 s (183 of 183).

| Criterion | Result |
|---|---|
| Least-squares drift of per-minute minimum, minutes 5–30 | Free internal +316 B over 25 min; free DMA-capable +316 B; largest internal and DMA blocks 0 B |
| Matched positions 396 ticks apart (1,436 pairs) | Free internal median 0 B (−156 to +140 B); largest block and PSRAM 0 B |
| Per-minute minimum of free internal at the start / end / lowest (minutes 5–30) | 66,119 / 66,371 / 65,795 B; lowest one-second sample in the phase 65,731 B |
| Lifetime low-water mark | 39,828 B internal, 32,040 B DMA-capable, unchanged throughout |
| Free PSRAM | 7,037,288 B, unchanged |
| Resets, watchdog, allocation failures | 0 |
| Unplanned disconnections | 0 |
| Refreshes | 1,832 in the endurance phase, all complete, none skipped |

Every board-timed stream met the M2 rule. One board operation log line (phone notification 1,268) was lost over USB; the board's batch summary and the PC's receiver both counted all 9,150 notifications. The summary script indexes slots by sequence number so that a lost line is not counted as a missed slot. The PC-timed writes delivered all 9,150 of 9,150 in sequence, but 16 PC slots (0.17 %) started at least one period late. Their acknowledged writes took up to 523 ms on the 60 ms phone link; the cause, Windows scheduling or link retransmission, was not isolated. By the M2 rule that is a FAIL of the PC-timed streams.

## Stress

Stress ran unpaced 244-byte traffic in both directions on both links at once:
- 400 unacknowledged writes from the board to the adapter;
- 400 notifications from the adapter stand-in;
- 40 acknowledged text requests;
- 400 board notifications on the phone link;
- 400 unacknowledged writes from the phone stand-in.

Two rounds were run, followed by 30 s at 10 Hz on both links. Configuration G repeated this for its 120 s dwell (two blocks), the endurance section ran it once, and `dual-r` ran it once more.

- **Delivery was never silently wrong.** Every frame the board reported sent arrived intact and in order; gaps at the receiver equal the sends the board reported as failed. No corrupt frame and no cross-link frame occurred.
- **Board sends failed with `BLE_HS_ENOMEM`.** Unacknowledged writes and notifications retry on that status for up to 400 scheduler ticks and still lost 0–18 of 400 per round. Acknowledged text requests do not retry in the diagnostic and failed immediately, 40 of 40 in every round (`last_status=6` in `dual-r`).
- **Links were dropped during or after stress.** In 3 of the 4 stress blocks, an attribute request on the adapter link went unanswered for 3 s, and the board's policy (an unanswered request leaves the ATT bearer unusable) disconnected that link. In `dual-r` both links timed out within 17 ms of each other and both were dropped. Windows was still delivering queued stress traffic at the time: 103 stale phone writes and 102 adapter notifications arrived after the counters were cleared. That the PC's backlog delayed the responses is a hypothesis.
- **Resources held.** Free internal heap fell by at most 3.5 kB during stress (62,343 B lowest sample, `dual-r`). The low-water mark and the largest block did not change, and the dashboard refreshed every second.

M1 is therefore FAIL under stress. Stress has no cadence criterion. The results show that floods must be paced, and that a 3 s ATT timeout policy turns a congested peer into a disconnection.

## Faults and recovery

Each fault ran on one link while the other carried its 1 Hz workload (adapter metrics, telemetry and keepalives; or phone notifications, PC writes and time reads). The fault passes if the faulted link recovers within its bounded policy. M10 also requires the other link to stay connected with zero missed slots and every frame verified. "Autonomous" means the board recovered without a host command. "PC re-pairing" means Windows refused the retained key after rotating its address and the harness paired again (`host_obd_repair`). "Restore" means the harness rebuilt a link the case left down. Every one is reported, not counted as autonomous recovery. Both runs are shown.

| Fault | `dual-q` | `dual-r` | Other link |
|---|---|---|---|
| Adapter: graceful disconnect, host-commanded reconnect | Recovered, 7.2 s, PC re-pairing | Recovered, 7.7 s, PC re-pairing | Unaffected |
| Adapter: peer stops answering and notifying, keeps advertising, returns after 8 s | Silence detected in 3.0 s; autonomous recovery 7.7 s after loss, although the stand-in was found at a different address (`same_address=0`) (2 attempts; the first lost to a supervision timeout, HCI 0x08) | Same; autonomous recovery in 8.1 s | Unaffected |
| Adapter: peer stops advertising too, returns | Autonomous recovery FAILED: on each of 5 attempts the returning stand-in requested pairing (passkey action), which the board refuses without the user (22.1 s); restore | Same (22.5 s); restore | Unaffected |
| Adapter: server recreated (new Windows device record), returns | Autonomous recovery FAILED as above (21.7 s); fresh pairing from the PC | Same (22.3 s) | Unaffected |
| Adapter: wrong passkey | Pairing rejected (HCI 0x05); later pairing with the right key succeeded | Same | Unaffected |
| Adapter: reply delayed 2.5 s, then reply truncated | Both timed out at the 2 s reply deadline; two replies mismatched by a late reply (one in each step) were rejected (counted corrupt) | Late reply discarded as `stale_reply`; one truncated-plus-late combination rejected (counted corrupt) | Unaffected |
| Adapter: damaged reply, damaged frame, phone-kind frame injected | All detected (`corrupt`, `foreign`); nothing reached the phone link | Same | Unaffected |
| Adapter: link dropped during a 200,000-write flood | Batch ended; reconnect with PC re-pairing (19.5 s) | Reconnected | Unaffected |
| Adapter: 5 rapid reconnects | All succeeded (3 with PC re-pairing) | All succeeded, 10.3 s in total | Unaffected |
| Adapter: 10 repeated discoveries | Passed | Passed | Unaffected |
| Phone: graceful disconnect | Advertising restarted autonomously; peer reconnected | Same | Unaffected |
| Phone: peer silent, then returns | Silence detected; link dropped; advertising restarted autonomously; peer reconnected | Same | Unaffected |
| Phone: wrong passkey | Rejected; right key then accepted | Same | Unaffected |
| Phone: time read answered after 1.5 s, then after 5 s | 1.5 s read succeeded; at 5 s the board dropped the phone link after its 3 s deadline (by design) | Same | **FAILED both runs:** an adapter request outstanding at the same time also went unanswered for 3 s and the board dropped the adapter link; restore |
| Phone: damaged, short and adapter-kind frames injected | All detected; nothing reached the adapter link | Same | Unaffected |
| Phone: link dropped during an unpaced notification flood (736 notifications in 4.7 s in `dual-q`, 330 in 4.7 s in `dual-r`) | Recovered | Recovered | **FAILED both runs:** 4 of 10 adapter requests failed immediately with `BLE_HS_ENOMEM` during the flood; the link stayed up |
| Phone: 5 rapid reconnects | All succeeded | All succeeded | Unaffected |
| Phone: 10 repeated time-service discoveries | Passed | Passed | Unaffected |
| Both links dropped together, then restored | Both back in 7.2 s | Both back in 14.8 s (one PC re-pairing, one supervision timeout on the way) | — |

The two cross-link failures have different causes:
- **Flood (board-side).** The adapter requests failed with `BLE_HS_ENOMEM` while the phone link's notifications held the shared buffers.
- **Delayed time read (bench coupling, hypothesis).** In the 1.5 s step of both runs, each adapter request issued while a time read was held completed within about 40 ms of that read being answered: round trips of 0.61–0.62 s and 1.23–1.24 s, against 40–60 ms otherwise. At 5 s, the adapter request outstanding at the time also waited until the board's deadline. The time service and the adapter stand-in run in one Windows process on one Bluetooth stack, and the service's delay is a non-blocking sleep. The likely cause is therefore that Windows serializes GATT requests across the two stand-ins. The board's two GATT clients run in separate tasks on separate connections; that NimBLE does not serialize them across connections was not isolated on this bench.

Autonomous recovery succeeded when the stand-in kept advertising, even though the board found it at a different address. It failed when the stand-in stopped advertising and returned: Windows then requested pairing on every attempt, and the board correctly refuses to pair without the user. The board does not request Windows' identity key (a bench workaround), so it cannot recognize a rotated address as a bonded peer. Why Windows re-paired in one variant and not the other was not isolated. A real adapter with a fixed address may avoid this; that is not tested.

Supervision timeouts (HCI 0x08) occurred during recoveries, when the returning Windows stand-in stopped responding at the link layer. The board treated each as a lost link and retried. They were not induced by RF loss.

## Reconnection cycles

Twenty disconnect and reconnect cycles per link, with the other link carrying its workload: the phone link at 1 Hz while the adapter link cycled, and the adapter link at 5 Hz while the phone link cycled.

| Run | Adapter cycles (host-commanded leave and reconnect) | Phone cycles (PC disconnects, board re-advertises autonomously) | Other link during cycles |
|---|---|---|---|
| `dual-q` | 20 of 20 recovered; median 9.3 s, max 11.7 s; 11 needed PC re-pairing | 18 of 20 passed. Cycles 9 and 15 failed in the harness's status parsing; the board's status lines show both links up with distinct handles and opposite roles. Median 7.1 s, max 8.5 s | Phone 1 Hz: 150 of 150 notifications, 144 of 144 PC writes, 0 missed. Adapter 5 Hz: 750 of 750, 0 missed |
| `dual-r` (parsing fixed) | 20 of 20; median 9.4 s, max 15.6 s; 11 needed PC re-pairing | 20 of 20; median 7.0 s, max 8.3 s | Phone 1 Hz: 160 of 160, 152 of 152, 0 missed. Adapter 5 Hz: 750 of 750, 0 missed |

Advertising restarted autonomously after every phone disconnection. No cycle disturbed the other link.

In `dual-r` the wrong-handler counter (`wrong_conn`) fired once, outside injection. During an adapter reconnect, a disconnect event reached the adapter link's handler for a connection handle the link had never been given, and that connection attempt then timed out after 6 s and was retried. The phone link stayed connected on its own handle throughout. The likeliest reading is an adapter connection that failed before its connect event reached the handler, not a phone-link event delivered to the wrong link. The handle and reason were not logged, so that is not proven. The handler ignored the event as designed.

## Radio initialization and shutdown cycles

The full NimBLE stack was stopped and started repeatedly with the dashboard running and no links:

| Run | Cycles | Stop time | Initialization cost | Free internal after shutdown |
|---|---|---|---|---|
| `dual-q` | 8 completed; cycle 9's stop gave no reply within the harness's 15 s timeout, which ended the section | 1.7 ms (board); cycle 9 see below | 37,884–37,920 B | 105,691–106,083 B in cycles 1–6, 117,215 B in cycles 7–8 |
| `dual-r` | 20 of 20 | 1.70–1.91 ms on the board; 5–11 ms PC round trip after the first | 37,888–37,904 B, once 47,960 B | Steps between 94,251 and 117,675 B |

All but one step in free heap after shutdown coincide with the dashboard changing face or mode, which allocates or frees LVGL objects; that attribution is likely but not proven. Each shutdown returned the heap to within −360 to +444 B of its value just before that cycle's initialization, with no trend over 20 cycles. The exception is cycle 8 of `dual-r`. There, with the face and mode unchanged, initialization cost 47,960 B, about 10.7 kB more than usual, and the next cycle returned it. What held the 10.7 kB is not known. The largest internal block stayed at 31,744 B in every cycle, and PSRAM returned in full.

The pre-registered M7 rule (free heap within 256 B of cycle 2, no monotonic trend) does not separate the dashboard's allocations from the radio's. As written it is FAIL: the deviation was 11,196 B in `dual-q` and 23,424 B in `dual-r`. The per-cycle return analysis above is supplementary and does not change that verdict.

In `dual-q` cycle 9, the `off` command produced none of its completion lines (stop timing, `state=off`, reply). The harness timed out after 15 s and sent its own shutdown `off`. That command completed with `state=off` 15.0 s after cycle 9's `before_off` sample. Whether the cycle 9 stop took 15 s and its lines were lost, or it never completed, was not determined. A 15 s stop was also seen once in the feasibility probes. The dashboard refreshed every second throughout and no reset occurred. `dual-r` adds a wait for the host task to exit and did not show a stall in 20 cycles, but 20 cycles cannot show that it is gone. The cause is not known.

After the 20 cycles both links were re-established from fresh pairings and ran 1 Hz on both links for 20 s with every frame verified.

## Software restart

`dual-r` restarted the board by console command. It booted in 1.44 s (PC clock). Bonds are RAM-only and were lost, so both links paired again, phone first this time, and were back 18.4 s after the restart command. Both links then ran 1 Hz for 20 s with every frame verified. The Windows peer again read the phone service over the adapter link twice after pairing, and the board refused both.

## Memory and comparison with single-role BLE

Static memory from `idf.py size` for images built from this branch with ESP-IDF 5.5.6. DIRAM is the internal RAM occupied before the heap starts: RAM-resident code, initialized data and zero-initialized data.

| Image | Binary | DIRAM used | RAM-resident code | Initialized data | Zero-initialized data |
|---|---:|---:|---:|---:|---:|
| Ordinary interactive, 116 rows | 1,119,664 B | 111,263 B | 82,699 B | 14,644 B | 13,920 B |
| Radio-free endurance, 58 rows (configuration A) | 1,123,536 B | 111,311 B | 82,699 B | 14,692 B | 13,920 B |
| BLE central (PR #26 configuration) | 1,436,064 B | 152,183 B | 113,827 B | 19,212 B | 19,144 B |
| BLE peripheral (PR #26 configuration) | 1,411,440 B | 151,327 B | 113,827 B | 19,212 B | 18,288 B |
| BLE dual (this record) | 1,458,336 B | 158,999 B | 116,299 B | 19,244 B | 23,456 B |

Linking both roles with two connections and extended advertising costs 6,816 B more static internal RAM than the central image: 4,312 B of zero-initialized data (connection and controller state for the second link) and 2,472 B of RAM-resident code. The dual image uses 46.4 % of the 3 MiB application partition.

Runtime heap, measured on the board (bytes of byte-addressable internal heap):

| Step (dual image) | Free internal | Largest internal block | Source |
|---|---:|---:|---|
| Boot, before the diagnostic's tasks start | 131,163 | 49,152 | First dashboard sample |
| Diagnostic tasks and queues created, radio off | 104,131 | 31,744 | `state=boot`, every `dual-q` capture |
| NimBLE initialized | −37,884 to −37,920 from before initialization | 31,744 | Radio cycles, `dual-q` |
| Both links connected and loaded | 65,731 lowest one-second sample in the 30 min endurance; 55,531 lowest in any capture | 31,744 | Endurance; `dual-r` stress section |
| Lifetime low-water mark | 39,828 (DMA-capable 32,040) | — | Same in every capture; set by initialization plus the first Instrument-face render |

The diagnostic's own five tasks (stacks 6,144 + 6,144 + 4,096 + 4,096 + 3,072 B, allocated from internal RAM by default) and their queues took 27,032 B at boot and are what first reduce the largest block to 31,744 B. A product would carry its own provider tasks in their place, so this cost is a property of the diagnostic, not of the radio. NimBLE initialization with two connections configured cost 37.9 kB, against 37,044 B for one connection in PR #26. Connecting both links and running the workloads cost about a further 2.3 kB.

Against the radio-free image (configuration A, this branch) and the single-role central endurance in PR #26, on the same dashboard-sample basis:

| Metric | Radio-free, 58 rows (A) | BLE central (#26) | BLE dual (this record) | Dual minus central |
|---|---:|---:|---:|---:|
| Minimum sampled free internal | 182,163 B | 94,655 B | 66,107 B | −28,548 B |
| Internal low-water mark | 130,632 B | 52,212 B | 39,828 B | −12,384 B |
| Smallest largest internal block | 100,352 B | 31,744 B | 31,744 B | 0 |
| Minimum sampled free PSRAM | 7,311,588 B | 7,050,032 B | 7,037,288 B | −12,744 B |
| Cool / Warm / Instrument median refresh, all modes | 49 / 48 / 73 ms | 54 / 54 / 88 ms (earlier dashboard build) | 48 / 48 / 72 ms (endurance) | — |
| Firmware size | 1,123,536 B | 1,425,200 B | 1,458,336 B | +33,136 B |

Against the radio-free image built from the same sources, the dual image with both links at 5 Hz rendered at the same median refresh on every face. It had 116,056 B less sampled free internal heap, a 90,804 B lower low-water mark and a largest block 68,608 B smaller. Of that, 47,688 B is static (DIRAM 158,999 against 111,311 B), 27,032 B the diagnostic's tasks, about 37.9 kB NimBLE initialization and the remaining about 3.4 kB connections and workload (calculated).

The 28.5 kB difference is accounted for, within measurement and version noise, by the extra diagnostic task stacks (15,360 B more than the single-role diagnostic's 8,192 B worker), the 6,816 B of extra static memory and the second connection's runtime state (the remaining about 6 kB, calculated, not measured directly). The PR #26 figures were measured on an earlier dashboard build, so small differences are not attributable to the radio.

The largest free internal block, 31,744 B, is the same as in every single-radio image and did not change in any phase, so contiguous headroom is no worse than with one role. With both links up, sampled free internal heap was 65.7–66.1 kB at its lowest in the 30-minute endurance and fell to 55,531 B at its lowest in any capture (`dual-r`). The lifetime minimum was 39.8 kB in the diagnostic. Without its extra tasks, a product image would have about 15–27 kB more.

## Failed experiments and defects found

Failures are kept as evidence; none was rerun to replace a result.

| Item | What happened | Disposition |
|---|---|---|
| One address for both roles (probe 1) | Windows merged the two board roles into one device; no second link | Bench limit; separate advertising address |
| Board identity key distributed (probes 2, 4) | Windows failed the phone-link pairing twice, "unspecified reason" | Bench limit; identity key not distributed |
| Peer identity key requested (probes 3, 4) | ESP32 controller refused the second link, HCI 0x0B Connection Already Exists | Bench limit (one PC, one identity); peer identity key not requested |
| NimBLE round-robin bond eviction (development) | A new bond on one link disconnected the other | Board finding 4; policy replaced in the diagnostic |
| Unpaced notification flood (development and qualification) | Other link's requests failed with `BLE_HS_ENOMEM` | Board finding 3; recorded, not mitigated in the diagnostic |
| Missed encryption-complete event (development, once) | Set-up hung waiting for encryption; logging was added | Not seen again in more than 50 later pairings; open observation |
| A 15 s radio shutdown (probe 2; possibly first-pass radio cycle 9) | `off` took 15 s instead of about 2 ms in probe 2; in cycle 9 no completion was logged; the dashboard kept refreshing | Open; see [radio cycles](#radio-initialization-and-shutdown-cycles) |
| Status parsing in the harness (first-pass cycles 9 and 15) | Operation lines from the concurrent workload, which also carry `status=`, replaced the link status; KeyError | Harness defect; fixed; board log shows both links up; rerun 40 of 40 |
| Lost USB log lines | One operation line in endurance and one dashboard tick line in configuration B never reached the PC | Summary counts slots by sequence and refreshes between ticks |
| Stale reply counted as corrupt (`dual-q` delayed-reply fault) | A reply arriving 0.49 s after its request timed out was assembled against the next request and rejected | Detected, never accepted; `dual-r` discards it as `stale_reply` |
| Harness radio-cycle timeout (first pass) | A 15 s command timeout ended the faults section during radio cycle 9; restart did not run | Timeout raised to 60 s with the stop time logged; rerun |
| Concurrent serial writes (development) | pyserial writes from two threads collided on Windows | Writes serialized |

## Limitations

- **One Windows PC stands in for both peers.** It shares one radio and one Bluetooth stack, and the bench needed a separate advertising address and no identity-key exchange. Windows appears to serialize GATT requests across both stand-ins and rotated its private address. Timing coupling between the links through the PC cannot be fully separated from board behavior. A real adapter and phone are different devices; that they avoid these limits is an expectation, not a result.
- **Synthetic payloads only.** The metric encodings, the navigation frames and the time service are bench-defined. Nothing here verifies the Vgate adapter, an ECU, an iPhone, ANCS or Google Maps.
- **No deliberate RF loss.** Peer silence, peer shutdown, graceful disconnection and incidental supervision timeouts (HCI 0x08) were exercised; range loss, shielding and interference were not. Abrupt RF-loss recovery is UNTESTED.
- **The wrong-handler detector was never shown to fire on an injected case.** The PC cannot deliver an event to the wrong NimBLE callback, so this part of M5 is UNTESTED.
- **Touch input and mode switching by hand were not exercised** (UNTESTED); touch polling continued throughout.
- **Unknown-time display was not exercised** in these runs; the RTC was trusted at every boot.
- **Small counts.** 0 failures in 20 cycles bounds the per-cycle failure probability only below about 14 % at 95 % confidence; no reliability figure is claimed.
- **CPU per core.** The per-core split is not reproducible because the LVGL task is not pinned; only the total and the per-task shares are reported.
- **Bench-only image.** The diagnostic's extra tasks, logging and console change memory and timing. Ordinary firmware is unchanged and still uses `MAX_CONNECTIONS=1`.

## Assessment

**Does the hardware support dual-link BLE?** Yes, at the loads a dashboard needs. On one ESP32-S3 with one NimBLE host, the board held a central link and a peripheral link at the same time:
- 1 Hz and 5 Hz telemetry, navigation, keepalive and time traffic for 30 minutes;
- reconnection of either link without disturbing the other;
- the dashboard, touch polling and clock unaffected.

No limit of the chip, the controller or the connection count was reached. The failures are in how the two links share resources, in policy choices of the diagnostic, and in the single-PC bench.

**Limiting resources.**
- **Internal memory.** With both links loaded, 55.5–66 kB of internal heap stayed free at the lowest one-second samples (39.8 kB lifetime minimum). Three quarters of what the dual image uses below the radio-free image is static BLE code and data plus initialization, not the second link. The largest free block, 31,744 B, is the binding constraint, as with one role. It is set by fragmentation from task stacks and the radio, and it rules out any new large internal or DMA allocation.
- **Shared buffer pool.** This is the bottleneck that matters in practice. A burst on one link starves the other, so each link's traffic must be paced.
- **CPU** is not a constraint: about 11 % of one core, of which rendering is 7.6 % and both links about 1.6 %.

**Headroom.** Representative load leaves memory and CPU headroom. Acknowledged 10 Hz exchanges need shorter connection intervals. A 10 Hz adapter poll was never a requirement (the product samples at 1 Hz) and should not be added without that change.

**Risks for a product.**
- Mbuf exhaustion coupling the links. Mitigate by pacing, by retrying or queuing on `BLE_HS_ENOMEM`, or by a larger or per-link pool; the effect of a larger pool on internal memory was not measured.
- Bond-store eviction dropping a connected peer; the replacement policy here fixes it.
- One GATT database exposed on both links; per-connection access checks fix it.
- The 3 s attribute-timeout-then-disconnect policy reacting to a congested peer.
- The unexplained 15 s stack stop, rare and harmless to the dashboard so far.

**Recommendations.**
- Adopt [ADR-015](../../adr/README.md) (proposed): one host, both roles and the five rules listed there.
- Keep the adapter poll at 1 Hz, with an interval that leaves the reply inside one period.
- Repeat the key cases with the delivered Vgate adapter and an iPhone. Distinct peers remove this bench's identity workarounds and, if the hypothesis holds, its Windows-side coupling. The cases: pairing, recovery after the peer disappears, flood coupling and a held time read.
- Log the handle and reason when the wrong-handler detector fires.

**Readiness for Wi-Fi coexistence.** Not ready to assume; ready to test.
- Wi-Fi start cost 47,016 B of internal heap in PR #22, against 55.5–66 kB lowest sampled free and a 39.8 kB lifetime minimum here, with the diagnostic's 27 kB of tasks included.
- In a product image without the diagnostic tasks, both radios probably fit on total heap. The largest block of 31,744 B and the DMA-capable figures, not total free, would decide it.
- Coexistence also time-shares one radio, which this record did not touch.
- A coexistence qualification should start from the product's real task set, measure the largest internal and DMA-capable blocks first, and keep both BLE links at 1 Hz representative load.

## Evidence and reproduction

Sanitized CSV evidence is in [`evidence/ble-concurrent/`](../../evidence/ble-concurrent) and was exported with `tools/ble/dual_export.py`. It contains no addresses, passkeys, service identifiers, dashboard label text or host timestamps. The dashboard file keeps the displayed time of day in minutes, `clock_minutes`, for the clock check. Each row carries its public run label and segment:
- dashboard refreshes and clock offsets;
- resources;
- operations, batches and receivers;
- memory states, host checks and events.

Raw serial captures and the binaries stay private.

| Run label | Image | Section |
|---|---|---|
| `q_config_b` … `q_config_g` | `dual-q` | Configurations B–G, 120 s dwell each |
| `q_workload`, `q_endurance`, `q_cycles`, `q_faults` | `dual-q` | Workloads; endurance and stress; reconnection cycles; faults and radio cycles |
| `r_stress`, `r_cycles`, `r_faults` | `dual-r` | CPU attribution and stress; reconnection cycles; faults, radio cycles and restart |

Reproduce with the [target README](../../../firmware/waveshare/README.md#concurrent-ble-qualification-build): build `MFD_BLE_BENCH=dual`, flash it at 0x10000, then for each section:

```powershell
python tools/ble/dual.py COM3 <private capture>.jsonl --section endurance
```

```powershell
python tools/ble/dual_summary.py <private capture>.jsonl --json <summary>.json
```

Host tests: `python -m unittest discover -s tools/ble -p "test_*.py"`, 41 tests passing on 2026-11-30. The firmware framing test `firmware/waveshare/test/ble_frames_test.c` passed under gcc in the ESP-IDF 5.5.6 container. All five images in the size table built with ESP-IDF 5.5.6.

Final board state, 2026-11-30: the ordinary interactive firmware built from main e956fb6 (1,119,664 B, SHA-256 52CCAEC3…8656F), written at 0x10000 and verified (digest matched). It booted to the dashboard. The board's starting image was the same size with a different digest (8D8138C9…FBA). The configuration embeds the compile date and time in the image (`CONFIG_APP_COMPILE_TIME_DATE=y`, not a reproducible build), which is the likely reason; the two builds were not compared byte by byte. The bootloader, partition table and NVS were not written; NVS keeps the earlier namespaces. No bench bond remains on the Windows PC, and the diagnostic's bonds were RAM-only.
