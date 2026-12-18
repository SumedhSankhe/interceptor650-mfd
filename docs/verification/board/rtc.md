# RTC and rider clock qualification

Status 2026-11-30 (Pacific): hardware research, portable clock logic, simulator study and firmware builds are complete. **Physical RTC qualification ran on 2026-11-30** after the BLE qualification released the board; see [physical results](#physical-results-2026-11-30). Without a backup cell the RTC does not keep time across any USB interruption. Backup hardware and clock placement await owner decisions. Issue #23; capability status in the [matrix](../README.md#current-waveshare-capability-matrix); decision record [ADR-014](../../adr/README.md).

## Sources

- Waveshare repository at commit `39154b69667ae35597c326768c9811de727f7e3f` (the CI pin): `hardware/schematic/ESP32-S3-Touch-AMOLED-1.43-Schematic-V1.2.pdf`, `examples/esp-idf/02_I2C_PCF85063`, `examples/esp-idf/07_LVGL_Test/components/touch_bsp` and `examples/factory`.
- NXP *PCF85063A Tiny Real-Time Clock/Calendar with Alarm Function and I2C-Bus*, product data sheet Rev. 7.3, 14 July 2026 ([product page](https://www.nxp.com/products/PCF85063A), [PDF](https://www.nxp.com/docs/en/data-sheet/PCF85063A.pdf)). "DS" below.
- Waveshare [board documentation](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43) and [FAQ](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43/FAQ), read 2026-11-30.

## Hardware findings

*Documented* comes from the sources above. *Verified* means observed on the delivered board.

| Item | Documented | Verified on this board |
|---|---|---|
| RTC controller | Schematic U2 PCF85063ATL (DS ordering code for the DFN2626-10 package). Vendor pages say "PCF85063". | Not inspected. The factory app read an advancing time over the bus (USB record). Chip marking unread. |
| I²C address | 7-bit 0x51 (DS write A2h / read A3h); vendor driver uses 0x51. | Not by this work. |
| Bus | I²C port 0, GPIO47 SDA / GPIO48 SCL, shared with FT3168 touch (0x38), QMI8658 IMU (0x6a) and the header SDA/SCL. RTC_INT on GPIO15. | Touch and IMU traffic observed on the same lines. |
| Bus clock | DS maximum 400 kHz. The vendor touch helper configures 600 kHz; the vendor RTC example uses 300 kHz. | Factory app read the RTC while touch ran; it does not show which rate was active. |
| Oscillator | 32.768 kHz crystal Y1 (2.0 × 1.2 mm), 22 pF C1/C3. Crystal part, tolerance and load capacitance are not documented. DS internal load selection 7 pF (default) or 12.5 pF; accuracy depends on the crystal. | Not measured. |
| Correction | DS offset register: 4.34 ppm per LSB (MODE 0) or 4.069 ppm (MODE 1), range +63 to −64 LSB; calibrated accuracy ±2 ppm possible; 1 ppm ≈ 0.0864 s/day. | Not used. |
| Supply | DS timekeeping 0.9–5.5 V (≥1.2 V for reliable start), I²C 1.8–5.5 V. 220 nA typical, 450 nA maximum at 3.3 V and 25 °C with the interface idle and CLKOUT disabled. Board CLKOUT configuration not determined. | Not measured. |
| Backup path | 3V3 → D1 (B5819WS) → VDD with C5 1 µF. J2 pin 1 → D4 → VDD. 3V3 → D3 → R32 4.7 kΩ → J2 pin 1 (charging path). The RTC has no switch-over pin; backup is the board diode-OR. | No cell fitted. |
| Backup connector | J2 "RTC", two pins. Waveshare FAQ: SH1.0, "RTC battery range is 1.5 to 3.3V." No cell type given. | Not inspected. |
| Compatible cell | Not documented. Inference from the schematic: the R32/D3 path charges whatever is fitted, which suits a rechargeable cell and conflicts with a primary lithium cell. | — |
| Behavior without USB | Not documented. See the hypothesis below. | **Time not retained.** A USB interruption of at most 2.06 s stopped the oscillator; a longer one reset the chip. See [physical results](#physical-results-2026-11-30). |

Communication at 0x51 on I²C port 0 at 400 kHz, the oscillator and the decode states were verified on 2026-11-30; see the [physical results](#physical-results-2026-11-30).

### Retention hypothesis (disproved 2026-11-30)

Without a J2 cell, only C5 holds the RTC supply after USB removal, because D1 blocks the collapsing 3V3 rail. Ignoring diode leakage, 1 µF falling from about 3.1 V to the 0.9 V DS minimum at 220–450 nA lasts on the order of 5–10 s. Undocumented D1/D3/D4 leakage would shorten that. Expect the time to survive a software reset (USB stays connected) and to be lost after USB interruptions longer than a few seconds, leaving the DS oscillator-stop flag set. This is an estimate to test, not a result.

The physical test retained less than predicted: the shortest practical unplug (at most 2.06 s) already stopped the oscillator. Diode leakage or a higher oscillator-sustain voltage than assumed may explain the gap; neither was measured.

### Earlier factory observation explained

The factory application calls `PCF85063_set_tim_init()` at the start of `user_example()` and writes 2024-09-01 09:58:50 every boot (`examples/factory/components/user_app/user_app.c`). The photographed 2024/09/01 10:01:10 in the [USB record](../display/waveshare-usb.md) is that write plus 2 min 20 s of running. It says nothing about retention or drift. The ESP-IDF RTC example likewise writes 2024-08-20 14:12:50 at start.

### Vendor driver review

`components/pcf85063` reads Seconds through Years in one access, which the DS requires. It is not reused as is:

- Seconds bit 7 is labelled "VL" (the PCF8563 name). On this part it is OS, "clock integrity is not guaranteed". The flag is returned but every caller ignores it.
- Months bit 7 is treated as a 19xx century flag; DS Months bits 7–5 are unused.
- Setting writes registers without STOP, so the prescaler is not reset and the new time can be off by up to a second.
- Bus errors are logged and the buffer is decoded anyway; BCD ranges and 12/24-hour mode are not checked.
- The examples overwrite the time at startup.

The bus wiring and address are reused. Decoding and encoding moved into the portable [clock module](../../../firmware/include/mfd/clock.hpp) with host tests, and a small [driver](../../../firmware/waveshare/main/rtc.cpp) performs the transfers.

## Timekeeping model

UTC is stored in the RTC and recorded with its quality. Presentation is separate.

| RTC decode | Snapshot quality | Rider display |
|---|---|---|
| Bus error, test mode, STOP set, oscillator-stop flag, invalid BCD or date, or earlier than 2026-11-01 | Unknown | `--:--` |
| Valid, oscillator running, trusted marker absent (for example a factory write) | Unverified | `--:--` (recording keeps the unverified UTC) |
| Valid, oscillator running, RAM_byte 03h = A7h | Trusted | `HH:MM` or `h:MM AM/PM` |
| Trusted UTC but no valid zone rule | Trusted | `--:--` |

- **Trust marker.** A trusted set writes A7h to RAM_byte in the same access as the time. RAM_byte resets to 00h with the time on power-on reset, which also sets OS, so the marker cannot survive a loss of RTC power.
- **Boot and power loss.** The firmware reads the RTC once at boot and advances it with `esp_timer`. Nothing is resurrected after power loss.
- **Zones.** POSIX-style rules: standard and daylight offsets, start and end as month/week/weekday/local minute. Southern-hemisphere rules are supported. Tests cover US Pacific, central Europe, eastern Australia, India and UTC, including the skipped and repeated hours. No time-zone database is embedded.
- **Formats.** 24-hour `HH:MM` and 12-hour `h:MM AM/PM`. No seconds or date.
- **Bench defaults.** Zone and format persistence is not implemented. The bench firmware uses US Pacific rules and 24-hour time; the endurance build alternates 12- and 24-hour blocks.
- **Synchronization.** `rtc_set()` stops the prescaler, writes UTC and the marker in one access and releases STOP. A future phone sync would supply UTC and the zone rule through that path. Ordinary timekeeping needs no phone, Wi-Fi or internet. The bench uses the development machine's UTC through `tools/rtc/bench.py`.

## Clock placement study

The candidate (not a production decision) puts the clock in the top-center header and moves the mock/design label to a footer line in diagnostic builds. Host Chromium checks of the three faces × three modes × two variants × five time states, including ECU-loss warnings, found no overlaps or circular-inset violations ([script](../../../simulator/design_gallery/clock_study.js), [contact sheets](../../../simulator/design_gallery/screenshots/clock)).

- The clock baseline is 72 px at 30 px (Arial; Georgia on Instrument-inspired). At 62 and 66 px the wide `12:58 PM` collided with the Instrument-inspired ticks at ±18°. At 72 px the smallest clearance is 4.0 px (font boxes, not ink) to both the ticks and the minimalist "Oil temp" title.
- In host previews the diagnostic label is 13 px at 444; it sits 4.0 px from the ECU-offline warning.
- The device uses Montserrat 28 for the clock at 72. It keeps the original Montserrat 16 mock label at 437 and moves the storage warning from 78 to 392.
- The endurance firmware counts overlaps and inset violations of those elements on the device from the laid-out LVGL boxes. `tools/verify_endurance.py` rejects any nonzero count.
- Physical photographs and the endurance capture are pending.

The 12-hour value sits visibly close to the telemetry title on the minimalist faces. Owner review is required before any production placement.

## Host verification (2026-11-30)

| Check | Result | Command / environment |
|---|---|---|
| Five C++ suites incl. `clock_test` | PASS | g++ 13.3 (`espressif/idf:v5.5.6` image) `-std=c++17 -Wall -Wextra -Werror -pedantic`; `clock_test` also with `-fsanitize=address,undefined` |
| Same suites on Windows | PASS | MSVC 19.41 `/std:c++17 /W4 /WX /permissive-`; `clock_test` with `/fsanitize=address` |
| Python renderer tests | PASS, 8 tests | `python simulator/test_render.py` (adds rider-clock fixture cases) |
| Chromium simulator | PASS, 20 cases | `npm test` (Playwright 1.65.1, Chromium 159) |
| Gallery capture | PASS, 96 face checks | `node design_gallery/capture.js` (unchanged faces without the clock) |
| Clock study | PASS, 180 checks | `node design_gallery/clock_study.js` |
| Bench tool tests | PASS, 4 tests | `python -m unittest discover -s tools/rtc` |
| Firmware builds | PASS | Interactive, endurance, RTC bench and Wi-Fi bench in `espressif/idf:v5.5.6`; dependency lock unchanged |

These are host results, not hardware qualification.

## Resource measurements

Measured with the same container and vendor commit against an export of main at a35d090.

| Metric | Baseline | With clock | Change |
|---|---:|---:|---:|
| Interactive image | 1,111,968 B | 1,119,664 B | +7,696 B |
| Endurance image | 1,113,536 B | 1,123,536 B | +10,000 B |
| RTC bench image | — | 1,126,112 B | (bench only) |
| Interactive flash .text / .rodata | 514,892 / 482,996 B | 522,100 / 483,436 B | +7,208 / +440 B |
| Static internal RAM (.data + .bss) | 28,492 B | 28,564 B | +72 B |
| Runtime internal heap, largest internal block, PSRAM, refresh duration, boot latency | Same-day main | See [physical resources](#physical-resources-2026-11-30) | — |

`esp_idf_size --diff` attributes the interactive change to `libmain.a` (+7,169 B) and `liblvgl.a` (+20 B). An intermediate build with a separate Montserrat 12 footer label added 11,472 B of LVGL font data; the final build reuses Montserrat 16.

The normal builds add no task or timer. They make one 11-byte I²C read at boot, under the LVGL lock that already serializes touch reads, and keep one small static sample. Clock strings fit small-string storage, and the clock reuses the existing once-per-second mock render. A production renderer can use `ms_until_next_minute()` to refresh at most once a minute. The bench console (4 KiB stack) exists only with `-DMFD_RTC_BENCH=ON`. The interactive log now reports the largest free internal block, and the endurance log reports the RTC state and layout-conflict count.

The shared I²C bus is lowered from the vendor touch helper's 600 kHz to the DS 400 kHz maximum after touch initialization. Touch must be rechecked on the panel.

## Physical procedure

Record date, host time-sync status (`w32tm /query /status`), room temperature if available, firmware SHA-256 and raw replies. Keep logs private and outside the checkout. Do not connect a backup cell.

1. Build in the pinned container with `idf.py -B build-rtc -DMFD_RTC_BENCH=ON build`. Flash only the app at 0x10000 over the matching partition table, following the [target README](../../../firmware/waveshare/README.md).
2. Communication and current contents: `python tools/rtc/bench.py PORT status`. Record state and raw registers before any write; the expected states are oscillator-stopped or before-minimum.
3. Trusted set: `python tools/rtc/bench.py PORT set`. Expect `after-set state=synchronized` and record the first-edge offset. A concurrent dashboard render can delay the set by tens of milliseconds. `edge` holds the display lock while it measures, so later samples are not delayed by rendering.
4. Advancement and short-term drift: `python tools/rtc/bench.py PORT sample --count 361 --interval 10 PRIVATE/rtc-drift-1.csv`, then `python tools/rtc/bench.py analyze PRIVATE/rtc-drift-1.csv`. Report the span, rate, residual and the ESP32 timer rate. Do not extrapolate an hour to long-term accuracy or temperature.
5. Software reset: `python tools/rtc/bench.py PORT restart`. Expect `synchronized`; confirm continuity with a short sample.
6. USB interruptions of about 1, 5, 15 and 60 s, 5 min and 30 min: time the duration by when the host serial port disappears and reappears (a stopwatch cannot time a quick physical unplug), then run `status`. If still synchronized, take edge samples to compare the offset. If not, record the state, then `set` again before the next duration.
7. Decide from step 6 whether ordinary key-off intervals need backup hardware. Present options to the owner; no purchase or connection without approval.
8. Invalid and uninitialized time: `poke 04 80` (does not set OS on this part, see results), `poke 03 00` (marker cleared), `poke 05 7a` (invalid BCD), `poke 00 20` then `poke 00 00` (STOP), `poke 00 58` (software reset). After each, confirm the state and that the panel shows `--:--`, then `set`.
9. Restore the interactive build and photograph trusted `HH:MM`, 12-hour time and `--:--` in all three faces and modes. Run the endurance capture with `tools/verify_endurance.py`, which now also checks clock format, design label and layout conflicts. Record heap, largest block, PSRAM, refresh and first-dashboard figures against the [physical MFD](../display/physical-mfd.md) and [Wi-Fi](../radio/wifi.md) baselines.

| Physical check | Result |
|---|---|
| RTC communication and raw read | PASS (2026-11-30) |
| Trusted set and continuous advancement | PASS (2026-11-30) |
| Short-term drift | MEASURED: about 45–54 ppm slow over 66 min, reference-dependent |
| Software-reset retention | PASS (2026-11-30) |
| USB-interruption retention by duration | FAIL: not retained at ≤2.06 s; longer durations not run |
| Backup hardware needed | YES, for any retention across power-off; option is an owner decision |
| Invalid and uninitialized handling on hardware | PASS for reset, stop, marker and BCD; OS cannot be injected by software |
| Panel clock placement, clipping and photographs | PASS on-device layout check (620 refreshes, zero conflicts); owner observed `--:--`; photographs not recorded |
| Touch at 400 kHz shared bus | PASS (owner swipe check, logged view changes) |
| Runtime heap, PSRAM, refresh and boot deltas | MEASURED; see below |

## Physical results (2026-11-30)

Board: the Waveshare ESP32-S3-Touch-AMOLED-1.43 used for the earlier records, USB powered from the bench PC, no J2 cell. Host: Windows 11, clock disciplined by w32tm to time.windows.com (stratum 5, root dispersion 7.8 s before the set and 4.0 s after the drift run; one sync at 16:41:29Z during the run). Room temperature was not recorded. The RTC bench image (commit b4014d0, 1,126,112 B, SHA-256 `8D03CEB39A18337D8078409453291AFBB0D054CEDA94B787D80DC4E5EA650DF7`) was flashed with its bootloader and partition table from `flash_args`. Logs, CSVs and raw replies are kept privately outside the checkout. Times below are UTC; raw is registers 00h–0Ah.

**Bench tool corrections.** The first session revealed two `tools/rtc/bench.py` faults, both fixed before the measurements below. Opening the port with DTR/RTS asserted reset the chip (the device timer restarted between commands); the console now opens with both deasserted, as `tools/capture_boot.py` does, and three later reads 2.07 s apart advanced the device timer by the same interval. `analyze CSV` was rejected by the argument parser; it now works as documented and has a unit test.

**Before any write.** `oscillator-stopped`, raw `00000000d9552001000924`: 2024-09-01 20:55:59, OS set, RAM_byte 00h, 24-hour mode. A second read showed 20:56:09 with OS still set, so the counter was advancing. This is the factory 2024 write advanced by about 11 h of running in total, with at least one oscillator stop that did not reset the registers (inference; the history between the factory boot and this test is unknown). The firmware classed it Unknown.

**Trusted set.** 15:47:11Z (`unix` 1796053631): after-set `synchronized`, raw `000000a711471530011126`; first edge 5.3 ms before host UTC as received, which includes USB reply latency.

**Short-term drift.** 361 edges at 10 s intervals over 3,960.2 s (15:47:52Z–16:53:52Z), all `synchronized`. Host UTC minus RTC moved from −5.2 ms to +183.5 ms.

| Reference | RTC rate | Largest residual |
|---|---:|---:|
| Host UTC, whole run | −47.84 ppm (slow) | 3.2 ms |
| Host UTC, before / after the 16:41:29Z sync | −48.12 / −45.40 ppm | 2.7 / 1.7 ms |
| Host monotonic counter | −54.01 ppm | 8.6 ms |
| ESP32 `esp_timer` vs RTC | timer +68.16 ppm | — |

The RTC runs roughly 45–54 ppm slow against this host (about 4–5 s per day); the spread is the host references, which are not independently verified. That exceeds typical tuning-fork crystal tolerance, so the crystal load capacitance versus the 22 pF board capacitors and the default 7 pF CAP_SEL is a hypothesis to examine; the offset register (+63 LSB at 4.34 ppm) could correct about this much. No offset was written. One hour at one unrecorded temperature says nothing about aging or temperature behavior.

**Software restart.** `restart` at 16:54:29Z: boot read `synchronized` 0.72 s after reset; six edges over 25 s afterwards gave host − RTC 184.2–187.7 ms, continuous with the drift run.

**Invalid states.** Each poke was followed by the reported state and, except STOP set, a fresh `set` (first edges −5.8 to −6.3 ms).

| Injection | Raw after | State | Note |
|---|---|---|---|
| `poke 04 80` | `000000a700551630011126` | `synchronized` | OS did not set; the write cleared it and zeroed seconds. OS is hardware-set only on this part. |
| `poke 03 00` | `0000000012551630011126` | `unsynchronized` | Marker removed → Unverified |
| `poke 05 7a` | `000000a7147a1630011126` | `invalid` | Minutes 7Ah rejected |
| `poke 00 20` | `200000a716551630011126` | `stopped` | |
| `poke 00 00` | `000000a716551630011126` | `synchronized` | Counting resumed from the stopped value; a STOP pulse not followed by `set` is not detected afterwards |
| `poke 00 58` | `0000000080000001060100` | `oscillator-stopped` | Software reset: 2000-01-01 00:00:00, OS set, marker cleared |

**USB interruptions** (owner unplugged and replugged the cable).

| Test | Duration | Raw after | State | Panel |
|---|---|---|---|---|
| 1 | Not measured; owner estimate "~1 s", later noted a physical unplug takes longer | `0000000086000001060100` | `oscillator-stopped`, POR values (2000-01-01 00:00:06), marker cleared | Not observed |
| 2 | Port absent 16:58:14.388–16:58:16.449Z, 2.06 s (upper bound; includes USB detection and enumeration) | `000000a7a1581630011126` | `oscillator-stopped`, time and marker retained, 16:58:21 read at about 16:58:23 | `--:--` (owner) |

Test 2 shows a short interruption stopping the oscillator while the registers survive, so the trust marker alone would have accepted a time about 1–2 s late; the OS flag caught it. Longer interruptions were not run: the RTC supply only continues to decay, so they cannot retain valid time when 2.06 s did not. Every key-off will lose the time without a backup source.

**Backup decision (owner).** Options: fit a cell or capacitor to J2 within the documented 1.5–3.3 V, taking into account that 3V3 charges J2 through D3 and R32 (so a primary lithium cell is unsuitable, by inference); or fit nothing and keep the clock at `--:--` after each power-up until a trusted source (future phone sync) sets it. No part was bought or connected.

### Physical resources (2026-11-30)

The clock endurance image (1,123,536 B, SHA-256 `24CE3EDE9F9D4D4E8D545C46FBF0236A77ACE2F537AA09845A37593A227C3F9D`) ran 620 consecutive refreshed views over 619.015 s; `tools/verify_endurance.py` passed, including clock format, design label and layout checks. The RTC read `synchronized` at boot and `layout=0` on every view. Main a35d090's endurance image (1,113,536 B) was flashed the same day for a 70 s comparison; the 2026-11-29 [physical endurance](../display/physical-mfd.md) run is the 620-view reference.

| Metric | Main a35d090 | With clock | Note |
|---|---:|---:|---|
| Internal free heap, tick 0 | 73,939 B | 73,619 B | −320 B |
| Internal free heap range, 620 views | 73,939–88,635 B (2026-11-29) | 73,619–88,251 B | |
| Internal lifetime minimum | 48,384 B (2026-11-29) | 48,124 B | −260 B |
| Largest internal block | 31,744 B | 31,744 B | unchanged |
| Free PSRAM | 7,377,532 B | 7,311,588 B | −65,944 B: the boot log's PSRAM pool shrinks from 7168K to 7104K, one 64 KiB MMU page of code and rodata copied to PSRAM (`CONFIG_SPIRAM_FETCH_INSTRUCTIONS`, `CONFIG_SPIRAM_RODATA`). A probe build with the clock in Montserrat 16 gave the same figure. Not a runtime allocation; constant for the run. |
| Largest PSRAM block | 7,208,960 B | 7,208,960 B | unchanged |
| First dashboard refresh | uptime 716,191 µs, 1.257 s log, 50 ms | uptime 719,875 µs, 1.265 s log, 48 ms | about +4 ms; includes the boot RTC read |
| Refresh median / p95 / max, first 66 views: Cool, Warm, Instrument | 52/52/52, 52/52/54, 76/76/76 ms | 48/48/48, 48/48/50, 62/64/64 ms | Faster with the clock; cause not determined, not attributed to the clock |
| Refresh median / p95 / max, 620 views: Cool, Warm, Instrument | 50/56/58, 50/56/58, 76/80/82 ms (2026-11-29) | 48/54/56, 46/54/56, 62/68/68 ms | |

The interactive clock image (1,119,664 B, SHA-256 `A51D8FEE9EB78B1CC0A14E8BD7E4CD940CDEDC2DFD72D8E7D7E08B52BC9E89C1`) logged `shared I2C 400 kHz: ESP_OK`, a synchronized RTC at boot and the first dashboard at 1.261 s. During the owner's touch check, swipes produced 16 logged view changes during a 420 s capture, reaching 7 of the 9 face/mode combinations (Warm navigation and Warm hybrid were not visited), with no reset. The owner reported touch OK.

## Open limitations

- Zone and hour-format persistence and a rider-facing way to change them are not implemented.
- Phone synchronization protocol is out of scope.
- RTC_INT and the offset register are unused.
- Clock placement and fonts are candidates for owner review.
- Crystal tolerance, temperature behavior and long-term aging are unknown.
- Flashing firmware that writes the RTC without clearing RAM_byte could leave a stale trust marker. Use `poke 03 00` after such firmware.
