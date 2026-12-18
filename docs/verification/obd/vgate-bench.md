# Vgate adapter and diagnostic cable: bench identification (off-bike)

Date: 2026-12-02 UTC (2026-12-01 Pacific), owner at the bench. Scope: #2 (cable and adapter identity) and #15 (BLE transport). Nothing was connected to the motorcycle and no ECU was present. The only data sent to the adapter were its own identity commands. This record identifies the delivered parts and their BLE transport. It does **not** verify the motorcycle's diagnostic pinout, protocol, PIDs or any ECU value. The exception is the [on-bike PID discovery results](#on-bike-pid-discovery-results-2026-12-02-utc) at the end, recorded later the same day.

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

On the OBD side, J1962 assigns 16 to battery +, 4 and 5 to chassis and signal ground, 6 and 14 to CAN high and low, and 7 to K-line. What the motorcycle's six-position socket carries on each terminal is **not** established here. [Diagnostics](../../diagnostics.md) records that socket as six positions with five wires; matching those five wires to these five terminals needs measurement on the bike (#2).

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

The [BLE transport research](../../research/phase-2-ble-diagnostics.md#vgate-gatt) cited one report of `0x18F0`/`0x2AF0`/`0x2AF1`, and a second report of an `IOS-Vlink` using the `e7810a71…` service. This unit exposes **both**. That the `0x18F0` pair carries ELM327 traffic is verified here. The role of the `e7810a71…` service was not exercised; it may be the BLE module's own channel (inference) and should be left alone until its purpose is known.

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

## Board as client: results (2026-12-02 UTC)

The owner was at the bench, with the adapter on the bench supply. The board ran the frozen image (ELF `bef3d62d6…` in every boot). Before flashing, `nvs` and the app region were backed up; both matched the known restored state. Parsed evidence and the plot are in `docs/evidence/2026-12-02-vgate-board/` (`runs.json`, `sweep.svg`). Raw logs are kept privately. A second reviewer recomputed the figures below from the raw logs, and its corrections were applied.

Owner and operator notes that are not in the raw logs are marked *(note)*.

### Summary

- **Automatic connection works in both power orders.**
  - Board first: `ATI` came about 17.4 s and 12.3 s after the owner was asked to switch the adapter on *(note: ask times 04:45:15 and 04:50:48 UTC)*. These are upper bounds on the time from power-on to `ATI`. In C1-02 the PC saw the adapter's first advertisement 1.0–1.3 s before `ATI`.
  - Adapter first: board resets with the adapter already on reached `ATI` 4.6–5.4 s after the board's boot (C2-01, C2-02, C3-01, C3-02). A true board power cycle (power-on reset) reached `ATI` at 3.6 s and showed the voltage at 4.2 s.
- **The voltage tile always matched the adapter.** In all runs, 2,474 dashboard frames showed an adapter value after a logged reading, and every one equalled the latest `ATRV` reading. Readings came every 0.94–1.04 s.
- **On adapter power loss the tile went stale 3.15 s after the last reading**, and the board reconnected by itself when power returned.
  - Power was lost between the last reply and the next request, so the stale delay after power loss was about 2.2–3.15 s.
- **The adapter reads lower than the supply.** It read 11.0 V with the supply display at 11.9 V, and a maximum of 13.4 V with the supply at 14.5 V *(note)*. The tile shows the adapter's value unchanged. The cause, and whether it is a scale or an offset error, are open (below).
- **Stability:**
  - No resets other than the planned capture resets and the owner's power cycle, and no aborts or asserts.
  - No timeouts or mismatched replies, except one timeout and two write failures at the moment of the adapter power loss.
  - The supervisor stack kept at least 3,416 B free.
  - After connecting, sampled free internal heap stayed at or above 172,227 B. The heap low-water mark, 127,636 B, was reached during start-up in every boot and did not move afterwards.

### Runs

Board times are ms since the board's own boot. "Ready" is the link after the subscription; "tile" is the first dashboard frame showing an adapter value.

| Run | Case | Adapter found | Ready | `ATI` | Tile | `ATRV` replies / timeouts | Frames tile = `ATRV` | Result |
|---|---|---|---|---|---|---|---|---|
| C1-01 | 1, board first | 31,647 | 32,676 | 32,780 | 33,240 | 118 / 0 | 235 / 235 | PASS |
| C1-02 | 1, board first | 15,792 | 16,876 | 16,996 | 17,239 | 103 / 0 | 207 / 207 | PASS |
| C2-01 | 2, adapter first (board reset while connected) | 3,168 | 4,526 | 4,635 | 5,239 | 56 / 0 | 111 / 111 | PASS |
| C2-02 | 2, adapter first (board reset while connected) | 3,480 | 4,626 | 4,734 | 5,239 | 56 / 0 | 111 / 111 | PASS |
| C3-01 | 3, adapter power cycle | 3,622; again 121,465 | 5,326; again 122,526 | 5,435; again 122,639 | 5,739; again 123,239 | 116 / 1 | 235 / 235 | Stale and reconnect: met. 30 s: not shown |
| C3-02 | 3, second repetition | 3,167 | 4,676 | 4,834 | 5,240 | 236 / 0 (in the capture) | 471 / 471 | Not run as a fault: stopped by the owner before the power cycle. About 236 s connected in the capture, and still connected at 255 s |
| C2B-01 | 2b, board power cycle (added by the owner) | 1,945 | 3,478 | 3,636 | 4,242 | 118 / 0 | 235 / 235 | PASS |
| C5-01 | 5, voltage sweep (procedure changed by the owner) | (connected since C2B-01) | — | — | — | 428 / 0 | 854 / 854 | PASS (judged part) |

How each case was timed:

- **Case 1:**
  - C1-01: `ATI` at about 04:45:32.4–32.7 UTC (capture start plus board time).
  - C1-02: `ATI` at 04:51:00.2–00.5. The PC listener saw the first advertisement at 04:50:59.17, and the board found the adapter within about 0.2 s of that.
- **Case 3** (C3-01):
  - The adapter answered at 62,587 ms. The next request timed out at 65,567 ms; it was a write failure (status 7) at the moment the link dropped.
  - The tile was stale from 65,738 ms. The link dropped with reason `0x208` (supervision timeout) at 65,836 ms.
  - The tile then stayed stale in all 115 frames until the reconnection; it never showed an old value.
  - The owner was asked to wait about 20 s *(note)*. The board scanned until the adapter returned, about 56 s after the power-off rather than the planned 30 s. When power returned is not known well enough to judge the 30 s criterion.
- **Case 4** (board reset while connected) is covered by C2-01, C2-02, C3-01 and C3-02: in each, the board was connected from the previous run when the capture reset it.
- **Case 2b** (C2B-01):
  - The owner unplugged the board's USB; the port was gone from 05:03:03.9 to 05:03:24.5 UTC, about 20.6 s.
  - The board logged reset reason 1 (power-on). Its captured log starts at 548 ms, because the boot ROM output was lost while USB re-enumerated.
  - The log begins with the tail of the C3-02 boot; that tail is not counted here.

### Voltage sweep (case 5)

The owner changed the procedure before running it. The supply was swept by hand, without reported steps, and the board logged every `ATRV` reading; the plot is drawn from the log against board time. Owner reports *(note)*: the highest setting was 14.5 V, the supply display and the multimeter (across white terminals 6 and 1) agreed throughout the sweep, and the board showed lower values.

- **Readings:** 428, from 8.7 V to 13.4 V as the adapter measured them. The sweep went below the planned 11.0 V floor; the adapter kept answering at 8.7 V.
- **Tile:**
  - Equal to the latest reading in 854 of 854 comparable frames. In all, 856 frames: one came before the first logged reading, and one is a log line spliced at the start of the no-reset capture.
  - Never stale, with no reconnect and no timeout.
  - The status counters show 550 requests sent and 550 answered, but they count from the C2B-01 boot. About 430 of those requests fall in the sweep capture.
- **Capture end:** the capture was stopped by the operator once the sweep was over, at about 554 s board time.

| Supply | Adapter `ATRV` | Difference | Ratio |
|---|---|---|---|
| 11.9 V, supply display only (identification, 04:15 UTC; no meter reading) | 11.0 V | 0.9 V | 0.924 |
| 14.5 V, owner-reported maximum *(note)* | 13.4 V, adapter maximum | 1.1 V | 0.924 |

**The cause of the gap is open.**
- Both points have the same ratio, which would fit a scale error of about 7.6 %.
- With 0.1 V resolution on both instruments, the differences could be 0.8–1.0 V and 1.0–1.2 V, so a constant drop of about 1 V fits them as well.
- The 14.5 V and 13.4 V figures are paired by their maxima, not by time.
- The meter sat at the bike-side terminals, so a drop in the cable, the OBD socket or the adapter's input is not excluded.
- Several recorded setpoints, with a meter reading at the OBD socket, would separate these explanations.

**Consequence:** a 14.5 V charging voltage would show about 1 V low and could look like undercharging. Before the tile is used for charging decisions, the owner decides on one of these, and any correction is labelled as such:
- a correction measured on this bench;
- adapter calibration (`ATCV`, which writes an adapter setting);
- the ECU's own voltage reading, which depends on #2.

**Owner decision, 2026-12-02 (after this run):** the ECU option fell away because the motorcycle does not support `0142`. The tile will show `ATRV + 1.0 V`, labelled as corrected adapter voltage. Raw `ATRV` stays available for logs and recordings, and no adapter setting is written. See [ADR-016](../../adr/README.md). The results above are unchanged.

### Verdict

| Criterion | Result |
|---|---|
| Connected and `ATI` within 30 s, no human action (cases 1, 2, 2b, 4) | PASS in C1-01, C1-02, C2-01, C2-02, C3-01's first connection, C3-02 and C2B-01 |
| Connected and `ATI` within 30 s of power return (case 3) | Not shown: one run, return time not measured |
| Tile value within 5 s of connection; about 1 Hz refresh | PASS in every run (0.36–0.76 s after ready; intervals 0.94–1.04 s) |
| Stale within 4 s of power loss, never the old value | PASS (C3-01: 3.15 s after the last reading, so about 2.2–3.15 s after power loss; stale throughout the outage) |
| Zero resets or aborts; dashboard running | PASS (only the planned capture resets and the owner's power cycle) |
| Case 5: tile equals `ATRV`, no stale while powered | PASS (854 of 854) |
| Case 5: `ATRV` against the meter | Not recorded per step (deviation); two owner-reported points, see above |

Deviations, all at the owner's direction:
- **Case 3:** one repetition instead of several; the second was stopped as not adding value. The outage lasted about 56 s instead of 30 s.
- **Case 4:** satisfied by board resets in the case 2 and 3 runs, not by separate runs.
- **Case 2b:** added, and run once.
- **Case 5:** run once, as a continuous logged sweep without per-step meter readings, and it went below the planned 11.0 V floor.

Other limits:
- The adapter's exact power-on time was observed only in C1-02, through the PC listener.
- The listener entries with RSSI −127 arrived exactly 60 s after a real appearance; they are probably cached reports (inference).
- The two no-reset captures (C2B-01, C5-01) start mid-line. Those spliced lines were excluded from the comparison; `runs.json` keeps them.

### Restoration

**PASS.** The session backups were written back and read back byte-identical (app `40804f6d…`, `nvs` `0d2f21da…`). The ordinary dashboard booted (ELF `9397c4fe2…`, `first_dashboard_ms=1260`) and ran timeline steps 0–17.

## Reproduction

~~~sh
python tools/ble/vgate_probe.py scan     PRIVATE/vgate/<date>/scan.jsonl
python tools/ble/vgate_probe.py gatt     PRIVATE/vgate/<date>/gatt.jsonl
python tools/ble/vgate_probe.py identity PRIVATE/vgate/<date>/identity.jsonl
~~~

## On-bike PID discovery: procedure (#2, #15)

Procedure as written before the first run. Results are in [On-bike PID discovery: results](#on-bike-pid-discovery-results-2026-12-02-utc) below; that run used macOS and reached the ECU. Record results, with raw replies and UTC times, as a new dated section of this record or the #2 diagnostic record, not in this procedure.

**What it sends.** The allowlist lives in `tools/ble/obd_discovery.py` and is checked before every write. Anything else, including a typo, is refused before a byte is written.

- Adapter: `ATI`, `AT@1`, `ATRV`, then `ATE0`, `ATL0`, `ATS1`, `ATH1`. No `ATZ`, `ATSP`, `ATTP`, `ATWS`, `ATCV` or any other command that resets or stores adapter settings. The adapter keeps its default automatic protocol search.
- ECU: `0100` first, with an 8 s deadline for the protocol search. Then `ATDP` and `ATDPN`; the summary records whether they followed a valid ECU reply. If `0100` gets no valid reply, the run stops there.
- Each further Mode 01 bitmap (`0120` … `01C0`) only when some responder's previous bitmap sets its last bit.
- Then exactly one read of each priority PID that some responder advertises: `010C`, `015C`, `010F`, `0142`, `0105`, `010B`, `0111`, `010D`, `0104`, `010E`, `0106`, `0107`, `012F`, `011F`. A final `ATRV` follows.
- With `--mode09-bitmap` only, `0900` (the Mode 09 support bitmap). The VIN request `0902` is refused, as are trouble-code reads and clears (Modes 03, 04, 07, 0A), Mode 08, and services 2F, 31, 3B and every other write or actuator service.

**How it waits.** One request at a time. After a missed deadline (2 s, except `0100`), the reply is marked `timeout` and invalidated. The tool then waits up to one more deadline for the prompt without sending anything. If the prompt never comes, a BLE write fails, or the link drops, the run stops and still writes its `summary` record.

**What counts as evidence.** A reply is used only if its prompt arrived within the deadline and the reply buffer did not overflow. A late or overflowed reply keeps its raw lines in the log. It never adds supported PIDs, never selects a later request and never yields a value. The run sends no ECU request unless `ATE0`, `ATL0`, `ATS1` and `ATH1` all return `OK` in time, because without headers responders cannot be told apart. `0100` counts as a valid ECU reply only when at least one responder returns a correctly decoded four-byte bitmap.

**What it records.** The private JSON-lines log gets every raw notification chunk, each reply's lines and its status lines (`SEARCHING...`, `BUS INIT`), adapter errors (`NO DATA`, `UNABLE TO CONNECT`, `?`, ...), timeouts, and a final `summary` record:

- supported PIDs per responder header (for example `7E8`, `7E9`), kept apart;
- each priority PID marked `ok` (decoded value with unit), `unsupported` (bitmap read, bit clear), `range_not_read`, `no_data`, `timeout`, `error` or `malformed`;
- `ATRV`, labelled as adapter input at start and end. This is a separate quantity from `0142`, the ECU's module voltage.

**Before the run**

1. Board: power it off, or run the ordinary dashboard image. The adapter accepts one BLE connection, and the `MFD_VGATE_BENCH` and `MFD_VGATE_CTS_BENCH` images would take it. Close any phone OBD app too.
2. Bike stationary, on its stand, in a ventilated place. Key ON, engine **off**, for the first run. Follow the electrical clearance for the diagnostic socket and cable in #2 before mating the adapter.
3. Keep logs in a private folder outside the repository. They contain the adapter's BLE identifier and ECU replies.

**macOS setup (one time, untested)**

~~~sh
cd interceptor650-mfd
python3 -m venv ~/.venvs/mfd-ble
source ~/.venvs/mfd-ble/bin/activate
pip install bleak==3.1.0
mkdir -p ~/mfd-private/vgate
~~~

macOS asks for Bluetooth permission for the terminal app (Terminal, iTerm, ...) on the first scan. Allow it. If it was refused earlier, enable the terminal app under System Settings > Privacy & Security > Bluetooth and restart the terminal. On macOS bleak reports a CoreBluetooth device UUID in place of the adapter's MAC address. The console shows only its hash.

**Run** (key ON, engine off)

~~~sh
python3 tools/ble/vgate_probe.py pids ~/mfd-private/vgate/$(date -u +%Y%m%dT%H%M%SZ)-pids-key-on.jsonl
~~~

Optionally repeat once at idle, still stationary, with a new log name (`-pids-idle`), to see RPM and temperatures change. Add `--mode09-bitmap` only if the Mode 09 support bitmap is wanted. Note the ignition/engine state, ambient conditions and anything unusual next to each log name.

## On-bike PID discovery: results (2026-12-02 UTC)

The owner ran `tools/ble/vgate_probe.py pids` at the motorcycle from a MacBook, following the procedure above. This is the first contact with the target ECU. Raw JSON-lines logs are kept privately; the frames and values below are copied from them. Owner notes that are not in the logs are marked *(note)*.

**Setting**

- Host: macOS, Python 3.14, `bleak` 3.1.0 (CoreBluetooth). The checkout was a fresh clone of `main` on 2026-12-02; its exact commit was not recorded *(note)*. `python3 -m unittest discover -s tools/ble` ran 76 tests, OK, on that host *(note)*.
- Bike stationary on its stand. Waveshare board off. The cable was mated to the motorcycle's diagnostic socket and the adapter to the cable.
- **Not done:** no meter readings were taken at the socket or the cable's OBD end *(note)*, and ambient temperature was not recorded. The socket pinout is therefore shown to work in use (adapter powered, ECU answering over CAN) but is **not metered**.

**Runs**

| UTC | Log | Conditions | Result |
|---|---|---|---|
| 17:35:30 | `dry-scan` | Bench supply, no ECU | `IOS-Vlink` found, service `0x18F0`, RSSI −41 dBm |
| 17:35:46 | `dry-identity` | Bench supply, no ECU | `ELM327 v2.3`, `OBDII to RS232 Interpreter`, `ATRV` 11.1 V |
| 17:35:48 | `dry-pids-no-ecu` | Bench supply, no ECU | Setup OK; `0100` → `SEARCHING...`, `UNABLE TO CONNECT` after 5,608 ms; stopped as designed |
| 17:37:47 | `20261202T173747Z-pids-key-on` | **Bench supply, no ECU** *(note: named key-on in error)* | Same as the dry run (5,609 ms). Echo was already off, consistent with no power loss since 17:35:48 |
| 17:55:21 | `20261202T175521Z-pids-key-on` | Bike, key ON, engine off | **ECU answered.** Adapter freshly powered (echo on) |
| 17:55:51 | `20261202T175551Z-pids-idle` | Bike, engine idling | ECU answered |
| 17:57:11 | `20261202T175711Z-pids-idle` | Bike, engine idling | ECU answered |
| 17:59:46 | `20261202T175946Z-scan-key-off` | Bike, key OFF, after the relay click below | Ran `pids`, not `scan`: `IOS-Vlink not found` within the 15 s search. The log holds only its `start` line, because the tool exits on "not found" without logging |

**Protocol and responder**

- `ATDP` `AUTO, ISO 15765-4 (CAN 11/500)`, `ATDPN` `A6`, recorded after a valid ECU reply (`after_valid_ecu_reply: true`) in all three bike runs.
- One responder, header `7E8`. No other responder appeared.

**Supported PIDs** (`7E8`, identical in all three bike runs)

| Request | Raw frame | Bitmap |
|---|---|---|
| `0100` | `7E8 06 41 00 B7 BE C0 11` | `B7BEC011` |
| `0120` | `7E8 06 41 20 80 00 00 01` | `80000001` |
| `0140` | `7E8 06 41 40 00 00 00 10` | `00000010` |

Decoded: `0101 0103 0104 0106 0107 0108 0109 010B 010C 010D 010E 010F 0111 0112 011C 0121 015C` (plus the range bits `0120`, `0140`). `0160` was not requested because bit `0160` is clear.

These three bitmaps are identical to the independent 2019 Interceptor capture cited in [phase-2-ecu.md](../../research/phase-2-ecu.md), which is now confirmed on this motorcycle rather than inferred from it.

**Priority PID values** (raw payload → decoded, SAE J1979 formulas in `obd_discovery.py`)

| PID | 17:55:21 key ON | 17:55:51 idle | 17:57:11 idle |
|---|---|---|---|
| `010C` engine speed | `0000` → 0 rpm | `1958` → 1,622 rpm | `19C1` → 1,648.25 rpm |
| `015C` engine oil temperature | `39` → 17 °C | `3B` → 19 °C | `44` → 28 °C |
| `010F` intake air temperature | `3A` → 18 °C | `3A` → 18 °C | `3A` → 18 °C |
| `010B` intake manifold absolute pressure | `64` → 100 kPa | `3E` → 62 kPa | `3F` → 63 kPa |
| `0111` throttle position | `29` → 16.1 % | `28` → 15.7 % | `28` → 15.7 % |
| `0104` calculated engine load | `00` → 0.0 % | `3C` → 23.5 % | `39` → 22.4 % |
| `010E` timing advance | `80` → 0.0° | `AA` → 21.0° | `A8` → 20.0° before TDC |
| `0106` short-term fuel trim bank 1 | `80` → 0.0 % | `80` → 0.0 % | `7A` → −4.7 % |
| `0107` long-term fuel trim bank 1 | `81` → 0.8 % | `81` → 0.8 % | `81` → 0.8 % |
| `010D` vehicle speed | `00` → 0 km/h | `00` → 0 km/h | `00` → 0 km/h |
| `0142` control module voltage | unsupported | unsupported | unsupported |
| `0105` engine coolant temperature | unsupported | unsupported | unsupported |
| `012F` fuel tank level | unsupported | unsupported | unsupported |
| `011F` run time since engine start | unsupported | unsupported | unsupported |
| `ATRV` adapter input, start → end | 10.8 → 10.8 V | 13.1 → 13.3 V | 13.0 → 13.1 V |

No reply in any bike run was late, overflowed, malformed, negative or `NO DATA`.

**Timing**

- ECU replies, request to prompt: 59–120 ms at idle; 91–254 ms in the key-on run, where the first four requests took 238–254 ms.
- The ten advertised priority PIDs took 0.71 s and 0.89 s at idle and 1.21 s with the key on, serialized one request per prompt.
- `0100` to the summary record, including bitmaps and `ATDP`/`ATDPN`: 1.13–2.06 s.
- The adapter kept its echo-off setting from the key-on run into the idle run 30 s later, so it was not reset by engine start. Whether the owner cranked between those two runs is inferred from the RPM, not noted.

**Key-off behaviour** *(note)*

- After engine off and the kill switch to STOP, the adapter's red light stayed on for roughly 30–45 s (estimated, not timed). A relay clicked and the light went off.
- About 2.5 min after the last idle run, the adapter was not found (17:59:46 log above).
- **Hypothesis, not verified:** the diagnostic socket's supply is relay-switched with a short after-run, so the adapter is unpowered when parked. A meter reading of OBD 16 to 4 after the click, or a parked current measurement, would confirm it. A sleeping adapter would also stop advertising.

### Findings

- **Available from the ECU over CAN 11/500:** engine speed, engine oil temperature and intake air temperature, the three ECU-sourced dashboard metrics. All decoded to plausible values: 0 rpm with the engine off and about 1,600 rpm at idle, MAP at about atmospheric with the engine off and about 62 kPa at idle.
- **`0142` is not supported.** The voltage tile cannot use the ECU's own reading. The open voltage decision in this record narrows to a bench-measured correction of `ATRV`, adapter calibration (`ATCV`, a write), or a separate battery measurement. With the key on, `ATRV` read 10.8 V; at idle, 13.0–13.3 V. No reference meter reading was taken, so the adapter's offset on the bike is not measured.
- **Not validated:** no value was compared with a reference instrument (#6). The oil temperature rose from 19 °C to 28 °C in about 80 s of idle; that rate is recorded, not judged. A throttle position of about 16 % with the throttle closed looks like a sensor offset (inference). Coolant being unsupported fits the air- and oil-cooled engine (inference). `0108`/`0109` (bank 2 fuel trims) and `0101` (monitor status) are advertised but outside the discovery allowlist and were not read.
- **Polling budget:** at idle, four PIDs fit in about 0.3–0.5 s, well within the one-second sample target. This is a single-shot discovery, not a sustained polling measurement.
