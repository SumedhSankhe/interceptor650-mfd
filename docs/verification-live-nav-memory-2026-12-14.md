# live-nav: memory and stability on the bench (2026-12-13/14)

Bench, the bench unit, `live-nav` images written over USB to `ota_1` (otadata selecting `ota_1`). Phone Bluetooth off, no Vgate link (the board was scanning for the adapter), no TripperDash++ client joined, so no video was decoded and the K1G handshake never ran. USB console captured with DTR/RTS deasserted and host UTC timestamps; logs kept privately. Tracking: #210. The I2C crash bisect is in [verification-live-nav-i2c-2026-12-13.md](verification-live-nav-i2c-2026-12-13.md).

## Overnight soak of the I2C fix (experiment C, `323edcf`)

Booted 2026-12-14 06:38:20 UTC, ran until 07:42:06 UTC (63.8 min of uptime) when the capture was stopped to flash the next image. No reset. `I2CSTAT` at the end: `imu_n=1376202 imu_err=3 imu_tmo=0 imu_lockfail=0 imu_max_us=540`, `touch_n=125794` (the three IMU errors were logged at boot and did not grow). `imu: status state=ok samples=418798 errors=0`. The owner's swipe routine ran in the first minutes; the rest of the soak was idle on Radar.

## Memory, before and after the decoder memory work

Each row is the board's own `NAV start`, `mfd:`, `VGATE mem` and `NAV decoder` lines on one boot. int = internal heap, dma = DMA-capable internal heap.

| Image | after esp_wifi_init (int free) | after decoder warm-up (int free / dma free) | steady int free | lifetime int min | dma min | decoder internal allocations | imu_log task |
|---|---|---|---|---|---|---|---|
| `aeaf466` (2026-12-13) | n/a (decoder task not created) | n/a | 28–35 KB | 12,816 B | 5,028 B | — | created |
| `1d15f8d` (2026-12-14 06:09 UTC) | 60,327 B | 15,199 B / 7,411 B | about 18.3 KB | 3,968 B | 792 B | not counted | not created (`task-not-created`), `VGATE alloc_fail` ×3 |
| `695b384` (2026-12-14 07:44 UTC, `LOG00225`) | 53,523 B | 29,331 B / 21,543 B | 37,179 B | 15,952 B | 8,164 B | `allocs_psram=16/531247B allocs_internal=0/0B` | created, 110.8 sets/s, lost 0 |

`695b384` boot detail: I2C driver reinstalled on core 1 with `ESP_INTR_FLAG_IRAM: ESP_OK`; startup animation `late=57 dropped=57`; `rsa-1024 key ready in 1098 ms`; `NAV start step=wait_done wait_ms=1200 pending=decoder_warmup`; `NAV decoder mem int_delta=-10564` (system-wide free-size difference over the warm-up, which includes the 9 KB decoder stack); `h264 task stack_hwm=6232 after warm-up`; `nav_done` at 6,818 ms with `int_free=22327 int_min=15952 int_largest=7936 dma_largest=7936`; no `alloc_fail`.

Steady state at 626 s: `LOAD core0=5% core1=5% int_free=37179 int_min=15952 int_largest=14336`; `VGATE mem dma_free=29391 dma_min=8164 dma_largest=14336`; `NAV stack k1g=4808 rtp=3400 h264=6232` (bytes unused). No reset in 10.5 min.

## Against the targets

| Target | Result (`695b384`) |
|---|---|
| steady internal free ≥ 40 KB | 37.2 KB, not met |
| lifetime int_min ≥ 24,576 B | 15,952 B, not met (the low is during start-up, after the RTP receiver starts) |
| largest DMA block ≥ 16 KB | 14,336 B steady (7,936 B at the end of start-up), not met |
| dma_min ≥ 8 KB | 8,164 B, met |
| decoder task created, imu_log created, no alloc_fail | met |

## Not covered

No phone, so no K1G handshake (the K1G stack mark has not seen the RSA private-key operation), no RTP traffic (the RTP and decoder marks have not seen a real stream), no video on Nav++ (`decode_ms`, core-1 load, `rtp_lost` unmeasured), no iPhone BLE link and no Vgate link during these runs. A run with the phone streaming is the next measurement.

## Start-up low, second pass (later on 2026-12-14, `1850afe`)

Bench, `live-nav` in `ota_1`, no phone joined, no Vgate. Boots of 45 s; figures are the `VGATE mem` and `LOAD` lines after the
start-up.

