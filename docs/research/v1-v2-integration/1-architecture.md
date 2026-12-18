# 1. Firmware architecture of the merged image

Research pass, 2026-12-13, read-only (nothing built, flashed or run). Labels: [M] measured (source and date), [C] read from code, [E] estimate. v1 = `main` at 23b95f0; v2 = PR 171, branch `v2/wifi-nav` at e98bdfb.

## Screen order
- [C] The vertical cycle in `firmware/include/mfd/gen3_navigator.hpp` is Telemetry, SpeedRpm, Hybrid, Navigation, then Codes (only while trouble codes are present), then wrap. Radar is reached sideways from SpeedRpm and skipped in vertical steps.
- Nav++ becomes a new `Mode` inserted before Codes in `step_mode`; Codes stays last. `mode_count` goes from 6 to 7, `gen3_mode.h` (the C view used by the refresh log line) needs its comment updated, and the navigator and route tests need new cases.
- `RouteSwitch` only has to compile with the new value: auto-switch and pull-back keep targeting Navigation (owner, 2026-12-13); Nav++ behaviour is a later UX topic.

## LVGL and drawing
- [C] Both images use LVGL 8.3.11.
- [C] v2's navigation screen uses Montserrat 16/22/32/48, which v1 removed in the image cleanup (#202). The ported screen uses the shared `gen3_l*` family (one font family, owner 2026-12-13).
- [C] The widgets it needs (label, line, image, canvas) are enabled in v1.
- [C] v2 draws video into an `lv_canvas` whose buffer pointer flips between two 528x304 RGB565 (byte-swapped) PSRAM buffers; the roads-only colour filter runs inside `convert()` in `video.cpp`.
- [C] v1's 60-degree rotation is applied at flush to the whole logical frame (`display_rotation_flush.cpp`), so the canvas needs no rotation of its own.
- [M] A full-screen refresh under rotation costs 43–58 ms (2026-12-12). [E] The 466x304 map band at about 4.4 pictures/s is about 20 % of the LVGL task's time.
- The risk is core contention: v2's decoder runs on core 1 at priority 5 and was 57–68 % busy [M, 2026-12-13]; v1's rotation workers (priority 5) run on both cores. Proposal: decoder at priority 4, then measure.

## Image size (not a blocker, owner 2026-12-13)
- [M] `live` is about 2.52–2.62 MB (`docs/verification/display/image-cleanup.md`); v2 is about 2.8 MB with the animation (v2 README).
- [E] Merged about 2.7–3.1 MB; the 3 MiB factory slot holds 3,145,728 B. `ota_1` and `ota_2` are already 4 MiB, so merged builds fit there without a table change.
- If factory needs 4 MiB, one unvalidated example keeps `nvs` and `phy_init` where they are (so the phone bond survives): factory 0x10000 (4M), otadata 0x410000, ota_0 0x420000 (3M), coredump 0x720000, ota_1 and ota_2 unchanged. It needs one USB table write, and ota_0 would then cover 0x700000, which the startup-fault test image reads.
- The unit is not sealed yet (HANDOFF, Wi-Fi maintenance handoff, lists the open conditions).

## Hidden coupling: the phone BLE link is the pod link
`pod_listen.c` is the board's BLE peripheral toward the iPhone. ANCS alerts, CTS time, phone battery and link speed hang off it, and v1 verified them only while the RE app was running. Split it into "phone link host" (keep) and "pod navigation handler" (drop), then test whether iOS reconnects a bonded board with no RE app (see [3](3-nav-source.md) R1).

