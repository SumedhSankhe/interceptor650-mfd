# Board capability audit: ESP32-S3-Touch-AMOLED-1.43

Date: 2026-12-04. Base: `main` at `77bd886`. Issues: [#3](https://github.com/SumedhSankhe/interceptor650-mfd/issues/3) (board bring-up), [#57](https://github.com/SumedhSankhe/interceptor650-mfd/issues/57) (epic: firmware and hardware resources).

Scope: what the delivered Waveshare board offers, what the `live` image uses today, what is unused, and which unused capabilities could help a motorcycle dashboard. This is a read-only research record. It changes no firmware, hardware, release or roadmap decision, and it is not a board test. No build, flash, serial session or purchase was made for it.

## Method and evidence labels

Sources are the repository at `77bd886` and the vendor or Espressif documentation it cites. Vendor and Espressif facts were checked against the repository's own citations; where a fact was not settled that way, it is marked unknown.

| Label | Meaning |
|---|---|
| **Board-verified** | Physically demonstrated on this board, as recorded in the [capability matrix](../verification.md#current-waveshare-capability-matrix). The status is quoted with its matrix row. |
| **Conditional** | Demonstrated only under the stated configuration or peer (matrix status CONDITIONAL). |
| **Documented** | Stated by the vendor, Espressif or the repository's inventory, with no board test in the repository. |
| **Config** | A fact about the `live` build configuration or source code, read from files in this audit. It describes what the image is set up to do, not what the board did. |
| **Reported** | A figure supplied with this research task from 2026-12-04 bench sessions. It is not in the repository at this commit and was not re-checked here. |
| **Unknown** | Not settled from the repository or the vendor documents read. |
| **Idea** | A possible use. Not a decision, not scheduled, not authorized. |

The `live` image is defined in [`firmware/build.sh`](../../firmware/build.sh) (variant table, row `live`). It has no build directory in the repository (`firmware/waveshare/builds/` is absent), so its sdkconfig is the layered list in that row: `sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults;sdkconfig.ble-cts-persist.defaults;sdkconfig.vgate-cts.defaults`, with the options `-DMFD_REDUCED_DRAW_BUFFERS=ON -DMFD_OBD_PHONE=ON -DMFD_STARTUP_ANIMATION=ON -DMFD_POD_LISTEN=ON -DMFD_SD_CARD=ON -DMFD_SD_LOG=ON`. Its effective `sdkconfig` was not generated here.

## Summary

- **Used today:** the dual-core CPU at 240 MHz (configured), 8 MiB octal PSRAM for large buffers and the logging ring, the 466 × 466 QSPI AMOLED with a 16-bit colour path, the FT3168 touch, the shared I²C bus, the PCF85063A RTC, the USB Serial/JTAG console, the microSD slot in SPI mode for development logs, and two BLE roles on one NimBLE host.
- **Not used by `live`:** the QMI8658 IMU, Wi-Fi (not started), the RTC backup header J2, the battery ADC, the RTC and IMU interrupt lines, the UART header, the spare GPIO, sleep and power management, and about 13 MiB of flash.
- **Constraints that dominate any new use:** internal SRAM (512 KB total; the largest free block is the limit, not the total), the 3 MiB factory partition with no OTA slot, and the microSD card's overhang, which means no card can stay in the closed housing (#56).

## 1. Resource-by-resource

### 1.1 CPU

| | Detail |
|---|---|
| Board | ESP32-S3R8, dual-core LX7, plus a low-power core. Vendor guide and repo inventory ([hardware/README.md](../../hardware/README.md#onboard-peripherals-and-exposed-connectors)). ROM query confirms the chip. Evidence: **board-verified** (matrix row "CPU: ESP32-S3 … dual-core LX7"). |
| Clock | Configured to 240 MHz (`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y`, [`sdkconfig.defaults:14`](../../firmware/waveshare/sdkconfig.defaults)). The clock is configured, not separately observed (matrix). |
| Tasks in `live` | LVGL port task: unpinned, priority 2, 16 KiB stack ([`panel.c:539`](../../firmware/waveshare/main/panel.c)). LVGL tick: `esp_timer`, 2 ms ([`panel.c:518-524`](../../firmware/waveshare/main/panel.c)). Startup-animation decoder: pinned to core 1 ([`startup_animation.c:42`, `:207`](../../firmware/waveshare/main/startup_animation.c)). OBD supervisor: unpinned, priority 3, 8 KiB ([`obd_bench.cpp:280`](../../firmware/waveshare/main/obd_bench.cpp)). CTS automatic-set task: unpinned, priority 1 ([`cts_clock.cpp:217`](../../firmware/waveshare/main/cts_clock.cpp)). SD log writer and pod log: unpinned, priority 1 ([`sd_log.c:203`](../../firmware/waveshare/main/sd_log.c), [`pod_listen.c:465`](../../firmware/waveshare/main/pod_listen.c)). |
| NimBLE host and controller | Task placement is not set in the repository's `live` sources. **Unknown.** |
| Load | About 11 % of one core in total in the concurrent-BLE diagnostic at representative load, of which LVGL is 7.6 % (matrix, "CPU headroom"). **Conditional.** Per-core split is not reproducible because the LVGL task is not pinned (matrix). The `live` image has no resource monitor (it is a bench-only option), so its own per-core load is **unknown**. |

### 1.2 Internal SRAM, PSRAM and flash

**Internal SRAM.** 512 KB chip total (matrix, **board-verified**). Draw buffers in `live`: one 58-row buffer, 58 × 466 × 2 = 54,056 B, DMA-capable internal ([`panel.c:92-94`, `:105`](../../firmware/waveshare/main/panel.c); single buffer by [`main/CMakeLists.txt:77-78`](../../firmware/waveshare/main/CMakeLists.txt)). The matrix records a largest free internal block of 31,744 B in its radio images, and a lifetime low-water of 48,124–56,564 B in the 116-row and single-radio endurance images. **Reported:** `live` floor 42–49 KB with the OBD link and SD logger running, and 89–101 KB in normal running, from 2026-12-04 bench runs (not in the repository at this commit). The largest block, not the total, limits large allocations (matrix).

**PSRAM.** 8 MiB octal, 80 MHz, **board-verified** (ROM detection and boot memory test, matrix). Code and read-only data are placed in PSRAM ([`sdkconfig.defaults:11-13`](../../firmware/waveshare/sdkconfig.defaults)), which takes pages from the free pool. `live` uses PSRAM for the 128 KiB SD-log ring and its 8 KiB write chunk ([`sd_log.c:32`, `:156`, `:187`](../../firmware/waveshare/main/sd_log.c)) and for the startup-animation frames and canvas ([`startup_animation.c:124`, `:191`](../../firmware/waveshare/main/startup_animation.c)). **Reported:** about 5.5 MB free. The LVGL draw buffers are internal in `live` (the PSRAM option is off). Moving LVGL objects to PSRAM is in progress elsewhere (PR #114, per the bench notes); nothing about it is decided here.

**Flash.** 16 MiB quad, JEDEC `20 40 18`, **board-verified** (ROM query and a full read, matrix). The table in [`firmware/waveshare/partitions.csv`](../../firmware/waveshare/partitions.csv):

| Partition | Type | Offset | Size |
|---|---|---|---|
| nvs | data/nvs | auto (0x9000) | 0x6000 (24 KiB) |
| phy_init | data/phy | auto (0xF000) | 0x1000 (4 KiB) |
| factory | app/factory | 0x10000 | 3 MiB (0x300000) |

Allocated end is 0x310000. Unallocated flash from there to the end of 16 MiB is 13,565,952 B (12.94 MiB, **Config**: computed from the table). There is no `ota_data`, no OTA slot, no data partition for logs and no core-dump partition. `live`'s own application size is not recorded in the files read (**unknown**). One variant's app size in the reproducible-build record is 1,227,920 B ([verification-reproducible-builds.md](../verification-reproducible-builds.md), line 126); this does not establish `live`'s size.

### 1.3 Display and touch

| | Detail |
|---|---|
| Resolution | 466 × 466 ([`panel.c:86`](../../firmware/waveshare/main/panel.c)). **Board-verified.** |
| Controller and bus | SH8601 or CO5300, chosen at run time from the panel ID (`0xff` is CO5300 on this unit; matrix). QSPI on the SPI bus, CS GPIO9, CLK GPIO10, D0–D3 GPIO11–14, RST GPIO21 ([`panel.c:76-82`](../../firmware/waveshare/main/panel.c)). SPI DMA with automatic channel ([`panel.c:414`](../../firmware/waveshare/main/panel.c)). **Board-verified.** |
| Colour depth | 16-bit RGB565 path (`LCD_BIT_PER_PIXEL` 16 when `CONFIG_LV_COLOR_DEPTH` is 16, [`panel.c:69-71`](../../firmware/waveshare/main/panel.c); `CONFIG_LV_COLOR_16_SWAP`, [`sdkconfig.defaults`](../../firmware/waveshare/sdkconfig.defaults)). **Config.** |
| Refresh path | LVGL 8.3.11 with software 270° rotation ([`panel.c:507-508`](../../firmware/waveshare/main/panel.c)). Full-panel refresh median 46.7–72.3 ms depending on face and buffer configuration (matrix, draw-buffer measurements), 52–54 ms in the 58-row radio images. Partial-update refresh is in the draw-buffer record. **Board-verified** for these figures (endurance runs). The dashboard updates at 1 Hz (matrix). |
| LVGL task period | Between 1 and 500 ms (`EXAMPLE_LVGL_TASK_MIN/MAX_DELAY_MS`, [`panel.c:126-127`](../../firmware/waveshare/main/panel.c)). |
| Brightness | The init sequences write DCS `0x51` = `0xFF` (full) at the end ([`panel.c:139`, `:152`](../../firmware/waveshare/main/panel.c)). No runtime brightness call exists in the sources read. Brightness control is **UNTESTED** (matrix). The panel's brightness range and curve are **unknown** in the repository. |
| Tearing effect | The SH8601 list sends `0x35` ([`panel.c:135`](../../firmware/waveshare/main/panel.c)); the CO5300 TE line is commented out ([`panel.c:147`](../../firmware/waveshare/main/panel.c)). Whether a TE signal is wired to a GPIO is **unknown**: no TE GPIO appears in the repository. |
| Ambient light | No sensor on the board (matrix: **UNSUPPORTED**). |
| Touch | FT3168, I²C `0x38` on GPIO47/48, driven by the vendor helper (`Touch_Init`, [`panel.c:451`](../../firmware/waveshare/main/panel.c)) and read as an LVGL pointer device ([`panel.c:234-248`](../../firmware/waveshare/main/panel.c)). Factory swipe and dashboard swipes **board-verified**, conditional (matrix). Gloves, wet glass, latency and taps not measured (matrix). |

### 1.4 Radios

**BLE.** NimBLE host. `live` sets `MAX_CONNECTIONS` to 2, `MAX_BONDS` to 4, controller activities to 4, LE Secure Connections only, persistent bonds in NVS, ATT MTU 247 ([`sdkconfig.ble.defaults`](../../firmware/waveshare/sdkconfig.ble.defaults), [`sdkconfig.vgate-cts.defaults`](../../firmware/waveshare/sdkconfig.vgate-cts.defaults), [`sdkconfig.ble-cts-persist.defaults`](../../firmware/waveshare/sdkconfig.ble-cts-persist.defaults)). Roles in `live` (from the CMake source lists, [`main/CMakeLists.txt:222-256`](../../firmware/waveshare/main/CMakeLists.txt)):

| Link | Board role | Used for | Evidence |
|---|---|---|---|
| Vgate adapter | GAP central, GATT client | Read-only OBD polling (`vgate_bench.c`, `obd_bench.cpp`) | Conditional: bench with the real adapter, no ECU, and on-bike discovery (matrix; [Vgate record](../verification-vgate-bench.md)). |
| Phone | GAP peripheral; GATT client for CTS reads; GATT server for the Tripper-pod service | Phone time (`cts_bench.c`, `cts_clock.cpp`), navigation frames (`pod_listen.c`, `pod_nav.cpp`) | Conditional: iPhone CTS and pairing, matrix; pod stand-in accepted by the official app, [pod record](../verification-tripper-pod.md). |

Concurrent central and peripheral: **conditional** with stand-ins, with 7 of 11 pre-registered criteria failing (buffer exhaustion, drops under floods). The ordinary firmware keeps `MAX_CONNECTIONS=1`; `live` raises it to 2 ([`sdkconfig.vgate-cts.defaults`](../../firmware/waveshare/sdkconfig.vgate-cts.defaults)), so the two-link memory and stability findings apply to `live` ([concurrent BLE record](../verification-ble-concurrent.md)).

**Wi-Fi.** 2.4 GHz 802.11 b/g/n, WPA2-Personal only tested (matrix). `live` never starts it: Wi-Fi sources are compiled only into the Wi-Fi and coexistence benches ([`main/CMakeLists.txt`](../../firmware/waveshare/main/CMakeLists.txt)), and the variant table says so. Wi-Fi init costs 56,648 B of internal heap (**board-verified**, [PROJECT_STATE](../PROJECT_STATE.md), physical session 1). Coexistence with BLE: stages 1–3 passed or passed by owner decision; stage 4 failed on a stuck adapter connect and on adapter liveness ([coexistence record](../verification-coex-physical.md)). 5 GHz is **UNSUPPORTED** (matrix).

**Classic Bluetooth.** **UNSUPPORTED** (matrix).

### 1.5 QMI8658 IMU

Board: 6-axis IMU, I²C `0x6a`, interrupt on GPIO8 ([`hardware/README.md`](../../hardware/README.md#onboard-peripherals-and-exposed-connectors)). Documented by the vendor. Board: WHO_AM_I `0x05` read and axes responding to motion, **conditional** in the factory app only (matrix). `live`: no driver, no register access and no interrupt use in `firmware/waveshare/main` (**Config**: a source search for the IMU name and the address found none). The matrix records the scale, bias and vibration response as unmeasured. The repository's [PROJECT_STATE](../PROJECT_STATE.md) lists IMU logging as wanted for testing, later.

### 1.6 PCF85063A RTC

Board: PCF85063ATL at `0x51` on the shared bus, 32.768 kHz crystal, interrupt GPIO15, `3V3` feed through a Schottky diode, backup header J2 (SH1.0, 1.5–3.3 V, charging path) ([hardware README, real-time clock](../../hardware/README.md#real-time-clock)). Communication, trusted set, software-restart retention and invalid-state decoding are **board-verified** (matrix). Accuracy is **conditional**: about −48 to −54 ppm in one 3,960 s run at unrecorded temperature.

`live` uses the RTC for the rider clock and for trusted-time setting from the phone (`rtc.cpp`, `cts_clock.cpp`). The interrupt pin (GPIO15) is not used (**Config**). Without a backup source, a USB interruption of 2.06 s or less stopped the oscillator and the panel showed `--:--` (matrix, **FAILED** retention as delivered). Backup options and the charge-path analysis are in [hardware/README.md](../../hardware/README.md#rtc-backup-options-research-2026-11-30-nothing-selected). No cell is fitted or approved (#27).

### 1.7 microSD

The slot uses SPI mode on SPI3 with GPIO38–41 (CS, MOSI, MISO, SCLK), following the vendor example ([`sd_card.c:3-4`, `:30-34`](../../firmware/waveshare/main/sd_card.c)). `live` writes one file per boot to `/sdcard/LOGS/LOGnnnnn.TXT` through a 128 KiB PSRAM ring, with a 500 ms drain and a 2 s sync ([`sd_log.c:2`, `:32-36`](../../firmware/waveshare/main/sd_log.c)). [PROJECT_STATE](../PROJECT_STATE.md) records that the logger ran on the bench, with its heap effect (minimum about 68 KB, about 61 KB during a download, not yet measured with both links up). The matrix row for the microSD is still **UNTESTED**, and the factory SDMMC-versus-SPI question is open. The sealed-housing problem is recorded: a fitted card overhangs the housing, so no card can stay in the closed unit ([PROJECT_STATE](../PROJECT_STATE.md#header-power-and-housing-fit-owner-bench-check-2026-12-03), [hardware README](../../hardware/README.md#enclosure), #56).

### 1.8 USB

USB Serial/JTAG on GPIO19/20 is the console and flashing path, **board-verified** (matrix), and `live` selects it ([`sdkconfig.defaults:28`](../../firmware/waveshare/sdkconfig.defaults)). USB OTG device or host is **UNTESTED** and shares the same pins. The USB-C input is also the VBUS net of header J1 pin 4, so USB-C must not be connected while the harness is powered ([hardware README](../../hardware/README.md#ignition-powered-design)).

### 1.9 Headers, free GPIO, ADC, battery connector and charger

Pin inventory from the vendor guide and the header photographs ([hardware README, pin headers](../../hardware/README.md#pin-headers)). The labels are not continuity-checked (repository note).

| Pins | Function | `live` use | Note |
|---|---|---|---|
| GPIO 9–14, 21 | QSPI AMOLED and reset | Used | [`panel.c:76-82`](../../firmware/waveshare/main/panel.c) |
| GPIO 47, 48 | Shared I²C (touch, IMU, RTC) | Used (touch, RTC) | IMU unused. Also the I²C header |
| GPIO 38–41 | microSD (SPI) | Used (dev log) | Free only if no card is fitted ([hardware README](../../hardware/README.md#pin-headers)) |
| GPIO 43, 44 | UART header (TXD, RXD) | Unused | Console is USB; UART untested (matrix) |
| GPIO 19, 20 | USB D−, D+ | Used (console) | Shared with USB-C |
| GPIO 4 | BAT_ADC | Unused | Battery sense node; no ADC read in the sources (**Config**); ADC accuracy **UNTESTED** |
| GPIO 8 | IMU interrupt | Unused | |
| GPIO 15 | RTC interrupt | Unused | |
| GPIO 42 | AMOLED_EN (per the guide) | Not driven | Guide lists it; project firmware does not drive it (hardware README) |
| GPIO 1, 2, 5, 6, 7, 16, 17, 18 | General purpose, free with the card in use | Unused | The repository's list of GPIO with no onboard function |
| GPIO 0 | BOOT key (strapping) | Not used | |
| GPIO 3, 45, 46 | Strapping pins | Not used | Avoid for new loads |
| 3V3, VBUS, GND, BAT | Power rails | VBUS and GND used via harness (not USB) | Current limits not documented in the repository (hardware README) |

**ADC.** The battery ADC is the only documented ADC node. Its accuracy and usable range are **UNTESTED**; the factory app read 4.16 V on USB (matrix). **Battery and charger.** The board has a Li-ion connector and charger. The project rule is that no cell is fitted, because the charger could draw current through the header ([hardware README](../../hardware/README.md#ignition-powered-design)). The battery connector and charger are **UNSUPPORTED** for the approved architecture (matrix).

**Audio.** None on the board (matrix: **UNSUPPORTED**).

### 1.10 Low-power and sleep

`live` sources contain no call to `esp_sleep`, `esp_pm`, the ULP coprocessor or the RTC-slow-memory API (**Config**: grep of `firmware/waveshare/main` and `firmware/include`). The chip's low-power core is noted in the matrix as present (ROM query). The current draw and rail measurements are **UNTESTED**: the matrix lists no Waveshare current or idle measurement (matrix, "Current and power consumption"). The motorcycle design is ignition-switched, and the board's power goes away at key-off ([hardware README](../../hardware/README.md#ignition-powered-design)). So a sleep state would matter only while power stays on, which the design does not provide for. The benefit of any sleep mode is **unknown**.

### 1.11 Hardware accelerators relevant to the display

| Accelerator | Status for ESP32-S3 | Basis |
|---|---|---|
| DMA (GDMA) for SPI | Used: the QSPI panel and the SPI bus use DMA ([`panel.c:414`](../../firmware/waveshare/main/panel.c)). | Config; board-verified through the display path (matrix). |
| PPA (pixel-processing accelerator) | **Not established for ESP32-S3.** The ESP-IDF PPA documentation and the LVGL integration guide found in this audit describe it on ESP32-P4. The ESP32-S3 technical reference was not read in this audit. Treat as absent until the S3 reference is checked. | Search only (Espressif and LVGL docs). **Unknown** for S3. |
| 2D-DMA (DMA2D) | **Not established for ESP32-S3.** Documented for the ESP32-P4 alongside PPA. Same caveat as PPA. | Search only. **Unknown** for S3. |
| LCD_CAM peripheral | **Unknown.** The panel uses QSPI on the SPI peripheral, so this path is not in use. No evaluation in the repository. | — |
| Crypto (AES, SHA) and TWAI (CAN) peripherals | Documented by Espressif for the S3; not used by `live`. TWAI would need an external CAN transceiver, which the board does not carry (hardware README lists none). Not evaluated in the repository. | Espressif datasheet, not read in this audit; **unknown** here. |

## 2. Unused or under-used capabilities, ranked

Ranking: usefulness to a motorcycle dashboard first, then cost (memory, power, effort, hardware). Every item is an **idea**, not a decision. Items marked "measure first" are not feasible to judge from the repository.

| Rank | Idea | Why it could help | Memory | Power | Effort | Hardware change | Blockers and evidence |
|---|---|---|---|---|---|---|---|
| 1 | **Brightness by time of day** (DCS `0x51`) | Night riding and readability. The theme already switches by the rider clock (day 07:00–17:00, [PROJECT_STATE](../PROJECT_STATE.md), 2026-12-02 entry), so the brightness schedule can reuse that rule. | ~0 | Likely lower draw at lower brightness; **unmeasured** | Low: one command path and a schedule | None | Brightness is **UNTESTED**; the range and curve are unknown; sunlight readability is untested (matrix). No ambient sensor (**UNSUPPORTED**), so this is time-based only. |
| 2 | **Flash partition for ride logs** in place of the microSD card | The card cannot stay in the sealed housing (#56). The unallocated 12.94 MiB could hold logs. Logs would survive the sealed unit. | Reuses the 128 KiB PSRAM ring | Flash writes cost power and cause stalls (**unmeasured** for `live`) | Medium: partition table, a wear-levelled file system, a port of `sd_log.c` | None | Flash writes and DMA: the draw-buffer study found `psram_dma_direct` underflows during NVS writes, so flash writes must be measured with the display running ([draw-buffer record](../verification-draw-buffers.md)). Wear limits and log volume per ride are **unknown** in the repository. |
| 3 | **OTA slots in the free flash** (partition table change) | Field updates without a laptop. Rollback. The free 12.9 MiB could hold two application slots if `live` fits 3 MiB each. | ~0 at run time | ~0 | Medium–high: partition table, `ota_data`, an update path, and the owner-controlled release process ([releases](../releases.md)) | None for flash | No update transport exists in `live`. Wi-Fi costs 56,648 B of internal heap and is not compatible with the current two-link floor without measurement. A BLE update path is undesigned. `live`'s application size is unrecorded. |
| 4 | **IMU logging (QMI8658)**, later lean and braking estimates | Records lean, braking and vibration beside the Vgate and phone data. Owner-listed for testing later ([PROJECT_STATE](../PROJECT_STATE.md)). Lean display is a later step. | Small ring; the existing PSRAM ring can hold it | Small | Medium: a driver, calibration, mounting orientation and a log format change | None on the board; mounting in the housing is open | Scale, bias and vibration response are **UNMEASURED** (matrix). Lean and braking estimates need calibration and a mounting reference the repository does not have. Measure first. |
| 5 | **RTC backup cell** (J2, #27) | Keeps the rider clock across key-off. Log timestamps and the brightness and theme schedule depend on it. The phone's CTS corrects it after a reconnect, which limits the cost of losing it. | ~0 | Charge-path draw (inferred, of the order of µA, [hardware README](../../hardware/README.md#rtc-backup-options-research-2026-11-30-nothing-selected)) | Low to medium: measure J2 voltage, then test retention | A cell and a holder on J2, after measurement | Charge path near the cell's upper limit; no cell approved (#27). Retention is **FAILED** as delivered (matrix). |
| 6 | **Core affinity** (pin LVGL to one core, the BLE host to the other) | Could keep the BLE host clear of redraw bursts. Redraws reach about 80 ms at representative load (matrix). | 0 | 0 | Low, but **measure first**: per-core attribution is not reproducible while the LVGL task is unpinned (matrix) | None | The NimBLE task placement is unknown in the repository. Pin changes need the concurrent-BLE criteria rerun. |
| 7 | **Wi-Fi for log download or OTA, in a maintenance mode only** | Would replace the USB pull of logs and allow updates without a cable. | 56,648 B internal (**measured**) against a reported floor of 42–49 KB | Radio time | High | None | Not feasible with BLE linked and the current floor. Coexistence stage 4 failed (matrix). Would need BLE stopped during the session. |
| 8 | **Header GPIO for external inputs or sensors** (GPIO 1, 2, 5, 6, 7, 16, 17, 18; and 38–41 if the card leaves) | Room for a rider input or another sensor without touching the bus. | Depends on the device | Depends on the device | Medium | Wiring, protection and a mounting plan | No device is chosen. Each pin needs a continuity and electrical check (hardware README: not continuity-checked). |
| 9 | **Supply-voltage ADC** (on a divider from the harness, not the battery pad) | Diagnoses brown-out and charging voltage. The brown-out threshold is **UNTESTED** (matrix). | Small | Divider draw | Low to medium | A divider with input protection | The battery ADC GPIO4 is a battery node, not the vehicle supply. Protection design is an owner decision (#5). |
| 10 | **Tearing-effect sync** (if TE is wired) | Could remove tearing on the panel (draw-buffer check DB5 is visual). | Low | Low | Medium | Unknown: no TE GPIO in the repository | Whether the panel's TE pin is connected is **unknown**. |
| 11 | **Sleep and power management** | Little value while the board loses power at key-off. | 0 | Unknown | High | None | No measurements exist (matrix). |

Already in flight elsewhere, so not ranked here: LVGL objects in PSRAM (PR #114, per the bench notes).

**Top five for owner review:** brightness by time of day (1), a flash log partition (2), an OTA slot plan (3), IMU logging (4), and the RTC backup cell (5). Core affinity (6) is cheap, but it needs a measurement first, so it follows them.

## 3. Unknowns that would change the ranking

- The effective `live` sdkconfig and application size (generate the build manifest; not done here, per the research rule).
- Brightness range and curve, and the sunlight readability of the 466 px panel (matrix V08).
- Flash write stalls and wear with the display and BLE links running.
- Per-core load for `live`, and NimBLE task placement.
- Whether the panel's TE line is wired.
- Whether the microSD slot runs in SPI mode on this unit (matrix: wiring unconfirmed).
- The S3 technical reference's peripheral list: PPA, 2D-DMA, LCD_CAM and TWAI were not checked against it here.

## 4. Sources

- Repository: [`firmware/build.sh`](../../firmware/build.sh), [`firmware/waveshare/partitions.csv`](../../firmware/waveshare/partitions.csv), [`firmware/waveshare/sdkconfig.defaults`](../../firmware/waveshare/sdkconfig.defaults), `firmware/waveshare/sdkconfig.*.defaults`, [`firmware/waveshare/main/CMakeLists.txt`](../../firmware/waveshare/main/CMakeLists.txt), and the `firmware/waveshare/main/` sources cited above.
- Records: [hardware/README.md](../../hardware/README.md), [phase-2-waveshare.md](phase-2-waveshare.md), [verification.md](../verification.md) (capability matrix), [verification-draw-buffers.md](../verification-draw-buffers.md), [PROJECT_STATE.md](../PROJECT_STATE.md).
- Vendor and Espressif: the Waveshare guide and repository cited in [phase-2-waveshare.md](phase-2-waveshare.md); the ESP-IDF PPA page for ESP32-P4 (searched, not read in full); the ESP32-S3 datasheet and technical reference (cited in the matrix, not read in this audit).

## 5. Validation

No build, flash, serial session or board access was used. Checks run in this audit: `git` checkout and status at `77bd886`, reads of the files above, and text searches of `firmware/waveshare/main` and `firmware/include` for the sleep, IMU, ADC and GPIO uses described. Those searches are the basis of the **Config** labels.
