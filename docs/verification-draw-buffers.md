# Draw-buffer physical qualification

Status: criteria revised and test design recorded on 2026-11-30 (Pacific), before any qualification run. Results follow in later sections as they are measured.

This record physically checks the display-buffer configurations studied in [#34](https://github.com/SumedhSankhe/interceptor650-mfd/issues/34) and merged with PR #40 ([study](research/psram-display-buffers.md)). Board bring-up is tracked in [#3](https://github.com/SumedhSankhe/interceptor650-mfd/issues/3). The bench is the delivered Waveshare ESP32-S3-Touch-AMOLED-1.43 on USB power only. No motorcycle connection, wiring change or header-power work is part of it. Production defaults are unchanged: the ordinary image keeps two internal 116-row buffers and radio images keep two internal 58-row buffers.

## Revised acceptance criteria (pre-registered)

The owner approved the study's criteria on 2026-11-30. On 2026-11-30, before any physical run, the owner directed four corrections. They are applied here; every other threshold is unchanged. Thresholds must not be relaxed after results are seen. The thresholds are coded as constants in `tools/draw_buffers/judge.py`.

Corrections:

1. **Total heap and largest block are separate.** Recovered memory need not form one contiguous free block. The recovery threshold now applies to total free memory. The largest-block criterion only requires no regression. Its improvement is reported as measured.
2. **The path precondition depends on the transmit mode.** Direct and driver-staged PSRAM configurations need non-zero PSRAM-sourced DMA transfers. Bounce-buffer configurations need verified bounce copies and zero direct PSRAM DMA transfers.
3. **CPU is judged on total busy time.** Per-core shares are reported but not gated, because per-core attribution was found unreliable in the [concurrent BLE record](verification-ble-concurrent.md#cpu-use). The original rule allowed idle time per core to fall by at most 5 percentage points. Busy time summed over both cores (0–200 % of one core) may now rise by at most 5 points of one core. For growth on a single core this is exactly as strict as the original rule, and for growth spread over both cores it is stricter. A mean over the two cores would allow one core 10 points, a relaxation, so it was not used.
4. **No other threshold changes.**

Each candidate is compared with the same-row internal double-buffer baseline measured in the same session: A58x2 for 58-row candidates, B116x2 for 116-row candidates and the radio baseline image for radio runs. Expected recovery is taken from the study's [candidates table](research/psram-display-buffers.md#candidates-and-estimated-internal-recovery).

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