## sdkconfig
- Wi-Fi in the normal boot is new; v1 starts Wi-Fi only in the maintenance boot, with no BLE.
- Conflicts (v1's choice unless noted):
  - Wi-Fi RX buffers: v2's 10 static / 64 dynamic / BA window 16, about +6 KB internal; to be trimmed (see [2](2-resources.md)).
  - v1 sets `SPIRAM_FETCH_INSTRUCTIONS`, `SPIRAM_RODATA` and `ESP_WIFI_IRAM_OPT=n`; v2 does not. Decoder speed with code in PSRAM is unmeasured.
  - BLE: 2 connections, Secure Connections pairing, NVS-persisted bonds (v2 has none).
  - Platform components stay at `-Os`; run-time stats options go in a bench layer only.
- New layer, e.g. `sdkconfig.mapnav.defaults`, and an `MFD_MAPNAV` option.

## Build
- Take from v2: `k1g.hpp` and `k1g_test.cpp`, `video.cpp`, `video_warmup.h`, `gen_warmup.py`, the AP/K1G/RTP code from `main.cpp`, the navigation view.
- Do not take: `display.cpp`, `ble_scan.cpp`, v2's maintenance files, its `lvgl_psram.c`.
- [C] `sd_card.c`, `i2c_bus.c` and `maint_server.c` are identical in both; `sd_log.c`, `imu_task.cpp`, `imu_log_task.cpp` and `startup_animation.c` differ. v2's task-stack changes are re-applied by hand to main's versions (main's `imu_task.cpp` has since gained the radar block).
- Add `espressif/esp_h264` (v2's lock pins 1.5.1) to `firmware/waveshare/main/idf_component.yml`, regenerate the lock in the pinned container, and add NOTICE / third-party notices entries (licence not yet read).

## I2C interrupt watchdog
- [M] v1 core dumps (2026-12-08/09): `btController` in `i2c_isr_handler_default`, status 0x8 (END_DETECT); cause open.
- [M] v2: 3 panics in 3 runs with the IMU sampler stack in PSRAM, none with it internal. v1's sampler stack is already internal.
- v2's core 1 pin, priority 6 and 100 ms I2C timeout are not in main; apply them by hand.
- A Wi-Fi AP on core 0 next to the BT controller is new load on the core where the watchdog fired.

## Tasks and cores (proposal)
- Core 0: Wi-Fi, BT, `rtp` (7), `k1g` (5), LVGL (2), `rotw0` (5).
- Core 1: `h264` (4), `imu` (6), `rotw1` (5), `links` (start-up only).
- Tasks that touch NVS, flash, I2C or SD keep internal stacks; only `k1g` and `rtp` move to PSRAM (ported `task_psram.h`). A task with a PSRAM stack must never run during a flash write.
- Decoder warm-up runs after the radios, before other tasks (end of `links_task`).

| v1 `live` task [C] | Core | Prio | Stack |
|---|---|---|---|
| LVGL | any | 2 | 16 KB internal |
| `rotw0` / `rotw1` | 0 / 1 | 5 | 2.5 KB |
| `links` | 1 | 1 | 6 KB |
| startup decoder | 1 | 2 | 4 KB |
| `obd` | any | 3 | 8 KB |
| `imu` | any | 3 | 4.6 KB internal |
| `imu_log` | any | 1 | 6 KB |
| `sd`, `sd_log` | any | 2, 1 | 8 KB, 4 KB |
| `health`, `cd_save`, `cts_auto`, log helpers | any | 1 | 3.5–4 KB |
| NimBLE host, BT controller | 0 | IDF default | host 5 KB |

| v2 task [C] | Core | Prio | Stack |
|---|---|---|---|
| `lvgl` | any | 2 | 12 KB |
| `k1g` | any | 5 | 8 KB PSRAM |
| `rtp` | any | 7 | 6 KB PSRAM |
| `h264` | 1 | 5 | 12 KB internal |
| `links` | 1 | 1 | 6 KB internal |
| `imu` | 1 | 6 | internal |
| `health`, `obdscr`, `obd`, `imu_log`, `sd_log` | any | 1–3 | 6–8 KB PSRAM |

## Staged path
0. [host] Codes position and enum name; `esp_h264` dependency; sdkconfig layer and `MFD_MAPNAV`.
1. [host] Port `k1g.hpp` and its test; K1G translator with host tests; scripted mock provider with explicit stale and missing states; drive Nav and Hybrid from it in face tests.
2. [host/QEMU] `Mode::MapNav` and its tests (QEMU covers LVGL only).
3. [board] AP and K1G without video; ANCS/CTS without the RE app; read `int_min`.
4. [board] RTP, decoder and canvas under rotation; compare with v2's 4.4 pictures/s, 0 of 63,874 packets lost, IMU 110.7 samples/s.
5. [board] Remove the pod path; soak longer than the INT_WDT history (2,129 s or more).

Stages 3–5 wait for the bench pause to lift.

## Not established
No v2 build artefact or `esp_h264` size in the repo (merged size is an estimate); iOS reconnection without the RE app; v2's 46-line `startup_animation.c` diff not examined; K1G record cadence; pod proximity steps are a hypothesis in v1's own code.

One point in this pass is superseded by [3](3-nav-source.md): it said `link_speed_note_guidance()` should be fed from K1G records. Navigation no longer rides BLE, so the Fast link mode is removed instead.
