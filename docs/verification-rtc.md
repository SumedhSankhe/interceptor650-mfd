# RTC and rider clock qualification

Status 2026-11-30 (Pacific): hardware research, portable clock logic, simulator study and firmware builds are complete. **Physical RTC qualification has not started.** The board was reserved for the separate BLE qualification, so nothing was flashed or connected for this work. Issue #23; capability status in the [matrix](verification.md#current-waveshare-capability-matrix); decision record [ADR-013](adr/README.md).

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
| Behavior without USB | Not documented. See the hypothesis below. | **Not tested.** |

### Retention hypothesis (unverified)

Without a J2 cell, only C5 holds the RTC supply after USB removal, because D1 blocks the collapsing 3V3 rail. Ignoring diode leakage, 1 µF falling from about 3.1 V to the 0.9 V DS minimum at 220–450 nA lasts on the order of 5–10 s. Undocumented D1/D3/D4 leakage would shorten that. Expect the time to survive a software reset (USB stays connected) and to be lost after USB interruptions longer than a few seconds, leaving the DS oscillator-stop flag set. This is an estimate to test, not a result.

### Earlier factory observation explained

The factory application calls `PCF85063_set_tim_init()` at the start of `user_example()` and writes 2024-09-01 09:58:50 every boot (`examples/factory/components/user_app/user_app.c`). The photographed 2024/09/01 10:01:10 in the [USB record](verification-waveshare-usb.md) is that write plus 2 min 20 s of running. It says nothing about retention or drift. The ESP-IDF RTC example likewise writes 2024-08-20 14:12:50 at start.

### Vendor driver review

`components/pcf85063` reads Seconds through Years in one access, which the DS requires. It is not reused as is:

- Seconds bit 7 is labelled "VL" (the PCF8563 name). On this part it is OS, "clock integrity is not guaranteed". The flag is returned but every caller ignores it.
- Months bit 7 is treated as a 19xx century flag; DS Months bits 7–5 are unused.
- Setting writes registers without STOP, so the prescaler is not reset and the new time can be off by up to a second.
- Bus errors are logged and the buffer is decoded anyway; BCD ranges and 12/24-hour mode are not checked.
- The examples overwrite the time at startup.

The bus wiring and address are reused. Decoding and encoding moved into the portable [clock module](../firmware/include/mfd/clock.hpp) with host tests, and a small [driver](../firmware/waveshare/main/rtc.cpp) performs the transfers.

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

The candidate (not a production decision) puts the clock in the top-center header and moves the mock/design label to a footer line in diagnostic builds. Host Chromium checks of the three faces × three modes × two variants × five time states, including ECU-loss warnings, found no overlaps or circular-inset violations ([script](../simulator/design_gallery/clock_study.js), [contact sheets](../simulator/design_gallery/screenshots/clock)).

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
| Runtime internal heap, largest internal block, PSRAM, refresh duration, boot latency | Prior physical runs | **Pending physical run** | — |

`esp_idf_size --diff` attributes the interactive change to `libmain.a` (+7,169 B) and `liblvgl.a` (+20 B). An intermediate build with a separate Montserrat 12 footer label added 11,472 B of LVGL font data; the final build reuses Montserrat 16.

The normal builds add no task or timer. They make one 11-byte I²C read at boot, under the LVGL lock that already serializes touch reads, and keep one small static sample. Clock strings fit small-string storage, and the clock reuses the existing once-per-second mock render. A production renderer can use `ms_until_next_minute()` to refresh at most once a minute. The bench console (4 KiB stack) exists only with `-DMFD_RTC_BENCH=ON`. The interactive log now reports the largest free internal block, and the endurance log reports the RTC state and layout-conflict count.

The shared I²C bus is lowered from the vendor touch helper's 600 kHz to the DS 400 kHz maximum after touch initialization. Touch must be rechecked on the panel.

## Physical procedure (pending board release and owner approval)

Record date, host time-sync status (`w32tm /query /status`), room temperature if available, firmware SHA-256 and raw replies. Keep logs private and outside the checkout. Do not connect a backup cell.

1. Build in the pinned container with `idf.py -B build-rtc -DMFD_RTC_BENCH=ON build`. Flash only the app at 0x10000 over the matching partition table, following the [target README](../firmware/waveshare/README.md).
2. Communication and current contents: `python tools/rtc/bench.py PORT status`. Record state and raw registers before any write; the expected states are oscillator-stopped or before-minimum.
3. Trusted set: `python tools/rtc/bench.py PORT set`. Expect `after-set state=synchronized` and record the first-edge offset. A concurrent dashboard render can delay the set by tens of milliseconds. `edge` holds the display lock while it measures, so later samples are not delayed by rendering.
4. Advancement and short-term drift: `python tools/rtc/bench.py PORT sample --count 361 --interval 10 PRIVATE/rtc-drift-1.csv`, then `python tools/rtc/bench.py analyze PRIVATE/rtc-drift-1.csv`. Report the span, rate, residual and the ESP32 timer rate. Do not extrapolate an hour to long-term accuracy or temperature.
5. Software reset: `python tools/rtc/bench.py PORT restart`. Expect `synchronized`; confirm continuity with a short sample.
6. USB interruptions of about 1, 5, 15 and 60 s, 5 min and 30 min: record the duration with a stopwatch, then run `status`. If still synchronized, take edge samples to compare the offset. If not, record the state, then `set` again before the next duration.
7. Decide from step 6 whether ordinary key-off intervals need backup hardware. Present options to the owner; no purchase or connection without approval.
8. Invalid and uninitialized time: `poke 04 80` (OS flag), `poke 03 00` (marker cleared), `poke 05 7a` (invalid BCD), `poke 00 20` then `poke 00 00` (STOP), `poke 00 58` (software reset). After each, confirm the state and that the panel shows `--:--`, then `set`.
9. Restore the interactive build and photograph trusted `HH:MM`, 12-hour time and `--:--` in all three faces and modes. Run the endurance capture with `tools/verify_endurance.py`, which now also checks clock format, design label and layout conflicts. Record heap, largest block, PSRAM, refresh and first-dashboard figures against the [physical MFD](verification-physical-mfd.md) and [Wi-Fi](verification-wifi.md) baselines.

| Physical check | Result |
|---|---|
| RTC communication and raw read | NOT STARTED |
| Trusted set and continuous advancement | NOT STARTED |
| Short-term drift | NOT STARTED |
| Software-reset retention | NOT STARTED |
| USB-interruption retention by duration | NOT STARTED |
| Backup hardware needed | UNDETERMINED |
| Invalid and uninitialized handling on hardware | NOT STARTED |
| Panel clock placement, clipping and photographs | NOT STARTED |
| Touch at 400 kHz shared bus | NOT STARTED |
| Runtime heap, PSRAM, refresh and boot deltas | NOT STARTED |

## Open limitations

- Zone and hour-format persistence and a rider-facing way to change them are not implemented.
- Phone synchronization protocol is out of scope.
- RTC_INT and the offset register are unused.
- Clock placement and fonts are candidates for owner review.
- Crystal tolerance, temperature behavior and long-term aging are unknown.
- Flashing firmware that writes the RTC without clearing RAM_byte could leave a stale trust marker. Use `poke 03 00` after such firmware.
