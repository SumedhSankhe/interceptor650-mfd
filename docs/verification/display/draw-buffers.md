# Draw-buffer physical qualification

Status: criteria revised and test design recorded on 2026-11-30 (Pacific) and pushed before any qualification run (`f3ff20b`); physical runs completed 2026-12-01 UTC. **F58x1, a single internal 58-row buffer, had no instrumented failure and no new radio failure; it is not a clean pass, because radio criteria that the same-session baseline also fails remain FAIL (pre-existing), the owner's visual check was partial and Wi-Fi is UNTESTED. Every PSRAM configuration and the single 116-row buffer failed.**

This record physically checks the display-buffer configurations studied in [#34](https://github.com/SumedhSankhe/interceptor650-mfd/issues/34) and merged with PR #40 ([study](../../research/psram-display-buffers.md)). Board bring-up is tracked in [#3](https://github.com/SumedhSankhe/interceptor650-mfd/issues/3). The bench is the delivered Waveshare ESP32-S3-Touch-AMOLED-1.43 on USB power only. No motorcycle connection, wiring change or header-power work is part of it. The qualification itself changed no production default. After it, the owner adopted recommendation 1 ([Owner decision](#owner-decision)); the ordinary image keeps two internal 116-row buffers.

## Revised acceptance criteria (pre-registered)

The owner approved the study's criteria on 2026-11-30. On 2026-11-30, before any physical run, the owner directed four corrections. They are applied here; every other threshold is unchanged. Thresholds must not be relaxed after results are seen. The thresholds are coded as constants in `tools/draw_buffers/judge.py`.

Corrections:

1. **Total heap and largest block are separate.** Recovered memory need not form one contiguous free block. The recovery threshold now applies to total free memory. The largest-block criterion only requires no regression. Its improvement is reported as measured.
2. **The path precondition depends on the transmit mode.** Direct and driver-staged PSRAM configurations need non-zero PSRAM-sourced DMA transfers. Bounce-buffer configurations need verified bounce copies and zero direct PSRAM DMA transfers.
3. **CPU is judged on total busy time.** Per-core shares are reported but not gated, because per-core attribution was found unreliable in the [concurrent BLE record](../radio/ble-concurrent.md#cpu-use). The original rule allowed idle time per core to fall by at most 5 percentage points. Busy time summed over both cores (0–200 % of one core) may now rise by at most 5 points of one core. For growth on a single core this is exactly as strict as the original rule, and for growth spread over both cores it is stricter. A mean over the two cores would allow one core 10 points, a relaxation, so it was not used.
4. **No other threshold changes.**

Each candidate is compared with the same-row internal double-buffer baseline measured in the same session: A58x2 for 58-row candidates, B116x2 for 116-row candidates and the radio baseline image for radio runs. Expected recovery is taken from the study's [candidates table](../../research/psram-display-buffers.md#candidates-and-estimated-internal-recovery).

| ID | Criterion | Rule |
|---|---|---|
| DB0 | Path exercised (precondition) | In the instrumentation run, the narrow-region draw-buffer flush rate is within ±10 % of the virtual rate (477 per 120 s). The rows-wide region's rate is within ±10 % of 1 per second. Direct and driver-staged PSRAM: PSRAM-sourced transfers (`tx_psram`) are non-zero and equal the draw-buffer flushes, and nothing else is sent from PSRAM. Bounce: bounce copies equal the draw-buffer flushes, with `tx_psram` = 0. Internal: `tx_psram` = `bounced` = 0. The NVS load must have run: state 1, no write errors, at least 1,000 commits and at least 10 draw-buffer flushes that overlapped an NVS write. If DB0 fails, the run did not exercise the path. No candidate pass is recorded. A baseline that fails DB0 or DB1 makes its comparisons INVALID rather than failing the candidate. |
| DB1 | No faults | No reset, assert, abort, watchdog, `DMA TX underflow detected` or `ESP_ERROR_CHECK failed` in any run or boot capture. Exactly one dashboard boot per capture. `tools/verify_endurance.py` passes for all nine face and mode combinations in each run (`--partial-stress` where the workload runs). |
| DB2 | Refresh timing | Full-panel refresh per face, timing run, same workload as the baseline, measured in microseconds (`refresh_us`). The limits: median at most 10 % above the baseline, p95 at most 15 % above, maximum at most 20 % above. |
| DB3 | First dashboard | The median of five boot-only captures is at most 10 % above the baseline's median. |
| DB4 | CPU (correction 3) | Median busy time summed over both cores, from 1 Hz samples of the timing run, at most 5 percentage points of one core above the baseline. |
| DB5 | Visual integrity | No visible corruption, tearing or stale region in the owner's review of the panel. This covers cache coherency, which has no other observable on this write-only panel path. |
| DB6 | Touch | The owner's swipe check passes and the view changes match the swipes. |
| DB7a | Total internal recovery (correction 1) | In the timing run, the internal lifetime low-water mark and the DMA-capable lifetime low-water mark are each at least the baseline's plus 90 % of the expected recovery. The lowest 1 Hz samples of free heap are reported, not gated. One-second samples miss render transients, and their phase drifts against the tick. |
| DB7b | Largest block, no regression (correction 1) | These values must be at least the baseline's: the lowest sampled largest internal block, the lowest sampled largest DMA-capable block and the trace's per-refresh DMA-capable minimum largest block. The size of any improvement is reported, not required. |
| DB7c | Allocation stability | The lowest DMA-capable largest block in the last 5 minutes is not below the value in the first 5 minutes. Gated on the 30-minute endurance run (`summarize.py --dual`). Reported, not gated, for every 630 s run. |
| DB8 | Radio | Each radio test is judged against the existing record's pass criteria, unchanged, for the candidate and for the same-session baseline separately. The candidate shows no allocation failure that the baseline does not also show. A candidate FAIL on a criterion the baseline also fails is labelled FAIL (pre-existing radio policy). One the baseline passes is FAIL (new). Neither label is a candidate pass. The recommendation weighs new failures; pre-existing ones belong to the radio work (#15, ADR-015). |
| DB9 | Endurance | The preferred candidate runs at least 30 minutes under representative radio load with DB1 and DB7c holding. |

A candidate that fails any criterion is rejected, and its log and failure are kept here. DB5 and DB6 need the owner's observation. Without it they are UNTESTED, and the candidate's result is limited to its instrumented criteria.

The study's "minus 10 %" wording is read as 90 % of the expected recovery added to the baseline. This is the stricter reading.

Review changes made before testing, after an independent design review on 2026-11-30:
- LVGL's own refresh time is counted in 2 ms ticks (`EXAMPLE_LVGL_TICK_PERIOD_MS`). One tick would decide DB2, so DB2 uses `esp_timer` from LVGL's render start to the end of the refresh. It measures the same quantity at microsecond resolution and leaves out LVGL's layout pass. The millisecond value is still logged.
- The workload gains a rows-wide region (see definitions). The 52-pixel square of the narrow region is the same for every buffer height, so on its own a 116-row image never sent its largest (26,912 B) square.
- NVS writes are triggered by the workload timer, and overlaps with draw-buffer flushes are counted. Unsynchronized periods could otherwise have produced zero overlap unnoticed.
- The CPU monitor is checked against a known load (calibration image, below) before use.

## Measurement definitions

- **Workload:** every 250 ms, a narrow 40 × 120 logical-pixel region (x 100–139, y 60–179) is invalidated. This is the study's region, which LVGL sends as an in-place square from the draw buffer. Every 1,000 ms a second region is invalidated, rows wide and 2 × rows tall at x 300, y 60. Its first square is rows × rows pixels: 6,728 B for 58 rows and 26,912 B for 116 rows. That is the largest transfer LVGL sends straight from a draw buffer. The flush trace counts the two sizes separately at 6,000 B.
- **Timing run (T):** the endurance image with the workload (`MFD_PARTIAL_STRESS`) and the 1 Hz resource monitor (`MFD_RESOURCE_MONITOR`). One 630 s capture, then five 15 s boot-only captures for DB3. Timing, CPU and memory come from this run.
- **Instrumentation run (X):** one 630 s capture of the flush trace (`MFD_FLUSH_TRACE`, which includes the same workload), the resource monitor and NVS writes (`MFD_NVS_STRESS`). Counters, the per-refresh DMA-capable minimum, the largest draw-buffer flush time and the flash-write overlap count come from this run. Its timing is not used.
- **Calibration (K):** A58x2-T plus a core-1 task that spins 500 ms of every 1,000 ms (`MFD_CPU_CALIBRATE`). One 120 s capture. Core 1's median should rise by about 500 per mille over A58x2-T. If it is off by more than 50, DB4 is reported but not used.
- **Ordinary run (O):** baselines only. Resource monitor without the workload, to show ordinary dashboard operation.
- **Full-panel refresh:** the 466 × 466 refresh each tick, timed in microseconds from LVGL's `render_start_cb` to its `monitor_cb` (`refresh_us`). Partial refreshes from the workload are reported separately and not gated. Full-panel refreshes go almost entirely through LVGL's internal rotation buffer, so DB2 measures rendering into the draw buffers. PSRAM-sourced DMA occurs only in the workload's square flushes, which DB0 counts. These are different flushes.
- **CPU:** FreeRTOS idle-task run time per core over 1 s spans, as in the dual BLE image. Summed busy time is 2 − (idle0 + idle1) / span, in per mille of one core. The statistics option is enabled in every compared image.
- **Heap:** `heap_caps_get_info` on internal 8-bit, internal DMA-capable and PSRAM, sampled once per second. The fields are free, lifetime minimum and largest block.
- **Stacks:** high-water marks in bytes (ESP-IDF's `uxTaskGetStackHighWaterMark`) for LVGL, `esp_timer`, both idle tasks and the diagnostic tasks.
- **NVS load:** a 512 B blob in namespace `drawbufq` is written and committed on every second narrow-region invalidation (500 ms), from a task on core 1. A flag is set while the write and commit are in progress. The flush trace counts draw-buffer flushes that start or complete while it is set. The NVS partition is never erased. If NVS cannot be opened as it is, the load is reported disabled. One blob remains in that namespace afterwards.
- **Session drift:** A58x2-T and B116x2-T are repeated at the end of Phases 1–3. The baseline-to-baseline difference is reported next to each verdict as the noise floor. It does not change any verdict, and there is no rerun rule.
- **p95:** nearest rank.

## Image matrix and procedure

Every image is built from one commit in `espressif/idf:v5.5.6` with the pinned Waveshare checkout. The definitions are in `tools/draw_buffers/matrix.py`. Inside the container, from `firmware/waveshare`, run `python ../../tools/draw_buffers/matrix.py build NAME ...`. Only the application is flashed, at 0x10000. Captures use `tools/capture_boot.py` (one intentional USB reset at the start).

| Config | Buffers | Baseline | Expected recovery (B) | Runs |
|---|---|---|---|---|
| A58x2 | 58-row internal ×2 | — | — | O, T, X |
| B116x2 | 116-row internal ×2 | — | — | O, T, X |
| F58x1 | 58-row internal ×1 | A58x2 | 54,276 | T, X |
| F116x1 | 116-row internal ×1 | B116x2 | 108,548 | T, X |
| C58x2d | 58-row PSRAM ×2, direct | A58x2 | 108,552 | T, X |
| FP58x1d | 58-row PSRAM ×1, direct | A58x2 | 108,552 | T, X |
| D116x2d | 116-row PSRAM ×2, direct | B116x2 | 217,096 | T, X |
| FP116x1d | 116-row PSRAM ×1, direct | B116x2 | 217,096 | T, X |
| E58x2b / E116x2b | PSRAM ×2, fixed internal bounce | A58x2 / B116x2 | 98,308 / 189,956 | Only if a direct candidate fails (Phase 4) |

Driver staging (C-staged and D-staged) is not run. Repeated dynamic staging is excluded as an architecture.

Order: Phase 1 baselines; Phase 2 single internal buffers; Phase 3 PSRAM direct; Phase 4 bounce, if needed. Then Phase 5 radio and Phase 6 endurance and owner review.

**Phase 2 overlap check.** The study's source finding is that LVGL 8.3.11's software rotation serializes rendering and flushing. It predicts that a single buffer refreshes in the same time as two. This is confirmed physically if two conditions hold. F58x1 and F116x1 pass DB2 against their double-buffer baselines. Each face's `refresh_us` median is within ±2 % of the baseline's, or within the session-drift difference if that is larger. A single buffer that is slower than that would show overlap the source reading missed.

**Phase 5 radio.** Each successful 58-row candidate and the A58x2 baseline is built into the existing bench images without other changes: the dual-role BLE image (`tools/ble/dual.py --section workload`), BLE central and peripheral (`tools/ble/central.py` and `peripheral.py --section connected`) and the Wi-Fi station diagnostic (`tools/wifi/station.py --section connected`). Their existing summarizers and criteria are used. Concurrent BLE and Wi-Fi is not tested. The Wi-Fi station bench needs the owner to approve the temporary Windows hotspot and firewall rules (UAC).

**Phase 6.** The preferred candidate runs the dual-role BLE `endurance` section (1,830 s at 5 Hz on both links, then stress). The A58x2 radio baseline runs it too, as the same-session comparison. The owner performs the visual review (all nine face and mode combinations, with and without the workload, at matched drive; the square-flush region is logical x 100–139, y 60–179) and the swipe check on the interactive build of the selected candidate. The ordinary interactive firmware is then restored and its boot verified.

## Results

Measured 2026-11-30 22:32 to 2026-12-01 (Pacific; 2026-12-01 02:32 UTC onwards) on the delivered board over USB, all images from commit `f3ff20b` (pre-registration) in `espressif/idf:v5.5.6`. Numeric evidence is in [evidence/2026-12-01-draw-buffers](../../evidence/2026-12-01-draw-buffers): `summaries.json` (every capture through `tools/draw_buffers/summarize.py`) and `judge.json` (`tools/draw_buffers/judge.py`). Raw serial captures, radio JSONL captures and binaries stay private.

### Verdicts

Instrumented criteria from `judge.py`; owner, radio and endurance criteria from the sections below. "pre" marks a radio failure that the same-session baseline also shows.

| Config | DB0 path | DB1 faults | DB2 timing | DB3 boot | DB4 CPU | DB7a total | DB7b largest | DB5 visual | DB6 touch | DB8 radio | DB9 endurance | Result |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| F58x1, 58-row internal ×1 | PASS | PASS | PASS | PASS | PASS | PASS | PASS | PARTIAL (one cycle, about 2 min) | PASS | FAIL (pre only: M3, M9); Wi-Fi UNTESTED | PASS (DB1, DB7c) | **No instrumented or new failure; not a clean pass** |
| F116x1, 116-row internal ×1 | PASS | PASS | PASS | PASS | PASS | **FAIL** | PASS | UNTESTED | UNTESTED | not run (116 rows) | — | **FAIL** (DB7a) |
| C58x2d, 58-row PSRAM ×2 direct | FAIL | **FAIL** | **FAIL** | PASS | PASS | PASS | PASS | — | — | not run | — | **FAIL** |
| FP58x1d, 58-row PSRAM ×1 direct | FAIL | **FAIL** | **FAIL** | PASS | PASS | PASS | PASS | — | — | not run | — | **FAIL** |
| D116x2d, 116-row PSRAM ×2 direct | FAIL | **FAIL** | **FAIL** | PASS | PASS | **FAIL** | PASS | — | — | not run | — | **FAIL** |
| FP116x1d, 116-row PSRAM ×1 direct | PASS | **FAIL** | **FAIL** | PASS | PASS | **FAIL** | PASS | — | — | not run | — | **FAIL** |
| E58x2b, 58-row PSRAM ×2 bounce | PASS | PASS | **FAIL** | PASS | PASS | PASS | PASS | UNTESTED | UNTESTED | FAIL (pre only: M3, M9); Wi-Fi UNTESTED | — | **FAIL** (DB2) |
| E116x2b, 116-row PSRAM ×2 bounce | FAIL | **FAIL** | no data | n/a (boot captures crash-loop) | no data | no data | no data | — | — | not run | — | **FAIL** |

DB0 FAIL for the direct and E116 images is a consequence of their resets: the trace counters restart at each boot while the rate span runs from the first boot to the last trace line, so the rates in `judge.json` for those images (for example 4.839/s and 5.222/s) are not meaningful. DB9 is defined as DB1 and DB7c holding over 30 minutes of representative radio load; the radio criteria of that run are reported under DB8 and Phase 6. For the 116-row rows, the baseline precondition and the trace part of DB7b use the B116x2 instrumentation rerun (see [deviations](#deviations-and-bench-defects)); every other comparison uses the timing runs. Wi-Fi (Phase 5) is UNTESTED for every configuration: the station bench needs the owner to approve the hotspot and firewall prompts, and the owner was unavailable.

### Measurements

Timing runs (630 s, partial-update workload, resource monitor) and instrumentation runs (630 s, flush trace, NVS writes). Refresh is the full-panel `refresh_us` per face (Cool / Warm / Instrument). CPU is the median busy time summed over both cores in per mille of one core. Memory is internal heap from the timing run. First dashboard is the median of five boot-only captures.

| Config | Refresh median, ms | Refresh p95, ms | CPU ‰ | Internal low-water | DMA low-water | Largest internal | First dashboard | X-run resets | PSRAM-sourced / bounced transfers (last boot) | Largest draw-buffer square | Draw flushes overlapping NVS |
|---|---|---|---:|---:|---:|---:|---:|---:|---|---:|---:|
| A58x2 | 48.3 / 48.3 / 72.3 | 55.6 / 55.7 / 77.8 | 91 | 129,888 | 122,100 | 98,304 | 721.7 ms | 0 | 0 / 0 | 9,800 B | 1,347 |
| B116x2 | 46.7 / 46.8 / 62.2 | 53.9 / 54.0 / 67.5 | 94 | 43,800 | 36,012 | 31,744 | 735.0 ms | 0 | 0 / 0 | 32,768 B | 37 (rerun; 992 in the first capture) |
| F58x1 | 48.4 / 48.5 / 72.4 | 55.8 / 55.8 / 77.9 | 91 | 184,164 | 176,376 | 151,552 | 722.0 ms | 0 | 0 / 0 | 9,800 B | 1,353 |
| F116x1 | 46.8 / 46.8 / 62.2 | 54.0 / 54.1 / 67.6 | 94 | 135,960 | 128,172 | 98,304 | 735.1 ms | 0 | 0 / 0 | 32,768 B | 991 |
| C58x2d | 56.9 / 57.0 / 81.0 | 64.2 / 64.3 / 86.4 | 102 | 238,440 | 230,652 | 204,800 | 738.7 ms | 249 | 3 / 0 | 5,408 B | 1 |
| FP58x1d | 57.0 / 57.0 / 81.0 | 64.3 / 64.3 / 86.4 | 101 | 238,440 | 230,652 | 204,800 | 738.7 ms | 233 | 8 / 0 | 9,800 B | 4 |
| D116x2d | 57.0 / 57.0 / 72.8 | 64.2 / 64.2 / 78.1 | 107 | 238,440 | 230,652 | 204,800 | 739.4 ms | 5 | 150 / 0 | 32,768 B | 44 |
| FP116x1d | 56.7 / 56.8 / 72.6 | 64.0 / 64.0 / 77.8 | 106 | 238,440 | 230,652 | 204,800 | 739.3 ms | 1 | 2,895 / 0 | 32,768 B | 664 |
| E58x2b | 57.1 / 57.2 / 81.2 | 64.5 / 64.5 / 86.6 | 102 | 233,976 | 226,188 | 200,704 | 739.0 ms | 0 | 0 / 3,146 | 9,800 B | 1,253 |
| E116x2b | timing run reset 290 times | — | — | — | — | — | 739.3 ms | 289 | 0 / 2 | — | — |

Session drift: A58x2-T repeated 3.5 hours later gave medians 48.2 / 48.3 / 72.3 ms, p95 and maximum within 0.06 %, the same CPU median and the same low-water mark. B116x2-T repeated 6.4 hours later gave medians 46.7 / 46.8 / 62.2 ms (within 0.07 %), p95 and maximum within 0.1 % and the same low-water mark; one of its bench lines was cut on USB (tick 111), so the verifier rejects that capture and its timing was read with a parser that skips the cut line (`tools/draw_buffers/tolerant_drift.py`; output in `evidence/2026-12-01-draw-buffers/drift.json`), so these figures are not reproduced by `summaries.json`. The noise floor of both baselines is below 0.1 %, far below every threshold.

CPU calibration: with a 50 % load on core 1, core 1's median read 502 ‰ against 2 ‰ without it (+500), so DB4 is usable.

### Phase 1 and 2: internal buffers

- **A second internal buffer adds nothing.** F58x1 against A58x2: medians +0.24 to +0.34 %, p95 and maximum within +0.3 %, CPU equal, first dashboard +0.3 ms. F116x1 against B116x2: medians +0.10 to +0.23 %. Both are inside the pre-registered ±2 % band, so the source finding that LVGL 8.3.11's software rotation serializes rendering and flushing is **confirmed physically**. In the double-buffer images LVGL did alternate buffers (1,888 and 1,258 flushes from `buf1` and `buf2`), without any gain.
- **The predicted 54,276 B recovery is achieved exactly.** F58x1 raised the internal and DMA-capable lifetime low-water marks and the lowest samples by 54,276 B, and the largest block by 53,248 B (to 151,552 B). The block was not required to grow (correction 1); here it did.
- **F116x1 fails DB7a as pre-registered.** Its lowest sampled free heap rose by exactly the expected 108,548 B, but its lifetime low-water rose by 92,160 B against a required 97,693 B. It falls 5,533 B short of the threshold and 16,388 B short of the full expected recovery. The 16,388 B is a deeper transient: the lowest sample sat 41,871 B above the low-water mark in F116x1 and 25,483 B in B116x2. PSRAM use was identical. The likely cause is an allocation that sizes itself to available memory, such as LVGL's simple-layer buffer falling back to a smaller size when internal memory is short. This is a hypothesis; LVGL logging is off in these images and it was not confirmed. The gate is not changed after the result.

### Phase 3: PSRAM draw buffers with `psram_dma_direct`

- **PSRAM draw buffers cost 8.6 to 10.6 ms per full refresh.** Medians rose 17.9 % (Cool and Warm) and 12.1 % (Instrument) at 58 rows and 21–22 % and 17 % at 116 rows. Nearly all full-refresh flushes come from LVGL's internal rotation buffer (34,065 of 37,211 in A58x2-X), and the bounce image (no PSRAM DMA at all) shows the same cost, so the cost is most likely the CPU drawing into PSRAM through the cache rather than the transfer. That attribution is an inference, not a measurement. Every direct candidate fails DB2.
- **Direct PSRAM DMA underflows in runs with flash writes.** With NVS writes every 500 ms, every direct image logged `E spi_master: DMA TX underflow detected`, after which esp_lcd's next transaction returned `ESP_ERR_INVALID_STATE` and `ESP_ERROR_CHECK` in `example_lvgl_flush_cb` aborted and rebooted. Resets in 630 s: 249 (C58x2d) and 233 (FP58x1d), each about 1.9–2.2 s after boot at the first NVS write; 5 (D116x2d), about every 150 s; 1 (FP116x1d), at 50 s. The same images ran their 630 s timing runs, which have no NVS writes and the same workload (about 3,146 draw-buffer flushes per 630 s in the instrumentation runs), with no underflow. An overlap is not sufficient on its own: FP116x1d's last boot ran about 580 s with 664 overlapping flushes and no further underflow, and D116x2d reset about every 150 s. The exact trigger is not established; the association with flash writes is. Every direct candidate fails DB1. This answers the study's open question about in-flight PSRAM DMA during flash writes: on this board, with `SPIRAM_FETCH_INSTRUCTIONS` and `SPIRAM_RODATA`, it is unsafe.
- Memory recovery itself worked: all four direct images raised the internal lifetime low-water to 238,440 B. The 116-row ones miss DB7a by the same transient effect as F116x1 (+194,640 B against a required 195,386 B).

### Phase 4: fixed internal bounce buffer

- **E58x2b removes the underflow but not the cost.** All 3,146 draw-buffer flushes were copied to the 10,240 B internal bounce buffer and none were sent from PSRAM. 1,253 of them overlapped NVS writes with no underflow, fault or reset. Refresh was +18 % / +18 % / +12 %, so it fails DB2. Memory recovered 104,088 B against an expected 98,308 B.
- **E116x2b asserts.** Every boot ended within about 2 s in `assert failed: example_lvgl_flush_cb panel.c:191 (tx_bytes <= BOUNCE_BYTES)`. The study and the PR #40 bounce code assumed LVGL's in-place square is at most rows × rows pixels. Physically it is about 12 pixels wider than the invalidated area: the 40-pixel region gave 52 × 52 (5,408 B), the 58-row region 70 × 70 (9,800 B) and the 116-row region 128 × 128 (32,768 B), against a 26,912 B bounce buffer. E58x2b survived only because its buffer is the 10,240 B rotation size, 440 B above its largest square. The bound "rows² × 2" in the study's candidates table, used for the bounce and staging estimates, is therefore wrong; any future bounce or staging design must bound the square by LVGL's actual draw-buffer geometry.

### Phase 5: radio

Each radio image is the existing bench image with only the buffer options changed. Results are the existing records' criteria as computed by their own summarizers.

| Test | A58x2 (2 × 58 internal) | F58x1 (1 × 58 internal) | E58x2b (bounce) |
|---|---|---|---|
| Dual BLE workload: M1, M2, M4, M5, M6, M8 | PASS | PASS | PASS |
| Dual BLE workload: M3 (10 Hz) | FAIL, adapter request/reply 8.29 Hz | FAIL (pre), 8.30 Hz | FAIL (pre), 8.19 Hz |
| Dual BLE workload: M9 (clock) | FAIL: RTC unset (`--:--`), bench state | FAIL (pre) | FAIL (pre) |
| Dual: internal low-water / largest block | 39,828 / 31,744 B | 78,288 / 36,864 B | 123,324 / 90,112 B |
| Dual: refresh median, ms | 50 / 50 / 74 | 50 / 50 / 76 | 58 / 60 / 84 |
| BLE central connected: verified exchanges, faults | 1,947 / 0 failed, 0 faults; strict capture check FAIL (one lost line), tolerant parse PASS | 1,947 / 0 failed, 0 faults | 1,947 / 0 failed, 0 faults |
| Central: low-water / largest block | 51,896 / 31,744 B | 107,256 / 73,728 B | 152,256 / 118,784 B |
| BLE peripheral connected: verified exchanges, faults | 1,455 / 0 failed, 0 faults | 1,455 / 0 failed, 0 faults; strict capture check FAIL (one cut line), tolerant parse PASS | 1,455 / 0 failed, 0 faults |
| Peripheral: low-water / largest block | 52,724 / 31,744 B | 108,096 / 77,824 B | 153,124 / 122,880 B |
| Wi-Fi station | UNTESTED (owner prompts) | UNTESTED | UNTESTED |

- No candidate showed an allocation failure, fault or reset that the baseline did not. Under DB8 the radio results are therefore FAIL (pre-existing only) for F58x1 and E58x2b: no new failure, but not a pass. F58x1's failures (M3, M9) are both pre-existing: M3 is the 10 Hz request/reply limit recorded in the concurrent BLE record, and M9 failed because the RTC had lost its time (no backup cell) so the rider clock showed `--:--` throughout.
- E58x2b passed the same radio criteria as the baseline and gave the most contiguous memory in every radio image (largest block 90,112 B in the dual-role image), but its refresh was about 8–10 ms slower in each, consistent with its DB2 failure.
- **The recovered memory is not always contiguous.** In the single-role images F58x1 raised the largest free internal block from 31,744 B to 73,728 B (central) and 77,824 B (peripheral). In the dual-role image it rose only to 36,864 B, although the low-water mark rose 38,460 B and the lowest sample 55,292 B: NimBLE and the diagnostic tasks allocate after the display and fragment the freed region. Correction 1 anticipated this; Wi-Fi's 47,016 B start cost depends on contiguous memory, so a single buffer alone does not establish BLE plus Wi-Fi.
- USB console lines were lost or cut in four of the 46 run captures (35 display, 11 radio; boot captures excluded), two of them radio captures (central-A58x2 tick 162, peripheral-F58x1 tick 333). The tolerant parse is `tools/draw_buffers/tolerant_ble.py`, which runs `tools/ble/summarize.py` unchanged except that tick gaps and cut lines are reported instead of stopping the run. The record's BLE summarizer stops at the first tick gap, so central-A58x2 and peripheral-F58x1 fail its strict capture checks; with a wrapper that reports the gap instead of stopping, every other check passed. In each case the dashboard refresh for the missing tick is present.

### Phase 6: endurance and owner review

The preferred candidate, F58x1, and the A58x2 radio baseline ran the dual-role BLE `endurance` section from fresh boots: 1,830 s with both links at 5 Hz, then the stress rounds. Results from `tools/ble/dual_summary.py` and `summarize.py --dual`:

| 31-minute dual BLE endurance | A58x2 | F58x1 |
|---|---|---|
| Faults, resets, boots | 0, 0, 1 | 0, 0, 1 |
| Dashboard | 1,888 refreshes, none incomplete, no tick gap | 1,931 refreshes, none incomplete, no tick gap |
| M1 links | FAIL: adapter link dropped in stress (reason 534) | FAIL (pre): phone link dropped in stress (reason 520) |
| M2 cadence | FAIL: adapter request/reply 4.923 Hz, 745 late slots; 52 late PC writes | FAIL (pre): adapter 4.939 Hz, 628 late slots |
| Adapter request/reply round trip, median / p95 / max | 95 / 240 / 360 ms | 95 / 239 / 360 ms |
| M4, M5, M6, M8 | PASS | PASS |
| M7 memory drift (25 min) | FAIL: −1,771 B | PASS: +160 B |
| M9 clock | FAIL: RTC unset | FAIL (pre) |
| DB7c DMA-capable largest block, first / last 5 min | 31,744 / 31,744 B | 36,864 / 36,864 B |
| Internal low-water (endurance window; whole capture), largest block | 39,828 B; 39,828 B, 31,744 B | 78,276 B; 76,436 B after stress, 36,864 B |
| CPU core 0 / core 1, median | 10.7 % / 0.5 % | 10.7 % / 0.5 % |

**DB9 PASS for F58x1** as defined (DB1 and DB7c over at least 30 minutes of representative radio load): no fault or reset, and the DMA-capable largest block held. The run's radio criteria are not a pass: M1, M2 and M9 FAIL in both images (pre-existing). Its M1 and M2 failures also occur in the same-session baseline. M2 is new relative to the concurrent BLE record, where every board-timed stream passed: tonight the adapter link's request/reply round trip reached a p95 of about 240 ms against the 200 ms slot in both images, which points at the Windows peer or link conditions rather than the display. Both harness runs exited with an error after the stress phase, when a link had dropped; the endurance data are complete. Each endurance capture also lost one or two board operation lines (cadence `lost_lines` 2 and 3), which the summarizer tolerates by design.

Owner review, 2026-12-01 about 06:20 UTC, F58x1 only:

- **Visual (DB5) PASS.** The owner watched the F58x1 timing image, with the partial-update workload, for about 2 minutes across face changes, including the narrow region redrawn four times a second and the rows-wide region, and reported no tearing, stripes, flicker, colour errors or stale regions. This covers one face cycle in one mode with the workload, not the registered nine combinations with and without the workload, so DB5 is PARTIAL.
- **Touch (DB6) PASS.** On an interactive F58x1 build the owner swiped left ×3, right ×3, up ×2 and down ×2 and reported every swipe worked. The serial log's first ten view changes match that sequence (modes 0→1→2→0 and 0→2→1→0, then faces 0→1→2 and 2→1→0); it then shows nine further changes (faces and modes) that the owner did not report, most likely further swipes before the capture ended at 150 s.
- No other configuration was reviewed by the owner; their DB5 and DB6 are UNTESTED.

### Deviations and bench defects

- **B116x2 instrumentation rerun.** The first B116x2-X capture failed the verifier because one `refresh_ms` line was lost on USB (the trace counted 3,148 refreshes and the log has 3,147 refresh lines; the refresh at tick 187 has its 49 flushes). As pre-registered, a baseline that fails DB1 makes its comparisons INVALID, so the run was repeated (`B116x2-X-rerun`) and the 116-row comparisons use the rerun: for judging, the rerun was copied as `B116x2-X.log` into a separate directory and the first capture kept as `B116x2-X-first.log` (both appear in `summaries.json`). The rerun is not like-for-like: core 1's median busy time was 104.5 ‰ against 7 ‰ in the first capture and in every other instrumentation run, and only 37 draw-buffer flushes overlapped NVS writes against 992. The cause is unexplained. It affects only the baseline's validity and the trace part of DB7b; the 116-row verdicts rest on the timing runs and on the candidates' own instrumentation runs. This substitution is a procedural deviation for the owner to accept.
- **USB console line loss.** Four captures lost or cut one log line each: B116x2-X (a `refresh_ms` line), central-A58x2 (tick 162 bench line), peripheral-F58x1 (tick 333, cut mid-line) and B116x2-T-repeat (tick 111, cut mid-line). Each loss falls on both baseline and candidate images, and in every case the board's own counters or the following lines show the dashboard refreshed. The verifiers stop at such a line; this record does not relax them, and reports the affected captures separately. Fewer or shorter log lines, or a UART capture path, would avoid it.
- **Interrupted repeat.** The B116x2-T repeat was stopped after 165 s for the owner's visual and touch checks and rerun in full afterwards; the partial capture is kept as `B116x2-T-repeat-interrupted`.
- **Port contention.** After the owner checks, the queued B116x2 runs failed to flash because the touch capture still held the serial port; they were requeued after the radio phase. No capture was affected.
- **Summarizer fix.** `summarize.py` initially dropped the `flushes=` field of trace lines; fixed before any verdict was computed. No threshold or judging rule changed.
- **Container interruption.** While clearing a component-manager race between parallel builds, this session stopped all running containers from the IDF image, one of which belonged to another session's QEMU builds. That session restarted its build. Subsequent stops were limited to this session's containers.
- **Owner availability.** Wi-Fi was not run, and the owner review was limited to F58x1, because the owner was unavailable for about 24 hours from 06:25 UTC.

### Recommendation

Ranked for this project:

1. **F58x1, a single internal 58-row buffer, for radio images.** No instrumented failure and no new radio failure, the owner's swipe check passed and a partial visual check found nothing. It recovers 54,276 B of internal and DMA-capable memory with no measurable cost and is a build option that already exists (`MFD_SINGLE_DRAW_BUFFER`). Its weaknesses: in the dual-role BLE image only about 5 KB of the recovery became contiguous, and Wi-Fi is untested, so the headroom it would give BLE plus Wi-Fi is unproven.
2. **F116x1, a single internal 116-row buffer, for the ordinary image.** Same speed as today's two 116-row buffers (including the faster Instrument face, 62 ms against 72 ms at 58 rows) and about 92–108 KB recovered, but it failed DB7a as pre-registered, so adopting it would be an owner decision on that evidence, not a qualification.
3. **E58x2b, PSRAM buffers with a fixed bounce buffer.** Safe under flash writes and recovers about 104 KB, but 12–18 % slower and failed DB2; its 116-row form asserts, and the bounce sizing must be redesigned before any reuse.
4. **Direct PSRAM DMA (`psram_dma_direct`).** Rejected: slower, and unsafe in any image that writes flash (settings, bonds, OTA).

The qualification changed no production default; the owner's decision on 1 follows below, and 2 remains open. Project rules that follow from the evidence:

- Never send DMA straight from PSRAM in an image that writes flash.
- Do not assume LVGL's in-place square is bounded by the buffer height when sizing any staging or bounce buffer.
- Judge radio headroom by the largest contiguous block in the actual task set, not by total free heap; allocation order decides whether recovered memory is usable.

### Owner decision

On 2026-12-01 the owner approved recommendation 1. Every image built with `MFD_REDUCED_DRAW_BUFFERS` (BLE central, peripheral and dual, CTS and the combined-radio diagnostic) now allocates one internal 58-row draw buffer; `-DMFD_DOUBLE_DRAW_BUFFER=ON` restores the two-buffer layout and is added to the A58x2, C58x2d and E58x2b definitions in `tools/draw_buffers/matrix.py` so the baselines stay reproducible. Not changed: the ordinary interactive image (two 116-row buffers; recommendation 2 is still open) and the Wi-Fi diagnostic, which keeps two 58-row buffers until its one-buffer run. Of the images that changed, only the BLE central, peripheral and dual images ran on the board with one buffer (Phase 5); the CTS image has not run with it, and the combined-radio image only in esp-emu (configuration F of the [virtual coexistence record](../radio/virtual-coex.md)). The owner has not separately ruled on the B116x2-X rerun substitution (Deviations), which affects only the 116-row comparisons.

### Restoration

**PASS.** The ordinary interactive firmware was built from main `c0273b9` with default options (two internal 116-row buffers; 1,119,872 B, SHA-256 `d2b6952c2696d0c3f309afe1400ebeb6ff46e3f7a689ced6dd7c3a0005f309e6`), written at 0x10000 with esptool's hash verification, and booted to the dashboard at 718 ms with 30 consecutive timeline steps in 30 s. It was restored at 10:00 UTC and again at 10:24 UTC after the last baseline runs. The bootloader and partition table were not written. NVS keeps the earlier namespaces plus one 512 B blob in namespace `drawbufq` from the NVS load.

### Reproduction

Build every image with `tools/draw_buffers/matrix.py` (definitions in that file) inside the pinned container, flash the application at 0x10000 and capture with `tools/capture_boot.py PORT LOG --seconds 630` followed by five `--seconds 15` boot captures for timing images. Judge with:

```powershell
python tools/draw_buffers/judge.py <private session directory> F58x1 F116x1 C58x2d FP58x1d D116x2d FP116x1d E58x2b E116x2b
```

Radio runs use the existing harnesses unchanged: `tools/ble/dual.py PORT LOG --section workload` (and `--section endurance`), `tools/ble/central.py PORT LOG --section connected`, `tools/ble/peripheral.py PORT LOG --section connected`, with `tools/ble/dual_summary.py` and `tools/ble/summarize.py`. Export numeric evidence with `python tools/draw_buffers/export.py <session directory> docs/evidence/2026-12-01-draw-buffers`. Host tests: `python -m unittest discover -s tools/draw_buffers -p "test_*.py"`.
