# Radios during the startup animation (`MFD_STARTUP_PARALLEL_LINKS`)

Status: board measurements and fallback tests, 2026-12-05 UTC (the evening of 2026-12-04 Pacific). Tracks [#75](https://github.com/SumedhSankhe/interceptor650-mfd/issues/75). The option is **default off and not in `live`**; the owner decides after these numbers.

## What changed

- `MFD_STARTUP_PARALLEL_LINKS` (needs `MFD_STARTUP_ANIMATION` and `MFD_OBD_PHONE`): `app_main` spawns a one-shot task (`links`, core 0, priority 1, 6,144 B stack) just before `startup_animation_play()`. It calls `cts_bench_start()`: NimBLE controller and host, phone/pod advertising, the Vgate central and the OBD supervisor. Without the option the same call runs after the animation, as before. BLE stays on core 0 and the decoder on core 1; animation, ribbon and timing are untouched. The task logs one `links:` line (start, duration, stack high-water mark, internal-heap lifetime minimum).
- Always compiled (also with the option off): before the ribbon strips are created, `ribbon_away()` allocates and frees 8 KB through LVGL's allocator; if that fails the strips are skipped and the cover image is removed as without the ribbon. LVGL halts (`LV_USE_ASSERT_MALLOC`) when an object allocation fails, so without the probe a failure there would hang.
- Test only: `MFD_STARTUP_FAULT_FLASH` reads a fault code from a flash word at 0x700000 (outside every partition) so fallbacks can be exercised without a rebuild. Magic `0x464C5400`, code in the low byte: 1 asset truncated mid-frame, 2 asset empty, 3 frame 40's zlib data corrupted in RAM (16 bytes XORed), 4 canvas allocation fails, 5 strip probe fails, 6 frame 40's zlib data truncated.
- Variants (local only, not in `all`/CI): `links-base` (`live` options plus `MFD_HEAP_REFRESH_LOG` and `MFD_STARTUP_HANDOFF_LOG`), `links-parallel` (+ option), `links-fault` (+ option + injector). All three were built from commit `009a8f9` with `firmware/build.sh`; the version string reads `v0.1.0-2-g009a8f9b289a-dirty` (a line-ending difference in `build.sh` in the work tree marked it dirty; the sources are the commit's).

| Image | Size (B) | SHA-256 |
|---|---:|---|
| links-base | 2,327,568 | `93e0523a2aaa8c2b2c4e5011439563e8a5d6f70e07c170012249ebae71e39b51` |
| links-parallel | 2,327,936 | `a5c4312a027a972eefce71d050133af535b08b86d5d230926a9a7beb597cdd77` |
| links-fault | 2,328,336 | `0bfe6f0ef20a8cb09f3d3c847555fbd97dd9ed94f210637370af3cc92ec5a316` |

## Method

Board: Waveshare ESP32-S3-Touch-AMOLED-1.43 on USB power, COM3 (16 MB flash). App-only writes at 0x10000 (`python -m esptool --chip esp32s3 -p COM3 -b 460800 --after hard_reset write_flash 0x10000 <app>`, hash verified); NVS never written. The real Vgate is on the motorcycle, so one `tools/obd/vgate_sim.py --seed 1` instance (Windows, `C:\Users\Sumedh\.venvs\mfd-ble\Scripts\python.exe`) served as the adapter for all runs. **No phone was linked in the timing runs above** (the owner joined later; see the owner session). Each boot: `python tools/ribbon_board_capture.py COM3 <dir> --boots N --seconds 20|22 --prefix off|on` (console `restart`), logs summarised with [tools/links_summary.py](../../../tools/links_summary.py). Times are device uptime from reset. Order: OFF ×6, ON ×6, fault runs, then OFF ×5 and ON ×5, twice, alternating. Filtered logs (refresh, ribbon-frame, OBD value and boot-ROM lines removed) and the summary are in [evidence/2026-12-05-parallel-links/](../../evidence/2026-12-05-parallel-links).

## Results: option OFF against ON (16 boots each)

| | OFF | ON |
|---|---|---|
| Faults | none | none (one log, `r3/on-boot5`, ends before the dashboard line because the capture window was cut short; its animation line is normal) |
| Animation: late frames / 150 | 94 | 96–98 |
| Animation: slip | 652–655 ms | 707–741 ms (**+55 to +90 ms**) |
| Ribbon duration | 0.903 s | 0.903–0.906 s |
| Reset → first dashboard refresh | 5,786–5,831 ms (median 5,790) | 5,852–5,882 ms (**+60 to +90 ms**) |
| Reset → pod advertising (phone can find the board) | about 5.3 s (`POD state what=adv`, `t_us` 5,285,701 in the one log checked) | 0.92 s |
| Radio start (`cts_bench_start`) | after the animation | starts at 0.775 s uptime, returns after 153 ms (usual) or 2.78 s (slow case, below) |
| Reset → OBD link up (simulator) | 16.4–19.9 s; 8.6 s in two boots (note below) | 11.9–14.8 s |
| Reset → first valid OBD value | 17.2–18.7 s (two boots had none within 20 s) | 12.7–15.6 s |
| Internal heap, lifetime minimum | 46,684–49,112 B | **43,344 B** (15 boots), **40,180 B** (1 boot, slow case) |
| DMA-capable internal minimum | 38,896–41,324 B | 35,556 B / 32,392 B |
| Largest internal block, lowest sampled | 31,744 B | 31,744 B |
| PSRAM lifetime minimum | 5,432,056 B | 5,420,152–5,420,168 B (−11.9 KB) |
| Internal free at animation hold end | 147,803 B | 81,495 B (the radio stack is already resident) |

- **Gain.** The radios, and so the phone-visible advertising, come up about 4.4 s earlier, and the first valid OBD value arrives about 4–5 s earlier. Link-up latency from radio start is about 11–12 s in both (the simulator's connect time dominates), so the gain is the head start.
- **Cost.** The internal-heap floor is 3.3–5.8 KB lower in the usual case (43.3 KB against 46.7–49.1 KB) and 6.5–8.9 KB lower in the slow case; the largest block is unchanged at 31,744 B. The floor is set inside the radio start: the `links:` line, printed when it returns, already reads 43,344 B. The animation slips 55–90 ms more and the first dashboard comes 60–90 ms later; the animation was not shortened. Late frames: +2 to +4.
- **Links-task stack.** 1,712–3,456 B of 6,144 B left at the lowest point, so 2.7–4.4 KB used; 4,096 B would be marginal. The 6 KB is part of the floor drop while it runs.
- **Slow case (cause not established).** In 1 of the 16 ON boots, and in 4 of 8 extra boots on `links-fault` with code 0 or 5 (`links: … took_us=2,77x,xxx int_min=40164`), `cts_bench_start` took 2.77 s instead of 153 ms. The host synced and advertised within 0.9 s, but the `OBD config` line (the Vgate supervisor) came only at the end of the animation, so the Vgate scan starts late in those boots. Untested hypotheses: the task is starved by the display loop, or it waits on the LVGL lock the animation holds (`cts_clock.cpp` and `pod_listen.c` take that lock from helper tasks). Which mode a boot gets is not set by the build. Those 8 extra logs are not kept in the repository; their `links:` lines are quoted here.
- **OBD link timing is simulator-dependent.** Link-up varied between runs of the same image (OFF: 8.6 s in the first boot after each flash, 16.4–19.9 s otherwise; `links-fault` code 0: 3.5–6.1 s). Rssi was −81 dBm in the OFF logs and −43 dBm later. Trust the head start, not the absolute times.
- PSRAM free after the animation matched OFF.
- **Not measured.** The first 38 boots had no phone. In the owner session the phone linked, but reset → phone link was not timed against OFF and the pairing-PIN overlay was not exercised (`pod_listen.c` gives up on its overlay if the LVGL lock is not free within 200 ms, so a PIN shown during the animation would be missed); the real Vgate; the motorcycle; the NimBLE host's stack headroom with a phone link; per-frame pacing beyond the late-frame count and total slip (no frame timestamps were logged).

## Fallbacks (`links-fault`, one boot each; code 0 behaves as ON)

| Code | Fault | Log | First dashboard refresh | Radios | Animation |
|---|---|---|---|---|---|
| 1 | asset truncated mid-frame | `asset rejected; skipping` | 758 ms | started at 0.71 s (105 ms), OBD link up | none |
| 2 | asset empty | `asset rejected; skipping` | 758 ms | same | none |
| 3 | frame 40 zlib bytes corrupted | `frame 40 rejected; stopping`, `complete=0 frames=40/150` | 1,639 ms | started, OBD link up | stopped at frame 40, image removed, dashboard shown |
| 4 | canvas allocation fails | `no memory; skipping`, `complete=0 frames=0/150` | 758 ms | started, OBD link up | none |
| 5 | strip allocation probe fails | `no memory for the ribbon strips; cutting to the dashboard`, `complete=1 frames=150/150` | 5,381 ms | started (slow case in this boot), OBD link up | full animation, then a cut: hold end to dashboard 49 ms |
| 6 | frame 40 zlib data truncated | `frame 40 rejected; stopping` | 1,640 ms | started, OBD link up | stopped at frame 40 |

No panic, abort, watchdog or allocation-failure line in any of them. Limits:

- The decoder rejects a frame only on an inflate error or a span outside the canvas. The canvas CRC is checked at build time (`pack.py`), **not at run time**, and zlib's Adler-32 is not verified, so corruption that still inflates would play as wrong pixels. The 16 bytes altered in code 3 happened to break the stream.
- Codes 4 and 5 inject the failure at the call site (canvas pointer, probe); the real allocators were not made to fail. LVGL's `lv_img_create` for the cover image still has no guard and halts if it fails.
- The panel was not watched, so the look of the abrupt cut after a stopped animation was not seen.

## Owner session: look, phone and RE app (2026-12-05 UTC)

`links-parallel` flashed app-only at 0x10000, a second `vgate_sim.py` instance (seed 2), the owner at the board with the RE app. Four boots (`restart`, 45 s each), then three boots of `links-base` (OFF) for comparison. Logs: [evidence/2026-12-05-parallel-links/owner/](../../evidence/2026-12-05-parallel-links/owner).

- **Tearing and banding: the owner saw none** in the four ON boots (answer in this session, "None seen"). Not asked about the OFF boots.
- **RE app: linked, time OK** (the owner's answer, "Linked, time OK"). The log shows the phone connecting at 0.99 s, 17.2 s, 1.01 s and 1.00 s (`POD state what=connected`), the time exchange (`what=time`) and the pod characteristics found within about 3 s of the link. The owner reported no problem with time or navigation.
- **Slow case:** 1 of 4 ON boots (boot 2: `took_us=2,767,122`, internal minimum 41,984 B); the other three took 153 ms (minimum 42,108 B). With the phone linked the floor is 42,108 B, not 43,344 B. Animation: 96–97 late frames, slip 695–749 ms; first dashboard 5.33 s (fast) / 5.84 s (slow case) in these boots.
- **Finding: the Vgate connect fails while the phone is linked.** When the phone connected first, every Vgate connect attempt failed with `rc=519` (25, 35 and 36 attempts in ON boots 1, 3 and 4) and the OBD link came up only after the phone disconnected (boot 1: 34.5 s, phone disconnect at 33.3 s) or never within 45 s (boots 3, 4). In boot 2 the Vgate linked first (15.0 s) and the phone joined at 17.2 s with no failure. **The same happens with the option OFF** (`links-base`: `rc=519` 34 and 33 times in boots 1 and 3, where the phone linked at 5.4 s; boot 2 had the Vgate first). So it is not caused by the option, but the option makes it more likely: the board advertises from 0.9 s, so a phone that reconnects at once (3 of 4 boots here) beats the Vgate scan, while with the option off the Vgate has a head start of a few seconds. `0x207` as an HCI "memory capacity exceeded" error is a guess, not verified; the cause is not investigated. Worth its own issue before the option is enabled. The simulator is a Windows BLE peripheral, so a real Vgate may differ.

### Note: phone Bluetooth toggled during the owner session (2026-12-05 UTC)

The owner reported toggling the phone's Bluetooth off and on with the RE app open and that it would not reconnect, and asked whether the phone or the board was at fault. The seven captures (4 ON, 3 OFF, 45 s each) contain **one** pod disconnect: ON boot 1, `CTS link=0 reason=531` at 32.3 s uptime (0x213, an HCI "remote user terminated connection": the phone side ended the link). Within 1.3 ms the board logged `CTS advertising=1 rc=0 interval_us=20000` and `POD state what=adv detail=fast`, with no error. For the 12 s until the capture ended there is no further pod event: no connection, encryption, bond or pairing line, and no advertising error or stop. (The Vgate simulator linked 1.2 s after the disconnect, so the central side kept working.) The other six boots show no disconnect and `bonded=0` throughout. Reading: **no board-side fault is visible in this window**, and no phone attempt reached the board inside it, which leans phone/app-side; it is not conclusive, because the captures end at 45 s, nothing is logged about the advertising state beyond its changes, the toggle may have been made in a window outside the captures, and a link attempt that fails below the host log would not appear. Separately, `POD state what=adv detail=start-failed` appears when the phone connects while the Vgate link is already up (ON boot 2, OFF boot 2): with both links up the board cannot re-advertise, as with two connections, so a phone that disconnects in that state may find the board not advertising. Whether that applies here is unknown (in boot 1 the Vgate linked after the disconnect). To settle it, run the toggle again with a capture covering it and a BLE scanner (such as nRF Connect) on a second device. This happened on the ON image; the same RE-app toggle was not tried on OFF.

## Real Vgate: boot and connect order on the PR #128 build (2026-12-05 UTC, owner at the bike, stationary)

The board ran `live` built from `778d86b` (PR #128; `elf=4b71002c` in every `SD log=on` line, app SHA-256 `06028636a52c76054146a5f8721d9f4545c8cb6b88b50e7bb0424f399b212298`), which has `MFD_STARTUP_PARALLEL_LINKS` with the links task on core 1 as on `main`. The adapter was the real Vgate on the motorcycle with ignition on, not the simulator. Raw SD logs `LOG00232` to `LOG00235` are private (about 28 min in four boots). Times are seconds from boot.

**Boots.** All four: `SD mount=ok`, no fault, abort, backtrace or watchdog line, no reset other than the boot itself (`reset_reason=11` for the first boot after the flash, `1` after). Radio start `links: core=1 started during playback`: `took_us` 103,293 / 46,709 / 75,270 / 115,300, so **no slow link start in 4 of 4** (the slow case was 2.77 s). Internal-heap minimum (`links:` line and every `VGATE mem` line, the same value): 42,244 / 44,472 / 42,560 / 42,236 B.

| Boot | Log | What it was | Result |
|---|---|---|---|
| 1 | `LOG00232` | 14.2 min, no Vgate and no phone | adapter never found: 19 failed scans, `connects=0` |
| 2 | `LOG00233` | S1, Vgate first, 67 s | below |
| 3 | `LOG00234` | S2, phone first, 10.3 min with engine run | below |
| 4 | `LOG00235` | 2.9 min, no Vgate and no phone | adapter not found: 5 failed scans |

**S1, Vgate first (`LOG00233`).** The Vgate connect started at 1.217 s (rc=0), the link was ready at 2.263 s and the OBD link up at 2.280 s (2.3 s after boot). First valid RPM at 3.66 s; `0900`, `0904` and `0906` answered 4.01 to 4.23 s. The phone linked at 48.55 s (wall 11:32:59), 46.3 s after the Vgate was ready; ID reply 1.0 s after the link and the clock set 11:33:00 UTC. OBD stayed up. At the phone connect the log shows `ble_gap_adv_validate rc=6` and `POD state what=adv detail=start-failed` (see below).

**S2, phone first, the real Vgate (`LOG00234`). Bug #126 reproduced on the real adapter.**
- The phone linked at 0.966 s (clock set 11:34:00). The first Vgate attempt came 0.09 s later, at 1.058 s, and **failed with `rc=519`, 27 times in all (`conn_fail=27`)**, about once a second, with `why=connect_rc` each time, until the phone ended its link (`CTS link=0 reason=531`) at 34.418 s.
- **OBD never came up while the phone stayed connected** (33 s). The next Vgate attempt, 0.26 s after the phone disconnected, succeeded: link ready at 35.713 s, OBD up at 35.732 s, first valid RPM at 36.50 s, Mode 09 at 36.74 s.
- Afterwards the phone connected twice more with the Vgate already linked (59.83 s, 565.41 s). Both got their ID reply in about 1 s, OBD kept running (about 564 s of 1.0 Hz samples from 36 s to the end), and the phone's own disconnects (`reason=531`, "phone ended the link", at 548.8 s and 596.6 s) did not affect OBD. So the failure is specific to the Vgate connecting while the phone is linked, not the other way round. Each phone disconnect restarted fast advertising immediately (`what=adv detail=fast`) and the phone reconnected after 16.6 s once; the log shows no reconnect attempt that failed.
- Not seen: `ble_drops=1` in the last status line is the Vgate link ending at 601.45 s (`why=disconnect`, after one request timeout at about 600 s, 71 s after the engine stopped), not a radio drop with the phone present. Its cause is not in the log.

**Advertising after a phone connect.** On all three phone connects with the Vgate already linked (S1 at 48.55 s; S2 at 59.83 s and 565.41 s) NimBLE logged `ble_gap_adv_validate rc=6` and the pod state `adv detail=start-failed` right at the connect. On the phone-first connect (S2, 0.97 s) the advertising restart succeeded (`adv detail=slow`). None of these connects failed or lost the ID reply. The logs do not say why the restart is refused with the Vgate linked.

**S3 to S6 (idle session, `LOG00234`).** Engine running 11:35:00 to 11:42:47 board time; blips to 3640 (461 s), 2930 (464 s) and 4020 rpm (511 s) at throttle 23 % at most; no fault, refresh or OBD error line during them: `timeouts=0 desyncs=0 late=0 write_fail=0 ev_dropped=0 internal=0` in every status line until the Vgate dropped. Engine off from 529.5 s with ignition on: RPM read 0, `valid`, until about 600 s and the link held for 71 s. The trims, loop status and warm-up are in [ecu-map-fit.md](../../research/ecu-map-fit.md#addendum-2026-12-05-mode-09-and-a-stationary-cold-start-pr-128-build). Not covered by a log: S5 as a separate warm-idle step (the oil reached 77 degC at most), S7 as a labelled step (the log has one phone disconnect at 548.8 s and a reconnect at 565.4 s with the Vgate linked; whether that was the Bluetooth toggle is for the owner to say; the board re-advertised at once and OBD stayed up), the screens by eye, and anything the owner noted by hand on the phone.

**Owner, by eye (2026-12-05):** S3 (throttle blips) and S5 (warm-idle blips) were "clean visually". The owner kept no times; the log shows one blip group (448 to 512 s of `LOG00234`), so which of the two steps it was is not recorded.

**Owner, S7 (2026-12-05):** the 548.8 s disconnect and 565.4 s reconnect in `LOG00234` were the phone Bluetooth toggle, with the Vgate linked. The owner reports the phone only reconnects when the RE app is brought to the front, so the 16.6 s gap is the phone's behaviour, not a board failure; the board re-advertised at once and OBD stayed up. The 596.6 s disconnect is the phone ending the link again. The adapter voltage (`ATRV`) supports the owner's reading that the ignition went off before the drop and the ECU stayed powered by its relay for a while: it fell from 12.8 to 13.4 V while charging to 11.4 V at the engine cut (529.5 s), sank to 10.9 V by about 545 s, then stepped up to 11.2 to 11.3 V at about 577 s (a load switched off), 23 s before the ECU stopped answering (600 s). The log does not record the ignition itself, so the 577 s step is an inference.

The board was left on this PR build, not restored to `main`'s `live`.

## Restore

After the owner session `live` was built again from `origin/main` `0e3ff64` in a clean worktree (`firmware/build.sh live`, version `v0.1.0-1-g0e3ff64ae290`, 2,325,744 B, SHA-256 `f7e000f33baab76a2b76650e93c0f921abd75caecf935b61109999a1d84ac553`) and written at 0x10000 with the hash verified, NVS kept; the fault word at 0x700000 had been erased earlier. It booted to the dashboard (`startup animation: complete=1 frames=150/150 late=94`, first dashboard refresh 6,207 ms after reset, no fault; [evidence/2026-12-05-parallel-links/live2/](../../evidence/2026-12-05-parallel-links/live2)). An earlier build of the same commit that evening had SHA-256 `2b63452b…813bb`: the two builds of one commit differ (the build is not bit-reproducible on this machine; cause not investigated), so the second hash is the one on the board. Both simulators were stopped and COM3 is released.

## Proposed text for #75

- **Validate on the board:** tearing and banding: **none seen by the owner** in four `links-parallel` boots (tick). The adapter half of "a run with the adapter and phone linked" is done with the simulator (38 boots, no fault); the phone half is done in the owner session (RE app linked, time OK, 4 boots) but exposed the Vgate-connect failure with the phone linked (above, also present with the option off); suggest ticking with that note.
- **Integrate optional non-blocking playback with graceful fallback:** the option exists and is measured (this record). Fallbacks for rejected, truncated, empty and corrupt-stream assets and for canvas and strip allocation were exercised on the board and reached the dashboard with the radios running. Caveats to write into the tick: no run-time CRC, real allocator failure not forced, no real adapter.
- **Owner decision:** enabling the option moves the radios ~4.4 s earlier, costs about 3–6 KB of internal-heap floor (up to 9 KB in the slow case) and +60–90 ms to the first dashboard. Understand the slow case and the `rc=519` failure before enabling it.

## Links task on core 1: 50-boot test (2026-12-05 UTC)

Question from the owner: both radios and the animation's display loop share core 0 while core 1 only decodes; is the slow link start core-0 contention? Test option `MFD_STARTUP_LINKS_CORE` (0 or 1, default 0, only with `MFD_STARTUP_PARALLEL_LINKS`) pins the links task; the NimBLE host, the BLE controller and the main task stay on core 0 (`CONFIG_BT_NIMBLE_PINNED_TO_CORE_0`, `CONFIG_BT_CTRL_PINNED_TO_CORE_0`, `CONFIG_ESP_MAIN_TASK_AFFINITY_CPU0`). Variants `links-core0` and `links-core1` (local only), built from `origin/main` `f90b6c4` plus this change, with the parallel option on and the heap and hand-off log options. SHA-256 `caee17756b2625b1…2702af` (core 0) and `5b38b1f677bb9b3b…741fdd0a` (core 1). 50 boots of core 1, then 30 of core 0 as the control, no phone, one `vgate_sim.py` instance, 12 s per boot, unattended (the owner said nobody needs to be at the board). Per-boot summaries: [evidence/2026-12-05-parallel-links/core-test-summary.txt](../../evidence/2026-12-05-parallel-links/core-test-summary.txt).

| | links task on core 0 (30 boots) | links task on core 1 (50 boots; 49 logged the `links:` line) |
|---|---|---|
| Slow start (`took_us` about 2.76 s) | **7 of 30** (23%) | **0 of 49** |
| Radio start duration, fast boots | 153 ms | 49–53 ms |
| Reset → pod advertising | 0.917–0.919 s (3.5 s in one boot) | 0.763–0.772 s |
| Internal-heap lifetime minimum | 43,344 B (18 boots), 40,080–40,180 B (9), 39,884 B (3) | 43,076 B (34 boots), 45,124–46,100 B (12), 41,288–41,356 B (3), 43,132 B (1) |
| Animation slip (median / range) | 716 / 682–758 ms | 708 / 703–739 ms |
| Late frames | 94–100 | 94–98 |
| First dashboard refresh | 5.29–5.88 s | 5.35–5.90 s |
| Faults (panic, abort, watchdog, allocation failure) | none | none |

Reading: pinning the links task to core 1 removed the slow start in this test (0 of 49 against 7 of 30; earlier runs had it in about 1 boot in 4 to 1 in 3), made the radio start about three times faster and the pod advertise 150 ms sooner, with the animation unchanged. The low-heap cases that went with the slow start (about 40 KB) did not appear; the floor is 43.1 KB typically and 41.3 KB at worst (3 boots, cause not examined), against 39.9 KB at worst on core 0. This supports the contention hypothesis (the links task waiting for the display loop on core 0) but does not prove the mechanism, and it did not separate core contention from the display lock. Not tested: a phone linked, the real Vgate, any time beyond 12 s per boot, and the Vgate `rc=519` failure, which this does not address. The `live` image is unchanged by this test and keeps the links task on core 0 until the owner decides.

## Owner decision: enabled in `live` (2026-12-05)

The owner decided on 2026-12-05 that `MFD_STARTUP_PARALLEL_LINKS=ON` goes into the `live` image on `main` ("In live on main", relayed by the coordinating session and confirmed by the owner in this session when merging). It is enabled **despite** two open questions, so that the SD ride logs collect evidence in normal use:

- **Slow link start.** About one boot in three: `cts_bench_start` takes about 2.77 s instead of 153 ms, the Vgate supervisor starts at the end of the animation, and the internal-heap floor reads about 40.2 KB (usual 43.3 KB; 42.1 KB with a phone linked). Cause unknown.
- **Vgate connect with a linked phone** fails with `rc=519` until the phone leaves; present with the option off too, but more likely with it on. Cause and fix (#126): [verification/radio/adv-gate.md](adv-gate.md).

What the `live` SD log shows for these, with no extra logging: the `links:` line (`took_us`, `begin_us`, stack high-water mark, internal-heap lifetime minimum `int_min`) distinguishes the fast and slow start; the `OBD config` line and the first `VGATE link state=connecting` line give the Vgate scan start; `VGATE mem … int_free= int_min= int_largest= dma_min=` lines (periodic, from the Vgate supervisor) give the internal-heap lifetime minimum and largest block (the `min=` in the `mfd: step=` lines is a different, higher figure and must not be used for the floor); `CTS link=` / `POD state` lines give phone connect and disconnect with reasons; `VGATE link … rc=` gives the connect failures. Not in the log without the heap/hand-off options: the heap at animation hold end and the ribbon timings; they are not needed to tell the two start modes apart.

## Owner decision: links task on core 1 in `live` (2026-12-05)

After the 50-against-30-boot result above (0 of 49 slow starts on core 1, 7 of 30 on core 0), the owner decided on 2026-12-05 ("Yes it should", relayed by the coordinating session; asked in this session when merging) that `live` pins the links task to core 1: the `live` row now sets `-DMFD_STARTUP_LINKS_CORE=1`. The `links:` log line now includes `core=`. The NimBLE host, controller and main task stay on core 0. A confirmation run with a phone linked follows the merge (recorded below once done); until then the core-1 result rests on simulator-only boots.

## Reproduce

```
bash firmware/build.sh links-base links-parallel links-fault
python -m esptool --chip esp32s3 -p COM3 -b 460800 --after hard_reset write_flash 0x10000 firmware/waveshare/builds/<variant>/interceptor650_mfd.bin
python tools/obd/vgate_sim.py --seed 1 --log <new file>
python tools/ribbon_board_capture.py COM3 <dir> --boots 5 --seconds 20 --prefix on
python tools/links_summary.py <dir>/*.txt
```

Fault code N on `links-fault`: write the four bytes of little-endian `0x464C5400 | N` at 0x700000 with `esptool write_flash`.
