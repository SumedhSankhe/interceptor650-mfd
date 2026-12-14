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
