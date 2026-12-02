# Vgate adapter and diagnostic cable: bench identification (off-bike)

Date: 2026-12-02 UTC (2026-12-01 Pacific), owner at the bench. Scope: #2 (cable and adapter identity) and #15 (BLE transport). Nothing was connected to the motorcycle and no ECU was present. The only data sent to the adapter were its own identity commands. This record identifies the delivered parts and their BLE transport. It does **not** verify the motorcycle's diagnostic pinout, protocol, PIDs or any ECU value.

## Summary

- **Adapter:** Vgate iCar Pro, label variant **BLE 4.0** (owner read). It advertises as `IOS-Vlink` with service `0x18F0`. Its BLE module reports Feasycom FSC-BT826N, hardware 1.2, software 5.4.2 (2019-08-19). The ELM side reports `ELM327 v2.3`.
- **Transport:** commands written to `0x2AF1` are answered on `0x2AF0` (notify), echoed, and terminated by the `>` prompt. Replies took 34–46 ms. A connection without pairing could discover services and exchange identity commands. MTU 247.
- **Cable:** the OBD-II female to 6-position cable connects five of its six bike-side terminals to OBD pins 4+5, 6, 7, 14 and 16. Terminal 4 connects to nothing.
- **Bench power:** the adapter ran from a bench supply through the cable's bike-side terminals and reported 11.0 V input while the supply displayed 11.9 V. Current was not measured (the supply has no current display).

## Parts

| Item | Observed | Source |
|---|---|---|
| Adapter | Vgate iCar Pro, "OBDII Diagnostic Interface", label variant BLE 4.0 | Housing print; label read by the owner (serial number and address not recorded here) |
| Cable | OBD-II 16-position female to white 6-position (2 × 3) bike-side connector, no molded numbers on either face | Owner photos (kept privately) |

## Cable continuity (unpowered)

Method: multimeter continuity (beep), checked first by touching the probes together. One probe was held in each OBD socket in turn; the other touched all six white terminals.

**Bench numbering, not the manufacturer's:**
- **White connector:** viewed from the mating face with the latch at the bottom, top row 1–3 and bottom row 4–6, left to right. All six cavities hold a metal terminal.
- **OBD female:** standard J1962 numbering by shape. Viewed from the mating face with the wider edge on top (confirmed by the owner), top row 1–8 and bottom row 9–16, left to right.

| OBD socket | White terminal |
|---|---|
| 4 | 1 |
| 5 | 1 |
| 6 | 5 |
| 7 | 3 |
| 14 | 2 |
| 16 | 6 |
| 1, 2, 3, 8, 9, 10, 11, 12, 13, 15 | none |
| none | 4 |

Every OBD socket beeped on at most one white terminal, so no two of the wired terminals are shorted together. Sockets 4 and 5 both reach terminal 1. Terminal 4 beeped on no OBD socket and on no other white terminal; that it has no wire behind it is an inference.

On the OBD side, J1962 assigns 16 to battery +, 4 and 5 to chassis and signal ground, 6 and 14 to CAN high and low, and 7 to K-line. What the motorcycle's six-position socket carries on each terminal is **not** established here. [Diagnostics](diagnostics.md) records that socket as six positions with five wires; matching those five wires to these five terminals needs measurement on the bike (#2).

## Bench power

1. The supply output was set to 12 V with nothing connected; its display then read 11.9 V.
2. Male jumper wires were pushed into white terminals 6 (+) and 1 (−) and connected with mini grabbers; polarity follows the continuity map (terminal 6 to OBD 16, terminal 1 to OBD 4/5). The adapter was plugged into the OBD end.
3. With the output on, the adapter's light came on.

The owner set the supply's current limit. No current figure is recorded, because the supply displays voltage only.

## BLE identification

All steps used `tools/ble/vgate_probe.py` (or the scratch scripts it consolidates) on the bench PC: Windows 11, Python 3.13, bleak 3.1.0. Raw logs, including device addresses, are kept privately.

1. **Scan.** A 12 s scan ending at 04:13:33 UTC saw an advertiser `IOS-Vlink` advertising service `0x18F0` at −70 dBm. With the supply output off, a 12 s scan starting at 04:13:59 UTC no longer saw it. With power restored it returned, which identifies it as this adapter.
2. **GATT layout** (connected at 04:14:46 UTC, no pairing prompt, MTU 247):

   | Service | Characteristic | Properties |
   |---|---|---|
   | `0x1800` Generic Access | `0x2A00`, `0x2A01` | read |
   | `0x1801` Generic Attribute | `0x2A05` | read |
   | `0x18F0` | `0x2AF0` | notify, indicate (CCCD `0x2902`) |
   | `0x18F0` | `0x2AF1` | write, write without response |
   | `0x180A` Device Information | `0x2A24`, `0x2A25`, `0x2A27`, `0x2A28`, `0x2A29` | read |
   | `e7810a71-73ae-499d-8c15-faa9aef0c3f2` | `bef8d6c9-9c21-4c9e-b632-bd58c1009f9f` | read, write, write without response, notify, indicate (CCCD) |

   Device Information read (serial number `0x2A25` not read): manufacturer `Feasycom`, model `FSC-BT826N`, hardware `1.2`, software `5.4.2,20190819`. These identify the BLE module inside the adapter.
