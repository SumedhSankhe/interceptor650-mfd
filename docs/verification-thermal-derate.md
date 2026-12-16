# Thermal brightness derate (V1)

Status: implemented, built, host-tested. Nothing has run on the board.

## Owner decisions (2026-12-16)

- **Input:** the ESP32-S3 die temperature that `board_health.cpp` already reads (`chip_temp_c`, driver range 20 to 100 C), sampled once a second and averaged over 5 s (`kAverageWindowS`). The same sensor handle is used; no second driver. A failed read empties the window.
- **Trip:** when the averaged temperature reaches 60 C, brightness drops in one step to 25 %.
- **Recovery, only while the temperature is falling:** the level earned is set by the table below. Between 42.5 and 35 C the level is held at 80 %. Below 35 C it is 100 %.

| Average at or below | Level |
|---|---|
| 57.5 C | 33 % |
| 55.0 C | 41 % |
| 52.5 C | 49 % |
| 50.0 C | 56 % |
| 47.5 C | 64 % |
| 45.0 C | 72 % |
| 42.5 C (held to 35.0 C inclusive) | 80 % |
| below 35.0 C | 100 % |

  Above 57.5 C and below 60 C the earned level is 25 %. The table is the single constant `kRecovery` (plus `kTripDecic`, `kFullBelowDecic`) in [`firmware/include/mfd/thermal_derate.hpp`](../firmware/include/mfd/thermal_derate.hpp).
- **Never decreases except at the trip:** if the temperature rises partway through recovery the level is held; only reaching 60 C drops it to 25 % again.
- **Boot:** start at 100 %; if the first averaged reading is at or above 60 C, trip at once. A first reading inside the recovery band leaves the level at 100 %.
- **Sensor unavailable:** keep the current level and log it once; do not blank or guess. Minimum brightness is 25 %; the panel is never blanked.
- **Scope:** `MFD_THERMAL_DERATE` (default OFF, needs `MFD_HEALTH_LOG`) is on in `live` only. It is not in `live-nav`.

## What was chosen where the decisions were silent

- Samples are taken every 1000 ms by their own task (`thermal`, priority 1) because the health line's 10 s interval is too coarse for a 5 s window. The health task and the thermal task share the sensor handle through a mutex.
- The average is of the samples held so far until the window is full (first reading at boot is one sample).
- A first valid reading is always logged once as `reason=boot`, whatever the level.
- A trip is a single register write. Recovery steps fade over 1.5 s (30 writes, 50 ms apart, linear in the register value). A new trip during a fade starts from the value actually shown.
- Percent to register is linear: 25 % is 0x40, 100 % is 0xFF (`register_for_percent`). Perceived brightness is not linear in the register; retune the table by eye.
- Only register 0x51 (write display brightness) is used. No HBM, ACL or 0x53 bits are assumed. The CO5300 variant of the panel takes the same command in its init list; this is not verified.
- Panel IO discipline: `mfd_panel_set_brightness` (`panel.c`) takes the LVGL mutex (100 ms bound, then retried on the next 50 ms tick) before `esp_lcd_panel_io_tx_param`. Every flush runs in the LVGL task under that mutex, and the rotation build waits for its last strip before it returns, so the write cannot overlap a queued colour transfer. The command word is the same QSPI form the `esp_lcd_sh8601` driver builds in its own `tx_param` (opcode 0x02, command in bits 15..8; checked against the driver source in the build tree).

## Log line

One line per level change, to the console and so to the SD ride log, in the `health` task's style:

~~~text
THERMAL level=<pct> temp_c=<C.t|-> reason=<trip|recover|boot|sensor_lost>
~~~

`temp_c` is the 5 s average of the die temperature, one decimal (`-` when there is none). `reason=boot` is written once, at the first valid reading. `reason=sensor_lost` is written once when the sensor stops reading (the level in the line is the level kept); there is no line when it returns. Example shape (invented values): `THERMAL level=41 temp_c=55.0 reason=recover`.

## Datasheet limits for reference (not measured here)

- ESP32-S3R8: recommended ambient up to 65 C, 85 C with PSRAM ECC. The die sensor reads above ambient.
- SH8601Z panel driver: -40 to +85 C operating.
- Other board parts: 85 C or better.

## Commands run and results

Host (in the pinned `espressif/idf:v5.5.6` image, g++ 13.3.0, run from the repository root):

~~~text
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/thermal_derate_test.cpp -o /tmp/t && /tmp/t
  -> thermal_derate_test: ok   (exit 0)
g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include firmware/test/health_log_test.cpp -o /tmp/h && /tmp/h
  -> health_log_test: all passed   (exit 0)
~~~

The test covers: boot below, inside the band and above 60 C; steady climb to 60; trip then recovery through every step; a rise partway holds; re-trip; the exact boundaries 60.0, 57.5, 42.5, 35.0 (and 34.9, 57.6); the averaging window (drop-off, rounding, a lone spike); sensor loss (logged once, resume, never available at boot); level never below 25 or above 100; register mapping; fade endpoints; the log line.

Builds (`firmware/build.sh`, same container):

| Image | App size | Result |
|---|---|---|
| `live`, this branch | 2,556,032 B (0x270080), 81.3 % of the 3 MiB slot, 0x8FF80 B free | built |
| `live`, the commit before this change | 2,554,720 B | built |
| `live-nav`, this branch | 2,541,008 B | built (no `MFD_THERMAL_DERATE`; no earlier size taken) |

Delta for `live`: +1,312 B. The `board_health.cpp` sensor lock is compiled into every image that has `MFD_HEALTH_LOG`, including `live-nav`.

Other variants were not built.

## Not verified

- Nothing ran on the board: no flash, no console output of a THERMAL line, no brightness change seen.
- No on-bike data: the die temperature in a ride, and how often 60 C is reached, are unknown.
- The offset between die temperature and housing air is unknown.
- The percent-to-brightness mapping has not been checked by eye on the panel.
- Sunlight readability at 25 % is not checked.
- The 0x51 write while LVGL flushes was reasoned from the driver and `panel.c` code, not exercised; the effect of a lock wait on rendering is not measured.
- That the temperature sensor driver call is safe from two tasks without the added mutex was not checked; the mutex makes it moot.
- The CO5300 init path was not examined beyond reading `panel.c`.
