# Vgate adapter and iPhone time on one board: two BLE links (bench)

Scope: #15 (adapter provider), #28 (phone time) and the real-peer repetition of #32. Bench only: the board on USB, the Vgate iCar Pro BLE 4.0 on the bench supply through the mapped cable ([Vgate bench record](verification-vgate-bench.md)), and the owner's iPhone (iOS 26.6.1). No motorcycle and no ECU.

This record holds the plan approved before any run. Results, the frozen image and the evidence are added below it as the session proceeds.

## Approved plan (pre-registered)

Approved by the owner on 2026-12-02 UTC (2026-12-01 Pacific), before any image was built or run. A missed threshold is FAIL. The session stops and reports after a FAIL.

### Image

A bench-only image, `MFD_VGATE_CTS_BENCH`, built from the merged Vgate client (`vgate_bench.c`) and the merged phone-time client (`cts_bench.c`, `cts_clock.cpp`) on one NimBLE host:

- **Adapter link (central, GATT client).** As in `MFD_VGATE_BENCH`: found by service `0x18F0`; only `ATI` and `AT@1` once per connection, then `ATRV` once per second. No reset, protocol setting, calibration (`ATCV`) or OBD request exists in the image. The stuck-connect watchdog, the liveness drop after 3 consecutive `ATRV` timeouts and the late-connect guards are kept.
- **Phone link (peripheral, GATT client of the phone).** As in `MFD_CTS_BENCH`: Current Time Service solicitation; LE Secure Connections with MITM; reads of Current Time and Local Time Information only, plus the Client Characteristic Configuration writes the existing image makes. The trust rule (encrypted, authenticated, bonded link) and the owner-approved automatic RTC setting are unchanged.
- **One host, two links.** Two connections. Each link's events go only to its own client. Phone-time reads are made only on the phone's link; a pairing or security request on the adapter link is refused. The bond store never evicts a connected peer (ADR-015). Traffic is paced: `ATRV` at 1 Hz, phone reads only when the existing auto-sync asks.
- **Dashboard.** The Vgate bench's live path: each `ATRV` value enters the real application as Voltage, source Adapter, and goes stale 3 s after the last value. The rider clock shows the RTC as set from trusted phone time; before that it shows the existing untrusted or `--:--` state. Oil, intake and RPM stay missing; no mock data is shown. Production layout, one 58-row draw buffer, no virtual overlays.
- **Build.** `espressif/idf:v5.5.6`, Waveshare checkout `39154b69`. The image is reviewed independently, then frozen; every boot is identified by its ELF SHA-256. Any source change voids the freeze.

### Owner decisions (2026-12-02 UTC)

