# Virtual ESP32-S3 verification (#33)

Recorded 2026-11-30 (Pacific time) from main at e956fb6. This record covers virtual execution only. Nothing here is physical qualification. No emulator run touched the board, a serial port, a USB device, a Bluetooth adapter or a Wi-Fi interface.

The physical concurrent-BLE qualification (#32) was in progress during this work. Every emulator ran in a Docker container with `--network=none`, 1–4 CPUs and no host devices. Raw logs are in [evidence/2026-11-30-virtual](../../evidence/2026-11-30-virtual).

## Summary

- **Espressif esp-emulator (esp-emu) 1.3.0 runs the unmodified production dashboard image.** That covers real ROM, bootloader, 8 MiB octal PSRAM, the SH8601 driver over the QSPI SPI path, LVGL and the mock timeline.
  - Its endurance image passed the existing `tools/verify_endurance.py`: 1,386 consecutive full-panel views over 1,385.025 s of device time.
  - In probe images it completed Wi-Fi station and soft-AP association, DHCP and a TCP echo.
  - Its SPI, I²C and GDMA models completed every probe transaction.
  - BLE interception was not reliable (see BLE below).
  - It is the recommended virtual target.
- **Espressif QEMU stops at the first panel command.** The version is `esp_develop_9.2.2_20260417`, bundled in `espressif/idf:v5.5.6`. It runs the same image and blocks there.
  - It has no GP-SPI2, I²C, Wi-Fi or BLE model.
  - Its GDMA moved data between internal buffers without raising the completion interrupt.
  - With a small emulator-only flush stub (`MFD_VIRTUAL_PANEL`), the dashboard logic and the endurance verifier ran under QEMU too.
- **Wokwi was not run.** CI needs a cloud account and token, it uploads firmware to Wokwi's servers, and its documentation lists no BLE and no QSPI AMOLED model.
- **Memory fidelity is high.** Both emulators run the target binary, so the ESP-IDF heap allocator, the linked image layout and the driver code are the board's. The esp-emu endurance run reproduced the physical largest internal block (31,744 B) and came within 260 B (0.5 %) of the physical lifetime low-water mark.
- **Timing is not faithful.** esp-emu refresh medians were 24–34 % faster than the physical medians. I²C, radio and DMA timing are not modelled realistically.
- **One finding feeds #34.** Under esp-emu, while ESP-IDF 5.5.6's SPI master queued one 32,000 B transaction whose source was in PSRAM, a 32,000 B internal DMA-capable allocation appeared. That matches the driver's staging path in source. Under QEMU, the same call was refused with `Using PSRAM must when cache is enabled` (`ESP_ERR_INVALID_STATE`).
- **BLE in esp-emu is unreliable.** NimBLE needs esp-emu to associate the running app with its ELF and intercept the controller. That happened in two earlier probe runs, one of which completed a full GATT session with a virtual Bumble central. It did not happen in 5 of 5 runs of the final probe build or in 3 runs of the project's BLE bench image. The passing logs were overwritten during evidence regeneration; see [the BLE notes](../../evidence/2026-11-30-virtual/espemu-ble-interception-notes.txt).

Status words: **PASS** and **FAIL** are the result of a check; **TIMEOUT** means the operation did not complete within the probe's limit; **BLOCKED** means no meaningful result line could be produced because the run hung, asserted or rebooted at an earlier step; **UNTESTED** means not attempted; **UNRELIABLE** means passed and failed under nominally identical conditions.

## Candidate comparison

| | esp-emu 1.3.0 | Espressif QEMU 9.2.2 (20260417) | Wokwi |
|---|---|---|---|
| Source and licence | [espressif/esp-emulator](https://github.com/espressif/esp-emulator), Apache-2.0 | [espressif/qemu](https://github.com/espressif/qemu), GPL-2.0 (upstream `COPYING`; GitHub's API reports NOASSERTION) | Proprietary simulator; [wokwi-cli](https://github.com/wokwi/wokwi-cli) and wokwi-ci-action MIT |
| Maturity (GitHub API, 2026-11-30) | Repository created 2026-05-13; 1.0.0 on 2026-11-13; 1.3.0 on 2026-11-27; releases about weekly | Tags 2025-08-18, 2026-04-19, 2026-11-09 | CLI v0.29.1 listed as latest ([releases](https://github.com/wokwi/wokwi-cli/releases)) |
| Host | Linux x86_64/arm64, macOS arm64; ran in the Linux IDF container under Windows Docker | Linux, macOS, Windows prebuilt; bundled in the pinned image | Cloud simulator; local CLI |
| Offline and isolated | Yes (`--network=none` verified) | Yes | No on the free path; firmware is uploaded per run ([Wokwi CI](https://docs.wokwi.com/wokwi-ci/getting-started)) |
| Cost and account | None | None | Free account and `WOKWI_CLI_TOKEN`; free tier 50 CI minutes per 30 days and 5-minute sessions per the same page (2026-11-30) |
| S3 PSRAM | Octal 8 MiB detected | Octal via `ssi_psram` property; 8 MiB detected; no cache-line model | Documented quad/octal 2–8 MB ([ESP32 guide](https://docs.wokwi.com/guides/esp32)); not run |
| GP-SPI2 / QSPI panel | Panel transactions complete | Not modelled; the dashboard blocks at the first command | No QSPI AMOLED part listed |
| GDMA | M2M and SPI DMA complete, including PSRAM | Internal M2M data moved, no completion interrupt; PSRAM cases moved no data | Listed as supported; not run |
| I²C | Master; register-file devices via `--i2c-dev`; absent address NACKs | No controller on S3 | Master listed; not run |
| Wi-Fi | Built-in WPA2/WPA3 AP, DHCP, NAT; emulator joins a firmware soft AP | `esp_wifi_start` blocks in PHY full calibration | Station to `Wokwi-GUEST` documented; not run |
| BLE | NimBLE host with controller replaced by HCI interception ([BLE guide](https://github.com/espressif/esp-emulator/blob/main/docs/guides/BLE.md)); unreliable here | Controller asserts in `btdm_low_power_mode_init` | Not implemented per the ESP32 guide |
| CI fit | Good: CLI `--timeout`, `--exit-on`, `--inject-on`, Linux runner | Logic-only probes | Token secret; paid tiers for volume |

Other candidates were considered but not run:

- **Renode** has no ESP32-S3 platform with these peripherals; only community work in progress exists.
- **The ESP-IDF Linux host target** is documented as experimental and single-core, and it runs host code rather than the target binary.
- **Unicorn-based Xtensa emulators** have no peripheral models.

## Pinned environment

| Item | Value |
|---|---|
| Container | `espressif/idf:v5.5.6` (local image `bf72fe7a15c2`); ESP-IDF v5.5.6, Python 3.12.3, toolchain esp-14.2.0_20260121 |
| QEMU | `qemu-system-xtensa` `esp_develop_9.2.2_20260417`, from the same image |
| esp-emu | v1.3.0 `esp-emu-1.3.0-x86_64-unknown-linux-gnu.tar.gz`, SHA-256 `b4b7a4b5b02aae918514518d9163852ec54b4b4fcf40ded7e9d51e04801feac2`. Downloaded from the espressif GitHub organisation's release page, checked against the release `SHA256SUMS`, extracted into an empty scratch directory outside the repository, and run only in network-less containers. |
| Bumble | 0.0.236 in an isolated virtual environment (`bumble>=0.0.220,<0.1`, from esp-emu `tools/requirements.txt` at v1.3.0); peer script `tools/bumble_test.py` from esp-emulator v1.3.0 |
| Board sources | Waveshare checkout 39154b69667ae35597c326768c9811de727f7e3f (read-only mount); LVGL 8.3.11 from it; `esp_lcd_sh8601` 2.0.1 per `dependencies.lock`; `partitions.csv` |
| Flash and PSRAM | Merged 16 MiB image; 8 MiB octal PSRAM; dual core at 240 MHz per `sdkconfig.defaults` |

Unavoidable differences, all visible in the logs:

- **QEMU console.** QEMU images use `firmware/virtual/sdkconfig.qemu.defaults`, which moves the console to UART0. esp-emu ran the unmodified USB Serial/JTAG configuration.
- **Chip revision.** QEMU reports chip revision v0.3, from the `idf.py qemu` eFuse image. esp-emu reports v0.0.
- **Emulated parts.** The emulated PSRAM reports its own generation and latency. MSPI timing tuning fails and falls back in both emulators.
- **Panel selector.** The bit-banged panel ID read returned 0xff in esp-emu, as on the board ([physical record](../display/physical-mfd.md)). QEMU returned 0x00.
- **QEMU watchdog.** The QEMU runner disables the timer-group watchdog, as `idf.py qemu` does, so the endurance verifier's watchdog check is weaker under QEMU.

## Proof of concept

| Path | Purpose |
|---|---|
| [firmware/virtual/README.md](../../../firmware/virtual/README.md) | Installation and execution |
| `firmware/virtual/idf.sh` | `idf.py` in the pinned image with bounded CPU and memory and no devices |
| `firmware/virtual/qemu_run.sh` | QEMU runner: no network, merged 16 MiB flash, octal PSRAM, optional serial harness |
| `firmware/virtual/espemu_run.sh` | esp-emu runner: no network; optional serial harness, loopback TCP echo and Bumble peer |
| `firmware/virtual/qemu_probe/` | Targeted probe used under both emulators. It covers boot identity, SMP scheduling, heap and draw-buffer allocation, allocation hooks that record driver-internal allocations, GDMA, GP-SPI2 in the panel's QSPI configuration, I²C, and optional Wi-Fi or BLE. |
| `firmware/virtual/serial_harness.py` | Drives the probe's UART through `pyserial` `socket://` and injects deterministic frame faults using the existing `tools/ble/frames.py` codec |
| `MFD_VIRTUAL_PANEL` (`firmware/waveshare/main/panel.c`) | Emulator-only build option: skips panel commands and touch polling and completes flushes immediately. Touch_Init's single boot write still runs and times out after about 1 s. The app version reads `emulator-only-do-not-flash`. CMake rejects the option with any bench option or without the UART-console overlay. Ordinary builds compile the original paths. |

## Execution evidence

All results below are virtual.

| Capability | esp-emu 1.3.0 | QEMU 9.2.2 | Evidence |
|---|---|---|---|
| Minimal application boot (probe) | PASS | PASS | `espemu-probe-console.txt`, `qemu-probe-uart.txt` |
| Unmodified production dashboard | PASS: panel init, LVGL refresh, mock timeline, RTC NACK shows `--:--` | BLOCKED after `LCD panel create success` (first SH8601 command never returns) | `espemu-dashboard-unmodified-console.txt`, `qemu-dashboard-uart.txt` |
| Endurance verifier on target binary | PASS on the unmodified image: 1,386 views, 1,385.025 s | PASS with `MFD_VIRTUAL_PANEL` and the watchdog disabled: 678 views, 677.069 s | `*-endurance*-verifier.txt`, `*.csv`, consoles |
| FreeRTOS SMP (pinned tasks; 10,000-item cross-core queue in order) | PASS | PASS | probe `rtos.*` |
| Virtual serial (5 pings) | PASS | PASS | `*-probe-harness.txt` |
| Deterministic communication fault injection (duplicate, gap, reorder, bit flip, truncation, echo kind) | PASS; device tracker equals host expectation | PASS | `*-probe-harness.txt` |
| Internal and PSRAM heap, 58/116-row buffers, 1,000-cycle churn | PASS | PASS | probe `alloc.*`, `heap.*` |
| Driver-internal allocations recorded during calls | Bus init 3,216 B; panel IO 1,540 B; 32,000 B during the PSRAM queue | Bus init and panel IO only | probe `spi.*` |
| GDMA M2M internal↔internal | PASS | TIMEOUT: data moved, completion interrupt never arrived | probe `gdma.*` |
| GDMA M2M with PSRAM | PASS | TIMEOUT, no data observed at the destination (see note below) | probe `gdma.*` |
| QSPI queued 32,000 B from internal DMA RAM | PASS | TIMEOUT (queued; never completed) | probe `spi.queue_internal_32000` |
| QSPI queued 32,000 B from PSRAM | PASS; 32,000 B internal DMA allocation during the queue call | FAIL `ESP_ERR_INVALID_STATE`, log `check_trans_valid(1167): Using PSRAM must when cache is enabled` | probe `spi.queue_psram_32000` |
| QSPI polling command (`esp_lcd_panel_io_tx_param`) | PASS (33 µs) | TIMEOUT; run last, after a stuck queued transaction, so it is not independent here. The dashboard log shows the same blocking independently. | probe `spi.panel_tx_param` |
| I²C bus, absent devices | Expected behaviour: NACK in about 12 µs (`FAIL err=ESP_FAIL` lines) | TIMEOUT (no controller) | probe `i2c.*` |
| RTC/touch register access | PASS against `--i2c-dev` register files (static, not a ticking RTC model) | BLOCKED | `espemu-probe-i2cdev-console.txt` |
| BLE host sync, advertising, connection, GATT discovery, read, write | UNRELIABLE: passed in earlier runs (logs not retained); 0 of 5 on the final build | BLOCKED: controller asserts (10 asserts and 11 boots in 25 s) | `espemu-ble-interception-notes.txt`, `espemu-probe-ble-console.txt`, `espemu-ble-repeat/`, `qemu-probe-ble-*.txt` |
| Project BLE peripheral bench image | FAIL in 3 runs (cause not established; two hypotheses in the notes) | not run | `espemu-ble-peripheral-bench-console.txt{,.peer}` |
| BLE central role, concurrent BLE connections | UNTESTED | BLOCKED | — |
| Wi-Fi station: association, DHCP, TCP echo through emulator gateway | PASS | BLOCKED: stops in PHY full calibration | `espemu-probe-wifi-console.txt`, `qemu-probe-wifi-uart.txt` |
| Wi-Fi soft AP joined by emulator station, concurrent with station | PASS | BLOCKED | `espemu-probe-wifi-console.txt` |
| Concurrent BLE and Wi-Fi | UNTESTED | BLOCKED | — |

Notes:

- **GDMA with PSRAM under QEMU.** The probe compares buffers after the 2 s timeout. QEMU models no cache lines (CPU reads go to emulated memory), so the empty destination most likely means the DMA did not read or write PSRAM. That is consistent with the upstream report that GDMA could not reach PSRAM before the 2026-11-09 tag ([espressif/qemu#180](https://github.com/espressif/qemu/issues/180)). The missing completion interrupt and the cache emulation prevent a firmer conclusion.
- **The 32,000 B allocation.** The probe's allocation hook records every allocation on either core while armed, and it recorded exactly one 32,000 B internal DMA-capable allocation during the PSRAM queue call. That matches `setup_dma_priv_buffer` in `spi_master.c`, which allocates and copies a staging buffer when a PSRAM source lacks `SPI_TRANS_DMA_USE_PSRAM`. The copy itself was not observed.
- **QEMU `ESP_ERR_INVALID_STATE`.** The source check is `SPI_CHECK(spi_flash_cache_enabled(), ...)`. That this check passes on the board is an inference: the board has never sent from PSRAM.
- **Second 116-row buffer.** Linking Wi-Fi into the probe made the second 116-row internal DMA allocation fail. The same happened under both emulators, which shows the static layout effect before flashing. The physical Wi-Fi diagnostic recorded the same failure ([Wi-Fi record](../radio/wifi.md)). The BLE probe variant allocated both 116-row buffers, unlike the physical BLE bench image ([BLE record](../radio/ble.md)), so the probe does not reproduce the BLE case.
- **QEMU BLE assert.** `0x4201cae7` decodes to `btdm_low_power_mode_init` at `components/bt/controller/esp32c3/bt.c:1759` (`qemu-probe-ble-assert-addr2line.txt`).

### Endurance comparison with the physical record

The physical figures are from the [physical MFD record](../display/physical-mfd.md) (PR #21 image). The virtual images are built from current main, which adds the RTC clock, so the images differ. The 65,944 B lower PSRAM figure in esp-emu reflects that.

| Measure | Physical (PR #21) | esp-emu, unmodified endurance | QEMU, `MFD_VIRTUAL_PANEL` |
|---|---|---|---|
| Free internal heap, sampled | 73,939–88,635 B | 73,619–88,251 B | 90,851–105,475 B |
| Lifetime internal low-water | 48,384 B | 48,124 B | 48,668 B |
| Largest internal block | 31,744 B | 31,744 B | 31,744 B |
| Free PSRAM | 7,377,532 B | 7,311,588 B | 7,386,964 B |
| Median refresh, Cool / Warm / Instrument | 50 / 50 / 76 ms | 38 / 38 / 50 ms | 4 / 4 / 12 ms |

The QEMU image skips the SPI bus, panel IO and touch allocations, so its free heap is higher. esp-emu medians are 24 % (Cool, Warm) and 34 % (Instrument) faster than physical, and QEMU skips the transfer entirely. Do not use either for display latency, throughput or CPU-load claims.

## Peripheral inventory

| Peripheral | esp-emu 1.3.0 | QEMU 9.2.2 |
|---|---|---|
| UART0 console, USB Serial/JTAG console | Both worked | UART0 worked; USB Serial/JTAG not exercised |
| GPIO input (panel ID bit-bang) | Same value as board (0xff) | Reads 0 |
| SPI flash, octal PSRAM, MMU/cache | Worked | Worked; no cache-line model; cache-enabled check false |
| GP-SPI2 (QSPI panel) | Worked | Absent |
| GDMA | Worked, including PSRAM | No completion interrupt; no PSRAM data observed |
| I²C master (touch, RTC) | Worked; devices are static register files | Absent |
| Timers, systimer, watchdogs | Worked (task watchdog fired in the bench run) | Worked; timer-group watchdog disabled by runner |
| Wi-Fi | Worked against built-in AP | Blocks in PHY calibration |
| BLE controller | Replaced by HCI interception; unreliable | Asserts |
| SD card, LEDC, RMT | Documented by esp-emu; not exercised | Not exercised |

## Verification fidelity

| Category | esp-emu | QEMU | Meaning for this project |
|---|---|---|---|
| Target binary execution | Yes | Yes | Real ROM, bootloader, application, IDF and LVGL code |
| Functional peripheral emulation | SPI, GDMA, I²C, Wi-Fi functional; BLE controller substituted when interception works | UART, PSRAM, timers only | Driver control flow and error paths can be exercised |
| Timing | The emulator's own cycle counter and `esp_timer` agree on 239 cycles/µs, which shows internal consistency, not fidelity | 39 cycles/µs | No latency, jitter, throughput or CPU-load conclusions |
| Memory allocation | Same allocator and linked layout as the board | Same | Allocation success or failure, fragmentation and driver-internal allocations are meaningful; absolute values shift with skipped peripherals |
| DMA-capable PSRAM allocation and SPI/QSPI transfer path | Allocator and driver decisions run as on the board; transfers complete functionally; bus timing, cache-maintenance effects and PSRAM bandwidth not validated | Allocator only; transfer path blocked | Phase 2 can test driver decisions in esp-emu, not throughput or visual integrity |
| Communication | Simulated: built-in AP, NAT, Bumble link layer | None | No RF, range, coexistence or interference evidence |
| Physical-only | Display optics and corruption, touch, RF, power, thermal, PSRAM bus timing, BLE controller memory and timing | — | Remains with the board after #32 |

**DMA-capable PSRAM and the SPI/QSPI path.** QEMU does not implement it. esp-emu implements it functionally:

- the allocator returned octal-PSRAM buffers that `esp_ptr_dma_ext_capable()` accepts;
- the SPI master took its staging path for a PSRAM source without `SPI_TRANS_DMA_USE_PSRAM`;
- the transfer completed.

Whether the board's GDMA reads PSRAM at the required rate without underflow or visual corruption cannot be shown virtually.

## Python harness reuse

| Tool | Reuse | Notes |
|---|---|---|
| `tools/verify_endurance.py` | Unchanged, both emulators | Works on emulator console logs |
| `tools/ble/frames.py` | Unchanged as a library | Drives the frame fault injection in `serial_harness.py` |
| `tools/capture_boot.py` | Not directly | It uses `esptool` hard reset and `serial.Serial(port=...)`, so it would need `serial_for_url` and no reset. The runners capture the console instead. |
| `tools/ble/central.py`, `peripheral.py`, `windows_peer.py` | No | They use the Windows BLE stack through Bleak; a virtual peer must be written for Bumble |
| `tools/wifi/*` | Partially | Endpoint and protocol modules could serve the emulator gateway on loopback; the Windows hotspot and firewall scripts do not apply |
| `tools/rtc/bench.py`, `tools/cts/bench.py` | Not attempted | The RTC needs a ticking PCF85063A model; CTS needs a Bumble GATT server peer |

## Recommended test architecture

1. **Host tests stay first** (C++ suites, Python tests, browser simulator) for portable logic.
2. **esp-emu target smoke and regression for firmware PRs:**
   - boot the unmodified image;
   - run a short endurance window through `verify_endurance.py` (it currently requires 10 minutes);
   - run the probe for allocations, including driver-internal ones;
   - run serial fault injection.

   This is most valuable before memory and radio changes, because allocation failures caused by the linked layout show up before flashing.
3. **esp-emu Wi-Fi functional checks** against the built-in AP. Add BLE checks only after the ELF-association problem is understood or fixed upstream.
4. **QEMU** only for logic-only probes. It needs no download but lacks the display, I²C and radio paths.
5. **The physical bench** keeps sole authority for timing, display output, touch, RF, coexistence, power and endurance acceptance.

## Proposed CI integration

Justified, as a later and separately reviewed change. Proposed shape:

- one GitHub Actions job on `ubuntu-latest` in the `espressif/idf:v5.5.6` container;
- it downloads esp-emu v1.3.0 and checks the SHA-256 above;
- it builds the probe and the ordinary endurance image;
- it runs the probe for about 40 s and greps the result lines;
- it runs about 120 s of endurance with a CI-only shorter duration option for the verifier.

Estimated cost is two builds of 3–4 minutes each plus about 5 minutes of emulation. No secrets and no paid service are needed. Wokwi is not proposed.

Before enabling it:

- pin and update esp-emu deliberately, given its weekly releases;
- keep BLE out of CI until ELF association is reliable;
- decide whether the probe joins the required checks.

## Failed experiments and unresolved questions

- **QEMU radio probe.** The first probe ran BLE then Wi-Fi in one image, and the BLE assert loop hid Wi-Fi. The probe now builds one radio per image.
- **QEMU serial socket.** QEMU closed the serial socket when input arrived during boot, during the I²C step. The harness now waits for the ready line under QEMU. Root cause not established.
- **esp-emu UART bridge.** esp-emu drops UART output sent before a client connects. The harness pings for readiness instead.
- **esp-emu Wi-Fi without NVS.** Without `nvs_flash_init()`, esp-emu Wi-Fi stopped at PHY init; with it, Wi-Fi worked.
- **esp-emu soft AP.** The emulator station failed the WPA2 4-way handshake with the firmware AP (reason 15) until `--wifi-fw-ap-password` matched.
- **esp-emu ELF association.** Required for BLE interception, panic intercepts and symbolised backtraces. It occurred in the unmodified dashboard run and in two earlier probe runs, but not in later runs, even though app-descriptor and file SHA-256 matched. The conditions were not established, and the passing BLE logs were overwritten during regeneration (a process error, recorded in the notes). Candidate upstream issue.
- **Project BLE bench image.** Two hypotheses remain: no interception, or a controller or PHY stall without NVS. Neither was confirmed.
- **Newer QEMU tag.** Not tested. Upstream reports that `esp_develop_9.2.2_20261109` lets GDMA reach PSRAM and fixes SMP interrupt routing. It would still lack GP-SPI2, I²C and radios.
- **Wokwi.** Not run, by design.

## Isolation record

- **Locations.** All work used this worktree and branch. Build directories are named `build-*` and are gitignored in `firmware/waveshare` and `firmware/virtual`. A session scratch directory outside the repository held the esp-emu release and the Bumble environment.
- **Network.** Every emulator container had networking disabled. Docker's default host networking was used only for these fetches:
  - the first board build's pinned `esp_lcd_sh8601` component;
  - the esp-emu release and its checksums;
  - the Bumble packages;
  - the esp-emulator documentation and `bumble_test.py`.
- **Resources.** Containers were limited to 1–4 CPUs. The longest run used 2 CPUs for about 23 minutes.
- **Other sessions and the host.** No other session's files, branches or processes were modified. One container that this session started was stopped with `docker kill` once enough endurance data was captured. Docker, WSL and the host were not restarted.