3. **Identity commands.** After subscribing to `0x2AF0`, each command was sent to `0x2AF1` with write-with-response, CR-terminated. Two runs gave the same replies:

   | Command | Reply (after echo) | Time to prompt, run 1 (04:15:47 UTC) | Run 2 (04:18:00 UTC) |
   |---|---|---|---|
   | `ATI` | `ELM327 v2.3` | 45 ms | 44 ms |
   | `AT@1` | `OBDII to RS232 Interpreter` | 46 ms | 34 ms |
   | `ATRV` | `11.0V` | 44 ms | 44 ms |

   Replies arrive as notification chunks: the echo (`ATI\r`) arrived in a separate chunk from the reply and prompt (`ELM327 v2.3\r\r>`). The adapter's echo is on by default.

## Comparison with the desk research

The [BLE transport research](research/phase-2-ble-diagnostics.md#vgate-gatt) cited one report of `0x18F0`/`0x2AF0`/`0x2AF1`, and a second report of an `IOS-Vlink` using the `e7810a71…` service. This unit exposes **both**. That the `0x18F0` pair carries ELM327 traffic is verified here. The role of the `e7810a71…` service was not exercised; it may be the BLE module's own channel (inference) and should be left alone until its purpose is known.

## Limits and open items

- **ATRV against the supply.** `ATRV` read 11.0 V while the supply displayed 11.9 V. Whether the 0.9 V is drop in the cable, jumpers and adapter input, or the ELM327's measurement accuracy, was not separated (a meter at the OBD socket under power would). No calibration command (`ATCV`) was sent.
- **Not tested:** pairing or bonding requirements for the ELM channel beyond these reads; adapter sleep and wake; behaviour on power loss; protocol search and any OBD request; the ESP32 as client (next).
- **Echo and formatting.** Echo is on by default. A provider will set its own echo, linefeed and header options at session start (`ATE0`, `ATL0`, ...), per the research plan. Those are adapter settings, not ECU commands.

## Board as client: approved plan (pre-registered)

Approved by the owner on 2026-12-01 Pacific (2026-12-02 UTC), before any board run. A missed threshold is FAIL.

**Image.** A bench-only image (`MFD_VGATE_BENCH`): BLE central only, no Wi-Fi and no phone link.
- It finds the adapter by its advertised service `0x18F0`, subscribes to `0x2AF0`, and writes to `0x2AF1` only from a fixed allowlist: `ATI` and `AT@1` once per connection, then `ATRV` once per second.
- It never sends a reset, a protocol setting, a calibration or an OBD request.
- Each `ATRV` value goes into the real application as a voltage reading with source **Adapter**. The dashboard's voltage tile shows it, and it goes stale 3 s after the last value. Oil, intake and RPM stay missing; no mock data is shown.
- The board scans until it finds the adapter, whichever powers up first, and scans again after any loss.
- It keeps the stuck-connect watchdog from the coexistence image.
- Liveness: after 3 consecutive `ATRV` timeouts (2 s each), the board drops the link and reconnects.

**Cases.** Each is run more than once. The adapter is on the bench supply and the board on USB.

1. Board first: board running, then the adapter powered on.
2. Adapter first: adapter on, then the board reset.
3. Adapter power cycle: connected, then the supply off for 30 s and back on.
4. Board reset: connected, then the board alone reset.
5. Voltage sweep: 11.0, 12.0, 12.5, 13.0, 13.5, 14.0 and 14.5 V, then back down the same steps, holding each 15 s. The ceiling is 14.5 V (owner), because no input rating for the adapter is documented. At each step: the supply display, a multimeter across terminals 6 and 1, the `ATRV` reply and the board's tile.

**Pass criteria.**
- **Cases 1–4:**
  - Connected and the `ATI` reply received within 30 s of both being powered, with no human action.
  - The voltage tile shows a value within 5 s of the connection and refreshes about once per second.
  - When the adapter loses power, the tile goes stale within 4 s and never keeps the last value.
- **All cases:** zero resets or aborts, and the dashboard keeps running.
- **Case 5:** judged that the tile equals the `ATRV` value at every step, with no reset and no stale state while the adapter is powered. Recorded, not judged: `ATRV` against the multimeter (the adapter's own accuracy).

Clarifications added after the image review, before any board run:
- **"Equals" means at the tile's one decimal place.** The adapter has answered with one decimal in every read so far (`11.0V`). A two-decimal reply would be rounded by the tile, and would be reported as such.
- **"Central only" describes behaviour.** The bench configuration compiles the peripheral role in, as the earlier central bench did, but the image never advertises.

**Frozen image** (2026-12-02 UTC, before the first board run). Any source change voids the freeze.
- Source: commit `71ba928`, reviewed independently twice. The first review's findings and the second review's two optional guards were applied before the freeze.
- Build: `espressif/idf:v5.5.6`, Waveshare checkout `39154b69`, `sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-central.defaults`, options `-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_VGATE_BENCH=ON` (resolved: one 58-row draw buffer; NimBLE central, GATT client, one connection, no NVS bonds).
- App: 1,182,576 B, SHA-256 `9da9e05df9454165cb11cc9ce56cf0fef7fcc665bc2ceb7013443e53cc9aa0e9`.
- **ELF SHA-256 `bef3d62d65ed2d30b38d4e9eb296e4143ef3776601b3f6541d279f95373f0375`.**
- The image neither initialises nor writes NVS.

## Reproduction

~~~sh
python tools/ble/vgate_probe.py scan     PRIVATE/vgate/<date>/scan.jsonl
python tools/ble/vgate_probe.py gatt     PRIVATE/vgate/<date>/gatt.jsonl
python tools/ble/vgate_probe.py identity PRIVATE/vgate/<date>/identity.jsonl
~~~
