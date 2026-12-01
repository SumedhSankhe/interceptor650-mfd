# Physical qualification of concurrent BLE and Wi-Fi (session 1)

Date: 2026-12-01 (board work began 18:26:40 UTC; the restoration began 18:50:21 UTC). Board: Waveshare ESP32-S3-Touch-AMOLED-1.43 on USB power from the bench PC (G7); no motorcycle power, no ECU, no adapter on the bike. The adapter side is a **STAND-IN** (configuration C): a Windows 11 GATT server on the bench PC, never counted as the Vgate. Owner reachable remotely and not at the bench; per decision 2 only stages needing no physical handling were run.

Criteria, thresholds and owner decisions were approved before the first run and are in the [physical plan](research/ble-wifi-physical-plan.md#physical-session-1-approved-subset). Virtual results are not evidence here; they appear only as comparisons.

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
- **Stages 3–5 not run.** Each needs the iPhone as the phone stand-in (a separate device from the adapter stand-in, #32) and the owner at the bench.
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

### C1–C16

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

## Next session (owner at the bench)

Stage 3 (30 min endurance) needs all of the following:
- the Windows Mobile Hotspot, with a session password provisioned into NVS keys `ssid` and `pass`;
- a TCP echo on port 7777 at the gateway that returns 48-byte frames unchanged. The existing `tools/wifi/endpoint.py` transforms frames and does not fit, so this is still to write;
- the iPhone running a generic BLE app subscribed to `MFD-COEX` as the phone side. Phone-to-board `N` frames are not judged unless another host is used.

Stage 4 follows if Stage 3 passes. Keep the mode 7 NVS image as the starting point. Expect one full RF calibration per boot unless the phy calibration namespace is preserved.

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
~~~
