# Independent Bluetooth LE qualification

Bench date: 2026-11-29/30 (Pacific). A USB-powered Waveshare ESP32-S3-Touch-AMOLED-1.43 ran the existing deterministic dashboard while exchanging synthetic data over Bluetooth LE with one Windows 11 development PC. The board was qualified as a central and, separately, as a peripheral. Wi-Fi was never initialized. The portable C++17 runtime, the LVGL renderer and the ordinary interactive firmware are unchanged. No ECU, OBD adapter, phone or production protocol was involved.

Each result below is a measurement on this bench unless it is marked as a hypothesis. Results against a Windows peer do not establish behavior with the Vgate adapter or an iPhone.

## Summary

| Area | Result |
|---|---|
| Central role: discovery, connection, GATT, security, workloads, endurance, recovery | PASS |
| Peripheral role: advertising, connection, GATT, security, workloads, endurance, recovery | PASS |
| Authenticated LE Secure Connections pairing in both roles | PASS |
| Ten-minute connected endurance with continuous dashboard, each role | PASS (656.005 s and 661.097 s) |
| Original 116-row display buffers with BLE linked | FAIL (boot assertion; 58 rows used) |
| NimBLE central-only host against the Windows peer | FAIL (peer dropped the link after 30 s; GATT server added) |
| 10 Hz acknowledged request/response at the peer's 50–60 ms interval | FAIL (6.0–8.5 Hz achieved; see latency) |
| Supervision-timeout loss, real adapter, iPhone, concurrent roles, concurrent Wi-Fi | UNTESTED |

Across the two completed endurance runs the board made 3,405 verified exchanges and carried 2,633 periodic telemetry and keepalive frames with no loss, duplicate, reordering or corruption. There was no unexpected reset, watchdog event or allocation failure after boot in any completed run.

## Reproduce the bench

Use the vendor commit, container digest and LVGL lock from the embedded GitHub Actions workflow. Build the two diagnostic images as described in the [target README](../../../firmware/waveshare/README.md). Verify the ordinary interactive application first, then flash only the diagnostic application at 0x10000. Keep captures and the factory backup outside the checkout.

On the Windows PC use Python 3.13 with pyserial 3.5, esptool 5.7.0 and bleak 3.1.0 (which brings the WinRT 4.2.1 projections). Each command takes the serial port and a new private capture file:

~~~text
python tools/ble/central.py PORT PRIVATE/central.jsonl
python tools/ble/peripheral.py PORT PRIVATE/peripheral.jsonl
python tools/ble/summarize.py PRIVATE/central.jsonl
python tools/ble/export.py OUTPUT_DIRECTORY central=PRIVATE/central.jsonl peripheral=PRIVATE/peripheral.jsonl
python -m unittest discover -s tools/ble
~~~

`--smoke` shortens every phase for a functional check. `--section` runs `preflight`, `workload`, `connected` or `faults` alone. A full run takes about 27 minutes. The controller removes its temporary Windows bond when it exits normally; after an interrupted run remove any `MFD-BLE-BENCH` entry from Windows Bluetooth devices. Reflash and verify the ordinary application before returning the board to use.

Windows reported support for both the central and the peripheral role on its Intel Bluetooth radio, so no phone was needed and no manual interaction was requested. The bench did not change Windows Bluetooth settings. It created one temporary pairing at a time and removed it.

## Stack and configuration

| Decision | Selection | Reason or evidence |
|---|---|---|
| Host stack | ESP-IDF 5.5.6 NimBLE | Supports central, peripheral, GATT client and server, and LE Secure Connections in one host. Its dynamic memory can be placed in PSRAM. Both roles passed on hardware. |
| Controller | ESP32-S3 controller, three activities, legacy advertising | Matches a BLE 4.x adapter and one phone. Extended advertising was not enabled. |
| Host memory | `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL` | Internal DMA-capable memory is the constraint identified in PR #22. The internal-allocation alternative was not measured. |
| Connections | One | Simultaneous roles are out of scope. |
| ATT MTU | Preferred 247 | One 251-byte link-layer payload. Both peers negotiated 247 and 251-byte data length. |
| Bonds | RAM only, at most two | `CONFIG_BT_NIMBLE_NVS_PERSIST` is rejected by the build. NVS is never initialized. |
| Pairing | LE Secure Connections only, MITM required, display-only I/O capability | Legacy pairing is compiled out. |
| Address | New static random address at every radio start | The factory address is not used on air or logged. |
| Roles | One role per image | `MFD_BLE_BENCH=central` or `peripheral`. |

