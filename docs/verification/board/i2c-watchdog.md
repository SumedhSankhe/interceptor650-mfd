# Interrupt-watchdog resets: cause and fix (#165)

Development board, 2027-01-01, ESP-IDF v5.5.6. The board reset now and then with `INT_WDT` on CPU 0, on rides and on the bench, in many builds.

**Cause.** A race in ESP-IDF's legacy I2C driver (`components/driver/i2c/i2c.c`), between the two cores:
1. A transfer ends. The interrupt handler, on core 0, wakes the waiting task and only then stores `I2C_STATUS_IDLE`.
2. A higher-priority interrupt on core 0 (the Bluetooth controller's is level 3) can hold the handler between those two steps.
3. Meanwhile the task, on core 1, starts the next transfer. The handler's late store then marks it as idle.
4. When that transfer raises its interrupt, the handler sees "idle", does nothing and does not clear it. It fires again at once, until the
   watchdog resets the board after 800 ms.

**Evidence from the crashes**
- `CD00428` (2027-01-01, decoded with the exact ELF): pending interrupt `A5 = 8` (`END_DETECT`), driver status `A8 = 2` (`I2C_STATUS_IDLE`), at the
  instruction that tests the status (`i2c.c:580`).
- All 29 `INT_WDT` dumps saved on the card up to 2026-12-15, from about ten builds, fit. 16 stopped in this handler with `A5 = 8` and the I2C registers' address in `A13`.
  The other 13 stopped in the interrupt dispatcher that calls it (`_xt_lowint1`, or just after it), with the handler's registers still in the window: pending
  interrupt 8 in `A9` in all 13, status 2 in `A12` in 11. In `CD00078`, checked with its exact ELF, `A11` is the address of `i2c_context`.
- The card's other four dumps are not watchdog resets: the three read are task stack overflows (`cts_bench`, `sys_evt`, `wifi`), a separate matter.

**Reproduced** with [`tools/bench/i2c_race`](../../../tools/bench/i2c_race/main/main.c): RTC reads from core 1 (read-only), the I2C interrupt on core 0, and after 15 s a
level 3 timer interrupt on core 0 that holds it for 60 us at random intervals, in place of the Bluetooth controller.

| Driver | Without the timer interrupt | With it |
|---|---|---|
| ESP-IDF's | 15 s, no reset | `INT_WDT` within 5 s, 3 of 3 starts; same `A5 = 8`, `A8 = 2` |
| corrected, first run | 15 s, no reset | 35 s, about 220,000 transfers, no reset, none failed |
| corrected, as committed | 15 s, no reset; 1 failed read in the first 5 s | 45 s, about 283,000 transfers, no reset, none failed |

With a fixed 157 us timer period neither driver reset: the transfers locked in step with the timer and never met the gap.

**Fix.** The build compiles a corrected copy of `i2c.c` that stores the status before it wakes the task (`firmware/waveshare/i2c_idle_fix.py` and `.cmake`). The
ESP-IDF file is not in this repository. The build stops if the file is not the expected one, so an ESP-IDF update needs a review here. The
disassembly of `live` shows the store before the call.

**`live` with the fix** (2,626,448 B, ELF `1c548eab9…`): starts, touch, IMU, RTC, phone clock and alerts work. The three IMU errors at start are also in
builds without the fix.

**`live` on the board**, phone and Vgate simulator linked, stationary. "Forced" adds a temporary level 3 timer interrupt on core 0 (holds of 60 us, or 50 to 300 us,
at random intervals, 60 s or 30 s after start). "Sensor on core 1" pins the IMU task there. These test builds are not in the repository.

| Build | Driver | Time | `INT_WDT` resets |
|---|---|---|---|
| as released, forced, 60 us | ESP-IDF's | 7 min | 0 |
| as released, forced, 50 to 300 us | ESP-IDF's | 4 min | 0 |
| sensor on core 1, forced, 50 to 300 us | ESP-IDF's | 2.5 min | 4, one of them 7 s after start, before the timer interrupt began |
| sensor on core 1, no added interrupt | ESP-IDF's | 8 min | 1, at 303 s |
| sensor on core 1, forced, 50 to 300 us | corrected | 20 min | **0** (429,000 IMU and 39,000 touch transfers, no timeout) |
| as released, forced, 60 us | corrected | 30 min | 0 |
| as released | corrected | 60 min | 0 (1,313,000 IMU and 119,000 touch transfers, no timeout; free memory steady; no link drop) |
| as released, plus the RE app fix (#235), 2,626,768 B, ELF `0d77abdcf…` | corrected | 4 h | 0 (5,214,000 IMU and 474,000 touch transfers, no timeout; free memory steady; no link drop) |

The first two rows show that a run of the ordinary build, even with the added interrupt, says little either way. The comparison that counts is the sensor task on
core 1. **Inferred:** in the ordinary build the IMU task may run on either core and is mostly on core 0, the interrupt's core, where the race cannot happen; other work
on core 0 moves it to core 1 now and then. That fits rare resets, but which core it ran on was not measured.

**Not verified:** a ride. Another cause of a blocked interrupt would still reset the board.

Build and run the bench image (the app goes to the `ota_2` slot; the board must be set to start it):

```
idf.py -C tools/bench/i2c_race -B <build dir> -D SDKCONFIG=<build dir>/sdkconfig [-DFIXED=1] build
```
