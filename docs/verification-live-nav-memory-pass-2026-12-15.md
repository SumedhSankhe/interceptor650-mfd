# live-nav memory pass: Builds A, B and C (2026-12-14 to 2026-12-15)

Bench, the bench unit on USB, images written by the agent to `ota_1` (owner approval 2026-12-14), console captured with DTR/RTS
deasserted and host UTC timestamps; logs kept privately. iPhone Bluetooth not connected and no Vgate during the A/B/C runs (same for
every build). Tracking: #210, PR #217. The baseline and the earlier passes are in
[verification-live-nav-memory-2026-12-14.md](verification-live-nav-memory-2026-12-14.md).

Labels: **measured** (from the board logs or the linker maps), **calculated** (from source), **not measured**.

## Images

| Image | Source | App SHA-256 (first 12) | ELF (first 8) | App size B |
|---|---|---|---|---|
| baseline `live-nav` | `9ff293a` (PR head `12b1161` differs only in a record) | `e5c4a70eb853` | `c79dbce7` | 2,656,992 |
| Build A `live-nav` | `ac50dac` | `1d8752160480` | `0a266b65` | 2,657,136 |
| Build B `live-nav` | `8e58f7a` | `6ef7040d21f5` | `e712a67b` | 2,658,224 |
| Build C `live-nav-lvflash` | `baec277` | `ed45a10bb1d8` | `04f0387d` | 2,657,888 |
| B and C timing variants (`live-nav-timing`, `live-nav-lvflash-timing`) | `baec277` | `4be4db3be0d1`, `1ab3d18d7e4d` | `f756d23e`, `cb740479` | 2,659,760, 2,659,424 |

Baseline and A timing variants were built from `9ff293a` and `ac50dac` with the `live-nav-timing` table row added locally (manifest
`dirty: true`, firmware sources unchanged). `live` from this branch: static RAM, sdkconfig and app size (2,546,592 B) unchanged.

## What changed

- **Build A** (`2b32d48`, `765fb6e`, `ac50dac`): the 48-record task statistics array of `log_task_cpu` in PSRAM (2,304 B); NVS page and
  hash-list cache in PSRAM first (`CONFIG_NVS_ALLOCATE_CACHE_IN_SPIRAM`; calculated 1.5 to 2.5 KB; the "about 24 KB" for NVS in the v2
  README is the `nvs` partition size, 0x6000, not RAM, and NVS is in `live` as well); SD writes from PSRAM in 1 KB pieces (text log
  chunk and IMU stdio buffer), so the card host's temporary internal DMA buffer is at most 1 KB. Chosen over a fixed host DMA buffer
  (`sdmmc_host_t.dma_aligned_buffer`): no permanent RAM and card reads unchanged; logging averages about 2.7 KB/s.
- **Build B** (`8e58f7a`): `app_main` returns at the navigation handoff; the IMU, resource and health tasks start from a 4 KB `navlate`
  task once `navstart` and `main` are gone (stack freed), or from a 15 s one-shot timer; one atomic exchange picks the path.
