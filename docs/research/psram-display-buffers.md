# PSRAM-backed display buffers (#34)

Research and virtual experiments, 2026-11-30 (Pacific time). This builds on the [virtual verification record](../verification/build/virtual.md) (#33, PR #36).

**Physical results (2026-12-01) are in the [draw-buffer qualification record](../verification/display/draw-buffers.md).** In short: a single internal buffer confirmed the no-overlap finding and the 54,276 B recovery; PSRAM buffers were 12–22 % slower, and direct PSRAM DMA underflowed whenever NVS writes overlapped display transfers. The rows × rows bound on LVGL's in-place square used below is wrong: physically the square was about 12 pixels wider than the invalidated area (128 × 128 for the 116-row region), so the bounce and staging sizes in the candidates table are underestimates. The acceptance criteria below were revised before testing; the revised set is in that record.

**Nothing here is physical evidence.** The board was not used while #32 held it. #32's concurrent-BLE record ([PR #38](../verification/radio/ble-concurrent.md)), merged afterwards, confirms why this matters: in the dual-role image with 58-row buffers, the largest free internal and DMA-capable block was 31,744 B at every sample, and the DMA-capable low-water mark was 32,040 B. Virtual results show allocation and driver behaviour only. They do not show throughput, latency, visual integrity or radio coexistence. Raw logs are in [evidence/2026-11-30-psram-study](../evidence/2026-11-30-psram-study/).

## Answers

1. **Can the existing QSPI path DMA directly from PSRAM?** Yes at source level, with ESP-IDF 5.5.6 and one option. It is physically untried.
   - `esp_lcd_panel_io_spi_config_t.flags.psram_dma_direct` makes esp_lcd set `SPI_TRANS_DMA_USE_PSRAM` on colour transfers whose buffer is in PSRAM.
   - Without the flag, the SPI master copies each PSRAM chunk into a newly allocated internal DMA buffer.
   - The `SH8601_PANEL_IO_QSPI_CONFIG` macro our `panel.c` uses does not set the flag.
2. **Most flushes already go through an internal buffer.** LVGL 8.3.11's 90/270° software rotation (which `panel.c` uses) sends rotated chunks from a 10,240 B internal rotation buffer, not from the draw buffers. Only the first square of a tall, narrow dirty area is rotated in place and sent straight from a draw buffer, at most rows × rows pixels.
   - The mock dashboard redraws full-width stripes, so in the plain image essentially no flush comes from a draw buffer.
   - The study's partial-update workload produced 477 such flushes in 120 s (7 % of all flushes), up to 5,408 B each.
3. **The second draw buffer adds no overlap.** With software rotation, LVGL 8.3.11 waits for every flush to finish before it continues (`lv_refr.c` `draw_buf_rotate`, "FIXME: Rotation forces legacy behavior where rendering and flushing are done serially"). The second buffer therefore cannot overlap rendering with transfer. This is a source reading; it needs a physical timing check.
4. **Virtual results.** In esp-emu every candidate ran the dashboard for 120 s without faults.
   - PSRAM buffers with `psram_dma_direct` used 0 B of internal memory for drawing and needed no staging.
   - The driver-staging variant made 477 internal allocations of up to 5,408 B in 120 s.
   - The BLE central bench image with 116-row internal buffers failed its second allocation at the same site as the physical bench (`buf2` assert; emulator heap figures differ from the board's). With PSRAM buffers it booted.
5. **Recoverable internal RAM.** Against the 58-row radio baseline (108,552 B measured, two buffers plus heap overhead):
   - single 58-row internal buffer: 54,276 B;
   - PSRAM direct: all 108,552 B;
   - PSRAM with a fixed 10,240 B bounce buffer: 98,308 B.

   Against the 116-row ordinary image (217,096 B), PSRAM direct recovers all of it.
6. **Recommendation.** Physically verify two candidates after #32 releases the board:
   - **F58×1**, a single internal 58-row buffer: lowest risk, +54 KB.
   - **D/F with `psram_dma_direct`**, PSRAM buffers: +108 KB in radio images, or 116-row strips back in radio images.

   Keep the explicit bounce buffer (E) as the fallback if direct PSRAM DMA shows underflow or corruption. Do not use the default driver staging. Details are in [Recommendation](#recommendation).

## Pinned sources inspected

| Component | Version | Where |
|---|---|---|
| ESP-IDF | v5.5.6 | `espressif/idf:v5.5.6`, `/opt/esp/idf` |
| esp_lcd SPI panel IO | IDF v5.5.6 | `components/esp_lcd/spi/esp_lcd_panel_io_spi.c`, `include/esp_lcd_io_spi.h` |
| SPI master | IDF v5.5.6 | `components/esp_driver_spi/src/gpspi/spi_master.c`, `spi_common.c`, `include/driver/spi_master.h` |
| GDMA, cache, heap | IDF v5.5.6 | `esp_hw_support/dma/gdma.c`, `hal/esp32s3/include/hal/gdma_ll.h`, `esp_mm/esp_cache_msync.c`, `esp_mm/heap_align_hw.c`, `heap/port/esp32s3/memory_layout.c` |
| LVGL | 8.3.11 | Waveshare checkout 39154b69667ae35597c326768c9811de727f7e3f, `src/core/lv_refr.c` |
| SH8601/CO5300 driver | `espressif/esp_lcd_sh8601` 2.0.1 | `managed_components/espressif__esp_lcd_sh8601` |
| Board integration | main at e956fb6 | `firmware/waveshare/main/panel.c`, `sdkconfig.defaults` |

## The transfer path as built

1. LVGL renders into a draw buffer: 466 × 58 or 466 × 116 RGB565, allocated with `MALLOC_CAP_DMA`, so internal RAM.
2. `sw_rotate = 1` with `LV_DISP_ROT_270` makes `draw_buf_rotate` (`lv_refr.c:1183–1268`) flush each area in pieces:
   - **Square piece.** If the dirty area is at least as tall as it is wide, its first w × w square is rotated in place and flushed straight from the draw buffer.
   - **Chunk pieces.** All remaining rows (and every row of a wide area) are rotated into `rot_buf` and flushed in pieces of at most `10240 / 2 / width` rows. `rot_buf` comes from `lv_mem_buf_get(CONFIG_LV_DISP_ROT_MAX_BUF)` (10,240 B). Through `LV_MEM_CUSTOM` that is `malloc`, which is internal under `SPIRAM_MALLOC_ALWAYSINTERNAL=16384`. `lv_mem_buf_release` only marks it unused (`lv_mem.c:332–344`), so it stays allocated in LVGL's buffer pool.

   After each piece LVGL busy-waits until `lv_disp_flush_ready`.
3. `example_lvgl_flush_cb` calls `esp_lcd_panel_draw_bitmap`. The SH8601 driver sends CASET and RASET with polling transactions, then calls `tx_color`.
4. `panel_io_spi_tx_color` (`esp_lcd_panel_io_spi.c:319–415`):
   - polls the 32-bit command;
   - sets `SPI_TRANS_DMA_USE_PSRAM` only if `psram_dma_direct` is set and the buffer is external (`:375–377`);
   - queues QIO chunks of at most `spi_trans_max_bytes`.

   That limit is `MIN(max_transfer_sz, SPI_LL_DMA_MAX_BIT_LEN / 8)` = 32,768 B on the S3 (`hal/esp32s3/include/hal/spi_ll.h:44`). The board's 434,312 B `max_transfer_sz` therefore only sizes the descriptor arrays.
5. `spi_device_queue_trans` → `setup_priv_desc` → `setup_dma_priv_buffer` (`spi_master.c:1187–1229`) runs in the calling task and decides whether to stage.

## Source-level determinations

| Question | Finding | Scope |
|---|---|---|
| Hardware support for DMA from PSRAM on S3 | Yes: "ESP32-S3 has hardware support for DMA to or from external RAM", with limits ([external RAM guide](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-guides/external-ram.html); `docs/en/api-guides/external-ram.rst:219–224`) | General S3 |
| Support in our exact path | Yes, through `psram_dma_direct` → `SPI_TRANS_DMA_USE_PSRAM` (`esp_lcd_io_spi.h:41`, `spi_master.h:121`: "has speed limit, but no temp buffer and save memory") | IDF 5.5.6 esp_lcd SPI + GP-SPI2 |
| Memory capability flags | Plain `MALLOC_CAP_DMA` never returns PSRAM: the S3 SPIRAM region has no DMA cap (`memory_layout.c:62–66`). `MALLOC_CAP_SPIRAM \| MALLOC_CAP_DMA` is converted to a cache-line-aligned SPIRAM allocation with the DMA flag removed (`heap_align_hw.c:101–108`). The capability matrix's suggestion of that flag pair therefore does not make DMA "work". Use `heap_caps_aligned_alloc(64, n, MALLOC_CAP_SPIRAM)` and the esp_lcd flag. | IDF 5.5.6 |
| Alignment | GDMA TX alignment is 1 for internal and external on S3 (`gdma.c:365–415`; the RX-only burst rule gives RX int 4, ext 32). With the flag set, `need_malloc` is false for any PSRAM pointer accepted by `esp_ptr_dma_ext_capable` (address check only). The project sets `CONFIG_ESP32S3_DATA_CACHE_LINE_64B=y`; the study allocates PSRAM draw buffers 64-byte aligned. | IDF 5.5.6, S3 |
| Cache coherency | For PSRAM TX the driver calls `esp_cache_msync(buf, len, C2M \| UNALIGNED)` (`spi_master.c:1223–1227`), a write-back through `Cache_WriteBack_Addr` inside a critical section (`esp_cache_msync.c:46–70`). `CONFIG_ESP_MM_CACHE_MSYNC_C2M_CHUNKED_OPS` is not set in this project, so each chunk is written back in one critical section. That costs CPU time with interrupts masked; the size was not measured. | IDF 5.5.6, S3 |
| Transfer size | 32,768 B per queued transaction on S3 with DMA; esp_lcd splits larger colour data. Descriptors: `ceil(434312/4092)` = 107 × 12 B = 1,284 B per direction, 2,568 B for TX and RX; the probe measured 3,216 B for bus init. | IDF 5.5.6 |
| Driver restrictions | SPI3 has no PSRAM DMA (S2 check only). DMA descriptors cannot live in PSRAM. "GPSPI transfer bandwidth should be less than PSRAM bandwidth, otherwise transmission data may be lost" (`spi_master.rst:356–363`). A TX underflow sets `SPI_TRANS_DMA_TX_FAIL`, which esp_lcd sees only as `ESP_ERR_INVALID_STATE` when it recycles the transaction later; the done callback still fires (`spi_master.c:952–970`, `:1338`). | IDF 5.5.6 |
| Hidden internal staging | Without the flag: for each PSRAM chunk, `heap_caps_aligned_alloc(alignment, len, MALLOC_CAP_DMA \| MALLOC_CAP_INTERNAL)` plus `memcpy`, freed only when esp_lcd next collects the transaction (next flush). Allocation failure returns `ESP_ERR_NO_MEM`, which `ESP_ERROR_CHECK` in `panel.c` turns into an abort. LVGL's `rot_buf` is a separate internal buffer in every configuration. | IDF 5.5.6, LVGL 8.3.11 |
| Flash-write windows | PSRAM access while the cache is disabled faults. With `SPIRAM_FETCH_INSTRUCTIONS` and `SPIRAM_RODATA` (both set here) the guide says the cache stays enabled during SPI1 flash writes. The SPI master ISR stays disabled during flash operations unless `SPI_MASTER_ISR_IN_IRAM`, which this project sets. Behaviour of an in-flight PSRAM-sourced SPI DMA during NVS writes is not documented for SPI LCDs; the RGB LCD guide warns of corruption without XIP from PSRAM. | Docs; untested |
| Bandwidth | "The bandwidth that DMA accesses external RAM is very limited, especially when the core is trying to access the external RAM at the same time." No figure for octal 80 MHz is published; the RGB LCD guide says EDMA and CPU share PSRAM bandwidth. 40 MHz QSPI is up to 20 MB/s. | Docs; untested |
| esp_lvgl_port guidance | Puts large PSRAM buffers behind a small internal DMA transfer buffer (`trans_size`) and warns that PSRAM frame buffers "will yield worse results" ([performance.md](https://github.com/espressif/esp-bsp/blob/master/components/esp_lvgl_port/docs/performance.md)) | Vendor guidance, other displays |

## Candidates and estimated internal recovery

Row bytes = 466 × 2 = 932. Buffer = 54,056 B (58 rows) or 108,112 B (116 rows). "Measured" is the allocation's internal-heap cost reported by the study image (`internal_used`, which includes heap overhead).

| ID | Configuration | Internal for draw (measured) | Other internal cost | Recovered vs A (108,552) | Recovered vs B (217,096) | PSRAM used |
|---|---|---|---|---|---|---|
| A | 58-row internal ×2 (radio images today) | 108,552 | — | — | 108,544 | 0 |
| B | 116-row internal ×2 (ordinary image) | 217,096 | — | −108,544 | — | 0 |
| C-staged | 58-row PSRAM ×2, driver staging | 0 | Transient per square flush; bounded by 58² × 2 = 6,728 B (observed 5,408) | about 102 K–108 K (transient) | — | 108,112 |
| C-direct | 58-row PSRAM ×2, `psram_dma_direct` | 0 | none | 108,552 | — | 108,112 |
| D-staged | 116-row PSRAM ×2, driver staging | 0 | Transient; bounded by 116² × 2 = 26,912 B (observed 5,408) | — | about 190 K–217 K (transient) | 216,224 |
| D-direct | 116-row PSRAM ×2, `psram_dma_direct` | 0 | none | 108,552 | 217,096 | 216,224 |
| E58 | 58-row PSRAM ×2, fixed internal bounce | 10,244 (bounce = max(58² × 2, 10,240)) | none | 98,308 | — | 108,112 |
| E116 | 116-row PSRAM ×2, fixed internal bounce | 27,140 (bounce 26,912) | none | 81,412 | 189,956 | 216,224 |
| F58×1 | 58-row internal ×1 | 54,276 | none | 54,276 | — | 0 |
| F116×1 | 116-row internal ×1 | 108,548 | none | ≈0 (taller strips) | 108,548 | 0 |
| F-P116×1 | 116-row PSRAM ×1, direct | 0 | none | 108,552 | 217,096 | 108,112 |
| G | `max_transfer_sz` reduced from 434,312 to 32,768 B (any of the above) | — | Descriptors fall from 2 × 1,284 to 2 × 108 B (computed, not run) | +2,352 | +2,352 | — |

Common to all: LVGL's 10,240 B rotation buffer (internal, from `lv_mem_buf_get`) and the SPI descriptors. The PSRAM column is only the draw buffers; PSRAM has 6.7–7.4 MB free in the physical images.

## Virtual experiments (esp-emu 1.3.0)

Method:

- Each candidate is the endurance image built with `MFD_FLUSH_TRACE`, run for 120 s of wall time with the unmodified panel driver over esp-emu's GP-SPI2 model.
- The trace build adds a timer that invalidates a narrow 40 × 120 px area every 250 ms. The mock dashboard redraws only full-width stripes, which never take LVGL's square path; the narrow area makes it occur, as a partial-update renderer would.
- The trace counts flush sources, the pointer and length handed to esp_lcd, and DMA-capable allocations of at least 256 B made inside `esp_lcd_panel_draw_bitmap` (driver staging).

Commands: `firmware/virtual/psram_study.sh 120` and `python firmware/virtual/psram_study_summary.py docs/evidence/2026-11-30-psram-study`. Results are in [summary.md](../evidence/2026-11-30-psram-study/summary.md).

| Candidate | Faults | Flushes / from draw buffer | Sent from PSRAM | Driver staging (count, max) | DMA-capable minimum largest block (per refresh) | Lowest sampled largest internal block (1 Hz) |
|---|---|---|---|---|---|---|
| A 58×2 internal | 0 | 6,883 / 477 | 0 | 0 | 90,112 | 100,352 |
| B 116×2 internal | 0 | 6,883 / 477 | 0 | 0 | 31,744 | 31,744 |
| C 58×2 PSRAM staged | 0 | 6,883 / 477 | 477 | 477, 5,408 B | 196,608 | 208,896 |
| C 58×2 PSRAM direct | 0 | 6,883 / 477 | 477 | 0 | 196,608 | 208,896 |
| D 116×2 PSRAM staged | 0 | 6,883 / 477 | 477 | 477, 5,408 B | 196,608 | 208,896 |
| D 116×2 PSRAM direct | 0 | 6,883 / 477 | 477 | 0 | 196,608 | 208,896 |
| E 58×2 PSRAM bounce | 0 | 6,883 / 477 | 0 (bounced) | 0 | 196,608 | 204,800 |
| E 116×2 PSRAM bounce | 0 | 6,883 / 477 | 0 (bounced) | 0 | 172,032 | 180,224 |
| F 58×1 internal | 0 | 6,883 / 477 | 0 | 0 | 143,360 | 151,552 |
| F 116×1 internal | 0 | 6,883 / 477 | 0 | 0 | 90,112 | 100,352 |
| F 116×1 PSRAM direct | 0 | 6,883 / 477 | 477 | 0 | 196,608 | 208,896 |

The first run of this matrix used an earlier trace build. Its counts were identical, but it reported only an end-of-run DMA-capable largest block. That snapshot showed staging 12,288 B below direct mode, a difference the per-refresh minimum above does not confirm. The matrix was rerun after the review fixes; the table is from the rerun.

Observations:

- **Flush sources.** 6,406 of 6,883 flushes (93 %) came from LVGL's internal rotation buffer, each at most 9,320 B (10 rows). The 477 square flushes from the draw buffer were at most 5,408 B (52 × 52 px).
- **Flush alignment.** Most transfers were not 16- or 64-byte aligned in address or length; the counts vary with where buffers land. On S3 the TX alignment requirement is 1, and direct mode staged nothing.
- **Staging churn.** Driver staging made one internal allocation per PSRAM square flush: 2,579,616 B of allocate/free churn in 120 s.
  - No lasting fragmentation was demonstrated: the per-refresh minimum largest block equals direct mode's.
  - The risk is allocation failure when internal memory is tight, as in radio images. `ESP_ERROR_CHECK` then aborts.
- **Single buffer.** With one buffer LVGL used only `buf1` and produced identical flush counts. No rendering or flush error occurred.
- **Plain timing build.** A plain (non-trace) PSRAM build with `-DMFD_PARTIAL_STRESS=ON` ran 60 ticks without faults (`plain-stress-D-psram116x2-direct.console`). This is the workload the physical plan uses for timing.
- **Repeated allocation and release.** The #33 probe ran 1,000 cycles of 58-row allocation and release with no change in the largest block.
- **Emulated refresh times.** They were identical for internal and PSRAM buffers (median 38–40 ms Cool and Warm, 50–56 ms Instrument). esp-emu does not model PSRAM or cache cost, so these numbers say nothing about PSRAM performance.

### Interaction with radio images

| Image | Result | Evidence |
|---|---|---|
| BLE central bench, 116-row internal ×2 | `assert failed: app_main panel.c:422 (buf2)` and reboot loop: the second allocation fails at the same site as on the physical BLE bench (heap figures differ from the board's) | `radio/ble-central-116-internal.txt` |
| BLE central bench, 116-row PSRAM ×2 direct | Boots; dashboard renders; 45 ticks. Sampled free internal 242,323–254,819 B, lowest largest block 163,840 B (BLE linked, not started) | `radio/ble-central-116-psram.txt` |
| Wi-Fi probe (#33), 116-row internal second buffer | FAIL to allocate; PSRAM 116-row pair PASS | `../2026-11-30-virtual/espemu-probe-wifi-console.txt` |

These images were not tested with BLE running: esp-emu BLE interception was unreliable in #33. On the board, starting BLE cost 37,044 B and Wi-Fi 47,016 B ([BLE](../verification/radio/ble.md), [Wi-Fi](../verification/radio/wifi.md)). Both are well below the 163,840 B largest block shown here, but that has not been run together.

### Status of the requested virtual checks

| Check | Status |
|---|---|
| Allocation success and failure | PASS (all candidates; failure reproduced for BLE + 116-row internal) |
| DMA capability flags | PASS: source and run agree (`esp_ptr_dma_ext_capable` = 1 for PSRAM; `MALLOC_CAP_DMA` excludes PSRAM) |
| Buffer alignment | PASS: draw buffers 64-byte aligned; transfer alignment recorded per flush |
| Initialization and ownership | PASS: staging present only in staged mode; bounce copy only for external sources |
| Transfer submission and completion | PASS, functional only (esp-emu completes; no bus timing) |
| Buffer reuse and lifetime | PASS: 120 ticks per candidate; staging freed at the next flush (allocation hook) |
| Fragmentation | PASS: in every candidate the DMA-capable minimum largest block was the same at the 10th refresh as at the end; staging adds churn only |
| Repeated allocation and release | PASS (#33 probe, 1,000 cycles) |
| Display flush behaviour | PASS, functional: flush sources and sizes recorded |
| Concurrent task execution | PASS, functional: LVGL task, dashboard timeline, esp_timer tick and trace timer on two cores |
| Interaction with virtual BLE and Wi-Fi workloads | PARTIAL: allocation and boot with BLE linked; radio traffic UNTESTED (esp-emu BLE unreliable; Wi-Fi traffic not combined) |
| Throughput, refresh latency, jitter, CPU load | BLOCKED (not modelled) |
| PSRAM DMA underflow, visual integrity, tearing | BLOCKED (not modelled) |
| Behaviour during flash writes (NVS) | UNTESTED |

## Emulator fidelity limits

Allocation, capability checks, alignment decisions, staging and the order of driver calls are the target binary's own behaviour. These are meaningful.

Not meaningful:

- any time, including refresh medians and `flush_us_max`;
- PSRAM bandwidth and contention with CPU, cache or radios;
- the cost of cache write-back;
- whether GDMA can keep a 40 MHz QSPI link fed from octal PSRAM;
- visual output;
- touch.

## Recommendation

1. **Do not change any production configuration yet.** All study options are off by default, and the ordinary and bench images are unchanged.
2. **First candidate: F58×1 (single internal 58-row buffer) for radio images.**
   - It recovers 54,276 B without PSRAM DMA.
   - The source shows no lost concurrency under software rotation.
   - Physical risk is limited to refresh timing, which the source says should be unchanged.
3. **Second candidate: PSRAM draw buffers with `psram_dma_direct`, single or double (D-direct or F-P116×1).**
   - It recovers 108,552 B in radio images, or allows 116-row strips with radios.
   - Because 93 % of flushes go through the internal rotation buffer, PSRAM DMA is limited to square chunks of at most rows² × 2 B.
   - The main unknown is CPU rendering into PSRAM through the cache, plus underflow on those chunks.
4. **Fallback: E (fixed internal bounce buffer), if direct mode shows underflow or corruption.** It costs 10,240 B (58 rows) or 26,912 B (116 rows) of internal RAM, allocated once.
5. **Avoid the default driver staging (C/D-staged).** It reintroduces internal allocation on every PSRAM flush, adds heap churn, and can abort through `ESP_ERROR_CHECK` when internal memory is low.
6. **Optional: G, `max_transfer_sz = 32768`,** saves about 2.4 KB of descriptors; any candidate can take it.
7. **If software rotation is ever replaced** (for example by panel-side orientation), every flush would come from the draw buffer, up to 32,768 B per transaction. The PSRAM bandwidth question then becomes central, so this study would need repeating.

## Physical verification plan (prepared, not executed; criteria approved)

Run only after #32 releases the board and the owner approves. Use the USB bench and procedures of the [physical MFD record](../verification/display/physical-mfd.md). Never connect motorcycle power. Build every image of one session from one commit with the pinned container, and measure baselines in the same session as candidates.

The mock dashboard redraws full-width stripes, which never send from a draw buffer (see [Answers](#answers), item 2). A plain run would therefore pass while never exercising PSRAM-sourced DMA. Every PSRAM image is run **with the partial-update workload**, `-DMFD_PARTIAL_STRESS=ON`, which adds the trace build's narrow-area invalidation to a plain build. Each baseline is run both with and without it.

| ID | Image | Options (all `-DMFD_ENDURANCE=ON`) |
|---|---|---|
| P-A | Baseline 58-row internal ×2 | `-DMFD_REDUCED_DRAW_BUFFERS=ON` |
| P-B | Baseline 116-row internal ×2 | none |
| P-F58 | 58-row internal ×1 | `-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_SINGLE_DRAW_BUFFER=ON` |
| P-F116 | 116-row internal ×1 | `-DMFD_SINGLE_DRAW_BUFFER=ON` |
| P-D | 116-row PSRAM ×2 direct | `-DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct` |
| P-FP | 116-row PSRAM ×1 direct | `-DMFD_SINGLE_DRAW_BUFFER=ON -DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct` |
| P-E | 116-row PSRAM ×2 bounce (only if P-D or P-FP fails) | `-DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=bounce` |
| P-RA | Radio baseline: the dual-role BLE image (`MFD_BLE_BENCH=dual`, [record](../verification/radio/ble-concurrent.md)) and the Wi-Fi diagnostic as they are (58-row internal ×2) | as in the target README |
| P-R | The selected 58-row candidate in the dual-role BLE image and in the Wi-Fi diagnostic | the radio image's options plus, for example, `-DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct` (compiled 2026-11-30, not run) |

The dual-role image's CMake guard (#32) requires `MFD_REDUCED_DRAW_BUFFERS`, and the Wi-Fi diagnostic forces 58 rows in `panel.c`. Radio images are therefore tested with 58-row candidates. Allowing 116-row PSRAM buffers in those images means relaxing those guards, which is an owner decision after the 58-row results.

Concurrent BLE and Wi-Fi in one image is **not planned**. The build refuses that combination ([BLE record](../verification/radio/ble.md)) and no combined image exists. It stays UNTESTED until one is defined.

Procedure per image:

1. **Plain timing run.** Flash the application only. Capture a 620 s endurance log with `tools/capture_boot.py` and run `tools/verify_endurance.py`. Its fault check now also fails on `DMA TX underflow detected` (logged by the SPI driver ISR) and `ESP_ERROR_CHECK failed`.
2. **Trace run.** Repeat with `-DMFD_FLUSH_TRACE=ON` and `sdkconfig.flush-trace.defaults`, which records flush sources, PSRAM-sourced transfers, driver staging and the DMA-capable minimum largest block. Use this run for counters only, not timing.
   - A TX underflow is reported only when esp_lcd next collects the transaction. It arrives as `ESP_ERR_INVALID_STATE` through `ESP_ERROR_CHECK`, which aborts. Both strings above are therefore the detection.
   - `flush_trace.c` records no return codes.
3. **Record:**
   - internal free, low-water and largest block, from the 1 Hz samples;
   - DMA-capable free and minimum largest block, from the trace line;
   - PSRAM free;
   - refresh per face: median, p95 and max, from the plain run;
   - first-dashboard time;
   - count of PSRAM-sourced transfers, from the trace run.
4. **CPU utilisation.** The dual-role BLE image already reports per-core busy share from FreeRTOS run-time statistics (`sdkconfig.ble-dual.defaults`); its record notes the split between cores is not reliable, so compare total busy time. Apply the same statistics to the non-radio candidates through a separate diagnostic overlay, which does not exist yet.
5. **Visual check.** Video the panel at matched drive for all nine face/mode combinations, with and without the partial-update workload. Inspect the square-flush region (logical x 100–139, y 60–179) and the stripe boundaries for tearing, stripes, stale chunks and colour errors.
6. **Touch.** Run the interactive variant of the selected candidate. The owner performs the swipe check from the RTC record, and the log records the number of view changes.
7. **Radio.** Run P-RA and P-R through the dual-role procedure of the [concurrent BLE record](../verification/radio/ble-concurrent.md) and the Wi-Fi diagnostic, with their existing pass criteria (for example its M7 memory-drift criterion). Add NVS writes during display activity to probe the flash-write window.
8. **Endurance.** As a proposal, run the selected candidate for 30 minutes under the radio workload, longer than the 620 s used per image elsewhere.

### Acceptance criteria

The owner approved these criteria unchanged on 2026-11-30, before any physical test. They are design thresholds, not measured limits; change them only by a new owner decision recorded here before the affected run. Compare each candidate with the same-row internal double-buffer baseline measured in the same session: P-A for 58 rows, P-B for 116 rows, P-RA for radio images.

- **Precondition.** In every PSRAM image's trace run, the PSRAM-sourced transfer count is non-zero and within 10 % of the virtual count for the same duration (477 per 120 s). Otherwise the run did not exercise the path, and no pass is recorded.
- **No faults.** No reset, assert, watchdog, `DMA TX underflow detected` or `ESP_ERROR_CHECK failed` in any run. The verifier passes for all nine combinations.
- **Refresh timing.** Against the baseline, with the same workload:
  - median refresh per face no more than 10 % above;
  - p95 no more than 15 % above;
  - maximum no more than 20 % above.
- **First dashboard.** First-dashboard time no more than 10 % above the baseline.
- **CPU.** Idle time per core no more than 5 percentage points below the baseline (once step 4 exists).
- **Visual integrity.** No visible corruption, tearing or stale region in the video review.
- **Touch.** The owner's swipe check passes. View changes match the swipes performed.
- **Memory.**
  - The smallest sampled largest internal block and the DMA-capable minimum largest block are at least the baseline's plus the candidate's expected recovery from the [candidates table](#candidates-and-estimated-internal-recovery), minus 10 %. Virtual heap values are not used as physical thresholds.
  - The DMA-capable minimum largest block does not decrease between the first and last 5 minutes of the endurance run.
- **Radio.** P-R meets the existing radio records' pass criteria, with no allocation failure that P-RA does not also show.

A candidate that fails any criterion is rejected. Retain its log and the failure in the verification record.

## Capability references

[docs/verification/README.md](../verification/README.md) row "116-row draw buffers with BLE or Wi-Fi linked" and backlog item 6 are updated. The earlier suggestion of `MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA` is replaced by the source finding and the virtual result. Physical status stays unchanged.

## Unresolved questions

- CPU cost of LVGL rendering into octal PSRAM at 80 MHz on this dashboard (physical).
- Whether GDMA sustains 40 MHz QSPI from PSRAM for square chunks during CPU and radio load (physical).
- Behaviour of an in-flight PSRAM-sourced SPI DMA during NVS writes with `SPIRAM_FETCH_INSTRUCTIONS` (physical; documentation is silent for SPI LCDs).
- The cost of `esp_cache_msync` critical sections on interrupt latency (physical).
- Concurrent BLE and Wi-Fi with any buffer configuration (no combined image exists).
- A production renderer that updates only changed regions would send more from the draw buffers than this workload does. Repeat the trace with that renderer before committing to PSRAM buffers.
