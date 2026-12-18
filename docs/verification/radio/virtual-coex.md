# Virtual qualification of concurrent BLE and Wi-Fi

Recorded 2026-11-30 (Pacific time; runs on 2026-12-01 UTC). The study started from main at c0273b9, after PR #36 (virtual targets) and PR #40 (draw-buffer study). **Everything here is virtual.** No run touched the board, a serial port, a USB device, a Bluetooth or Wi-Fi adapter or the iPhone. The physical display-buffer qualification ran in another session during this work. Raw evidence is in [evidence/2026-11-30-coex-virtual](../../evidence/2026-11-30-coex-virtual).

Status words follow the [virtual record](../build/virtual.md): **PASS**, **FAIL**, **BLOCKED**, **UNTESTED**, **UNRELIABLE**. A PASS here means the firmware's logic and allocations behaved under emulation. It never means RF coexistence, timing, throughput, latency or CPU load on the board.

## Summary

- **Combined image.** One NimBLE host was central toward a virtual adapter and peripheral toward a virtual phone while a Wi-Fi station ran. In emulation, all three initialised and exchanged verified payloads with the dashboard rendering.
  - This held for all seven combinations (Wi-Fi, central, peripheral, both BLE roles, Wi-Fi with each role, all three) in each of the three draw-buffer configurations A, F and C.
  - No heap allocation failed in any recorded run.
- **Phase 2 cause found.** esp-emu 1.3.0 does not associate these images with their ELF while `CONFIG_SPIRAM_FETCH_INSTRUCTIONS` is on, and always does with it off. Without association there is no BLE interception.

  | Image | Option on | Option off |
  |---|---|---|
  | BLE probe | 0 of 8 | 5 of 5 |
  | Combined images | 0 of 6 | 48 of 48 |

  - The runs rule out ELF symbol resolution, the Windows bind mount, the batch size and the CPU count as causes. An emulator-only overlay turns the option off.
- **Virtual BLE memory excludes the controller.** Interception replaces the BLE controller, so the controller's internal and DMA-capable allocations never happen.
  - The virtual NimBLE cost is 6,532 B; the physical cost, controller included, was 37,044 B.
  - So every virtual BLE heap figure is about 30 kB optimistic (inference).
  - Without the overlay the real controller task starves CPU 0, so this cannot be measured virtually.
- **Draw buffers matter most for headroom.** With all three radios, the internal low-water was:

  | Configuration | Virtual low-water |
  |---|---|
  | A: 58-row internal × 2 | 39,828 B |
  | F: 58-row internal × 1 | 68,408 B |
  | C: 58-row PSRAM × 2, direct DMA | 123,708 B |

  - The largest internal block with Wi-Fi was 31,744 B in A, 36,864 B in F and 90,112 B in C.
  - On the board these would be lower by up to the controller's memory, about 30 kB. That is a rough inference, not a subtraction (see [Readings](#memory-comparison-across-draw-buffer-configurations)). A has the least margin.
- **Faults.** These passed, and no corrupt or late payload was ever accepted:
  - Wi-Fi disconnect and reconnect;
  - each BLE peer disappearing and returning;
  - delayed and malformed responses;
  - both connection orders;
  - restart and recovery;
  - a wrong Wi-Fi password, a missing hotspot service and a missing adapter, each without disturbing the other links.
- **#32 shared-buffer starvation reproduced.** A sustained notification flood on the phone link exhausted NimBLE's shared mbuf pool, and metric requests on the adapter link failed with `BLE_HS_ENOMEM`.
  - This happened in 2 of 3 floods with Bumble's immediate controller credit, and in every flood with a synthetic per-connection-event credit model.
  - Turning Wi-Fi off changed nothing, because esp-emu has no RF arbiter.
