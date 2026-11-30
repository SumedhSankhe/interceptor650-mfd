# Concurrent Bluetooth LE qualification

Status: test plan pre-registered on 2026-11-30 (Pacific) before any qualification run. Feasibility probes on the same day are recorded below. Results follow in later sections.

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