**Cause, measured.** The decoder was not the low. Around the warm-up decode call alone the probe showed internal RAM unchanged
(`int_free_before=39555 int_free_after=39555 int_low_during=39555`) once nothing else ran beside it. The earlier attribution
("the decoder keeps 10.6 KB") was the IMU start (11.5 KB), which ran at the same moment because app_main stopped waiting before the
warm-up. A diagnostic image with heap allocation hooks (not merged) listed the internal allocations of 1 KB or more: at the low,
the main task's 12 KB stack (held until app_main returns), the start task's 8 KB stack (a self-deleted task is freed later by the
idle task), the IMU sampler and log stacks (4.6 and 6.1 KB), the health log stack (5.1 KB), the core-dump saver's 6.1 KB stack
(created on every boot, held for its 5 s start delay even with a blank partition) and the SD driver's temporary DMA buffer for each
write from the PSRAM log chunk (as large as the write).

**Changes** (all `live-nav` only):
- The navigation start sequence runs to its end (warm-up and RTP receiver included) before app_main goes on.
- The start task then waits for the main task to end (10 ms on the bench) and starts the IMU, resource and health tasks itself; after a
  15 s timeout app_main starts them as before.
- No core-dump saver task when the coredump partition's first word is blank.
- The SD log writes 4 KB pieces (one FATFS sector) instead of 8 KB.

| Measure | Before (`9402de7` and the intermediate images, 6 boots) | `1850afe` and the same code built dirty (4 boots) | Target |
|---|---|---|---|
| Lowest internal RAM | 8,064 to 14,804 B | 26,508 to 27,100 B | 24,576 B: met |
| Lowest DMA-capable RAM | 276 to 7,016 B | 18,720 to 19,312 B | 8 KB: met |
| Largest DMA-capable block | 12,800 B | 18,432 B | 16 KB: met |
| Steady internal free | 36.8 KB | 36.8 KB | 40 KB: not met |
| Free internal RAM when the IMU starts | 24 to 41 KB | 45.7 KB | |

Phone stream on `1850afe` (TripperDash++, dark map style, Nav++ on screen, about 2 min after the board had run 47 min idle): the map
shown (`map=live`), 222 pictures decoded and `decode_fail=0`, `frame_age_ms=38`, RTP 62 of 2,822 packets lost. 60 s window: 178
pictures converted, 5 skipped, conversion 45 ms (the filter is off), decode IDR 161 ms and P 127 ms on average. Core 1 62 to 63 %.
Internal free 35,063 B with the stream, lowest unchanged at 26,508 B; DMA lowest 18,720 B. Stacks left: k1g 4,444, rtp 3,396, h264
5,280, sys_evt 1,612, wifi 1,440 B. IMU 110.8 sets/s, 0 lost. No reset, no watchdog report.

Not checked: the start timeout path (app_main starting the tasks itself), which needs a start that takes over 15 s.

## Steady free, stack pass (later on 2026-12-14, `9ff293a`)

The navigation task stacks were sized from reading until a real-session mark existed. The marks of the day's bench sessions
(handshakes with the RSA decrypt, streams with loss, decode errors logged, reconnects), least left: decoder 5,240 of 9,216 B, K1G
4,380 of 8,192 B, RTP 3,396 of 6,144 B. Change: decoder 7 KB, K1G 6 KB, RTP 5 KB (5 KB of internal RAM).

| Measure | `1850afe` | `9ff293a` | Target |
|---|---|---|---|
| Internal free, idle (no phone) | 36.8 KB | 42.0 KB | 40 KB: met |
| Internal free, phone streaming on Nav++ | 35.1 KB | 39.0 to 39.4 KB | |
| Lowest internal RAM | 26.5 KB | 29.6 KB | 24.5 KB: met |
| Lowest DMA-capable RAM | 18.7 KB | 21.8 KB | 8 KB: met |
| Largest DMA-capable block | 18.4 KB | 21.5 KB | 16 KB: met |
| Stacks left with a stream (k1g / rtp / h264) | 4,444 / 3,396 / 5,280 B | 2,372 / 2,380 / 3,216 B | |

Stream on `9ff293a` (about 4 min on Nav++, dark map, filter off): 518 pictures decoded, `decode_fail=0`, RTP 67 of 5,554 lost,
`frame_age_ms` 81, 205 to 223 pictures converted per 60 s, core 1 68 to 73 %, IMU 110.8 sets/s with 0 lost, no reset, no watchdog
report. The stack margins match the prediction (2,332 / 2,372 / 3,192 B). Not exercised: the RTP and K1G error paths beyond those
in the day's sessions.

The next pass (Builds A, B and C, leak check with a phone simulator, matched streaming) is in
[verification-live-nav-memory-pass-2026-12-15.md](verification-live-nav-memory-pass-2026-12-15.md).