1. **Voltage:** the tile shows the adapter's `ATRV` value unchanged, labelled with its source (Adapter). It reads about 1 V below the supply ([Vgate bench record](verification-vgate-bench.md#voltage-sweep-case-5)). Any correction waits for a bench calibration with several recorded setpoints and a meter at the OBD socket, or for the ECU's own reading (#2). `ATCV` stays excluded.
2. **Bonds:** persistent (`MFD_CTS_PERSIST`, authorized 2026-11-30). The image writes bonds and one identity address to NVS. After a board power cycle iOS is expected to need one tap in Settings > My Devices; RAM bonds would need pairing again from a scanner app.
3. **Time zone and format:** US Pacific rules, 24-hour, as in the existing bench. The phone's offset is logged and compared (`rule_match`), not adopted.
4. **Freeze and evidence:** independent review before flashing; ELF SHA-256 checked in every boot; raw logs kept privately, one directory per run.

### Procedure rules

- Before any write: back up `nvs` (0x9000, 0x6000) and the app region privately. At the end: restore both, read them back byte-identical, and boot the ordinary dashboard. NVS is restored whether or not the image wrote to it.
- Record only the iOS version. No device names, addresses, passkeys or serial numbers in the repository.
- Pairing uses one connection from a generic scanner app (nRF Connect), as in the phone-time record; any earlier board entry in iOS Settings is forgotten first.
- One step at a time with the owner. Owner or operator notes that are not in the raw logs are marked as notes.

### Cases

One fresh boot per case unless the case is itself a restart. The adapter is on the bench supply; the board on USB.

| # | Case | Steps |
|---|---|---|
| P0 | First pairing with the adapter connected | Adapter connected and polling; pair the phone once from the scanner app with the board's passkey |
| B1 | Both links up | After P0 (or a reconnect): both links held at least 5 min |
| S1 | Phone first (twice) | Adapter off; board boots, phone reconnects; then the adapter is powered |
| S2 | Adapter first (twice) | Adapter on; board boots, adapter connects; then the phone reconnects |
| A1 | Adapter power cycle (twice) | Both links up; supply off for 30 s, then on. The operator marks the off and on times |
| F1 | Phone Bluetooth off | Both links up; iPhone Bluetooth off for 60 s, then on (one tap in Settings if needed) |
| F2 | Phone out of range | Both links up; phone carried away until the link drops, held 60 s, then returned |
| R1 | Board power cycle | Both links up; USB unplugged about 10 s. Record how the phone link returns (automatic, one tap, or re-pairing) |
| E1 | Endurance | Both links up for 30 min, no intervention |

### Pass criteria

**Voltage (all cases):**

- The voltage tile equals the latest `ATRV` value at its one decimal place in every comparable dashboard frame.
- While the adapter link is ready, consecutive `ATRV` readings are 0.9–1.1 s apart.
- After adapter power loss, the tile goes stale within 4 s of the loss and never shows the old value during the outage.
- After the adapter is powered (S1, A1) or the board boots with the adapter on (S2, R1), `ATI` arrives within 30 s with no human action.

**Clock:**

- The RTC is set from phone time only from a result on an encrypted, authenticated, bonded link, under the existing automatic-setting rules. Before trust, the clock shows the existing untrusted or `--:--` state.
- Once set, the board's time (RTC plus monotonic timer) is within 1 s of the phone's Current Time read at the same moment, for every later trusted read in the run.
- The owner confirms that the displayed hours and minutes match the phone's display *(note)*.
- During adapter faults (A1) the phone link stays up; during phone faults (F1, F2) the clock keeps running from its last trusted set and keeps its quality.

**Links (all cases):**

- Zero `BLE_HS_ENOMEM` on either link.
- Zero mismatched or unparseable adapter replies; zero `ATRV` timeouts except at a planned adapter outage.
- No unplanned drop of the other link during any fault on one link.
- Zero resets or aborts other than planned ones.

**Memory (all cases):**

- Free internal heap at least 24,576 B and largest DMA-capable block at least 16,384 B at every sample.
- Zero allocation failures.
- Drift is reported, not judged (the method question from the coexistence record is still open).

**Endurance (E1):** all of the above for 30 min, and at least 99 % of the expected `ATRV` readings (one per second while ready).

Recorded, not judged: pairing steps and times, reconnect times of the phone, `rule_match`, connection parameters, heap low-water marks and the largest internal block.

## Frozen image (2026-12-02 UTC, before the first board run)

Any source change voids the freeze.

- **Source:** commit `26c5522`.
- **Build:** `espressif/idf:v5.5.6` (`sha256:bf72fe7a…`), Waveshare checkout `39154b69`.
  - Defaults: `sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults`.
  - Options: `-DMFD_ENDURANCE=ON -DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_VGATE_CTS_BENCH=ON -DMFD_CTS_PERSIST=ON`.
- **Resolved:** one 58-row draw buffer (`MFD_SINGLE_DRAW_BUFFER=1`); NimBLE central and peripheral, GATT client; 2 connections, 4 bonds, 4 controller activities; Secure Connections only; legacy advertising; persistent bonds in NVS.
- **App:** 1,227,920 B, SHA-256 `7dc0c4542998607802b368fd5465eaaf08b571bca26724ffbc9b51b260f5b7c2`.
- **ELF SHA-256 `1352e044480bab0bb541b04683a51c0ab4a5c7f5072babdfae0df052f0beca08`.**
  - The boot log shows its first 9 characters.
  - Every `VGATE status` line carries it as `elf=`. Correction after the first boot: only the first 9 characters (`1352e0444`). `esp_app_get_elf_sha256` is limited by `CONFIG_APP_RETRIEVE_LEN_ELF_SHA=9`, like the boot line. The full value is checked on the private image copy.
- **Shared-source regressions:** the standalone `MFD_VGATE_BENCH` and `MFD_CTS_BENCH` (persistent) images build with no warnings from project code. Their behaviour differs from their frozen records only in logging and in the adapter-write hand-off. They are not run in this session.

**Independent review.** Three passes, each checked against the NimBLE 5.5.6 source. None found a blocker.

| Pass | Commit reviewed | Findings | Fixed in |
|---|---|---|---|
| 1 | `93529ee` | 4 should-fix | `8983728` |
| 2 | `8983728` | 3 should-fix | `26c5522` |
| 3 | `26c5522` | Clean; 3 notes | — |

Changes made in response:

- **Adapter writes and drops run on the host task.** Adapter writes and supervisor-requested drops run on the NimBLE host task. They first check that the link is still the ready adapter link, with the board as central.
  - The write hand-off is claim-or-cancel under a spinlock. A timed-out or half-staged command is never sent.
- **The adapter never bonds.** The bond store refuses security, subscription, CSFC and peer-address records for the adapter's addresses, including an identity the adapter distributes.
  - An encrypted adapter link has its keys deleted and is dropped.
  - A failed pairing attempt keeps the link.
- **Measurable logs:**
  - DMA-capable heap figures;
  - a line for every failed allocation;
  - the ELF SHA-256 in every status line (9 characters; see the correction above);
  - the `ATRV` arrival time;
  - the stored bond count;
  - phone-time lines printed whole under the stdout lock;
  - NimBLE warnings kept.
- **Bond-store eviction:** a subscription or CSFC overflow never evicts the record's own peer, as in NimBLE's own policy.
- **Build guard:** CMake requires at least 4 controller activities.

**Known limits** (review notes accepted without change):

- **Adapter with a private address.** If the adapter paired using a resolvable private address that the controller does not resolve, or distributed an identity address different from its static address, its records would not match the refusal. Nothing has shown that this adapter requests pairing or uses such an address.
  - A store that refuses everything except the phone's records would close this gap, but would put the phone's bonding at risk. It is not used.
- **Allocation-failure line during a flash operation.** It prints the allocator's function name from flash. A failed allocation while the cache is disabled, which is already invalid, could fault there.
- **Reply time of a late write.** `ms` for a write the host task completes after the 500 ms hand-off timeout can be under-reported. The reply timeout and `max_ms` are unaffected.

**Inherited behaviour to keep in mind when reading logs.** With `CONFIG_BT_NIMBLE_ENABLE_CONN_REATTEMPT=y`, a link lost while connecting (0x3E) is re-attempted without a disconnect event.
- The phone link can then show `link=1` with no `CTS link=0` line.
- The adapter link recovers through the discovery failure path.

**Procedure addition for the clock criterion.** After the first set, the phone is read only on its notifications or the auto-sync's confirming read. The operator therefore sends the console command `read` at each checkpoint, so the 1 s comparison (`CTS auto … jump_ms`) has samples.
- `jump_ms` compares against the RTC's whole second plus 500 ms, so it carries ±500 ms of quantisation. The criterion is judged as |`jump_ms`| ≤ 1,000 ms, which allows for that.
- The owner's visual check covers the displayed hours and minutes.

## Owner decisions during the session

- **Solicitation: CTS and ANCS (2026-12-02 UTC, before P0).** The first boot showed `solicit=1805+ancs`, a setting stored in NVS by the 2026-11-30 CTS bench and kept in the backed-up NVS. The owner chose to keep it rather than switch to CTS only. This is a deviation from the plan's "Current Time Service solicitation"; the cases and criteria are unchanged.
  - The board never subscribes to ANCS, and the image has no ANCS client.
  - In the 2026-11-30 tests, ANCS solicitation changed nothing in pairing, reconnection or trusted time, and iOS showed no notification-sharing prompt ([phone time record](verification-cts.md#persistent-bond-variant-owner-authorized-2026-11-30)).

## Results (2026-12-02 UTC)

The owner was at the bench, with the iPhone on iOS 26.6.1. The board ran the frozen image (`elf=1352e0444` in every status line). Raw logs are kept privately, one directory per run. Figures were parsed from the raw logs with a scratch judge script. A second reviewer recomputed them from the raw logs with an independent parser. Every verdict reproduced, and its corrections (case-end windows, rounding, the E1 heap sources, the first-reply table and the restore entry) are applied.

### Setup (not a pre-registered run)

- **Backup:** `nvs` and the app region were each read twice. The two reads were identical and matched the state restored after the Vgate session (`nvs` `0d2f21da…`, app `40804f6d…`).
- **Flash:** the frozen app was written at 0x10000 with `--after no-reset` and verified.
- **First boot (B0-01):**
  - ELF `1352e0444…`; NVS OK; a new identity address stored; 0 bonds; advertising.
  - The adapter was not found in 55 s (6 scans). Its light was off. When the owner restarted it, the board connected without any action on the board. `ATI` arrived about 1.4 s after the connect attempt began.
  - Whether the adapter had gone to sleep, lost power or had a loose contact was not determined. Adapter sleep is still untested.
- **Solicitation:** `1805+ancs`, from earlier NVS contents, kept by owner decision (above).

### P0: first pairing with the adapter connected — PASS

- Phone link up at 06:19:46.9.
- iOS refused the unencrypted reads (ATT 0x05), so the board requested pairing. The owner entered the one-time passkey in nRF Connect.
- Secured at 06:20:06.0: `enc=1 auth=1 bonded=1`, key size 16.
- First trusted read at 06:20:06.2: offset −480 min, `rule_match=1`. A confirming read 7 s later was also trusted, and the RTC was set at 06:20:13.6 (`error=ESP_OK`, `synchronized`).
- Status: `bonds=1`, subscribed to Current Time notifications.
- The owner confirmed that the displayed hours and minutes matched the phone *(note)*.
- **Adapter, from capture start to secured (06:19:41–06:20:06):**
  - 25 `ATRV` readings, 960–1,035 ms apart;
  - 49 of 49 frames with tile = `ATRV`;
  - 0 timeouts, 0 drops, 0 security events, 0 store refusals.

### B1: both links held — PASS

Window 06:20:06–06:25:40 (5.6 min), no intervention.

| Criterion | Result |
|---|---|
| Tile = latest `ATRV` (one decimal) | 666 of 666 frames; 0 stale |
| `ATRV` spacing 0.9–1.1 s | 332 intervals, 947.7–1,051.1 ms, none outside |
| Timeouts, mismatches, unparseable replies | 0 (status counters: 583 sent, 583 answered) |
| `BLE_HS_ENOMEM`, allocation failures, resets | 0 |
| Drops of either link | 0 |
| Clock: \|`jump_ms`\| ≤ 1,000 at checkpoint reads | −11 ms (06:20:37), −194 ms (06:25:30); RTC whole-second quantisation applies |
| Free internal heap ≥ 24,576 B | Lowest sample 155,215 B (lifetime low-water 110,624 B, at start-up) |
| Largest DMA-capable block ≥ 16,384 B | 69,632 B at every sample |

Recorded, not judged:
- `ATI` reply time was 91 ms, and the first `ATRV` took 139 ms. Later `ATRV` replies took a median 37 ms (5th–95th percentile 30–45 ms; standalone image: about 45 ms).
- The phone link ran at a 30 ms connection interval with a 720 ms supervision timeout.
- The dashboard's `ECU OFF / PHONE OFF` line reports the ECU and navigation phone sources, which this image does not provide. It does not reflect the CTS link.

### S1: phone first — PASS (one run, by owner decision)

**S1-01** (board restarted at 06:28:38 with the adapter off):
- **Phone.** The phone reconnected with the stored bond after one tap in Settings > My Devices, with no passkey. The link came up at 56.4 s board time and was secured at 06:29:35.8, 57.2 s after boot (`enc=1 auth=1 bonded=1`).
  - The RTC had kept the time across the software restart, so auto-sync found it in sync and did not write it.
  - `jump_ms` at reads: −85, −214, −73.
- **Adapter, powered once the phone was trusted:**
  - The owner was asked to switch it on after 06:30:19.1. The board found it at 06:30:39.0 and received `ATI` at 06:30:39.8, so `ATI` came at most 20.8 s after power-on.
  - The PC scan used to timestamp power-on records only a summary at its end, so no tighter bound exists.
- **To the end of the case (about 06:32:38):**
  - tile = `ATRV` in 237 of 237 frames;
  - 118 `ATRV` intervals, 933.7–1,078.9 ms;
  - 0 timeouts, `ENOMEM`, allocation failures or link drops; the only reset was the planned one;
  - free internal heap ≥ 155,199 B; largest DMA-capable block 69,632 B.
- **Rest of the capture (idle, to 06:35:20):** one 2,010 ms interval at about 06:34:25 is a lost log line, not a lost reading. Across it, the status counters advance 5 readings per 5 s (`v_seq` 225→230, `sent`/`ok` 227→232, 0 timeouts), and the tile stayed live. Whole capture: 542 of 542 frames; 269 intervals, 930.5–2,010.0 ms.

**Deviation:** the plan called for S1 twice. The owner judged a repeat unnecessary after a clean S1-01. Later cases reconnect the adapter several more times.

**Unplanned observation** (end of the P0/B1 capture, adapter supply switched off at about 06:28:20):
- One `ATRV` timed out, then the link dropped with reason `0x208` (supervision timeout).
- The tile went stale, and the board went back to scanning.
- The phone link stayed up.

### S2-01: adapter first, board power-on — FAIL as written, PASS by owner decision

**Owner amendment before the run:** the owner judged a reset over USB not representative of "board boots", because the board stays powered. S2 was therefore run as a real power-on: the board's USB was unplugged while the adapter was on and connected. The capture logged through the port loss (16.0 s, 06:35:26.9–06:35:42.9; the owner's estimate was about 10 s). Boot ROM lines were lost during USB re-enumeration, so the image is identified by `elf=1352e0444` in the status lines.

| Criterion | Result |
|---|---|
| `ATI` ≤ 30 s after boot, no human action | 2.7 s (reset reason 1, power-on) |
| Phone back with the stored bond | One tap in Settings, no passkey; `enc=1 auth=1 bonded=1` at 43.1 s board time |
| Clock after power loss | RTC `oscillator-stopped` at boot (`--:--`). Two agreeing trusted reads 7 s apart set it at 06:36:35.7 (`ESP_OK`). Checkpoint read `jump_ms=87` |
| Tile = `ATRV` | 119 of 119 frames to 06:36:46; 328 of 328 to the 06:38:30 checkpoint |
| `ATRV` spacing 0.9–1.1 s | **Missed: 1 interval, 894.5 ms** (of 59 to 06:36:46; of 164 to the 06:38:30 checkpoint). All others were within the range |
| Timeouts, `ENOMEM`, allocation failures, drops, store refusals | 0 (166 sent, 166 answered by the checkpoint) |
| Memory floors | Free internal heap ≥ 155,195 B; largest DMA-capable block 69,632 B |

**Cause of the miss.** The board schedules `ATRV` 1 s apart, but the criterion is judged on reply arrival. The adapter's first `ATRV` reply after a connection was slow (142 ms; the next was 36 ms). That shortened the first reply-to-reply interval to 894.5 ms. Nothing on the board ran late or skipped a reading. The same pattern appeared at other connections (B0-02 also gave a first interval under 900 ms, before any judged run). The table includes later connections, found by the second reviewer:

| Connection | First reply | Next reply | First interval |
|---|---|---|---|
| B0-02 | 139 ms | 37 ms | 899.0 ms |
| S1-01 | 85 ms | 45 ms | about 960 ms |
| S2-01 | 142 ms | 36 ms | 894.5 ms |
| A1-01 (reconnect) | 52 ms | 41 ms | 990.0 ms |
| R1-01 | 92 ms | 35 ms | 944.0 ms |

**Owner decision (2026-12-02 UTC):** accepted as an artifact of the adapter's first-reply latency. The raw interval stays in the record.
- For the remaining runs, a short first interval after a new adapter connection, with a slow first reply as the cause, is reported in the same way.
- Any other out-of-range interval is judged as written.

### S2: second run skipped by owner decision

The owner chose to go to A1 after S2-01. S2-01's cold-boot connect took 2.7 s, and R1 is another cold boot.

### A1: adapter power cycle — PASS (one run, by owner decision)

**A1-01** ran on the S2-01 boot, about 4 min after power-on, with both links up.
- **Power off at about 06:40:26 UTC.**
  - The last reading was **5.30 V**, the adapter measuring its own collapsing supply. The tile showed it, equal to `ATRV`.
  - The next request timed out, and the link dropped with reason `0x208`.
  - The tile went stale 3.1 s after the last reading and stayed stale in all 121 outage frames.
- **Power on.** The watcher saw the first 0x18F0 advertisement at 06:41:28.69. `ATI` followed about 1.1 s later, with no action.
- **Outage:** about 62 s, not the planned 30 s (operator timing; deviation).
- **Phone link and clock:** no phone drop; checkpoint read `jump_ms=−327`.
- **To the end of the case (about 06:41:50):**
  - tile = `ATRV` in 100 of 100 frames;
  - 47 intervals, 975.0–1,080.0 ms;
  - 0 `ENOMEM`, allocation failures or resets; the only timeout was at the planned loss;
  - free internal heap ≥ 155,195 B; largest DMA-capable block 69,632 B.
- **Deviation:** the plan called for A1 twice; the owner skipped A1-02.
- **Observation for the voltage decision:** a brownout reading (5.3 V) reached the tile for one reading before the link dropped. On the bike, a value like this could briefly look like a real battery reading.

### F1-01: phone Bluetooth off (Control Center) — PASS, with an observation

This ran on the S2-01 boot. The owner used the Control Center Bluetooth button for both off and on.

| Time (UTC) | Event |
|---|---|
| 06:44:21.3 | Bluetooth off: iOS kept the LE link open, sent a Service Changed indication and withdrew the Current Time Service. The board's 5 rediscovery attempts found it absent (status 14) and stopped. The link stayed encrypted and bonded, with no time service, and the board did not advertise |
| 06:46:13.7 | Bluetooth on: iOS ended the link (reason 531 = 0x213, remote user terminated). The board advertised again |
| 06:46:15.8 | The phone reconnected **by itself**, with no tap |
| 06:46:16.2 | Secured with the stored keys |
| 06:46:16.8 | CTS rediscovered |
| 06:46:17.0 | Trusted read, `jump_ms=239`, resubscribed |

- **Voltage unaffected:**
  - tile = `ATRV` in 339 of 339 frames, never stale;
  - 169 intervals, 930.0–1,080.0 ms;
  - 0 timeouts, 0 adapter drops.
- **Clock:** ran from the RTC throughout (22:43–22:46) and kept its trusted set.
- **No `ENOMEM`, allocation failures or resets.** Free internal heap ≥ 155,195 B; largest DMA-capable block 69,632 B.

**Observation:**
- The Control Center button is not a radio-off. For about 2 min the board held a phone link with no time service and could not get the time back on its own.
- Recovery here came only because iOS ended the link when Bluetooth was turned on. If iOS had kept the link without republishing the service, the board would have stayed there until the link dropped.
- A later image could restart discovery periodically while linked without the service. This does not fail a criterion here: the clock keeps its last trusted time during phone loss.

### F2: phone out of range — not run, by owner decision

The owner judged it not a realistic case for this setup, because the phone stays next to the display in use (as decided for the phone-time bench on 2026-11-30). The nearest real-world event, walking away at a stop, is close to the R1 power-cycle case.

### R1-01: board power cycle with both links up — PASS

Both links were up (status at 06:48:04). The owner unplugged the board's USB at about 06:51:57 UTC and plugged it back in at about 06:52:10 (port loss logged for about 12 s). Reset reason was power-on, and the status lines identify the image as `elf=1352e0444`.

| Criterion | Result |
|---|---|
| Adapter: `ATI` ≤ 30 s after boot, no human action | 2.7 s |
| Phone link return | **Not automatic.** The board advertised fast for 30 s and then slow; no reconnect in 77 s. After **one tap** in Settings > My Devices, the link was secured with the stored keys at 78.1 s board time (no passkey, no re-pairing) |
| Clock after power loss | `--:--` from boot (RTC `oscillator-stopped`). Two agreeing trusted reads 7 s apart set the RTC at 06:53:36.7 (`ESP_OK`). Checkpoint `jump_ms=75`. Dashboard showed `22:53` |
| Tile = `ATRV` | 196 of 196 frames |
| `ATRV` spacing | 98 intervals, 944.0–1,021.0 ms |
| Timeouts, `ENOMEM`, allocation failures, drops, store refusals | 0 |
| Memory floors | Free internal heap ≥ 155,179 B; largest DMA-capable block 69,632 B |

The phone result matches the phone-time record (iOS 26.6.1): with persistent bonds, iOS needs one tap after the board restarts. In F1, iOS reconnected by itself only because it had restarted the link from its own side.

### E1-01: endurance, 30 min — PASS

This ran on the R1-01 boot, from 06:54:44 to 07:25:10 UTC (30.4 min), with no intervention. A checkpoint `read` and `status` were sent every 5 min.

| Criterion | Result |
|---|---|
| Tile = `ATRV` | 3,649 of 3,649 frames; never stale |
| `ATRV` spacing 0.9–1.1 s | 1,822 intervals, 945.0–1,078.9 ms, none outside |
| ≥ 99 % of expected readings | 1,823 readings in 1,826 s, so 99.8 % of the expected 1 Hz count (status counters: 1,973 sent, 1,973 answered since boot) |
| Timeouts, mismatches, unparseable replies | 0 |
| `BLE_HS_ENOMEM`, allocation failures, resets | 0 |
| Drops of either link | 0 (`link=1 bonds=1` at all 7 status checkpoints) |
| Clock \|`jump_ms`\| ≤ 1,000 | 345, −233, −77, 79, 380, −327, −73 ms; every read `in-sync`, no RTC write |
| Free internal heap ≥ 24,576 B | `VGATE mem` (365 samples) 155,323–155,343 B; dashboard ticks 155,179–155,215 B; one `CTS status` sample 145,079 B at 07:19:46. Lifetime low-water 110,624 B (start-up), unchanged |
| Largest DMA-capable block ≥ 16,384 B | 69,632 B at all 365 samples |

**Drift, reported only:**
- The periodic `VGATE mem` samples stayed within a 20 B band, and the dashboard ticks within 36 B. The largest block did not move.
- One `CTS status` sample at 07:19:46 read about 10 kB lower (145,079 B). Inference: it caught a short allocation, like the dips in the coexistence record. It is far above the floor.

### Restoration — PASS

Restore started at 07:26:56 UTC.
- **Write-back:** the session backups were written back, `nvs` (24,576 B at 0x9000) and the app region (3,145,728 B at 0x10000). esptool reported "Hash of data verified" for both.
- **Read-back:** fresh reads matched the backups byte for byte (`nvs` `0d2f21da…`, app `40804f6d…`).
- **Boot:** the ordinary dashboard booted (ELF `9397c4fe2…`) and ran timeline steps 0–17, with no `VGATE` or `CTS` lines. This also removed the phone bond and the bench identity from the board.

## Summary

| Case | Result |
|---|---|
| P0 first pairing with the adapter connected | PASS |
| B1 both links held | PASS |
| S1 phone first | PASS (one run; repeat skipped by owner) |
| S2 adapter first (real power-on) | FAIL as written, PASS by owner decision (first-reply interval 894.5 ms); repeat skipped by owner |
| A1 adapter power cycle | PASS (one run; repeat skipped by owner) |
| F1 phone Bluetooth off (Control Center) | PASS, with an observation |
| F2 phone out of range | Not run (owner decision) |
| R1 board power cycle | PASS |
| E1 endurance, 30 min | PASS |
| Restoration | PASS |

Open items for the owner:
- the phone needs one tap after every board power-on;
- a phone link with no time service is not retried;
- brownout readings at adapter power loss reach the tile;
- the adapter's ATRV offset and correction;
- adapter sleep (untested).