The central image also compiles the NimBLE GATT server, which requires the peripheral-role option. It registers only the mandatory GAP and GATT services and never advertises. This follows from a failed first attempt: with a central-only host, Windows' notifications reported "unreachable" after 22.8 s and Windows terminated the link 30 s after connecting, in two consecutive attempts. With the GATT server present the same sequence passed. The likely cause is that Windows' own attribute requests received no reply; this was not confirmed with an air trace. Whether a Vgate adapter issues such requests is unknown.

Wi-Fi is disabled by never initializing it. The build refuses to combine the BLE and Wi-Fi diagnostics.

## Display buffers and allocation attempts

| Attempt | Largest internal heap region at boot | Result |
|---|---:|---|
| Ordinary interactive image, 116 rows, no radio (PR #21) | 287,680 B | Boots; two 108,112 B DMA buffers allocated |
| BLE central-only, 116 rows | 247,104 B | FAIL: `assert failed: app_main panel.c:295 (buf2)` on every boot |
| Same, plus controller code in flash and BSS in PSRAM | 266,664 B | FAIL: same assertion |
| BLE central with GATT server, 58 rows | 246,952 B | Boots; used for qualification |
| BLE peripheral, 58 rows | 247,808 B | Boots; used for qualification |
| Wi-Fi diagnostic, 58 rows (PR #22) | 237,576 B | Boots |

Linking the BLE controller and host removes about 40 KiB from the main internal heap region before any radio code runs. Moving the controller to flash returned 19,560 B, which was still not enough for the second 108,112 B buffer. The original 116-row configuration is therefore not viable in a BLE image with the tested options. Both BLE images use the 58-row buffers verified in PR #22 (two buffers of 54,056 B), selected by the new `MFD_REDUCED_DRAW_BUFFERS` build option. The ordinary interactive firmware keeps 116 rows; the interactive image built from this branch is still 1,111,968 B.

## Security and pairing

- The host generates a random 128-bit service identifier for each run and provisions it over USB. The central scans only for that identifier and stores only a matching advertiser. During qualification the board counted and ignored up to 75 advertising reports from other nearby devices in a single 5 s scan and connected to none of them.
- The peripheral advertises only that identifier and a generic name. Its diagnostic characteristics require an encrypted, authenticated link. A client that has not authenticated within 30 s is disconnected.
- Pairing uses passkey entry. The host generates a one-time six-digit passkey, sends it to the board over USB and supplies it to Windows through the custom pairing API. The passkey is never logged.
- Every connection in the completed runs reported encrypted, authenticated and bonded with a 16-byte key. Windows reported that Secure Connections was used for each pairing. This is LE security mode 1 level 4 as reported by both ends; it was not independently verified with a sniffer.
- The board refuses to continue on failed or unauthenticated security and terminates the link. A wrong passkey, a missing passkey and a peer that had forgotten its bond were each rejected (see failure handling).
- Bonds exist only in RAM on the board and disappear at radio shutdown or reset. Captures and committed data contain no device address, key, passkey or service identifier. Payloads are synthetic.

## Test peers and payloads

Windows acts as a GATT server (the stand-in for an adapter) for the central test and as a GATT client (the stand-in for a phone) for the peripheral test. The diagnostic service has a write characteristic, a notify characteristic, a read characteristic, a read-only characteristic without notifications, and, on the Windows server, an unprotected "hello" read plus a separate write/notify pair for text exchanges.

Every frame starts with a kind letter and a 32-bit sequence number followed by a deterministic body. Receivers check every byte and account for missing, duplicate and out-of-order sequence numbers. The representative messages are:

| Kind | Represents | Size |
|---|---|---:|
| B | Periodic battery voltage and temperature readings | 12 B |
| N | Turn-by-turn instruction (maneuver and distance) | 20 B |
| K | Keepalive / connection status | 5 B |
| E | Adapter-style text request and reply ending in a `>` prompt, delivered in 20-byte notification chunks | 12 B request, 21–204 B reply |
| C/c | Write without response and its notified echo (notification round trip) | 20–244 B |
| W, R, S | Acknowledged write, read, and stress frames | 20–512 B |

The text exchange is synthetic. It is not the ELM327 command set and no OBD request was sent. The firmware implementation of the framing is compiled into a host test and cross-checked against the Python implementation with shared vectors.

Round-trip times on the board come from its microsecond timer. Times in the peripheral test come from the Windows performance counter and include the Windows stack. One-way notification latency was not measured because the two clocks are not synchronized; the echo measures a write plus a notification.

## Central-role results

| Test | Result | Evidence |
|---|---|---|
| Stack initialization | PASS | 40.9 ms on first start (no stored RF calibration), 5.1 ms on restart. |
| Discovery of the known advertiser | PASS | 11 scans in the cycle phase: 9.5–260 ms, median 59 ms. RSSI median −44 dBm, range −79 to −43 dBm at about arm's length. |
| No connection to other advertisers | PASS | 15 scans with the peer absent each ran the full 5.0 s, found nothing, and ended without a connection. |
| Connection | PASS | 258–517 ms, median 283 ms. Initial interval 50 ms. |
| MTU and data length | PASS | MTU 247 and 251-byte data length on every connection. MTU exchange took 52–401 ms. PHY 1M. |
| Service and characteristic discovery | PASS | Seven characteristics with expected properties and both notification descriptors: 1.32–2.29 s, median 1.94 s. |
| Fresh authenticated pairing | PASS | 1.72–3.40 s in three pairings. |
| Re-encryption with the retained bond | PASS | 388–494 ms, median 392 ms. |
| Characteristic reads | PASS | 20, 244, 246, 300 and 512 B, 20 each, all bytes verified. |
| Writes with response | PASS | 20, 244, 245 and 512 B, 20 each. Long-write payloads were fully verified in the supplementary run described below. |
| Writes without response | PASS | 480 frames at 1, 5 and 10 Hz, all received intact and in order at Windows. |
| Notification subscription and delivery | PASS | 480 periodic frames at 1, 5 and 10 Hz, none missing, duplicated, reordered or corrupt. |
| Ten connection/disconnection cycles | PASS | Ten cycles of scan, connect, secure, discover, subscribe, echo and disconnect. |
| Peer shutdown and return | PASS | See failure handling. |

Windows, as the peripheral, repeatedly requested connection-parameter updates: 15 ms during activity and 60 ms when idle, with a 9.6 s supervision timeout. The board accepted them. Most central measurements therefore ran at 50–60 ms.

Two shorter supplementary central runs followed corrections to the Windows test server (the firmware image was unchanged). In the first full run the server checked each offset part of a long write separately, so only the first 242 bytes of the 245- and 512-byte writes were verified there. With reassembly in the test server, 80 acknowledged writes of 20, 244, 245 and 512 B (20,420 B) were all verified byte for byte at Windows. The second supplementary run repeated the fault cases; see failure handling.

## Peripheral-role results

| Test | Result | Evidence |
|---|---|---|
| Advertising of the diagnostic service | PASS | Windows found the session identifier in 0.13–2.53 s, median 0.54 s, RSSI median −35 dBm. |
| Connection and discovery from Windows | PASS | 0.92–2.28 s including Windows service discovery, median 2.03 s. Windows reported the expected four characteristics and properties. |
| MTU, data length and PHY | PASS | MTU 247, 251-byte data length, 2M PHY on every connection. |
| Fresh authenticated pairing | PASS | 3.1–3.2 s in two pairings. |
| Reads | PASS | 20, 244, 246, 300 and 512 B, 20 each, verified at Windows. |
| Writes with response | PASS | 20, 244, 245 and 512 B, 80 writes, every byte verified on the board, including long writes. |
| Writes without response | PASS | Keepalives and 400-frame bursts received intact and in order. |
| Notifications | PASS | 480 periodic frames at 1, 5 and 10 Hz received intact and in order at Windows. |
| Bidirectional integrity | PASS | Echo of 20 and 244 B frames; both directions verified. |
| Ten connection/disconnection cycles | PASS | Ten cycles of find, connect, secure, subscribe, echo and disconnect. |
| Advertising recovery after client departure | PASS | Advertising restarted by the firmware 0.68–0.72 ms after each of 14 disconnections, without a host command. |

Windows chose a 60 ms interval and briefly 15 ms after connecting. When the board requested 15 ms during the stress phase Windows granted it. Windows needed about 3.2 s to release the link after the client closed.

## Latency and throughput

Application throughput here is verified payload bytes divided by the time the application took to deliver them. It includes the diagnostic's pacing, attribute overhead, connection interval and the peer's scheduling. It is not link-layer or PHY throughput: the 1M and 2M PHY rates are 125 and 250 kB/s before any protocol overhead, and none of these figures approach them.

Round trip, median / p95 / maximum in milliseconds:

| Operation | Central (board timer, 50–60 ms interval) | Peripheral (Windows timer, 60 ms interval) | Peripheral at 15 ms |
|---|---|---|---|
| Read 20 B | 90 / 90 / 140 | 120 / 122 / 131 | — |
| Read 244 B | 100 / 194 / 195 | 120 / 179 / 180 | — |
| Read 512 B (long read) | 300 / 394 / 399 | 360 / 420 / 478 | 105–120 / 137–150 / 150 |
| Write with response 20 B | 94 / 94 / 94 | 120 / 120 / 123 | — |
| Write with response 244 B | 100 / 189 / 200 | 120 / 180 / 180 | — |
| Write with response 245 B (long write) | 347 / 400 / 450 | 360 / 420 / 420 | — |
| Write with response 512 B | 500 / 550 / 550 | 540 / 600 / 600 | 135–150 / 151–180 / 180 |
| Echo 20 B at 1 Hz | 90 / 90 / 90 | 110 / 292 / 299 | — |
| Echo 20 B at 5 Hz | 70 / 70 / 120 | 93 / 122 / 172 | — |
| Echo 20 B at 10 Hz requested | 100 / 150 / 200 (8.5 Hz achieved) | 120 / 121 / 180 (8.3 Hz achieved) | — |
| Echo 244 B | 150 / 244 / 297 | 120 / 180 / 180 | 31–45 / 60–61 / 74 |
| Text exchange, 21 B reply, 1 Hz | 86 / 135 / 135 (first byte 85) | — | — |
| Text exchange, 21 B reply, 5 Hz | 66 / 115 / 116 | — | — |
| Text exchange, 21 B reply, 10 Hz requested | 100 / 150 / 250 (8.5 Hz achieved) | — | — |
| Text exchange, 204 B reply in 11 chunks | 149 / 204 / 300 (6.0 Hz achieved) | — | — |
| Navigation write with response 20 B, 10 Hz requested | — | 120 / 121 / 360 (8.2 Hz achieved) | — |

A request and its reply need at least two connection events. At the 50–60 ms intervals chosen by the Windows peer the acknowledged 10 Hz workloads completed every exchange but could not keep a 100 ms period, so the 10 Hz target is recorded as FAIL at that interval. The 1 Hz and 5 Hz workloads kept their period. Unacknowledged 10 Hz streams in both directions kept 10 Hz with no loss; their arrival gaps ranged from 50 to 150 ms (central) and 60 to 180 ms (peripheral) because frames are released on connection events.

Verified one-way payload throughput in the stress phase, 244-byte frames:

| Direction | Interval | Delivered | Throughput |
|---|---|---|---:|
| Board to Windows, writes without response (central) | 50–60 ms | 800 / 800 | 6.8–8.8 kB/s |
| Windows to board, notifications (central) | 50–60 ms | 800 / 800 | 6.8–8.6 kB/s |
| Board to Windows, notifications (peripheral) | 60 ms | 400 / 400 | 22.6 kB/s |
| Board to Windows, notifications (peripheral) | 15 ms | 2,000 / 2,000 | 55.1–57.6 kB/s |
| Windows to board, writes without response (peripheral) | 60 and 15 ms | 2,400 / 2,400 | Delivered intact; rate not isolated |

Windows accepted bursts of notifications and unacknowledged writes into its own queue faster than the link carried them (400 frames queued in about 0.3–0.45 s). Delivery was therefore counted at the receiver, and the controller waited for the queue to drain. An application that needs bounded latency must pace such writes itself.

## Memory

All values are bytes of byte-addressable heap. "Low-water" is the allocator's lifetime minimum. Both BLE images use 58-row buffers.

| Step | Central | Peripheral |
|---|---:|---:|
| Free internal before initialization | 145,887 | 146,743 |
| Free internal after initialization | 108,843 | 109,699 |
| Internal cost of initialization | −37,044 | −37,044 |
| Largest internal block before / after initialization | 57,344 / 34,816 | 59,392 / 36,864 |
| Free PSRAM before / after initialization | 7,078,252 / 7,050,436 (−27,816) | 7,080,088 / 7,052,096 (−27,992) |
| Free internal before / after shutdown | 107,499 / 144,223 (+36,724) | 109,591 / 146,335 (+36,744) |
| Largest internal block after shutdown | 34,816 | 40,960 |
| Free PSRAM after shutdown | 7,078,252 | 7,080,088 |
| Shutdown time | 1.5–1.6 ms | 1.5–1.6 ms |

Shutdown returned all PSRAM and all but about 300 B of internal memory. The largest contiguous internal block did not return to its pre-initialization size, as also seen with Wi-Fi. Total free heap overstates contiguous headroom.

Minimum sampled values at the dashboard's one-second samples, by phase:

| Phase | Central free / low-water / largest block | Peripheral free / low-water / largest block |
|---|---|---|
| BLE disabled | 131,723 / 88,464 / 57,344 | 132,579 / 89,320 / 59,392 |
| Initialized, idle | 96,087 / 53,476 / 31,744 | 96,943 / 54,332 / 31,744 |
| Scanning or advertising | 94,727 / 52,236 / 31,744 | 95,535 / 53,044 / 31,744 |
| Connected, idle | 94,655 / 52,236 / 31,744 | 96,895 / 53,044 / 31,744 |
| Connected, representative data | 94,655 / 52,224 / 31,744 | 95,259 / 52,768 / 31,744 |
| Connected, ten-minute endurance | 94,655 / 52,212 / 31,744 | 95,455 / 52,768 / 31,744 |
| Connected, stress | 91,719 / 49,572 / 31,744 | 92,399 / 49,908 / 31,744 |

Free PSRAM never fell below 7,049,716 B (central) and 7,051,944 B (peripheral); its largest block stayed at 6,946,816 B. An active connection and data transfer cost at most about 4.4 kB of additional internal memory beyond initialization. The lifetime internal low-water mark was 49,572 B (central) and 49,908 B (peripheral), reached during stress.

Attribution of internal memory, measured at the largest internal heap region at boot and at initialization:

| Contribution | Internal memory |
|---|---:|
| Two draw buffers reduced from 116 to 58 rows | +108,112 B returned |
| BLE controller and host linked, not started (static data and RAM-resident code) | about −40,700 B (central), −39,900 B (peripheral) |
| BLE initialization | −37,044 B |
| Connection and data transfer | up to about −4,400 B |

A radio-free endurance image with the same 58-row buffers (no Bluetooth or Wi-Fi linked) ran for 624.013 s with 625 consecutive full refreshes. It separates the buffer change from the radio:

| Metric, ten-minute endurance | Original, 116 rows | Radio-free, 58 rows | BLE central, 58 rows | BLE peripheral, 58 rows |
|---|---:|---:|---:|---:|
| Largest internal heap region at boot | 287,680 | 287,680 | 246,952 | 247,808 |
| Minimum sampled free internal | 73,939 | 182,483 | 94,655 | 95,455 |
| Internal low-water mark | 48,384 | 130,752 | 52,212 | 52,768 |
| Smallest largest internal block | 31,744 | 100,352 | 31,744 | 31,744 |
| Minimum sampled free PSRAM | 7,377,532 | 7,377,532 | 7,050,032 | 7,051,960 |
| Cool / Warm / Instrument median refresh (ms) | 50 / 50 / 76 | 52 / 52 / 86 | 54 / 54 / 88 | 52 / 52 / 86 |

Halving the buffers alone returns 108,544 B of sampled free internal heap and raises the largest block to 100,352 B, at a cost of 2 ms (Cool, Warm) and 10 ms (Instrument) of median refresh. A connected BLE image then uses 87,028–87,828 B of that sampled heap and 77,984–78,540 B of the low-water mark, and brings the largest block back to 31,744 B. With BLE linked but not started, sampled free internal heap was already 50,760 B (central) and 49,904 B (peripheral) below the radio-free image; this includes the diagnostic's own 8 kB worker stack. PSRAM use by BLE is about 327,500 B below the radio-free image, of which about 28,000 B is released at shutdown; the remainder matches the roughly 290–313 kB larger image, whose code and read-only data this configuration copies into PSRAM; that attribution was not measured directly.

## Dashboard performance

Full-panel refresh duration, median / p95 / maximum in milliseconds. Every one of the 1,613 (central) and 1,490 (peripheral) dashboard updates in the completed runs was followed by exactly one complete 466 × 466 refresh; none was skipped or late by a tick.

| Phase | Central: Cool, Warm, Instrument | Peripheral: Cool, Warm, Instrument |
|---|---|---|
| BLE disabled | 54 / 56 / 58, 54 / 56 / 56, 88 / 88 / 88 | 54 / 56 / 58, 54 / 56 / 56, 88 / 88 / 90 |
| Initialized | 52 / 60 / 60, 46 / 60 / 60, 80 / 92 / 92 | 52 / 60 / 60, 46 / 60 / 60, 80 / 92 / 92 |
| Scanning or advertising | 52 / 58 / 60, 52 / 60 / 60, 87 / 92 / 92 | 53 / 58 / 58, 53 / 60 / 60, 88 / 92 / 94 |
| Connected, idle | 46 / 60 / 60, 46 / 60 / 60, 88 / 88 / 90 | 52 / 60 / 60, 46 / 60 / 60, 82 / 92 / 92 |
| Connected, representative data | 52 / 60 / 60, 52 / 60 / 60, 88 / 92 / 94 | 54 / 60 / 62, 54 / 60 / 60, 88 / 94 / 94 |
| Connected, endurance | 54 / 60 / 60, 54 / 60 / 62, 88 / 92 / 94 | 52 / 58 / 60, 52 / 58 / 60, 86 / 92 / 94 |
| Connected, stress | 47 / 62 / 64, 50 / 64 / 64, 90 / 100 / 104 | 56 / 64 / 64, 57 / 64 / 68, 94 / 104 / 104 |

Within the same image, an active BLE link changed the median refresh by at most 2 ms relative to the BLE-disabled phase outside stress. Under stress the Instrument face rose from 88 ms to 90–94 ms median and from 88–90 ms to 104 ms maximum. The first dashboard refresh appeared 1.32 s on the boot log (0.719 s application uptime, 52 ms render) in both images, compared with 1.257 s for the ordinary image; BLE is not started at boot in the diagnostic.

## Endurance

| Check | Central | Peripheral |
|---|---|---|
| Connected duration | 656.005 s | 661.097 s |
| Consecutive full-panel refreshes | 657 | 662 |
| Faces, modes and units | All three faces and modes, metric and imperial | Same |
| Stale, unsupported, disconnected and expired-navigation labels | Verified from actual LVGL label text in all nine face/mode combinations | Same |
| Request/response and write exchanges initiated | 1,950 verified, 0 failed (650 text exchanges, 650 navigation writes, 217 echoes, 217 acknowledged writes, 216 reads) | 1,455 verified, 0 failed (661 navigation writes, 661 echoes, 133 reads) |
| Periodic streams | 656 telemetry and 656 keepalive notifications received by the board | 660 telemetry notifications received by Windows; 661 keepalives received by the board |
| Missing / duplicate / out of order / corrupt | 0 / 0 / 0 / 0 | 0 / 0 / 0 / 0 |
| Resets, watchdog events, allocation failures | 0 | 0 |

Equivalent dashboard positions are 396 ticks apart. Second-minus-first differences across the endurance phase:

| Resource | Central: pairs, minimum / median / maximum (B) | Peripheral: pairs, minimum / median / maximum (B) |
|---|---|---|
| Free internal | 261, −80 / 0 / +68 | 266, 0 / 0 / 0 |
| Largest internal block | 261, 0 / 0 / 0 | 266, 0 / 0 / 0 |
| Free PSRAM | 261, 0 / 0 / 0 | 266, 0 / 0 / 0 |
| Largest PSRAM block | 261, 0 / 0 / 0 | 266, 0 / 0 / 0 |

There is no indication of progressive consumption or fragmentation over ten minutes. Longer soak tests were not run.

## Failure handling

Every case used bounded waits (3 s per attribute request, 5 s scan, 5 s connect, 30 s pairing and authentication deadline, five recovery attempts with 1–8 s back-off). The dashboard refreshed once per second through every case and no reset occurred.

| Case | Role | Result | Evidence and kind of recovery |
|---|---|---|---|
| Unavailable GATT service | Central | PASS | Discovery of an unrelated identifier returned "not found"; the link stayed usable. |
| Unavailable GATT service | Peripheral | PASS | The Windows client found no service under an unrelated identifier. This is a peer-side check. |
| Notification subscription failure | Central | PASS | Subscribing to a characteristic without a configuration descriptor was reported and refused. |
| Notification subscription failure | Peripheral | PASS | Windows could not subscribe to the non-notifying characteristic. With no subscriber the board refused to notify and reported it. |
| Peer accepts a request but never replies | Central | PASS | Two text requests timed out after 2 s each; the link stayed up and the next exchanges passed. |
| Interrupted characteristic operation | Central | PASS | An unanswered read was abandoned after 3 s and the board dropped the link. Host-commanded reconnection with the retained bond then passed. |
| Interrupted characteristic operation | Peripheral | PASS | The client left during a notification burst after 1,143 frames. The batch ended, the link closed and advertising resumed autonomously. |
| Unexpected disconnection by the peer | Both | PASS | Windows ended the link when it removed its bond (central) and when the client departed (peripheral). The board cleared its state. |
| Peer forgot the bond | Central | PASS | Re-encryption was refused, the board requested no passkey it did not have, dropped the link, and a new passkey pairing then passed. |
| Connection rejection: wrong passkey | Both | PASS | Pairing failed on both ends in 0.4–0.5 s and the board terminated the link. |
| Connection rejection: unauthenticated client | Peripheral | PASS | A connected client that never paired was disconnected by the firmware at the 30 s deadline. |
| BLE shutdown and reinitialization | Both | PASS | Restart took 5.1 ms; a fresh pairing and exchange then passed. |
| Peer shutdown | Central | PASS | With the Windows service withdrawn, the firmware detected 3.0 s of keepalive silence and dropped the link. |
| Peer return, autonomous recovery | Central | PASS | With the peer absent, attempts 1–3 failed within their bounds; attempt 4 succeeded after the peer returned, 21.6 s after the loss, with no host command. |
| Peer return, host-commanded recovery | Both | PASS | Reconnection with the retained bond and a verified exchange. |
| Peer absent | Central | PASS | Scan ended after 5.0 s with nothing found; connect was refused without a known peer. |
| Supervision timeout from radio loss or range | Both | UNTESTED | Needs shielding or distance; not automated on this bench. |
| Bluetooth radio switched off at the peer | Both | UNTESTED | Would change the PC's Bluetooth configuration. Application shutdown was used instead. |

In the first central run the silence watchdog also tripped three times before the intended peer shutdown, and the firmware recovered autonomously each time in 3.5–3.9 s. No keepalive reached the board within 3 s on those occasions although the Windows stream was running. The hypothesis is that the Windows server waited on the record of a subscriber from before the board's radio restart; the test server now addresses only the current client. The supplementary fault run confirmed this: with that change the watchdog tripped once, 3.0 s after the last keepalive of the intended peer shutdown, and the firmware recovered autonomously on its second attempt, 9.6 s after the loss.

## Comparison with the baselines

Values for the original image and the Wi-Fi diagnostic are from PR #21 and PR #22. Percentages are relative to the Wi-Fi diagnostic, which shares the 58-row buffers; differences from the original image include the buffer change and are not attributable to a radio.

| Metric | Original MFD | Wi-Fi diagnostic | BLE central | BLE peripheral |
|---|---:|---:|---:|---:|
| Display-buffer height | 116 rows | 58 rows | 58 rows | 58 rows |
| Minimum sampled internal heap, endurance | 73,939 B | 99,059 B | 94,655 B (−4,404, −4.4%) | 95,455 B (−3,604, −3.6%) |
| Internal low-water mark, endurance | 48,384 B | 56,564 B | 52,212 B (−4,352, −7.7%) | 52,768 B (−3,796, −6.7%) |
| Smallest largest internal block | 31,744 B | 31,744 B | 31,744 B (0) | 31,744 B (0) |
| Minimum sampled free PSRAM | 7,377,532 B | 6,701,948 B | 7,050,032 B (+348,084, +5.2%) | 7,051,960 B (+350,012, +5.2%) |
| Cool median refresh | 50 ms | 54 ms | 54 ms (0) | 52 ms (−2) |
| Warm median refresh | 50 ms | 54 ms | 54 ms (0) | 52 ms (−2) |
| Instrument median refresh | 76 ms | 88 ms | 88 ms (0) | 86 ms (−2) |
| Firmware size | 1,111,968 B | 1,661,408 B | 1,425,200 B (−236,208, −14.2%) | 1,401,440 B (−259,968, −15.6%) |
| Largest internal heap region at boot | 287,680 B | 237,576 B | 246,952 B (+9,376) | 247,808 B (+10,232) |
| Radio initialization, internal heap | — | −47,016 B | −37,044 B | −37,044 B |
| Radio initialization, PSRAM | — | −63,376 B | −27,816 B | −27,992 B |
| Radio initialization time | — | 3.0 ms | 40.9 ms first, 5.1 ms repeat | 36.9 ms first, 5.1 ms repeat |
| Unexpected resets during completed endurance | 0 | 0 | 0 | 0 |

Against the original image, the BLE endurance minimum of sampled free internal heap is 20,716 B higher (central) and 21,516 B higher (peripheral). That is the net of 108,112 B returned by the smaller buffers and about 87,000 B consumed by linked and running BLE. BLE with the host in PSRAM uses less internal and external memory than the Wi-Fi diagnostic and a smaller image. In both radio diagnostics the smallest largest internal block is the same 31,744 B as in the original image, so contiguous internal memory is no better than before the buffers were halved.

The diagnostic uses 45.3% (central) and 44.6% (peripheral) of the 3 MiB application partition.

## Implications

- **OBD request/response telemetry.** Text exchanges with chunked replies completed 100% at 1 and 5 Hz with a 66–86 ms median and 115–135 ms p95 at the peer's 50–60 ms interval. Three or four serialized requests per second fit that budget; ten do not unless the adapter accepts a shorter interval. As central the board chooses the initial interval, but the Windows peer changed it, and an adapter may also. The adapter's own ECU wait is additional and unmeasured. Suitability with the delivered Vgate adapter remains gated by #2 and #15.
- **Phone navigation.** Twenty-byte instruction writes completed 100% at 1 and 5 Hz. Acknowledged writes took 53–120 ms median and up to 360 ms. This supports the proposed one-snapshot-per-second contract with margin. iOS chooses its own connection parameters and background behavior; neither was tested.
- **Simultaneous central and peripheral.** One role left 91,719–92,399 B free internally at the worst sample, a 49,572 B low-water mark and a 31,744 B largest block. A second connection adds controller and host state that was not measured. The central image already carries the peripheral code, so the static cost is largely paid; the dynamic cost and scheduling are UNTESTED. This does not show that concurrent roles work.
- **Concurrent BLE and Wi-Fi.** The two initializations cost 37,044 B and 47,016 B of internal heap when measured separately, and each image alone already reduces the largest block to 31,744–40,960 B. Both radios in one image would also add both static footprints. Whether the two fit together with the 58-row buffers, and how coexistence affects latency, is UNTESTED and should not be assumed.
- **Display buffers.** A radio image cannot use the 116-row buffers. The 58-row buffers cost 4 ms (Cool, Warm) and 12 ms (Instrument) of median refresh in PR #22 and are sufficient for one radio. The smallest largest block of 31,744 B, not total free heap, is now the tightest figure. Further buffer or renderer work is justified only if a concurrent-radio measurement shows an allocation failure; none was observed here.

## Limitations and blockers

- All results use one Windows 11 PC at short range on a desk. No Vgate adapter, iPhone or Android device was tested. Adapter GATT layout, pairing model and timing remain open under #15; iOS behavior under #7.
- Simultaneous central and peripheral operation, concurrent BLE and Wi-Fi, 2M or coded PHY selection, extended advertising, more than one bond, and privacy with resolvable addresses were UNTESTED.
- Range, RF interference, on-bike operation, supervision-timeout recovery and soak tests longer than eleven minutes were UNTESTED.
- One-way notification latency and current consumption were not measured.
- Internal NimBLE host allocation, and BLE with 116-row buffers under any further linker changes, were not measured.
- The cause of the central-only failure against Windows was inferred from behavior, not from an air trace.
- The diagnostic authorizes its peer by a provisioned identifier and passkey over USB. A product needs its own pairing window, bond storage and bond-reset design.

## Evidence, restoration and validation

The [numerical captures](../../evidence/ble) contain allowlisted categorical and numeric fields from the completed runs: `dashboard.csv`, `memory.csv`, `link.csv`, `exchange.csv` and `batch.csv`, with run labels `central`, `peripheral`, `central_long_writes` and `central_faults`. Rows from the Windows side have a zero board timestamp. Private captures, boot logs and binaries stay outside the repository.

| Image | Size | SHA-256 |
|---|---:|---|
| BLE central diagnostic | 1,425,200 B | `ac69888f69a4b28ae8c58df3b13b6fc6b2b4ac11bb5e300d765c600e2ba79c33` |
| BLE peripheral diagnostic | 1,401,440 B | `c76bd2a4fb841ec8ff6f48379aaae1f87dc02a10e9cfa787d4fa78152d095008` |
| 58-row radio-free endurance baseline | 1,113,536 B | `96d08c754a5bf1a4903c31a7d602ac4b311b08e78dc4eb51ba595e3c8beeaa0b` |

The first capture of the radio-free baseline lacked one refresh log line and was discarded; the repeated capture is the one reported, with a partial pre-reset line removed before verification. `baseline-58-row.csv` holds it.

**Restoration and cleanup — PASS.** The ordinary 1,111,968 B dashboard binary (SHA-256 `128440f6b193b5cc490a3335eacb31fbbe313b33c944b494a133f8dc199e7676`) was written back to 0x10000 and the flash contents verified against it. The restored USB capture showed steps 0 through 17, a wrap to 0 and continuation to 7, with the first dashboard at 1.257 s on the boot log. Only the application partition was written during qualification; the bootloader, partition table, NVS, eFuses, secure boot and flash encryption were not touched, and the factory backup was not used. No bench process remained. One unpaired `MFD-BLE-BENCH` device entry was left in Windows after the last run and was removed by hand; the controller's cleanup now unpairs unconditionally, a change that was not re-exercised on hardware. No bench device remains in the Windows Bluetooth device list.

**Automated validation.** Run locally: 26 BLE protocol and failure-handling tests and the 10 existing Wi-Fi tests passed; the firmware framing test passed under gcc in the pinned container; the interactive (1,111,968 B), radio-free 58-row, Wi-Fi diagnostic (1,661,424 B from this branch, 16 B larger than the PR #22 build) and both BLE diagnostic images built with the pinned dependencies. The embedded workflow now also builds both BLE images and runs the BLE protocol tests; hosted results are recorded on the pull request.
