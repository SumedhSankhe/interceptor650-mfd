# live-nav: I2C interrupt-watchdog resets, bench bisect (2026-12-13)

Bench, owner present, 2026-12-13 Pacific (UTC times are 2026-12-14). Board: the bench unit, `live-nav` images written over USB to `ota_1` with otadata selecting `ota_1`; afterwards the board was returned to `factory` (`live`) between runs that crashed. Phone Bluetooth was off for every run, so there was no iPhone link; there was no Vgate link (the board was scanning for the adapter). No TripperDash++ client joined, so no video was decoded. The USB console was captured with DTR/RTS deasserted and timestamped with host UTC; logs are kept privately. Tracking: #210, #165.

## Symptom

`live-nav` `aeaf466` (PR #217) crash-looped about 20 times (SD log index 193 to 214) and entered maintenance mode by itself (three failed boots). Its core dump, decoded with gdb against a rebuild of the same commit (the original ELF was lost; the code is the same, the ELF hash differs by build time), stopped in `i2c_isr_handler_default` (`driver/i2c/i2c.c:565`) on the IDLE task, driver object at `0x3c26f218`. `live-nav` `1d15f8d` (the memory pass, which reinstalled the I2C driver with an IRAM-safe interrupt and its object in internal RAM) took `Interrupt wdt timeout on CPU0` 32 s after boot; its backtrace, decoded with addr2line against the exact ELF, runs from `i2c_ll_get_intr_mask` (I2C interrupt entry) through `_xt_lowint1` into the Bluetooth controller (`r_llm_le_adv_report_ind_duplicate_check` … `btdm_controller_task`). This is the signature of the ride resets in #165 (there: `btController` in `i2c_isr_handler_default`).

The `1d15f8d` boot logged `I2C probe: calloc(MALLOC_CAP_DEFAULT) external_ram=1`: a default-capability allocation does land in PSRAM on this image. Moving the I2C driver object to internal RAM did not stop the resets, so a PSRAM driver object is not the cause.

## Bisect

Each image was booted by an esptool reset, left running, and taken through the owner's swipe routine (every vertical screen several times in both directions, Telemetry pages, Speed to Radar and back, about 2 minutes). Every image is `1d15f8d` plus the one change listed; each was a clean build (`dirty: false`).

| Run | Change from `1d15f8d` | IMU sampler | I2C interrupt core | Result |
|---|---|---|---|---|
| base | none (`1d15f8d`, `LOG00215`) | core 1, priority 6, 100 ms timeout | core 0 | INT_WDT at 32 s (boot 06:09:18, panic 06:09:50 UTC) |
| A | IMU settings of `live` (`542f185`, `LOG00218`) | not pinned, priority 3, 20 ms | core 0 | no reset in 14.5 min, swipes included |
| B | 20 ms timeout only (`531fe6b`, `LOG00219`) | core 1, priority 6, 20 ms | core 0 | INT_WDT at 2 min 53 s (on Hybrid, after the swipes), then three more within about 20 s of each reboot and the automatic maintenance entry |
| C | B plus the shared I2C driver installed from a task pinned to core 1 (`323edcf`, `LOG00224`) | core 1, priority 6, 20 ms | core 1 | no reset in 11.8 min, swipes included |

`I2CSTAT` in A, B and C: `imu_err=3` logged at boot and flat afterwards, `imu_tmo=0`, `imu_lockfail=0`. Slowest IMU transfer (`imu_max_us`): about 1,840 µs in A, 530 µs in C.

## Reading

- The resets need the shared I2C interrupt on core 0, beside the Bluetooth controller, and become frequent when the IMU sampler is pinned to core 1 at priority 6. The 100 ms transfer timeout is not the trigger (B crashed with 20 ms). The mechanism is not established.
- With the interrupt on core 1 the core-1, priority-6 sampler ran clean. This is one run of about 12 minutes, not a soak and not a ride.
- `live` installs the shared I2C interrupt on core 0 (vendor `Touch_Init`). Whether moving it to core 1 removes the #165 ride resets is untested; it would be a separate change to `live`.

## Adopted in `live-nav`

`panel.c` (MFD_MAPNAV only): after `Touch_Init`, the shared I2C driver is deleted and reinstalled from a task pinned to core 1 with `ESP_INTR_FLAG_IRAM` (`CONFIG_I2C_ISR_IRAM_SAFE=y` in `sdkconfig.mapnav.defaults`). `CMakeLists.txt`: the sampler keeps core 1 and priority 6 and uses the 20 ms timeout. `live` is unchanged.

## Not covered

Phone link, Vgate link and video decoding were all absent; a longer soak, a cold power-on, the phone streaming video on Nav++, and a ride are still to do. Internal RAM on these images is still far below target (steady about 18 KB free, display DMA memory as low as 792 B); that is the next piece of work.
