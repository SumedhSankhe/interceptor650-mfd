# Physical qualification of concurrent BLE and Wi-Fi (sessions 1 and 2)

Session 2 (2026-12-02 UTC, owner at the bench) is [below](#session-2-2026-12-02-utc). It ran Stage 3 and Stage 4 and stopped at a Stage 4 FAIL; Stage 5 was not run.

## Session 1

Date: 2026-12-01 (board work began 18:26:40 UTC; the restoration began 18:50:21 UTC). Board: Waveshare ESP32-S3-Touch-AMOLED-1.43 on USB power from the bench PC (G7); no motorcycle power, no ECU, no adapter on the bike. The adapter side is a **STAND-IN** (configuration C): a Windows 11 GATT server on the bench PC, never counted as the Vgate. Owner reachable remotely and not at the bench; per decision 2 only stages needing no physical handling were run.

Criteria, thresholds and owner decisions were approved before the first run and are in the [physical plan](../../research/ble-wifi-physical-plan.md#physical-session-1-approved-subset). Virtual results are not evidence here; they appear only as comparisons.

## Summary

- **Stage 1 (memory at boot): PASS.** With all three radios started, the lowest sampled free internal heap in the first 120 s was 79,519 B against a 24,576 B floor. The smallest largest DMA-capable block was 31,744 B against a 16,384 B floor. No allocation failed and the board did not reset.
- **The BLE controller is real memory.**
  - NimBLE initialisation, controller included, cost 38,124 B of internal heap.
  - The virtual host-only figure was 6,532 B. The 31,592 B difference is consistent with the virtual record's ~30 kB controller inference; attributing all of it to the controller is itself an inference.
  - Wi-Fi initialisation cost 56,648 B, identical to the virtual figure.
- **All-radio headroom is lower than the virtual F figures.**
  - The lifetime low-water was 44,332 B (virtual F: 68,408 B).
  - The largest internal block was 31,744 B (virtual F: 36,864 B; virtual A: 31,744 B).
- **Stage 2 (adapter burst): PASS in 5 of 5 runs.** A 200-frame adapter-to-board burst produced no abort, assert, watchdog or reset. Every board status line up to t = 115 s showed zero lost, duplicated, reordered or corrupt frames.
  - This does not discriminate the board from the emulator. The virtual `prvSelectHighestPriorityTaskSMP` assert (5 of 6 runs) occurred only in the full f4 scenario with all three links connected; isolated 200-frame adapter bursts did not abort in the emulator either.
  - Limits: the phone link was advertising, not connected, and Wi-Fi was scanning, not associated.
- **Stages 3–5 not run in session 1.** Each needs the iPhone as the phone stand-in (a separate device from the adapter stand-in, #32) and the owner at the bench; see session 2.
- **Restoration: PASS.** The ordinary dashboard and the original NVS partition were written back from the session backups. Both read back byte-identical, and the dashboard ran 20 consecutive timeline steps in 20 s.

## Configuration

| Item | Value |
|---|---|
| Image | `MFD_COEX_BENCH`, production layout (`sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.coex.defaults`, no virtual overlay), options `-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_COEX_BENCH=ON` |
| Display buffers | F58x1: one internal 58-row buffer (G2, owner decision 2026-12-01), resolved `MFD_SINGLE_DRAW_BUFFER=1` |
| Source | Commit `b7fcfe1` on this branch: main `989c021` plus the adapter service-UUID match (decision 3) and the residual fixes (decision 5) |
| Toolchain | `espressif/idf:v5.5.6` (`bf72fe7a15c2`), Waveshare checkout `39154b69` |
| Image identity | ELF SHA-256 `4002003b0951ed1e35af9bebc33b4c09d7584bd382d93609848c115e3598260e` (the boot log shows `4002003b0...` in every run); app 1,867,616 B, SHA-256 `31636c04fd05e273b85d6e3c617b9a6316e7a41823e1a26aa957b2f6c4ccf8d2` |
| Adapter stand-in | `tools/ble/coex_adapter.py` on the bench PC (Python 3.13.14, bleak 3.1.0 / WinRT 4.2.1), 5 Hz `B` frames, metric replies, one 200-frame burst 30 s after subscription |
| Phone, hotspot | None. Wi-Fi tried the image's default SSID and was refused with reason 201 (no AP found); the phone link only advertised |
| Host tools | esptool 5.7.0, pyserial 3.5; `tools/capture_boot.py` (one intentional USB reset per capture) |

Runtime settings came from NVS namespace `coex`, key `mode` only. The images were generated with the IDF `nvs_partition_gen.py` and written to `nvs` (0x9000, 0x6000). No credentials were provisioned.

## Procedure

1. Backups (decision 4).
   - Read back `nvs` (0x9000, 0x6000) twice; both reads were identical.
   - Read back the app region (0x10000, 0x300000). Its first 1,119,872 B match SHA-256 `d2b6952c…5f309e6`, the ordinary dashboard restored at the end of #34.
2. Wrote the frozen app at 0x10000; esptool verified the hash. The bootloader and partition table were not written.
3. Stage 1. For each mode in turn (0, 6, 1, 7): wrote that mode's NVS image (hash verified), then `capture_boot.py COM3 boot.log --seconds 150` from a fresh reset.
4. Stage 2. Five runs. Each wrote the mode 7 NVS image and started the adapter stand-in. After 5 s of advertising it captured a fresh 120 s boot, then stopped the stand-in with Ctrl+Break so it printed its final summary.
5. Restoration.
   - Wrote both backups back, hash verified, and read both back.
   - Captured a 40 s boot: 40 consecutive timeline steps from 1.2 s to 40.2 s, at most 1,009 ms apart.
   - Read 20 s more from the port without a reset.

Raw logs, backups, NVS images and per-run manifests are kept privately, outside the repository, one directory per run. `docs/evidence/2026-12-01-coex-physical/runs.json` holds the parsed numbers, every `COEX mem` and `COEX status` sample, the adapter event and summary lines, and the SHA-256 of every raw file.

## Results

### Stage 1: memory at boot (C8 floors, C9)

Internal heap in bytes, from the `COEX mem` lines. DMA-capable free heap was 7,788 B below internal free heap in every sample, with the same largest block.

| Run | Mode | Free before radio init | After radio init | Lowest sampled free, first 120 s | Lifetime low-water | Smallest largest block (internal = DMA) | `alloc_fail` | Resets after boot |
|---|---|---|---|---|---|---|---|---|
| S1-01 | 0 (none) | 182,731 | 182,731 | 168,583 | 132,580 | 90,112 | 0 | 0 |
| S1-02 | 6 (BLE) | 182,731 | 144,607 | 130,415 | 98,384 | 57,344 | 0 | 0 |
| S1-03 | 1 (Wi-Fi) | 182,731 | 126,083 | 107,115 | 74,896 | 34,816 | 0 | 0 |
| S1-04 | 7 (all) | 182,731 | 88,239 | 79,519 | 44,332 | 31,744 | 0 | 0 |

Every run logged one configuration line (one boot) and one `rst:0x15 (USB_UART_CHIP_RESET)`, the capture's intentional reset. No error-level line was logged. Each run had 150 `bench:` ticks. Free PSRAM after radio initialisation: 6,617,440 / 6,588,824 / 6,553,568 / 6,525,384 B.

Comparisons (reported, not judged):

| Quantity | Physical | Virtual | Note |
|---|---|---|---|
| BLE initialisation (mode 6 minus none, after `nimble_port_init`) | 38,124 B internal and DMA-capable; 28,616 B PSRAM | 6,532 B (host only) | About 31.6 kB is the controller. The physical single-role BLE record measured 37,044 B |
| Wi-Fi initialisation (mode 1 minus none) | 56,648 B | 56,648 B | Identical |
| Both, BLE first (mode 7 minus none) | 94,492 B | 63,184 B | Wi-Fi after BLE took 56,368 B |
| Mode 7 lifetime low-water | 44,332 B | 68,408 B (F), 39,828 B (A) | 24,076 B below virtual F |
| Mode 7 smallest largest internal block | 31,744 B | 36,864 B (F), 31,744 B (A) | Equal to virtual A (two buffers) and below virtual F (one buffer); the effect of the second buffer was not measured physically |
| Mode 1 lifetime low-water | 74,896 B | 74,944 B (F) | Within 48 B |
| Mode 6 lifetime low-water | 98,384 B | 130,448 B (F) | 32,064 B lower: the controller |
| Free before radio initialisation | 182,731 B | 183,163 B (F) | 432 B lower |

Observations (characterisation only):

- **The low-water kept falling after initialisation.** In mode 7, `int_min` was 56,208 B right after Wi-Fi initialisation, 47,296 B by t = 5 s and 44,332 B by t = 60 s. About 11.9 kB of it formed after initialisation; what drove it (scanning is a candidate) is not shown by the log.
- **Fewer Wi-Fi retries with BLE running.** Without an access point, Wi-Fi logged 61 disconnects (reason 201) in 145 s with Wi-Fi alone and 30 in mode 7. The cause (for example radio time shared with BLE scanning) is a hypothesis.
- **Every radio boot logged a full RF calibration.** `phy_init: failed to load RF calibration data (0x1102)`: replacing the NVS partition removed the stored calibration, so each radio boot calibrated in full.

**Verdict: PASS** on the approved Stage 1 thresholds. Free internal ≥ 24,576 B and largest DMA-capable block ≥ 16,384 B held at every sample in the first 120 s, with zero `COEX alloc_fail` lines and zero resets.

### Stage 2: adapter burst (C9 burst rule)

Mode 7 (adapter link connected; phone advertising; Wi-Fi scanning). Board counters are from the last status line (t = 115 s); stand-in counters are from its final summary, which covers a few seconds more.

| Run | Adapter link ready (board ms) | Board `obd_rx` | Missing / dup / reorder / corrupt | Metric requests sent / matched / timed out / stale | Largest 5 s `obd_rx` step | Stand-in burst accepted / refused | Abort, assert, watchdog, reset |
|---|---|---|---|---|---|---|---|
| S2-01 | 3,412 | 763 | 0 / 0 / 0 / 0 | 732 / 731 / 0 / 0 | 223 | 200 / 0 | none |
| S2-02 | 5,513 | 753 | 0 / 0 / 0 / 0 | 719 / 718 / 0 / 0 | 144 | 200 / 0 | none |
| S2-03 | 5,163 | 756 | 0 / 0 / 0 / 0 | 716 / 715 / 0 / 0 | 146 | 200 / 0 | none |
| S2-04 | 5,662 | 753 | 0 / 0 / 0 / 0 | 714 / 713 / 0 / 0 | 128 | 200 / 0 | none |
| S2-05 | 5,162 | 756 | 0 / 0 / 0 / 0 | 715 / 714 / 0 / 0 | 151 | 200 / 0 | none |

At 5 Hz a normal 5 s step is about 25 frames, so the largest step marks the burst arriving. In S2-01 the whole burst landed in one window (223, with 25 on either side); in S2-02 to S2-05 it spanned two (103 + 144, 146 + 101, 120 + 128, 151 + 96). Sent minus matched was 1 in every run, consistent with one request outstanding at the status line (the log does not record per-request state).

Every run also had:
- zero `m_bad`, `m_aborted`, `m_enomem` and `m_err`;
- zero adapter drops or connection failures;
- zero `alloc_fail`, and no error-level line.

The adapter link used connection interval 40 (50 ms) and negotiated an MTU of 247. Lowest sampled free internal heap: 79,487–79,519 B; lifetime low-water 44,324–44,332 B.

**Verdict: PASS** for C9's burst rule in this configuration: zero aborts, asserts or resets in 5 of 5 repetitions. This does not show that the virtual assert cannot occur with all three links connected; that case is covered by Stage 3.

### C1–C16 after session 1 (superseded by the session 2 table)

| ID | Criterion | Result | Runs | Notes |
|---|---|---|---|---|
| C1 | Three links maintained | UNTESTED | | Stage 3; needs the iPhone and the hotspot |
| C2 | Establishment orderings | UNTESTED | | Not in session 1 |
| C3 | Hotspot discovery | UNTESTED | | Stage 5 |
| C4 | Cellular reachability | UNTESTED | | Stage 5 |
| C5 | BLE cadence with Wi-Fi traffic | UNTESTED | | Stage 3 |
| C6 | Wi-Fi traffic | UNTESTED | | Stage 3 |
| C7 | Endurance | UNTESTED | | Stage 3 |
| C8 | Memory | PASS (boot floors only) | S1-01 to S1-04 | Floors held; drift rule needs Stage 3 |
| C9 | Allocation failures | PASS (boot, idle and adapter burst; heap and NimBLE only) | S1-01 to S1-04, S2-01 to S2-05 | Zero `alloc_fail`, zero `BLE_HS_ENOMEM`, zero resets. lwIP `ERR_MEM` not exercised: Wi-Fi never associated. Load and flood cases need Stages 3 and 4 |
| C10 | Dashboard continuity | UNTESTED | | One `bench:` tick per second in every Stage 1 run (150 per 150 s), but not judged here (Stage 3) |
| C11 | Independent failure | UNTESTED | | Stage 4 |
| C12 | Recovery cases | UNTESTED | | Stage 4 |
| C13 | CPU | UNTESTED | | Not in the session 1 subset |
| C14 | Read-only diagnostics | UNTESTED | | No adapter on a bike |
| C15 | Cross-link isolation | UNTESTED | | Stage 3 |
| C16 | Privacy | UNTESTED | | Deferred by the owner (decision 6) |

## Deviations and limits

- **Stand-in only.** The adapter is a Windows GATT server, not the Vgate. Stage 2 exercises the board's reception path, not a real adapter's timing.
- **No connected phone or Wi-Fi in Stage 2.** The virtual abort occurred with all three links connected; this configuration is the closest the bench allows without the owner present.
- **The firmware changed after the virtual record.** Three changes were made before freezing: the service-UUID match (decision 3), the `ph_advertise` and `exh_active` fixes (decision 5), and a guard so a failed connect event cannot demote a connected phone link (from independent review). The fixes were reviewed; none was exercised by a fault here.
- **Burst setup.** Stage 2 used an isolated adapter burst with the phone advertising (status lines show `phone=scan`) and Wi-Fi scanning; the virtual abort needs the full f4 scenario with all links connected, which needs Stage 3's setup.
- **Stage 2 run records.** The S2 `run.txt` files omit the NVS image hash; each boot log confirms `mode=7` from NVS, and the 107-byte compressed write matches `mode7.bin`.

## Restoration

**PASS.**
- The session backups were written back: app region 3,145,728 B at 0x10000 and `nvs` 24,576 B at 0x9000. esptool verified both hashes.
- Both read back byte-identical to the backups.
- The ordinary dashboard (two 116-row buffers, ELF `9397c4fe2...`) booted with `first_dashboard_ms=1261`. The 40 s boot capture showed 40 consecutive timeline steps, and a later reset-free 20 s read showed 20 more, about 1 s apart, with no reset.
- The bootloader and partition table were never written.

## Run log

Every run is listed; none was discarded.

| Run ID | Start (UTC) | Case | Image ELF prefix | Config | Result | Cause if not PASS |
|---|---|---|---|---|---|---|
| backup | 18:26:40 | Read-back of `nvs` and app region | (ordinary dashboard) | — | done | |
| flash | 18:27:22 | Frozen app written at 0x10000 | `4002003b0` | — | hash verified | |
| S1-01 | 18:27:41 | Stage 1, mode 0 | `4002003b0` | C, F58x1 | PASS | |
| S1-02 | 18:30:13 | Stage 1, mode 6 | `4002003b0` | C, F58x1 | PASS | |
| S1-03 | 18:32:46 | Stage 1, mode 1 | `4002003b0` | C, F58x1 | PASS | |
| S1-04 | 18:35:19 | Stage 1, mode 7 | `4002003b0` | C, F58x1 | PASS | |
| S2-01 | 18:38:54 | Stage 2, burst 200 | `4002003b0` | C (STAND-IN), F58x1 | PASS | |
| S2-02 | 18:41:25 | Stage 2, burst 200 | `4002003b0` | C (STAND-IN), F58x1 | PASS | |
| S2-03 | 18:43:32 | Stage 2, burst 200 | `4002003b0` | C (STAND-IN), F58x1 | PASS | |
| S2-04 | 18:45:40 | Stage 2, burst 200 | `4002003b0` | C (STAND-IN), F58x1 | PASS | |
| S2-05 | 18:47:48 | Stage 2, burst 200 | `4002003b0` | C (STAND-IN), F58x1 | PASS | |
| restore | 18:50:21 | Backups written back and verified | `9397c4fe2` | ordinary | PASS | |

## Session 1 next steps (as written; done in session 2)

Stage 3 (30 min endurance) needs all of the following:
- the Windows Mobile Hotspot, with a session password provisioned into NVS keys `ssid` and `pass`;
- a TCP echo on port 7777 at the gateway that returns 48-byte frames unchanged. The existing `tools/wifi/endpoint.py` transforms frames and does not fit, so this is still to write;
- the iPhone running a generic BLE app subscribed to `MFD-COEX` as the phone side. Phone-to-board `N` frames are not judged unless another host is used.

Stage 4 follows if Stage 3 passes. Keep the mode 7 NVS image as the starting point. Expect one full RF calibration per boot unless the phy calibration namespace is preserved.

## Session 2 (2026-12-02 UTC)

Date: 2026-12-02 UTC (2026-12-01 Pacific). Board work from 01:27 UTC (backup); restoration began 03:20:42 UTC. Owner at the bench with the iPhone (iOS 26.6.1). Board on USB power from the bench PC (G7); no motorcycle power, no ECU, no adapter on the bike. The adapter side is the same **STAND-IN** as session 1. Owner decisions 7 to 9 and the Stage 4 run schedule were recorded in the [physical plan](../../research/ble-wifi-physical-plan.md#physical-session-1-approved-subset) before the runs they govern.

### Session 2 summary

- **Stage 3 (30 min endurance): FAIL as written; PASS by owner decision (decision 8).**
  - All three links stayed ready and subscribed for the full 30 min: Wi-Fi to the PC hotspot with TCP echo, the adapter stand-in, and the iPhone over nRF Connect.
  - Zero frame errors on every link, zero allocation failures, zero resets, one dashboard tick per second.
  - C8's drift rule was missed: −1,057 B over 25 min against ≤ 512 B, for free internal and free DMA-capable memory; the largest blocks did not drift.
  - The per-minute minimum sat at 79–80 kB in 18 of 25 buckets and dipped to 68–70 kB in 7, which cluster later in the window. The per-minute maxima (91.7–93.1 kB) and the largest block (31,744 B) stayed flat. Inferred, not shown: the dips are a short ~11 kB allocation that some samples catch. The owner judged the miss a measurement artifact; that it is not a leak is a hypothesis.
  - C5's "reconciled within 2 at run edges" was not shown: board and host clocks align only to about ±1–2 s, which is 5–10 frames at 5 Hz. Sequence tracking showed no gap and the stand-in reported zero failed sends.
- **Stuck adapter connect (new finding).**
  - In 4 of the 9 session 2 boots, the adapter connect attempt started and no connect-complete event followed. None of the 5 Stage 2 boots in session 1 showed it.
  - On the session 1 image (S4-02, first boot) the link stayed in `connecting` for 180 s with no retry: a FAIL of C1/C12 outside the injected faults.
  - The owner chose to fix and retry (decision 9). A watchdog (commit `07d06bc`, reviewed independently twice) now cancels after 8 s and releases the link to the retry path.
  - On the new image it fired three times (S4R-02, both boots; S4R-04). The adapter was ready 11.5, 12.0 and 10.5 s after the stuck attempt began, with no user action.
  - Each time the cancel returned `BLE_HS_EALREADY` (`rc=2`, `conn_active=0`): the NimBLE host held no pending connect. This suggests the attempt ended without its event reaching the handler (inference). The root cause is undiagnosed.
- **Stage 4: FAIL (stopped at S4R-04).**
  - Rerun in full on the new image (ELF `5aac9362…`).
  - Wi-Fi cycling (S4R-01), restart (S4R-02) and wrong password (S4R-03) passed.
  - S4R-04 (adapter stand-in stopped for 60 s, then started again) failed. Windows kept the LE link up after the stand-in process exited, so the board never saw a disconnect. Its requests timed out (88), its link stayed `ready` for the rest of the run with no adapter frames after t = 150 s, and it never re-subscribed to the restarted stand-in.
  - This was not a radio disappearance, which is a bench limitation. It exposed a real firmware gap: the board has no liveness check, so it keeps a silent link marked ready.
  - The flood case (S4R-05) was not run; the owner stopped the session after S4R-04.
- **Stage 5: not run** (gate not met; the owner chose not to run the iPhone-hotspot case this session).
- **Restoration: PASS.** Both session 2 backups were written back and read back byte-identical. The ordinary dashboard booted (ELF `9397c4fe2…`, `first_dashboard_ms=1260`) and ran timeline steps 0–17.

### Session 2 configuration

| Item | Value |
|---|---|
| Image, S3-01, S4-01, S4-02 | Session 1 frozen image, ELF `4002003b0…` (source `b7fcfe1`) |
| Image, S4R-01 to S4R-04 | Session 2 frozen image: source `07d06bc` (stuck-connect watchdog), same toolchain, Waveshare checkout, options and sdkconfig checks; app 1,868,640 B, SHA-256 `83feaed1050d159d320df1571b055561e2e9f072f3c7e76a8f60c8d8cb146b63`; ELF SHA-256 `5aac9362b0979fdd8ee24d306d7c762662fe1ad01ecf4fbb0b29538e5d17dd22` (boot logs show `5aac9362b...`) |
| NVS | Namespace `coex`: `mode=7`, session-generated `ssid` and `pass` (never logged or committed), plus the run's fault key (`f_wcyc=120`, `f_rst=180`, or a wrong `pass`). Stage 4 images were written with `--after no-reset`, so each captured boot is `boots=1`; S3-01's captured boot is `boots=2`, after the boot that followed flashing |
| Hotspot | Windows Mobile Hotspot (`tools/wifi/hotspot.ps1`), 2.4 GHz WPA2, session-generated name and password; stopped at the end |
| Echo | `tools/wifi/coex_echo.py` on the hotspot address, TCP 7777: returns 48-byte frames unchanged and checks them on the host. Two temporary inbound rules (`tools/wifi/firewall.ps1 -TcpPorts 7777 -UdpPorts 0`), scoped to the hotspot interface, its address, the local subnet and the echo's interpreter; both removed themselves when the echo stopped |
| Adapter stand-in | `tools/ble/coex_adapter.py --rate 5`, no burst |
| Phone | iPhone, iOS 26.6.1, nRF Connect for Mobile, connected to `MFD-COEX` and subscribed to the `…C00F0003` notify characteristic by the owner after each boot. No `N` frames were sent toward the board; only board-to-phone `S` frames are judged |

### Session 2 procedure

1. Backups (decision 4): `nvs` and the app region read back; both matched session 1's restored state byte for byte.
2. NVS image with session-generated Wi-Fi credentials made privately; session 1 frozen app (hashes checked) and NVS written, hash verified.
3. Hotspot and echo started; firewall rules created after the owner accepted the UAC prompts. The first attempt timed out and created nothing. The rule had to target the versioned Store interpreter `python3.13.exe`, which the helper now accepts.
4. S3-01: stand-in started, fresh 2,400 s boot capture; the owner subscribed the iPhone at t = 249.9 s. The 30 min window is t = 249.9–2,049.9 s.
5. Stage 4 runs per the pre-registered schedule, each with a fresh NVS image, a fresh boot and the owner subscribing the phone after boot (driver: NVS write without reset, stand-in start, capture, optional stand-in gap).
6. After S4-02: fix, two independent reviews, rebuild, freeze (decision 9), new app flashed and hash verified, Stage 4 rerun as S4R-01 to S4R-04.
7. Cleanup: echo stopped (forcibly, so its log ends with a periodic rather than a final summary) and hotspot stopped; no `MFD-Bench-*` firewall rule and no listener on 7777 remained.
8. Restoration (below).

Raw logs, backups, NVS images and manifests are kept privately, one directory per run. `docs/evidence/2026-12-02-coex-physical-session2/runs.json` holds every `COEX` link, fault and config event (IPv4 addresses removed), every `COEX status` and `COEX mem` sample, the stand-in events and summaries, the echo events, and the SHA-256 of every raw file.

### Stage 3: 30 min endurance (S3-01)

Window t = 249.9–2,049.9 s from the phone's subscription; 360 status lines at 5 s intervals with no gap.

| Criterion | Threshold | Measured | Verdict |
|---|---|---|---|
| C1 three links | All ready throughout | All 360 status lines `wifi=ip obd=ready phone=ready sub=1`; no disconnect, reconnect or unsubscribe | met |
| C5 adapter frames | Zero missing, duplicate, reordered or corrupt; `m_timeout` + `m_bad` = 0 | 8,975 `B` frames, 0 / 0 / 0 / 0; 11,743 metric requests sent and 11,743 matched; 0 bad, 0 timeouts | met |
| C5 phone frames | Zero refused | 3,464 `S` frames sent; 0 `ENOMEM`, 0 no-mbuf, 0 errors, 0 drops | met (board side only) |
| C5 edge reconciliation | Board-to-peer counts within 2 | Not shown (clock alignment ±1–2 s). Stand-in final summary: 11,985 sent, 0 failed, 0 late. Board's last status (t = 2,395 s; by clock alignment about 4–6 s before the stand-in stopped, derived): 11,965 received with no gap | not shown |
| C6 Wi-Fi echo | ≥ 99 % verified, 0 corrupt | 1,752 of 1,752 (100 %); 0 corrupt, 0 timeouts, 0 closed | met |
| C8 floors | Free internal ≥ 24,576 B; largest DMA block ≥ 16,384 B | Lowest free internal 68,375 B (whole capture); largest DMA block 31,744 B throughout | met |
| C8 drift | ≤ 512 B over 25 min (t = 549.9–2,049.9 s), least squares of per-minute minima | Free internal −1,057.2 B; free DMA-capable −1,057.2 B; largest internal 0 B; largest DMA 0 B | **missed** |
| C9 | Zero `alloc_fail`, `BLE_HS_ENOMEM`, resets | 0, 0, 0 (the one `rst:` line is the capture's intentional reset) | met |
| C10 continuity | One `bench:` tick per second, none skipped | 1,800 ticks (249–2,048), no skip | met |

Counter deltas are taken between the status lines at t = 250 s and t = 2,045 s (1,795 s of the window). Lifetime low-water `int_min` was 43,612 B: 44,244 B at the end of the first minute, 43,612 B from t = 855 s and flat after. The per-minute minimum was 79–80 kB in 18 of the 25 drift buckets and 68–70 kB in the other 7, which cluster later in the window and produce the slope. Inference, not shown: a short ~11 kB allocation that some samples catch. The echo's summary nearest the capture's end (02:10:42 UTC) showed 2,348 frames echoed and all valid. That count is cumulative from the echo's start and includes the boot after flashing; the board's `w_ok` at its last status was 2,335. The echo's one `reordered` is the board's frame counter restarting at the capture's reset.

**Verdict: FAIL as written**: C8 drift missed, and C5's edge reconciliation not shown. The owner classified Stage 3 as **PASS by owner decision** (decision 8; both points were reported to the owner before the decision). The C8 method was not amended.

### Stage 4: faults

"Recovered" is measured on the board's clock, from the end of the cause to the link's `tcp_connected` (Wi-Fi) or `ready` (adapter) line. For the restart rows the times are board ms since the reboot, which leaves out the reboot itself (not measured). Every run had zero aborts, asserts, `alloc_fail` and `BLE_HS_ENOMEM`.

| Run | Image | Case | Faulted link | Other links | Verdict |
|---|---|---|---|---|---|
| S4-01 | `4002003b0` | Wi-Fi off 5 s every 120 s, 4 cycles | TCP back 1.87 / 2.00 / 1.59 / 1.35 s after each hold | 0 frame errors, 0 drops | PASS |
| S4-02 | `4002003b0` | Restart at 180 s | After the restart: Wi-Fi 3.5 s, adapter 3.7 s, phone 17.0 s (owner; user action expected) | 0 frame errors | **FAIL**: in the first boot the adapter connect was stuck from 1.8 s until the restart at 181.4 s, with no event and no retry |
| S4R-01 | `5aac9362b` | As S4-01 | 1.22 / 1.07 / 1.84 / 1.79 s | 0 frame errors, 0 drops | PASS |
| S4R-02 | `5aac9362b` | As S4-02 | After the restart: Wi-Fi 3.5 s; adapter 14.0 s (stuck connect, watchdog cancel at 10.1 s); phone 16.9 s (owner) | 0 frame errors | PASS (first boot: stuck at 1.7 s, cancel at 9.8 s, ready 13.3 s) |
| S4R-03 | `5aac9362b` | Wrong Wi-Fi password, 180 s | 25 join failures, all reason 15 (4-way handshake timeout), all handled; lowest free internal 79,359 B | Adapter ready at 6.1 s; 0 frame errors | PASS (with the correct password in S4R-04, TCP connected at 3.5 s) |
| S4R-04 | `5aac9362b` | Stand-in stopped at t ≈ 150 s; new process 60 s later | Board link stayed `ready`. 88 metric timeouts; `obd_rx` frozen at 688 from t = 150 s to the end (415 s). The new stand-in received 70 requests and could answer none (no subscription) | Wi-Fi 404 exchanges and phone 807 frames over the whole run, 0 errors | **FAIL**: never back to a working link |
| S4R-05 | — | Phone-link flood | — | — | not run (owner stopped the session) |

Stuck-connect timings (board ms):

| Run | `connecting` | Watchdog cancel (`rc=2 conn_active=0`) | `ready` |
|---|---|---|---|
| S4R-02, first boot | 1,733 | 9,769 | 13,263 |
| S4R-02, after restart | 2,062 | 10,069 | 14,020 |
| S4R-04 | 2,113 | 10,177 | 12,572 |

S4R-01 and S4R-03 had no stuck attempt; their adapter links were ready at 3.6 and 6.1 s. At the end of S4R-04 the stand-in's counts matched the board's exactly (688 frames sent and received; 1,284 requests answered and matched), so edge reconciliation works when the stand-in stops while the capture runs. S4R-04's log lacks the `bench: tick=225` line (224 is followed by 226, with the refresh in between logged), probably a lost log line; C10 is not judged on S4R-04.

**Verdict: Stage 4 FAIL** (S4-02 on the session 1 image; S4R-04 on the session 2 image).

### C1–C16 after session 2

| ID | Criterion | Result | Runs | Notes |
|---|---|---|---|---|
| C1 | Three links maintained | PASS in S3-01 (30 min, STAND-IN adapter); FAIL on the session 1 image in S4-02 | S3-01, S4-02 | The stuck connect (S4-02, first boot) kept the adapter link from coming up; on the session 2 image the watchdog recovered it each time |
| C2 | Establishment orderings | UNTESTED | | |
| C3 | Hotspot discovery | UNTESTED | | Stage 5 (iPhone hotspot) not run |
| C4 | Cellular reachability | UNTESTED | | Stage 5 not run |
| C5 | BLE cadence with Wi-Fi traffic | PASS for frame integrity; edge reconciliation UNTESTED | S3-01 | Phone link judged on board-side counts only |
| C6 | Wi-Fi traffic | PASS | S3-01 | Image timeout 3 s, not C6's 2 s |
| C7 | Endurance (30 min only) | FAIL as written (C8 drift; C5 edge reconciliation not shown); PASS by owner decision | S3-01 | 60 min not run |
| C8 | Memory | Floors PASS; drift FAIL as written | S1-01 to S1-04, S3-01, all Stage 4 runs | The owner judges the drift an artifact of the per-minute-minimum method (decision 8) |
| C9 | Allocation failures | PASS for boot, idle, adapter burst, endurance, Wi-Fi cycling, restart, wrong password and adapter gap; flood UNTESTED | S1, S2, S3-01, S4, S4R | lwIP `ERR_MEM` is not counted separately |
| C10 | Dashboard continuity | PASS (continuity only) | S3-01 | Refresh-time thresholds not judged |
| C11 | Independent failure | FAIL | S4R-04 | Wi-Fi cycling and wrong password pass (S4R-01, S4R-03); the adapter disappearance was not recovered (link held by Windows; no liveness check) |
| C12 | Recovery cases | Restart PASS on the session 2 image (S4R-02); FAIL on the session 1 image (S4-02) | S4-02, S4R-02 | Phone reconnection after a restart is user action expected (no bonds; nRF Connect does not reconnect) |
| C13 | CPU | UNTESTED | | |
| C14 | Read-only diagnostics | UNTESTED | | No adapter on a bike |
| C15 | Cross-link isolation | PASS | S3-01, S4R-01, S4R-03, S4R-04 | No fault on one link caused frame errors on another |
| C16 | Privacy | UNTESTED | | Deferred by the owner (decision 6) |

### Session 2 deviations and limits

- **Owner's phone use.** The owner used the iPhone for other things during S3-01 (times not recorded) and was on a FaceTime call during the Stage 4 rerun (S4R-01 and S4R-02; ended before S4R-03). No run showed a phone disconnect, unsubscribe or send error, but the phone was not the idle peer the plan assumed.
- **Stand-in "disappearance" is not a radio loss.** Stopping the Windows process left the LE link up (S4R-04). A true disappearance needs the PC's Bluetooth radio switched off or a separate stand-in device.
- **Stages 1–3 on the session 1 image.** The session 2 image differs only by the watchdog; Stages 1–3 were not rerun on it.
- **Phone-to-board frames.** nRF Connect does not write the board's framed `N` messages, so that direction is untested.
- **Echo log.** The echo ran through every session 2 run and was stopped forcibly at cleanup, so its log has no final summary. Its last periodic summary (03:20:15 UTC) shows 19 connections and 6,102 frames echoed, all valid, with 8 `reordered`: one each time the board's frame counter restarted at a reset.
- **Edge reconciliation.** Run edges were not timestamped on a common clock. A future run should log a host timestamp at the board's reset, or mark a frame.

### Session 2 restoration

**PASS.**
- Written back from the session 2 backups: app region 3,145,728 B at 0x10000 and `nvs` 24,576 B at 0x9000, both hash verified on write.
- Both read back byte-identical: app `40804f6d…b31326a4` and `nvs` `0d2f21da…e9cdff61`, identical to session 1's restored state.
- A 40 s capture showed the ordinary dashboard (ELF `9397c4fe2...`) with `first_dashboard_ms=1260` and timeline steps 0–17 in order, with no abort.
- Hotspot off; no bench firewall rule or listener left.

### Session 2 run log

Every run is listed; none was discarded.

| Run ID | Start (UTC) | Case | Image ELF prefix | Result | Cause if not PASS |
|---|---|---|---|---|---|
| backup | 01:27:13 | Read-back of `nvs` and app region | (ordinary) | done | |
| flash | 01:28:45 | Session NVS and session 1 frozen app | `4002003b0` | hash verified | |
| S3-01 | 01:30:44 | Stage 3, 30 min endurance | `4002003b0` | FAIL as written; PASS by owner decision | C8 drift −1,057 B; C5 edge reconciliation not shown |
| S4-01 | 02:20:16 | Wi-Fi cycling | `4002003b0` | PASS | |
| S4-02 | 02:30:49 | Restart | `4002003b0` | FAIL | Adapter connect stuck for 180 s in the first boot |
| fix | 02:47:36 (flash) | Watchdog, two reviews, rebuild, freeze at `07d06bc`, flash | `5aac9362b` | hash verified | |
| S4R-01 | 02:47:53 | Wi-Fi cycling | `5aac9362b` | PASS | |
| S4R-02 | 02:58:10 | Restart | `5aac9362b` | PASS | |
| S4R-03 | 03:05:26 | Wrong Wi-Fi password | `5aac9362b` | PASS | |
| S4R-04 | 03:08:43 | Adapter stand-in gap, 60 s | `5aac9362b` | FAIL | Link held by Windows; no liveness check; never recovered |
| S4R-05 | — | Phone-link flood | — | not run | Owner stopped the session |
| restore | 03:20:42 | Backups written back and verified | `9397c4fe2` | PASS | |

## Next session

- **Liveness.** Decide whether the bench image, and later the provider, drops and reconnects the adapter link after a run of metric timeouts or a silent period. Then rerun S4R-04 with a true disappearance (PC Bluetooth radio off, or a separate stand-in device), and run S4R-05 (flood) under decision 7.
- **Stuck connect.** Diagnose why a central connect attempt gets no `BLE_GAP_EVENT_CONNECT` although the host no longer holds it. It happened in 4 of 9 boots here; the watchdog bounds it at about 12 s.
- **C8 method.** Decide before the 60 min run whether to amend the drift rule, for example to per-minute maxima or to minima over longer windows.
- **Stage 5.** The iPhone Personal Hotspot case (T2), with a one-off hotspot password. The gateway is then the phone, so without an echo there only association, DHCP and link stability can be judged.

## Reproduction

~~~sh
# Build (from the repository root, Git Bash; WAVESHARE_VENDOR_HOST = pinned Waveshare checkout)
firmware/virtual/idf.sh firmware/waveshare -B build-coexphys -DSDKCONFIG=build-coexphys/sdkconfig \
  "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.coex.defaults" \
  -DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_COEX_BENCH=ON build
# NVS image per mode, outside the repository (CSV: key,type,encoding,value / coex,namespace,, / mode,data,u8,<m>)
python $IDF_PATH/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py generate mode7.csv mode7.bin 0x6000
# Board (bench PC)
python -m esptool --chip esp32s3 -p COM3 -b 460800 read-flash 0x9000 0x6000 nvs-before.bin
python -m esptool --chip esp32s3 -p COM3 -b 460800 read-flash 0x10000 0x300000 app-before.bin
python -m esptool --chip esp32s3 -p COM3 -b 460800 --after no-reset write-flash 0x10000 interceptor650_mfd.bin
python -m esptool --chip esp32s3 -p COM3 -b 460800 --after no-reset write-flash 0x9000 mode7.bin
python tools/capture_boot.py COM3 <run>/boot.log --seconds 150
python tools/ble/coex_adapter.py <run>/adapter.log --rate 5 --burst 200 --burst-at 30   # Stage 2, own console; Ctrl+C or Ctrl+Break to stop
# Session 2 additions (credentials session-generated and kept outside the repository)
#   NVS CSV adds: ssid,data,string,<ssid> / pass,data,string,<pass> / f_wcyc or f_rst,data,u16,<s>
python tools/wifi/coex_echo.py <hotspot IPv4> <run>/echo.log   # TCP 7777, own console
powershell -File tools/wifi/firewall.ps1 add MFD-Bench-<16 hex> <hotspot IPv4> <echo interpreter path> <echo pid> -TcpPorts 7777 -UdpPorts 0 -MaxMinutes 120   # elevated
python -m esptool --chip esp32s3 -p COM3 --after no-reset write-flash 0x9000 <run>.bin   # captured boot is boots=1
python tools/ble/coex_adapter.py <run>/adapter.log --rate 5   # Stage 3 and 4
~~~
