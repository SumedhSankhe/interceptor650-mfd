# Startup animation: bounded-lookahead playback (virtual)

Status: emulator experiment, 2026-12-02 (Pacific). Tracks [#75](https://github.com/SumedhSankhe/interceptor650-mfd/issues/75). **Every number here is from esp-emu 1.3.0, not from the board.** Nothing here has been run on the physical ESP32-S3 or its AMOLED. No production firmware or dashboard code is changed; the harness patches a disposable copy of the project inside the build container.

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

## Outcome

In the emulator, a depth-2 lookahead with the decoder on core 1 sustains the frozen 60 fps sequence pixel-exactly with about one fifth of the preload player's peak heap and one tenth of its setup time. Preload remains the reference baseline and the fallback. No production implementation is selected; selection waits on physical validation.

## Reproduce

Raw summary lines for all 51 boots, with derived pacing, are in [evidence/2026-12-02-startup-animation/runs75-summary.txt](evidence/2026-12-02-startup-animation/runs75-summary.txt). The harness is in [firmware/virtual/startup75](../firmware/virtual/startup75).

Build, inside the project build image with the repository mounted read-only at `/src` and a writable `/out`:

```
bash /src/firmware/virtual/startup75/build.sh <baseline|standard|radio|host> <original|9|xor>
```

Run, in a network-isolated container with esp-emu 1.3.0 unpacked at `/emu`:

```
python3 /src/firmware/virtual/startup75/run.py <image> <depth,core,verify,load> ...
```

For the baseline image the first setting is the mode instead of the depth (1 = paced preload, 3 = unpaced with CRC check). esp-emu itself is not in the repository.