- **Bounded bursts: UNRELIABLE.** A 200-frame adapter burst during the full scenario aborted the firmware with a FreeRTOS SMP scheduler assert in 5 of 6 runs. Isolated bursts did not, and a larger host stack did not prevent it. Cause not established; an emulator artefact is suspected.
- **Image size.** 1,867,424 B (59.4 % of the 3 MiB app partition), 747,552 B more than the ordinary image.
- **Not measured.** RF coexistence, airtime, latency, throughput, CPU load, the iPhone and its hotspot. The [physical plan](../../research/ble-wifi-physical-plan.md), not executed, covers them.
- **Independent review.** It found defects in the first firmware and harness commit; they were fixed in bb5f0e3 before the recorded runs.
  - The runs made with that first commit are kept in `superseded-A-f989646/` and not used.
  - The A runs then exposed one more counting defect (stale replies), fixed in b4b1acd. The affected case was rerun (`A-r2-f3`).
  - `images.txt` maps every run to its image and commit.
  - Three low-severity residuals from the second review remain in the source, so the recorded images match it (see [Known residual issues](#known-residual-issues)).

## Combined-radio diagnostic image (Phase 1)

`-DMFD_COEX_BENCH=ON` (`firmware/waveshare/main/coex_bench.c`, [build notes](../../../firmware/waveshare/README.md#combined-radio-diagnostic-build)) adds a diagnostic to the endurance dashboard. The ordinary image, its defaults and the other bench images are unchanged. CMake refuses the option without endurance mode or the 58-row draw buffers, together with another bench option, or with persistent bonds.

| Interface | Board role | Traffic (synthetic, `ble_frames.h`) | Checks |
|---|---|---|---|
| Adapter link | GAP central, GATT client. Connects to the name `VOBD-SIM`, exchanges MTU, discovers the service and subscribes to two notifying characteristics | Peer notifies 20-byte `B` frames at 5 Hz. The board writes one metric request and waits for the chunked reply (one outstanding, 3 s timeout, new request after the reply) | Sequence tracker (missing, duplicate, reordered, corrupt); each reply compared byte for byte with the expected text; stale and malformed replies counted |
| Phone link | GAP peripheral `MFD-COEX`, GATT server (write and notify) | Peer writes 20-byte `N` frames at 5 Hz. The board notifies `S` frames at 2 Hz once subscribed | Writes accepted only from the connected phone handle (ADR-015 per-connection check); sequence tracker; notification `BLE_HS_ENOMEM` and mbuf failures counted |
| Wi-Fi | Station, WPA2-PSK, power save `WIFI_PS_MIN_MODEM` (logged) | One 48-byte `W` frame per second over a persistent TCP connection to port 7777 at the gateway; a bounded 32-frame burst on request | Echo compared byte for byte; timeout (3 s), close and corruption each resynchronise the stream |

None of these are ELM327 commands, OBD-II PIDs or ECU values. Nothing is written to an ECU.

Runtime settings come from NVS namespace `coex`, so one image covers every combination:

| Key | Meaning |
|---|---|
| `mode` | radio bits: 1 Wi-Fi, 2 central, 4 peripheral (default 7) |
| `wifi_first` | initialise Wi-Fi before NimBLE |
| `d_wifi`, `d_obd`, `d_ph` | start delay of each interface, s (connection order) |
| `f_wcyc` | station-initiated disconnect every N s, held 5 s, then reconnect |
| `f_rst` | `esp_restart()` at N s on the first boot of a configuration |
| `f_exh` | sustained flood on the phone link at N, 2N and 3N s: at most 3,000 notifications in 3 s, 1 ms pause after each refusal |
| `f_wburst` | 32-frame Wi-Fi burst at N s |
| `ssid`, `pass` | station credentials (default: the emulator's test access point) |

The image logs `COEX` lines:

- configuration;
- initialisation results;
- internal, DMA-capable and PSRAM heap (free, lifetime minimum and largest block) at each phase and every 5 s;
- every link transition and fault;
- a status line every 5 s;
- task stack high-water marks every 60 s.

A failed-allocation callback counts every heap allocation failure with its size and capabilities. The endurance dashboard keeps its own per-second `bench: tick` heap line and per-refresh timing.

`firmware/waveshare/sdkconfig.coex.defaults` layers on `sdkconfig.defaults;sdkconfig.ble.defaults`:

- **BLE.** Two NimBLE connections, central and peripheral roles, GATT client and server, four controller activities, RAM-only bonds.
- **Advertising.** Legacy advertising with one identity. The #32 image's second advertising address was a workaround for one Windows PC playing both peers.
- **Wi-Fi.** Station only (`CONFIG_ESP_WIFI_SOFTAP_SUPPORT=n`), with the Wi-Fi bench's buffer settings.
- **Coexistence.** Software coexistence enabled.

[ESP-IDF 5.5.6 coexistence research](../../research/ble-wifi-coexistence.md) explains each choice from source. Its main points:

- software coexistence was already on in the BLE-only images;
- Espressif lists station plus BLE scanning, advertising or connected as stable on the S3, and SoftAP plus BLE as unstable;
- with both connected, each radio gets half of a period longer than 100 ms;
- the NimBLE msys pools and controller ACL credit are shared by both links.

### Draw-buffer configurations

The three configurations from PR #40 that fit the 58-row radio images were built as six images: each with the emulator BLE overlay below, and each in the production layout.

| Name | Options added | Draw buffers |
|---|---|---|
| A | — | 58-row internal × 2 (reviewed radio baseline) |
| F | `-DMFD_SINGLE_DRAW_BUFFER=ON` | 58-row internal × 1 |
| C | `-DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct` | 58-row PSRAM × 2, `psram_dma_direct` |

Since PR #42, 58-row images default to one draw buffer. To rebuild A or C, also add `-DMFD_DOUBLE_DRAW_BUFFER=ON`; F needs no option.

### Image size

[sizes/summary.md](../../evidence/2026-11-30-coex-virtual/sizes/summary.md) has the raw `esp_idf_size` output.

| Image | `.bin` bytes | Share of the 3 MiB app partition | Static D/IRAM |
|---|---|---|---|
| Ordinary dashboard | 1,119,872 | 35.6 % | 111,263 B |
| Wi-Fi bench (PR #22) | 1,671,520 | 53.1 % | 130,523 B |
| Dual-role BLE bench (#32) | 1,458,608 | 46.4 % | 158,999 B |
| Combined, production layout (A, F or C) | 1,867,376–1,867,424 | 59.4 % | 160,627 B |

The combined image adds 747,552 B to the ordinary image. It uses 1,628 B more static internal RAM than the dual-role BLE bench and 30,104 B more than the Wi-Fi bench. Static IRAM is full in every image, as before. The draw-buffer choice changes code size by under 100 B; its effect is on the heap (Phase 4).

## Emulator BLE reliability (Phase 2)

PR #36 found BLE interception in esp-emu 1.3.0 unreliable. It passed in two earlier runs and failed in every run of the final probe and the BLE bench image. The cause was not established.

**Cause found: a configuration option triggers an emulator defect.** The runs rule out ELF symbol resolution, the Windows bind mount, the batch size and the CPU count. In the BLE probe image family the outcome follows `CONFIG_SPIRAM_FETCH_INSTRUCTIONS` alone. That option makes the app copy its instructions to PSRAM and remap them at start-up. All runs used esp-emu 1.3.0, 2 CPUs (one run 4) and Bumble 0.0.236 (`phase2-elf-association/`).

| Instructions in PSRAM | Read-only data in PSRAM | Runs | ELF associated, 7 functions intercepted | Full Bumble GATT session |
|---|---|---|---|---|
| yes | yes | 6 (including ELF copied to container `/tmp`, `--batch-size 1000`, 4 CPUs) | 0 of 6 | 0 |
| yes | no | 2 | 0 of 2 | 0 |
| no | yes | 2 | 2 of 2 | 2 of 2 |
| no | no | 3 | 3 of 3 | 3 of 3 |

What the logs and the binary show:

- **Not a hash mismatch.** No failing log has esp-emu's mismatch, unverified or "cannot be checked" warnings. The binary contains all three. So the comparison never ran or returned silently.
- **Deterministic per image.** Images with the option on sometimes associate: the PR #36 dashboard, and 7 of 11 PR #40 study images. PR #40 images with the same instruction-segment size always gave the same result, so the outcome looks determined by the image, not random. The esp-emu source is not published, so the mechanism was not established. It is a candidate upstream report; nothing was posted.
- **Workaround.** `firmware/virtual/sdkconfig.virtual-ble.defaults` turns off only that option. Read-only data stays in PSRAM as on the board. Every run of a combined image built with it associated and intercepted (48 of 48). This changes the memory layout, so production-layout images were built and run as well.

**Fidelity cost (important).** With interception on, esp-emu replaces `esp_bt_controller_init`, `esp_bt_controller_enable`, `esp_bt_controller_disable`, `esp_bt_controller_deinit` and the three VHCI functions (console logs). The controller's own allocations (`MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA`, `bt.c:139`), its task and its stack never exist in these runs. Virtual BLE heap figures are therefore host-only.

**Production layout** (`prod-layout/`). The same images without the overlay never associated (0 of 6 runs). With all three radios started (A, F and C), the real controller task took CPU 0 after `BLE_INIT`. The idle-task watchdog fired every 10 s, and the dashboard stopped after its first tick. That matches the PR #36 bench image and an upstream esp-emu report of a NimBLE peripheral on the S3 without interception. These runs are BLOCKED. They do not measure the controller's own heap, because the firmware never reached its next memory sample. The ~30 kB estimate therefore stays an inference from the physical record.

## Virtual peers (Phase 3)

`firmware/virtual/coex_peers.py` runs three Bumble 0.0.236 controllers on one in-process `LocalLink`:

| Logical interface | Identity | Role and behaviour |
|---|---|---|
| Emulated chip | public `00:11:22:33:44:55` | esp-emu connects to it over loopback TCP 9544 as the board's HCI controller |
| Virtual OBD adapter `VOBD-SIM` | static random `F0:0B:D0:00:00:01` | Peripheral and GATT server. Answers metric requests (`tools/ble/frames.py`), notifies `B` frames. Faults: disappear for N s, delayed replies, malformed replies, bounded bursts |
| Virtual phone `VPHONE` | static random `C0:FF:EE:00:00:02` | Central and GATT client. Scans for `MFD-COEX`, connects, discovers, subscribes and writes `N` frames. Faults: disappear, malformed writes, bounded bursts |

`firmware/virtual/coex_hotspot.py` runs behind esp-emu's built-in WPA2-PSK access point. The emulator's DHCP server and user-mode NAT map the gateway (10.0.2.1) to the container's loopback. The service echoes `W` frames, and its faults are delayed, corrupted and closed connections. It is a functional stand-in for the Personal Hotspot. It does not model iOS, cellular data, discoverability or RF.

Harness additions to Bumble's virtual controller, each stated in the script:

- **Privacy commands.** The resolving-list and privacy-mode commands are acknowledged, as in esp-emu's `bumble_test.py`.
- **Legacy reports.** The emulated chip's controller reports legacy advertising PDUs, because the image scans with legacy commands.
- **Supervision-timeout model.** Bumble's `on_hci_reset_command` resets nothing (a TODO in 0.0.236). Without this, the peers kept their links to a rebooted board and never reconnected (dry run `dev/dry-f7-restart`). The harness terminates the emulated chip's links with reason 0x08 when its host resets.
- **Optional credit model**, `--credit-model PER_EVENT,INTERVAL_MS,BUFFERS`, off unless named. Bumble returns a Number Of Completed Packets event as soon as it receives each ACL packet (`controller.py:243-250`, 64 buffers by default), so the host never runs out of controller credit. The model returns at most `PER_EVENT` credits per link every `INTERVAL_MS`. The runs used 4, 30 ms and 12 buffers. These are **assumptions**: the S3 controller's buffer count and timing are closed and were not measured.

Peer fault times are host seconds counted from each link's first connection. Firmware faults use emulated time. Emulated time ran at 0.69–0.79 of host time in BLE runs and 1.0 in Wi-Fi-only runs (last dashboard tick ÷ run length). The injected delays were 8 s, so they always exceed the board's 3 s timeouts. Earlier 4 s delays did not (`dev/dry-f3-delay-malformed`).

## Coexistence experiments (Phase 4)

Each experiment is one fresh boot of 150 s host time (about 105–145 s emulated), in its own directory. Configuration A ran every case with the image built from bb5f0e3; F and C ran the coexistence set and the credit-model flood with images built from b4b1acd ([images.txt](../../evidence/2026-11-30-coex-virtual/images.txt); `run.txt` records the HEAD at run time, not the image's commit). b4b1acd changes only the handling of stale metric replies. No run in this section had one (`m_stale=0` in every status line), so the two commits behaved identically here.

### Functional results

Status: PASS means each started interface reached its working state and stayed there, every payload verified, no heap allocation failed, and the dashboard kept rendering.

| Case | Radios (NVS `mode`) | A | F | C | Notes (counts for A; F and C also had zero errors, with different counts) |
|---|---|---|---|---|---|
| c1 Wi-Fi alone | 1 | PASS | PASS | PASS | 144 echoes, 0 errors |
| c2 BLE central alone | 2 | PASS | PASS | PASS | 713 `B` frames, 1,039 metric replies byte-exact, 0 errors |
| c3 BLE peripheral alone | 4 | PASS | PASS | PASS | 735 `N` writes; phone peer verified 220 `S` notifications |
| c4 both BLE roles | 6 | PASS | PASS | PASS | both links, 0 errors |
| c5 Wi-Fi + central | 3 | PASS | PASS | PASS | |
| c6 Wi-Fi + peripheral | 5 | PASS | PASS | PASS | |
| c7 all three | 7 | PASS | PASS | PASS | 104 echoes, 709 `B` frames, 1,035 replies, 718 writes, 215 notifications, 0 errors |

The dashboard logged one tick per emulated second in every case. The largest gap between ticks was 1,016 ms. No layout conflict, panic or watchdog occurred. Refresh medians (40 ms emulated) are not physical timings.

These results do not show:

- RF coexistence. esp-emu models no shared radio, airtime arbiter or beacon timing;
- latency or throughput;
- the iPhone or its hotspot.

### Memory comparison across draw-buffer configurations

Internal heap in bytes, from the `COEX mem` lines:

- "Sampled minimum" is the lowest 5 s sample after start-up.
- "Low-water" is the allocator's lifetime minimum.
- "Largest" is the smallest largest internal block seen.
- DMA-capable free heap was 7,788 B below internal free heap (the RTC RAM region), with the same largest block.
- PSRAM is the lowest free PSRAM.

| Config | Radios | Draw buffers in internal RAM | Free before radio init | After radio init | Sampled minimum | Low-water | Largest | PSRAM free |
|---|---|---|---|---|---|---|---|---|
| A | none (dashboard only) | 110,600 | 127,863 | — | — | — | — | — |
| A | BLE (c2–c4) | | | 121,331 | 107,179 | 75,148 | 32,768 | 7,768,308 |
| A | Wi-Fi (c1) | | | 71,215 | 51,675 | 39,828 | 31,744 | 7,730,604 |
| A | all (c7) | | | 64,679 | 55,387 | 39,828 | 31,744 | 7,702,168 |
| F | none | 55,300 | 183,163 | — | — | — | — | — |
| F | BLE | | | 176,631 | 162,479 | 130,448 | 86,016 | 7,768,308 |
| F | Wi-Fi | | | 126,515 | 106,975 | 74,944 | 34,816 | 7,730,604 |
| F | all | | | 119,979 | 110,683 | 68,408 | 36,864 | 7,702,168 |
| C | none | 0 | 238,463 | — | — | — | — | — |
| C | BLE | | | 231,931 | 217,779 | 185,748 | 139,264 | 7,660,132 |
| C | Wi-Fi | | | 181,815 | 162,275 | 130,244 | 90,112 | 7,622,436 |
| C | all | | | 175,279 | 165,983 | 123,708 | 90,112 | 7,593,992 |

Readings:

- **Internal-heap cost of each stack** (identical in A, F and C):
  - Wi-Fi initialisation takes 56,648 B;
  - NimBLE host initialisation takes 6,532 B;
  - both take 63,184 B.
  - Under load, the lowest samples fall a further 9–20 kB.
  - The physical Wi-Fi bench measured 47,016 B for Wi-Fi initialisation ([Wi-Fi record](wifi.md)) with a different configuration (SoftAP support, station and access point). The 9,632 B difference was not investigated.
- **The BLE figure is host-only.** The physical NimBLE initialisation, controller included, cost 37,044 B ([BLE record](ble.md)). So roughly 30 kB of controller memory, internal and DMA-capable, is missing from every virtual BLE number. This is an inference; the production-layout runs below could not measure it.
- **Draw buffers.**
  - F frees 55,300 B of internal RAM against A.
  - C frees all 110,600 B and costs 108,176 B of PSRAM (A against C, all radios).
  - With all three radios, the virtual low-water is 39,828 B in A, 68,408 B in F and 123,708 B in C.
  - Two caveats limit any projection to the board.
    - **The low-water is set by Wi-Fi.** In A it is 39,828 B in every run with Wi-Fi, with or without BLE, so the minimum occurs during Wi-Fi initialisation. The controller's memory would lower it only if it is still held then. In this start order (BLE first) it would be, but that was not measured.
    - **The 37,044 B figure comes from single-role bench images** with different NimBLE settings, not from this image.
  - So on the board the margin is lower by up to about 30 kB, leaving A with the least. Measure it physically before relying on A with both radios.
- **Wi-Fi fragments the internal heap.** The largest internal block is 31,744 B in A with Wi-Fi, 32,768 B without. In F it is 34,816–36,864 B; in C 81,920–90,112 B.
  - The physical Wi-Fi bench recorded 37,888 B after station start ([Wi-Fi record](wifi.md)).
- **No heap allocation failed in any recorded run**, faults included.

### Production PSRAM layout (no emulator overlay)

| Config | Case | Result | Free before radio init | After Wi-Fi init | Sampled minimum | Low-water | Largest | PSRAM free |
|---|---|---|---|---|---|---|---|---|
| A | Wi-Fi alone | PASS, 144 echoes | 127,439 | 70,791 | 51,283 | 39,828 | 31,744 | 6,550,884 |
| F | Wi-Fi alone | PASS, 144 echoes | 182,739 | 126,091 | 106,551 | 74,520 | 32,768 | 6,550,900 |
| C | Wi-Fi alone | PASS, 144 echoes | 238,039 | 181,391 | 161,851 | 129,820 | 86,016 | 6,442,728 |
| A, F, C | all three radios | BLOCKED | as above | — | — | — | — | — |

The Wi-Fi-alone results:

- **Internal heap.** It is within 424 B of the overlay images in every column but the largest block. The largest block is the same in A, 2 kB smaller in F and 4 kB smaller in C. The overlay keeps the internal-heap picture.
- **PSRAM.** It holds about 1.18 MB less free here, because the instructions live there, as on the board.

## Fault injection (Phase 5)

Configuration A, all three radios, except where noted. Host-time fault schedules are approximate in emulated time.

| Case | Injection | Result | Observation |
|---|---|---|---|
| f1 Wi-Fi disconnect and reconnect | Station disconnect every 40 s, held 5 s | PASS | 3 cycles, reason 8. Each got an address 1.0 s (emulated) after reconnecting, and TCP resumed. Both BLE links stayed up with 0 errors. 107 echoes |
| f2 BLE peer disappearance and return | Adapter away 20 s, then phone away 15 s | PASS | Each link went back to scan or advertising and reconnected: the adapter 2.0 s after its return, the phone 0.5 s (host time). The other BLE link and Wi-Fi were undisturbed. No request was lost (`m_aborted=0`) |
| f3 delayed and malformed responses | Every 7th reply delayed 8 s and every 11th malformed; every 13th phone write corrupted; every 17th echo delayed 8 s, every 23rd corrupted, every 41st connection closed | PASS (b4b1acd, `A-r2-f3`) | **Board side** (status line, a few seconds before the end): 273 requests = 213 byte-exact + 24 malformed + 35 timed out + 1 outstanding; 34 late replies discarded as stale. Echoes: 5 corrupt, 6 timed out, 2 closed. Phone writes: 67 corrupt. **Peer side** (final summaries): 25 malformed and 39 delayed replies; 68 corrupted writes; the hotspot delayed 7, corrupted 5, closed 2. Every injection seen by the board's last status was detected; none was accepted. The first run (`A-f3`, bb5f0e3) showed the stale-reply accounting defect fixed in b4b1acd |
| f4 bounded bursts | 200-frame adapter burst at 30 s, 200-frame phone burst at 45 s, 32-frame Wi-Fi burst at 60 s | UNRELIABLE | 5 of 6 runs aborted at the adapter burst with a FreeRTOS SMP scheduler assert (`tasks.c:3642`). 1 run, with an 8 KiB host stack, completed every burst. Isolated adapter bursts of 16–200 frames completed with 0 lost frames. Cause not established; see [burst-crash](../../evidence/2026-11-30-coex-virtual/burst-crash/README.md) |
| f5 order: BLE first, Wi-Fi at 40 s | `d_wifi=40` | PASS | Phone, adapter, then Wi-Fi; no disturbance when Wi-Fi joined |
| f6 order: Wi-Fi first, phone at 30 s, adapter at 50 s | `wifi_first=1`, delays | PASS | Wi-Fi initialised first and associated at 2 s; phone at 31 s; adapter at 52 s |
| f7 restart and recovery | `esp_restart()` at 60 s | PASS | All three links back within 2.4 s of reboot (emulated), with the supervision-timeout model in the peers. Integrity clean across the reboot. RAM bonds are not involved (no pairing) |
| f8 shared-buffer exhaustion, Bumble credit | 3 × 3 s phone-link flood (at most 3,000 notifications) | Reproduced in 2 of 3 floods | 88 and 64 refused sends on the phone link. On the adapter link, 19 and 5 metric requests failed with `BLE_HS_ENOMEM`. The third flood was fully accepted. No disconnect, timeout or allocation failure |
| f8b, with the credit model (4 credits per 30 ms, 12 buffers) | as f8 | Reproduced in 3 of 3 floods, in each of A, F and C | 457–496 sent, 2,504–2,543 refused per flood. 22–27 `BLE_HS_ENOMEM` on the adapter link per flood. The phone peer's missing status frames equal the board's refused status sends (15, 16, 15) |
| f8c, as f8b with Wi-Fi off | `mode=6` | Same as f8b | Wi-Fi had no effect, as expected: esp-emu models no RF arbiter |
| f9 independent failure: adapter absent | No `VOBD-SIM` | PASS | Central kept scanning (24 scans, every 4.6 s); phone and Wi-Fi unaffected |
| f10 independent failure: hotspot service down | No echo service | PASS | Associated with an address; 114 TCP connection failures (ECONNRESET), retried each second; both BLE links unaffected |
| f11 independent failure: wrong password | `pass` wrong | PASS | Never associated: 7 × reason 2 and 7 × reason 204 in 115 s; both BLE links unaffected |
| f12 peers appear late | Peers power on after 60 s | PASS | Board scanned and advertised meanwhile; both links up at 47–48 s emulated |

### PR #38 (#32) resource findings, reproduced virtually

| Physical finding (#32) | Virtual result |
|---|---|
| Unpaced floods exhaust buffers the two links share; `BLE_HS_ENOMEM` on the other link | **Reproduced** (f8, f8b). It needed a sustained flood: a 300-notification burst with Bumble's immediate credit did not exhaust the pool (`dev/dry-f8-exhaust`). The shared pools are host-side NimBLE code, run unchanged under emulation |
| Allocation failure under flooding (M6) | Not reproduced: no heap allocation failed. The refusals were msys mbuf pool exhaustion, which the heap callback does not see |
| 3 s attribute timeout dropped links after stress | UNTESTED: this image issues no acknowledged ATT requests after start-up, and no link dropped |
| Bond eviction disconnects the other link | UNTESTED: this image does not pair |
| Coupling between stand-ins on one Windows PC | Not applicable: the virtual peers have separate controllers and identities |

### Unavailable experiments

| Experiment | Status | Reason |
|---|---|---|
| Access point disappearing (hotspot switched off) | UNTESTED | esp-emu's access point cannot be stopped at run time; f1 covers a station-initiated disconnect only |
| RF coexistence, airtime, BLE event skipping under Wi-Fi slices | BLOCKED | No shared-RF arbiter model in esp-emu |
| Real controller memory and timing | BLOCKED | Interception replaces the controller |
| Pairing, bonding and eviction | UNTESTED | Not in this image |
| iOS behaviour (locked screen, hotspot visibility, idle shutdown, cellular) | BLOCKED | Not emulatable; see the [physical plan](../../research/ble-wifi-physical-plan.md) |
| BLE under the production PSRAM layout | BLOCKED | No interception without the overlay (Phase 2) |


## Known residual issues

Found by the second review. They were left in the source so that the recorded images match it. Neither occurred in any recorded run. The first two were fixed after this record, before the first physical session ([physical plan](../../research/ble-wifi-physical-plan.md), decision 5); the images recorded here predate the fix.

- **`ph_advertise` race.** It sets the phone link's state after `ble_gap_adv_start` returns. If the phone's connection event is handled first, the state is overwritten, and status notifications would not be sent. Every phone run sent them (`ph_tx_ok` > 0). Fix: set the state before starting, as `obd_scan` does.
- **`exh_active` never clears** if `xTaskCreate` for the flood task fails.
- **Peer counts.** `coex_peers.py` counts adapter notifications sent before the board subscribes, so peer `tx` counts can exceed what was deliverable.

## Fidelity and limits

| Measure | Meaning here |
|---|---|
| Allocation success, failure and largest blocks | Meaningful, with the same allocator and linked layout as the board, except that **the BLE controller's allocations are absent** in BLE images, and the emulator BLE overlay keeps instructions in flash |
| Connection state machines, GATT procedures, frame integrity, error paths | Meaningful for firmware logic; the peers are Bumble, not an adapter or iOS |
| Shared NimBLE buffer behaviour | Host side real; controller credit synthetic (Bumble returns credit at once; the credit model is an assumption) |
| Wi-Fi association, DHCP, TCP | Functional against esp-emu's access point; no RF, coexistence arbitration, beacon timing or power save behaviour |
| RF coexistence, airtime, latency, throughput, CPU load, refresh timing | **Not measured.** esp-emu has no shared-RF arbiter model; its refresh medians are not the board's ([virtual record](../build/virtual.md#endurance-comparison-with-the-physical-record)) |
| Dashboard continuity | Ticks and refreshes counted in emulated time; shows the rendering task kept running, not its timing |

## Reproduction

From a clean checkout, with Docker and the inputs listed in the [virtual README](../../../firmware/virtual/README.md#combined-ble-and-wi-fi-experiments):

~~~sh
export ESP_EMU_DIR=... BUMBLE_VENV=... WAVESHARE_VENDOR_HOST=...
COEX="-DMFD_ENDURANCE=ON -DMFD_COEX_BENCH=ON -DMFD_REDUCED_DRAW_BUFFERS=ON"
V="sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.coex.defaults;../virtual/sdkconfig.virtual-ble.defaults"
firmware/virtual/idf.sh firmware/waveshare -B build-coex-A -DSDKCONFIG=build-coex-A/sdkconfig "-DSDKCONFIG_DEFAULTS=$V" $COEX build
# Since PR #42 this line builds F. A: add -DMFD_DOUBLE_DRAW_BUFFER=ON;
# C: add -DMFD_DOUBLE_DRAW_BUFFER=ON -DMFD_DRAW_BUFFERS=psram -DMFD_PSRAM_TX=direct;
# production layout: drop the last file from SDKCONFIG_DEFAULTS.
firmware/virtual/coex_matrix.sh firmware/waveshare/build-coex-A docs/evidence/<new-root> A
python firmware/virtual/coex_summary.py docs/evidence/<new-root>/* --csv summary.csv
~~~

Builds used `espressif/idf:v5.5.6` (local image `bf72fe7a15c2`), the Waveshare checkout at 39154b69 (read-only), esp-emu 1.3.0 (SHA-256 `b4b7a4b5…feac2`, the PR #36 release, extracted in a container) and Bumble 0.0.236 with the PR #36 dependency set.

## Isolation record

- **Location.** All work was in this session's worktree and branch. Build directories are named `build-*` and are gitignored. The esp-emu release, the Bumble environment, logs and research notes were in a session scratch directory outside the repository. The esp-emu archive was copied from the PR #36 session's scratch directory and checked against the release SHA-256. No file of another session was modified.
- **Network.** Every emulator container ran with `--network=none`. Default Docker networking was used only to install the pinned Bumble packages. The ESP-IDF build reused the already-fetched `esp_lcd_sh8601` component.
- **Resources.**
  - Builds were capped at 3 CPUs and 6 GiB, and emulator runs at 2 CPUs and 3 GiB.
  - At most two emulator runs and one build ran at once.
  - The physical session's build containers were seen running and were left alone.
- **No hardware or radio access.** No container had host devices. Nothing used the board, a serial port, a USB device, a Bluetooth or Wi-Fi adapter or the phone.
