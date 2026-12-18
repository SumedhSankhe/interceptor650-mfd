# Startup animation: bounded-lookahead playback

Status: emulator experiment, 2026-12-02 (Pacific), and a first physical run the same evening ([Physical board](#physical-board-2026-12-03-utc)). Tracks [#75](https://github.com/SumedhSankhe/interceptor650-mfd/issues/75). **The board did not sustain 60 fps: the emulator result does not carry over.** The sections before "Physical board" are esp-emu 1.3.0 numbers only. The measurements use a harness that patches a disposable copy of the project inside the build container. The animation is now part of the `live` image ([In the live image](#in-the-live-image)); the dashboard itself is unchanged.

## What was tested

The owner approved animation version C on 2026-12-02: 466 × 466, 150 frames, 60 fps, 2.5 s. It is frozen as `firmware/virtual/startup75/approved.bin` (1,325,524 B, SHA-256 `55dcc40b…41a0e3`): per frame a 16-byte header, the dirty rectangles, and a zlib stream of RGB565 changed-pixel spans, with a CRC-32 of the full canvas after the frame.

Two players were compared on the same asset:

- **Preload (reference baseline)**, `baseline.inc`: inflate all 150 frames into PSRAM, then play.
- **Bounded lookahead**, `lookahead.inc`: a decoder task inflates frames into PSRAM and passes them through a queue of fixed depth to the display loop. A counting semaphore caps the frames held at the queue depth.

Run settings are four bytes written into the flash image: queue depth, decoder core, verify mode, init load. Verify mode 0 is paced playback. Modes 1–3 check the canvas CRC on every frame and are unpaced, so their deadline counts are not meaningful; mode 2 also times continuous decoding and mode 3 plays the sequence three times to check cleanup.

## Results

A deadline is missed when a frame's refresh completes after the end of its 1/60 s slot. Peak heap is the drop in the lifetime minimum of free heap during playback. Setup is the time from player entry to the first frame's slot.

### Queue depth and decoder core (paced, no load)

| Player | Decoder core | Missed / 150 | Queue empty | Peak heap (B) | Setup (ms) |
|---|---:|---:|---:|---:|---:|
| Preload | – | 0 | – | 2,888,924 | 353.5 |
| Lookahead, depth 2 | 1 | 0, 0 (two boots) | 0 | 580,840 | 34.4 |
| Lookahead, depth 4 | 1 | 0, 0 | 0 | 657,136 | 34.4 |
| Lookahead, depth 8 | 1 | 0, 0 | 0 | 796,416 | 34.4 |
| Lookahead, depth 16 | 1 | 0, 0 | 0 | 1,078,048 | 38.1 |
| Lookahead, depth 32 | 1 | 0, 0 | 0 | 1,583,352 | 69.9 |
| Lookahead, depth 2 | 0 | 20 | 0 | 580,840 | 34.4 |
| Lookahead, depth 4 | 0 | 21 | 0 | 657,136 | 34.4 |
| Lookahead, depth 8 | 0 | 15 | 0 | 796,416 | 34.4 |
| Lookahead, depth 16 | 0 | 6 | 0 | 1,078,048 | 38.2 |
| Lookahead, depth 32 | 0 | 1 | 0 | 1,583,352 | 70.2 |

- With the decoder on core 1, every depth met all 150 deadlines. Median frame interval 16.67 ms, p95 18.4–18.8 ms, the same as preload (p95 18.5 ms).
- With the decoder on core 0, every depth missed deadlines although the queue never ran empty. The frames were ready; the display loop was late. The cause is not established.
- Depth 2 on core 1 against preload: peak heap 580,840 B against 2,888,924 B, setup 34 ms against 353 ms.
- Dashboard first refresh followed the last frame by 46 ms in every run.

### Pixel equivalence and cleanup

- Canvas CRC-32 matched the approved reference on all 150 frames at depths 2, 4, 8, 16 and 32 (`wrong=0`), and for both alternate packings below.
- Three consecutive plays in one boot (verify mode 3): free heap after the first play was 32 B below the starting value and unchanged after the second and third; PSRAM free was identical before and after each play; all 150 buffers were returned each time.

### Decoder throughput

Continuous decoding of the sequence eight times on core 1 (1,200 frames, 18,891,728 B of output): 2.539 s for the original packing (about 472 frames/s) and 2.292 s for the XOR packing (about 524 frames/s).

### Lossless packing

`pack.py` re-encodes the frozen frames and asserts every canvas CRC.

| Packing | Asset (B) | App image (B) | Missed / 150, depth 2 core 1 | CRC mismatches |
|---|---:|---:|---:|---:|
| Original | 1,325,524 | 2,478,304 | 0 | 0 |
| zlib level 9 | 1,325,346 | 2,478,128 | 0 | 0 |
| XOR against previous canvas, level 9 | 1,078,842 | 2,231,648 | 0, 0 | 0 |

The XOR packing saves 246,682 B of asset with no pacing cost in the emulator. The preload baseline image is 2,456,000 B. All fit the existing 3 MiB app partition.

### Concurrent initialization load

`load.cpp` starts work on core 0 when playback starts: a synthetic telemetry task that drives the real `mfd::obd::Acquisition` state machine against canned replies for 2.0 s (12 writes, 5 events), and, where NimBLE is built in, NimBLE initialization.

| Image | Load | Depth | Missed / 150 | Peak heap (B) | Result |
|---|---|---:|---:|---:|---|
| standard (no BLE) | telemetry | 2 | 0 | 591,144 | complete |
| host (NimBLE host, controller disabled) | none | 2 | 0 | 586,728 | complete |
| host | telemetry + NimBLE host init | 2 | 0, 0 | 644,116 | complete |
| host | telemetry + NimBLE host init | 4, 8, 16, 32 | 0 each | 720,412 – 1,639,408 | complete |
| host, XOR packing | telemetry + NimBLE host init | 2 | 0 | 628,500 | complete; CRC run `wrong=0` |
| radio (controller enabled) | none | 2 | 0 | 606,956 | complete |
| radio | telemetry + BLE init | 2, 4, 8, 16, 32 | – | – | **incomplete** |

- **The radio runs with BLE init did not complete.** All seven stopped after the `BLE_INIT: Bluetooth MAC` log line and ran to the emulator timeout (16 s, and 24 s with `--skip-bootloader`). Hypothesis, not verified: esp-emu does not model the Bluetooth controller far enough for `nimble_port_init()` to return. This is an emulator limitation of the test, not a playback result.
- The host image is a workaround: controller disabled, NimBLE host on a UART transport (`host.defaults`). `nimble_port_init()` returned 0 in 0.53 ms and the host task ran, but the host never synchronised (`synced=0`) because nothing answers on the UART. It exercises host-stack start-up and its allocations (about 43 KB still held after playback) only.
- **Controller initialization, radio calibration and real BLE activity during playback are unmeasured.**

## Limits of this evidence

- Emulated time and emulated SPI/QSPI transfer cost. Frame pacing, the core-0 result and all throughput figures must not be carried over to the board.
- Display scanout, tearing, banding and perceived smoothness cannot be observed in the emulator.
- The dashboard in these images is the mock timeline. The builds were made from commit `3d389b2`, before the gen2 face and the `live` image merged; the lookahead player has not been built against `live`.
- Two paced boots per configuration at most; the emulator is close to deterministic, so repeats add little.
- One further boot is incomplete for an unrelated reason: the first three-play cleanup run hit the 16 s emulator timeout after two plays and was repeated with 24 s.

## Physical board (2026-12-03 UTC)

Waveshare ESP32-S3-Touch-AMOLED-1.43 on USB power; no adapter, phone interaction or motorcycle. The image is the `live` variant (same options and sdkconfig layers) with the lookahead player and the XOR-packed asset patched into a disposable copy by `install_board.py`: 2,079,328 B against 995,952 B for `live`. The player runs after `dashboard_start()` with the LVGL lock held; its full-screen image covers the face and is deleted to reveal it. `live` uses one internal 58-row draw buffer and software rotation. Only the application at 0x10000 was written; `nvs` was not touched. Eleven boots, each one reset, no fault. Nobody watched the panel during these timing runs.

| Depth | Decoder core | Radio start | Late frames / 150 | Peak lag (ms) | Sequence (s) | Peak heap (B) |
|---:|---:|---|---:|---:|---:|---:|
| 2 | 1 | after dashboard (as `live`) | 136, 136 | 463, 462 | 2.504, 2.503 | 601,480 |
| 8 | 1 | after dashboard | 136 | 463 | 2.504 | 792,528 |
| 32 | 1 | after dashboard | 135 | 454 | 2.500 | 1,579,520 |
| 2 | 1 | during playback | 140, 139, 139 | 505, 509 | 2.552, 2.556, 2.559 | 665,432 |
| 2 | 0 | after dashboard | 136 | 789 | 2.855 | 601,480 |
| 2 | 0 | during playback | 139 | 840 | 2.908 | 665,424 |

- **60 fps is not met.** With the decoder on core 1, 93 of 150 frames needed more than their 16.67 ms slot to render and send (median 19.4 ms, p95 25.4 ms, maximum 27.6 ms). The sequence falls behind from frame 14, is 0.46 s late at frame 107, and catches up only because the last frames change few pixels. Every frame is shown, so the middle of the reveal plays slow and the end plays fast.
- **The limit is the refresh, not the decoder.** Decoding took a median of 2.7 ms per frame (0.42 s for the sequence). At depth 32 no frame was supplied late and 135 still finished late. Queue depth changes heap only.
- No frame needed more than 33.3 ms in the runs without radio start, so the same refresh path would fit a 30 fps schedule. That is an inference from these timings; 30 fps playback was not run.
- **Radio during playback.** `cts_bench_start()` (NimBLE controller and host, phone-time advertising, the Vgate link and the OBD supervisor) returned in 73 ms and advertising started; the harness calls it on the display task, so frame 0 was held for that long. Peak lag rose from 0.46 s to 0.51 s and the sequence from 2.50 s to 2.56 s. No adapter or phone was connected, so traffic on a live link during playback is unmeasured.
- Decoder on core 0 is worse on the board as well: peak lag 0.79 s, sequence 2.86 s.
- Canvas CRC matched on all 150 frames (unpaced run: 5.35 s for the sequence with a CRC of the full canvas per frame). Three consecutive plays returned free heap to within 4 B and PSRAM to the same value. That run printed a task watchdog warning, because the main task does not yield while unpaced; there was no reset.
- First dashboard refresh completed 44–45 ms after the last frame, 3.28 s after boot (3.33 s with the radio started during playback).

### Start-up artefacts seen by the owner

Owner observations on cold power-on, 2026-12-02 (Pacific), each followed by a change in `install_board.py` only:

| Observed | Inferred cause (not measured) | Change | Owner's check after the change |
|---|---|---|---|
| The whole screen flashed white before the animation. | The LVGL task draws once before `app_main` takes the lock, and the default theme's screen is white. | Set the screen background black before the LVGL task is created. | White flash gone. |
| A grey area in the lower left, the rest black. | Both panel init lists end with display-on at full brightness about 260 ms before the first draw, so the panel shows what its memory holds. | Switch the panel off after init; switch it on after a full black frame is written. | Grey area gone. |
| The animation ends quickly and the wordmark does not finish. | Measured: the refresh is 0.46 s behind by frame 107 and the player then ran the remaining frames as fast as it could to end at 2.5 s, so the wordmark's 483 ms fade (frames 112–141) played in about 165 ms; the image was removed with the last frame. | A late frame moves the rest of the schedule back instead of being caught up, and the final frame is held 0.5 s in total. One boot: fade 469 ms, sequence 2.95 s plus hold, dashboard 4.12 s after boot. | Ending looks right; the wordmark finishes. |

The first two changes are now in `panel.c` for every image, and `install_board.py` no longer applies them; the owner confirmed a cold start of plain `live` with them. They move the first dashboard refresh about 35 ms later (0.75 s after boot against 0.72 s, one boot each). The third is the pacing of the production player.

### CPU and memory on the board

The same image rebuilt with `perf`: FreeRTOS run-time statistics (`sdkconfig.resource-monitor.defaults`) and `board_perf.inc`, which records per-core busy time and heap figures around the player and then once a second for 30 s. 2,082,144 B. Depth 2, decoder on core 1. The control is the same image with the animation skipped. `live` runs both BLE roles on one host, phone-time peripheral and Vgate central; in these runs the board was advertising and scanning with **no adapter and no phone link**, so link traffic is not part of the load. Eight boots, no fault. The owner watched the panel during this session and approved the look; no tearing or banding assessment was recorded.

| | Control (no animation) | Animation, radio after (as `live`) | Animation, radio during playback |
|---|---:|---:|---:|
| Boots | 2 | 3 | 3 |
| Core 0 busy during playback | – | 98 % | 99 % |
| Core 1 busy during playback | – | 16 % | 16 % |
| Core 0 / core 1 busy, seconds 11–30 after | 12–13 % / 1–2 % | 11–13 % / 2–4 % | 11–12 % / 3–4 % |
| Internal heap, lowest ever (B) | 74,680 | 74,660 | 52,872 |
| DMA-capable heap, lowest ever (B) | 66,892 | 66,872 | 45,084 |
| Largest internal block, lowest sampled (B) | 34,816 | 34,816 | 31,744 |
| Internal heap free, seconds 11–30 (B) | 109,471–109,503 | 120,683–121,439 | 119,723–121,415 |
| PSRAM, lowest ever (B) | 6,376,516 | 5,830,384 | 5,825,552 |
| PSRAM free afterwards (B) | 6,376,516 | 6,376,516 | 6,376,516 |
| First dashboard refresh after boot | 0.72 s | 3.28 s | 3.34 s |

- **CPU.** Playback takes all of core 0: the display loop (main task) used 96–97 % of the 2.57 s window, which includes its short busy-wait before each on-time frame. The decoder used 16 % of core 1. Once the dashboard is up the load is the same as the control.
- **PSRAM.** Playback borrows about 575 KB (canvas plus queued frames) and returns all of it.
- **Internal heap is the constraint.** Playing before the radio starts (the `live` order) leaves the lifetime minimum where the control has it, 74.7 KB, because the radio start is the low point either way. Starting the radio during playback stacks the two: the minimum drops by 21.8 KB to 52.9 KB, the DMA-capable minimum to 45.1 KB and the largest block to 31.7 KB. Nothing failed, but that is the headroom a real adapter and phone link would have to fit in, and it was not tested with them.
- Internal free memory in seconds 11–30 was about 11 KB higher in the animation runs than in the control. The cause is not established; it is not evidence that the animation saves memory.
- Lowest free stack: main 8,556 B of 12,288; LVGL 12,688 B of 16,384; NimBLE host 2,056 B of 5,120 with the radio started during playback against 2,388 B in the control; controller 2,692 B.
- The statistics add their own overhead to every case alike. The busy figures come from the idle tasks; per-task shares of unpinned tasks are not attributed to a core.

Per-boot lines: [evidence/2026-12-02-startup-animation/board-perf-summary.txt](../../evidence/2026-12-02-startup-animation/board-perf-summary.txt).

Summary lines and derived timing for each boot: [evidence/2026-12-02-startup-animation/board-summary.txt](../../evidence/2026-12-02-startup-animation/board-summary.txt). Full serial logs are kept privately.

## In the live image

`firmware/build.sh live` builds with `-DMFD_STARTUP_ANIMATION=ON`. `startup_animation.c` is the lookahead player as measured above, without the benchmark output and flash settings: queue depth 2, decoder on core 1, XOR-packed asset, no catch-up, final frame held about 0.5 s. The build repacks `firmware/virtual/startup75/approved.bin` with `pack.py`, which checks every frame's canvas CRC, so a damaged asset fails the build. `app_main` plays it after `dashboard_start()` and before the radio starts, the order that left the internal-heap minimum where it is without the animation.

- **It blocks.** The dashboard and the radio wait for the animation: first dashboard refresh 4.14 s after boot against 0.75 s without it. Issue #75 asked for non-blocking playback; starting the radio during playback was measured above and costs 21.8 KB of internal-heap headroom, and it was never run with an adapter or phone link.
- **Fallback.** A rejected asset, a failed allocation or task, a frame that is not supplied within 0.5 s or a span outside the canvas ends playback and the dashboard appears. These paths were reviewed, not exercised on the board.
- Image size 2,077,824 B (995,952 B before) in the 3 MiB partition.
- Two boots on the board, 2026-12-03 UTC: `complete=1 frames=150/150 late=93 slip_us=468335 total_us=3382741`; then the first dashboard refresh, BLE sync and advertising, no fault. The panel was not watched for these two boots; the owner had approved the same pacing in the harness image.
- Not run: `live` with the adapter or the phone linked, and the motorcycle.

## Outcome

On the board, the frozen 60 fps sequence plays pixel-exactly and hands off cleanly, but the refresh path cannot hold 60 fps for the larger frames, so the timing of the reveal is distorted. In the emulator, a depth-2 lookahead with the decoder on core 1 sustains the frozen 60 fps sequence pixel-exactly with about one fifth of the preload player's peak heap and one tenth of its setup time. Preload remains the reference baseline and was not run on the board. The owner chose the lookahead player with the schedule allowed to slip (every frame shown, about 2.95 s plus the hold) after watching it on the board, and it is in `live`. A cheaper refresh that would hold 60 fps is not investigated.

## Artifacts (owner decision, 2026-12-03)

- **Final artifact:** `firmware/virtual/startup75/approved.bin`, version C as approved by the owner: 466 × 466, 150 frames, 1,325,524 B, SHA-256 `55dcc40b4131b22765cfc06776d22fb6e013aaf0c7ac02bb7731e6fabd41a0e3`. `pack.py` rebuilds the board asset from it and checks every frame's canvas CRC. Playback and builds are reproducible from the repository.
- **Documentation preview:** [media/startup-animation.gif](../../media/startup-animation.gif), written by `python tools/startup_preview.py` from `approved.bin` with every canvas CRC checked. It uses every second frame (a GIF cannot hold 60 fps), runs 2.5 s and then holds the last frame, and is transparent outside the round panel. It shows the asset at its designed pace, not the board's timing, and does not include the ribbon-away hand-off.
- **Original artwork:** [evidence/2026-12-02-startup-animation/original-artwork-chatgpt.gif](../../evidence/2026-12-02-startup-animation/original-artwork-chatgpt.gif). This is the owner's ChatGPT-generated GIF of 2026-12-02 (414 × 623 px, 129,894 B, SHA-256 `19eec470af695577063306295e194aa9b5f7060b037b2c1e6861721eeb820b38`), the source of the early GIF experiment.
- **Not preserved:** the renderer that produced version C, its intermediate source images and the preview videos. A search of this PC's Codex folders, the Codex worktrees, every git branch, stash and unreachable commit, and the user folders (2026-12-03) found none. They were most likely produced in a Codex cloud task. Changing the animation would mean recreating a renderer; the frozen frames are the reference. The owner accepted this and closed the item as is.

## Reproduce

Raw summary lines for all 51 boots, with derived pacing, are in [evidence/2026-12-02-startup-animation/runs75-summary.txt](../../evidence/2026-12-02-startup-animation/runs75-summary.txt). The harness is in [firmware/virtual/startup75](../../../firmware/virtual/startup75).

Build, inside the project build image with the repository mounted read-only at `/src` and a writable `/out`:

```
bash /src/firmware/virtual/startup75/build.sh <baseline|standard|radio|host> <original|9|xor>
```

Run, in a network-isolated container with esp-emu 1.3.0 unpacked at `/emu`:

```
python3 /src/firmware/virtual/startup75/run.py <image> <depth,core,verify,load> ...
```

For the baseline image the first setting is the mode instead of the depth (1 = paced preload, 3 = unpaced with CRC check). esp-emu itself is not in the repository.

Board: build with `board_build.sh <baseline|lookahead> <original|xor> [perf]` in the build image (repository at `/src`, writable `/out` and `/scratch`), flash `/out/board-<player>-<level>.bin` at 0x10000 only, then run `board_run.py PORT OUTPUT_DIR NAME <depth,core,verify,load> ...` with esptool and pyserial. It writes the four settings bytes at flash offset 0x700000, outside every partition, resets the board and captures the serial output. With load 1 the radio starts when playback starts; with load 0 it starts after the dashboard, as in `live`. Restore `live` afterwards.