- **Build C** (`baec277`, bench variants only): `CONFIG_LV_ATTRIBUTE_FAST_MEM_USE_IRAM=n` (LVGL's fast drawing functions in flash).

Static internal heap start (measured from the ELF, `.dram0.heap_start`): A +2,304 B, B −208 B against A (timer and handoff code),
C +22,016 B against B.

## Leak check (Phase 0)

- **Phone, baseline, 10 manual cycles** (2026-12-15 01:09 to 03:03 UTC): internal free 41,939 B before the first join, 39,627 B after
  the tenth; steps at cycles 1, 2, 7 and 10 and a 760 B return when the station left with the link; largest block constant (21,504 B).
  The iPhone's station sometimes stayed associated for about 4.5 min after the app closed, so the cycles were not alike.
- **Phone simulator, every build, 10 cycles** (`tools/mapnav/phone_sim.py`, 120 s stream, 150 s idle; analysed with
  `tools/bike/nav_mem_cycles.py --anchor link --settle 120`): after the first session internal free, largest block, DMA free and PSRAM
  return to the same value to the byte after every cycle. Kept once: baseline 1,000 B, A 1,012 B, B 1,004 B, C 1,004 B. **No
  progressive loss** in any build; the per-cycle steps seen with the phone are not reproduced with identical sessions.

## Boot profiles (5 boots each, no phone, measured)

| | Steady internal free | Lifetime low | Largest internal / DMA block | DMA low | Ribbon slowest frame | Faults |
|---|---|---|---|---|---|---|
| baseline | 41,959 | 29,580 | 21,504 | 21,792 | 87.7 to 89.1 ms | 0 |
| A | 45,895 | 34,704 | 26,624 | 26,916 | 87.6 to 88.4 ms | 0 |
| B | 45,187 to 45,703 | 34,704 | 26,624 | 26,916 | 87.6 to 89.0 ms | 0 |
| C | 67,699 to 67,719 | 40,468 to 40,472 | 31,744 | 32,680 to 32,684 | 92.1 to 94.3 ms | 0 |

Build B start-up (measured): `navlate` started the late tasks 10 ms after the handoff with `navstart_gone=1 main_gone=1`; its stack
mark 988 B of 4,096. During the Wi-Fi start free internal RAM is about 13 KB higher than in A (`main`'s 12 KB freed). The timeout
variant (`live-nav-slowstart`, sequence held 17 s, 3 boots): `wait_timeout ... pending=test_delay` at 21.4 s, `late_start
by=timeout`, the sequence finished afterwards (`nav_done` at 25.6 s), same steady and low values as B. **The lifetime low did not move
with Build B**: it is set by a dip in the 100 ms after the late tasks start (B: 47,307 B after the IMU start, 34,704 B before the IMU
log opens; the health task's 5 KB stack accounts for about 5.5 KB of it). In C the same dip goes deeper (80,827 B at the late start to
40,472 B), so it is not a fixed amount.

Esp_wifi_init dips internal RAM by about 58.6 KB while it runs and keeps 26.6 KB (B and C, measured from the `NAV start` lines); in
the baseline and A the dip stops at about 39.8 KB, so part of it is taken from PSRAM when internal RAM is short.

Late-start heap trace (`live-nav-latetrace`, `266fff2`, 3 boots): in the 1.5 s after the late start the internal allocations were the
three task stacks (4,608, 6,144 and 5,120 B with their 360 B control blocks), small objects and repeated 512 B SD sector buffers;
window low 35,043 B with the 8 KB trace task held. The dip seen in B did not occur in the window; this image's lifetime low
(28,556 B) came after it, while the trace dump was printed, so the trace itself disturbed the boot. **Cause of the late-start dip: not
identified** (open).

## Matched streaming (timing variants, phone simulator, measured)

Per image: 2 boots, 30 scripted swipes (`swipe up/down/left/right`), Nav++, 15 min stream, 10 connect/disconnect cycles. The video is
`ffmpeg testsrc2` at 526x300, 4 fps, a keyframe each second, x264 baseline: 38.9 KB/s, keyframes about 14.6 KB (the phone: about
38 KB/s, keyframes about 15 KB); its other frames are larger than a map's, so decode load is higher than with the app. Shown pictures
are about 2 a second with this stream (conversion skipped while a newer picture waits), against about 3.4 a second with the phone's
map: the comparison is between builds, not with the phone. Figures from `tools/bike/nav_ab.py`.

| | baseline | A | B | C |
|---|---|---|---|---|
| Internal free, idle / streaming (median) | 39,799 / 39,023 | 43,723 / 42,959 | 43,543 / 42,767 | 65,543 / 64,779 |
| Internal lifetime low | 29,580 | 34,704 | 34,704 | 40,400 |
| DMA low / largest DMA block | 21,792 / 21,504 | 26,916 / 26,624 | 26,916 / 26,624 | 32,612 / 31,744 |
| Swipe refresh p50 / p95 / max (ms) | 62.2 / 65.6 / 66.1 | 62.7 / 66.4 / 66.4 | 62.9 / 66.3 / 66.8 | 66.4 / 69.5 / 70.2 |
| All full-screen refresh p50 / p95 / max (ms, about 7,500 each) | 59.3 / 79.0 / 123.5 | 59.2 / 78.9 / 124.9 | 59.2 / 79.0 / 121.7 | 62.0 / 81.5 / 127.2 |
| Ribbon slowest frame (ms) | 90.6 | 89.8 | 89.6 | 95.0 |
| Map shown per second (median) | 2.0 | 2.0 | 2.0 | 2.0 |
| Decode keyframe / other mean (ms), other max | 71.8 / 89.7, 146 | 71.3 / 89.2, 163 | 71.0 / 88.5, 145 | 73.5 / 90.8, 180 |
| Conversion mean (ms) | 42.1 | 42.0 | 42.0 | 42.0 |
| Core 0 / core 1 while joined, p50 / p95 / max (%) | 19/20/21, 49/50/51 | 18/19/20, 49/50/51 | 19/20/22, 49/50/51 | 19/21/22, 49/51/52 |
| RTP packets sent / received | 66,815 / 66,815 | 66,815 / 66,815 | 66,815 / 66,815 | 66,815 / 66,815 |
| Decoded / decode failures | 4,229 / 0 | 4,223 / 0 | 4,226 / 0 | 4,226 / 0 |
| IMU dropped samples | 0 | 0 | 0 | 0 |
| SD slow write p95 / max (ms), errors | 36 / 87, 0 | 37 / 126, 0 | 35 / 90, 0 | 37 / 61, 0 |
| Task watchdog / panic / allocation failure | 0 / 0 / 0 | 0 / 0 / 0 | 0 / 0 / 0 | 0 / 0 / 0 |
| Chip temperature, max (°C, on-die) | 49.9 | 50.9 | 49.9 | 50.9 |

## Build C against the proposed criteria (owner, 2026-12-14)

| Criterion | Result |
|---|---|
| At least 18 KB more steady internal RAM than B | met: +22.0 KB idle, +22.0 KB streaming |
| Lifetime low above 56.9 to 58.4 KB | **not met**: 40.4 KB (the late-start dip, above) |
| Full-screen p95 refresh no more than 15 % slower | met: swipes +4.8 % (66.3 to 69.5 ms), all full-screen +3.2 % |
| Median navigation fps no more than 10 % lower | met: unchanged (2.0) |
| Zero lost motion samples | met |
| Zero watchdog resets or allocation failures | met |
| No progressive memory loss | met (10 cycles flat) |
| No regression in bonding, maintenance persistence or alerts | **not measured**: no phone on Bluetooth during the runs; the maintenance boot line and NVS opened normally on every boot |

Build C stays a bench variant; the trade (about 22 KB of internal RAM for about 5 % slower drawing and about 2 % slower decoding) is
for the owner.

## Other findings

- The board's `rtp_lost` counter (`NAV stat`) counts the RTP sequence jump at every new session as lost packets (baseline phone
  cycles: 202,461 "lost" of 76,388 received). Single-session figures, such as the 1.5 % of the 2-hour run, are unaffected. Not fixed.
- `tools/bike/nav_ab.py` matched `NAV state` lines as `NAV stat` before `2795d78`; fixed.
- The 2-hour stream on the baseline (2026-12-14, 1 h 59.7 min, one session of 68 min): no reset, median 3.4 pictures shown a second
  (1.4 to 3.9), conversion 45 ms, keyframe decode 160 ms, other 112 ms (max 348), RTP loss 1.5 %, 0 decode failures, core 1 47 to
  91 %, IMU 0 dropped. Internal free after the phone left: 40,123 B against 41,959 B before it joined.

## Not tested

- Bonding, alerts and maintenance persistence with the phone on these builds; Wi-Fi maintenance download speed with 1 KB SD writes
  (reads are unchanged; writes during a download are not).
- Real app and iOS behaviour (reconnect, auto-join) and real map content: a ride.
- The cause of the late-start dip.

## Board state at the end

v1 `live` from `main` (`2f08167`, app SHA-256 `75e0270fcdd4…`, 2,546,432 B) written to `ota_2` with `otadata` selecting it (owner,
2026-12-14), after `ota_2` and `otadata` were read back to private backups; the board booted `v0.2.0-7-g2f08167` from `ota_2`
(`MAINT boot=normal slot=ota_2`), health line at 15.6 s `int_free=108359 int_min=57016`. `nvs` and `factory` were not written. The
Windows Wi-Fi profile for the board's access point was removed from the PC.
