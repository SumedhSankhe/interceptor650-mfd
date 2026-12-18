# Report 2: resources and radio coexistence

Returned as text by the research agent (its file write was refused). Labels: M measured (doc, date), C code/config, V vendor docs, E estimate. Nothing built, flashed or run.

## 1. Internal RAM: the blocker, with levers
- v1 `live-alerts`: 107-110 KB free steady, lowest 57-58 KB (M, verification/display/image-cleanup.md 2026-12-13; radar build). Rotation 60 renders into a 434 KB PSRAM frame with two 11 KB internal strips (M, 2026-12-12).
- v2: about 62 KB free, 26 KB lowest; boot dips 9,092 B with the warm-up change, 4,996 B before, phone streaming (M, v2 README 2026-12-09/12-13).
- Costs: BLE init 38 KB plus one ~30 KB contiguous controller block (M); Wi-Fi init 47-57 KB (M); decoder 15.4 KB internal + ~0.5 MB PSRAM, must start after Wi-Fi (M); v2 has no NVS (~24 KB) which v1 needs.
- Merged estimate (E, two routes): 20-30 KB free steady, lifetime low 5-15 KB, under the project's 24,576 B floor.
- Levers: v1's layers `ESP_WIFI_RX_IRAM_OPT=n`, `ESP_WIFI_IRAM_OPT=n`, `ESP_PHY_IRAM_OPT=n` (V: RX_IRAM_OPT alone ~17 KB); `ESP_WIFI_STATIC_RX_BUFFER_NUM` 10 -> 6 -> 4 with `RX_BA_WIN` matched (~6-10 KB); dynamic RX/TX buffers 64 -> 16; h264 task stack to PSRAM (12 KB) within PSRAM-stack rules; lower `SPIRAM_MALLOC_ALWAYSINTERNAL` from 16384; boot order BT, Wi-Fi, decoder warm-up, tasks. Keep `SPIRAM_FETCH_INSTRUCTIONS`/`SPIRAM_RODATA` (v1 relies on them for cache during NVS, core-dump and OTA flash writes; v2 lacks that).

## 2. PSRAM: fine
Merge adds ~1.5-1.7 MB (E): video buffers 642 KB, decoder 0.5 MB, assembly 160 KB, Wi-Fi/lwIP. ~3-3.8 MB stays free. Bandwidth use ~6-8 MB/s (E). Risk: v1's code-in-PSRAM may slow the decoder (v2 measured with code in flash).

## 3. CPU
- M: v2 decoder 30% (35-min run) to 57-68% (2026-12-13) of core 1; IMU sampler ~4%; rotation full refresh 43-47 ms split over both cores (2026-12-12).
- E merged on nav screen: core 0 ~25-45%, core 1 ~65-95% (tight). Other screens: core 1 ~10-15%.
- Priorities: sampler 6 above rotation worker; rotation worker >= decoder; shed pictures, never samples.
- C: K1G heartbeats and nav records handled in `k1g_task` on every screen, so session and nav text stay live off the nav screen; video packets still received, dropped before assembly: radio load identical on all screens, so coex tests must run with video flowing on a non-nav screen.
- Returning to nav waits for the next keyframe (unmeasured; app sends one per second per public docs). Options: decode while hidden, or hold last frame.

## 4. Coexistence
- Shipped combination never measured: SoftAP video + real Vgate + bonded iPhone with ANCS.
- Evidence: STA-mode 30-min test with three links and a Windows Vgate stand-in (M, 2026-12-02); v2 SoftAP + one BLE link to simulator, 35 min, 0 of 63,874 packets lost (M); v1 SoftAP alone in maintenance (M).
- V (ESP-IDF coexistence guide): SoftAP with station + BLE is "C1, unstable"; S3 has no BLE-vs-Wi-Fi priority knob; time slicing from TBTT over 100+ ms periods.
- Settings: `ESP_COEX_SW_COEXIST_ENABLE=y`; Wi-Fi task on core 1 (`ESP_WIFI_TASK_PINNED_TO_CORE_1`) as a single-variable test; phone link Slow (285-300 ms) now the RE-app "Fast" trigger is gone (alerts still ~1 s); Vgate uses NimBLE default connection parameters (C) -> request ~100 ms+; Vgate scan 30/50 ms (60% duty) -> reduce; supervision timeout >= 6 s.
- iPhone joined + bonded: no documented problem found. Unknowns: iOS leaving a no-internet AP; bond reconnection without the RE app (v1 saw ~90 s without auto-reconnect after a Bluetooth toggle).

## 5. Risks ranked (tests planned only; bench paused)
1. Internal RAM and boot fragmentation: 10 cold boots with phone already streaming, then 60-min run.
2. SoftAP + two BLE links drop a link or add alert latency: real Vgate + iPhone on the bike, 60 min plus a ride.
3. Core 1 saturation with decoder code in PSRAM: per-core load line, target < 85%.
4. I2C interrupt-watchdog resets (unexplained), likelier under load: reset count over ride hours.
5. Flash writes during PSRAM stacks / display DMA: force a bond write and a core dump during video.
6. Keyframe wait when returning to nav.
7. iPhone leaves AP / fails to reconnect.
8. Wi-Fi buffer trims losing keyframe bursts.
9. Boot contention (v2 animation slips 1.4 s).
10. Thermal.

Unknown: static RX buffer size (~1.6 KB assumed), why v2 chose 10 static RX buffers, decoder cost with code in PSRAM.
