# QMI8658 motion sensor: raw capture, first slice (#150)

Recorded 2026-12-06 (Pacific) for the first slice of issue #150, which the owner approved the same day as an exception to the hardware-validation freeze. **Host tests and the emulator only: no board was flashed, no serial port was opened, and nothing in this record is a measurement of the sensor.** What this slice adds: the sensor read by project firmware behind two build options that are off in `live`, and its raw data recorded to the SD card. Out of scope and not started: lean angle, acceleration or braking processing, crash detection, vibration analysis, anything on the display, mounting calibration, bias and scale measurement. The IMU row of the [capability matrix](verification.md#current-waveshare-capability-matrix) stays CONDITIONAL until board evidence exists.

## Sources

Every register address, bit position, code and scale factor in the firmware comes from one place, the Waveshare example driver, repository `waveshareteam/ESP32-S3-Touch-AMOLED-1.43` at commit `39154b69667ae35597c326768c9811de727f7e3f` (the commit `firmware/docker` pins), files `examples/esp-idf/03_I2C_QMI8658/components/qmi8658c/qmi8658c.h` and `qmi8658c.c`. The tree `firmware/build.sh` keeps (`examples/esp-idf/07_LVGL_Test/components`) does not contain that example, so the files were read from the same pinned commit with `gh api`. **The QST QMI8658C datasheet (Rev 0.6, 13 January 2021) was not used for the firmware; it was read afterwards, on 2026-12-06, for the rate analysis only** (it is not in the repository: it is marked do-not-distribute). Nothing below is taken from memory of the data sheet.

| Item | Value | Where in the vendor files |
|---|---|---|
| Registers | WHO_AM_I 0x00, revision 0x01, CTRL1 0x02, CTRL2 0x03, CTRL3 0x04, CTRL5 0x06, CTRL7 0x08, STATUS0 0x2E, timestamp 0x30–0x32, temperature 0x33–0x34, Ax…Gz 0x35–0x40 (16 bits each, low byte first) | `enum Qmi8658Register` (decimal there), `qmi8658_read_sensor_data`, `qmi8658_readTemp`, `qmi8658_read_timestamp` |
| Identity | WHO_AM_I must read 0x05 | `qmi8658_get_id` |
| Addresses | 0x6a (`QMI8658_SLAVE_ADDR_L`) and 0x6b (`_H`) | `qmi8658c.h`, `qmi8658_get_id` |
| CTRL2 / CTRL3 | range code `<< 4` \| output-rate code; bit 7 self-test (left clear) | `enum qmi8658_AccRange`, `qmi8658_GyrRange`, `qmi8658_config_acc/gyro` |
| Output-rate codes | 0 = 8000 Hz … 4 = 500, 5 = 250, 6 = 125, 7 = 62.5, 8 = 31.25 Hz (same codes for both sensors) | `enum qmi8658_AccOdr`, `qmi8658_GyrOdr` |
| Scale | accelerometer 16384, 8192, 4096, 2048 counts/g for ±2, 4, 8, 16 g; gyroscope 2048 … 16 counts/dps for ±16 … ±2048 dps; temperature raw/256 = °C | `ssvt_a`, `ssvt_g`, `qmi8658_readTemp` |
| Sensor enables | CTRL7 bit 0 accelerometer, bit 1 gyroscope | `QMI8658_ACC_ENABLE`, `_GYR_ENABLE`, `qmi8658_enableSensors` |
| Data ready | STATUS0 `& 0x03` | `qmi8658_read_xyz` |
| Init order | sensors off, CTRL2, CTRL3, CTRL5, sensors on, 1 ms | `qmi8658_config_reg`, `qmi8658_enableSensors` |

The tests check these values against the vendor's decimal register numbers and its `1<<14`… scale factors (`firmware/test/imu_test.cpp`).

**Values the vendor files give without a meaning, and one deliberate difference.** The vendor writes CTRL1 = `0x60 | INT1_ENABLE | INT2_ENABLE` (0x78). The files do not say what 0x60 means. The firmware writes 0x60 and leaves the two interrupt enables (0x08, 0x10) clear because INT (GPIO8) is not used; this is a change from the vendor's value and is untested on the board (see Not verified). CTRL5 is written 0x00 (both low-pass filters off), which is what the vendor's two configure functions leave when called with the filter disabled.

**Deliberately not done, because the sources give no safe account of them:** the vendor's soft reset (register 0x60), its on-demand gyroscope calibration (about 2 s, needs the unit still, and changes the bias the bench work is meant to measure), the CTRL8 write, the FIFO and the CTRL9 commands, self-test, and any conversion of the sensor timestamp (its unit is not stated, so it is logged raw).

**Address finding.** The vendor's example I²C helper (`I2C_writr_buff(0x6b, …)` in `qmi8658c.c`) uses 0x6b, while `hardware/README.md` and the USB bench record the sensor answering at 0x6a under the factory app. The firmware probes 0x6a first, then 0x6b, and records the address that answered in the log header and the console. Which one the board uses under project firmware is not verified.

## What was chosen

| Setting | Value | Why |
|---|---|---|
| Accelerometer range | ±8 g (4096 counts/g, 0.244 mg per count) | The vendor's own default pair (`qmi8658_config_reg(0)`). No measurement of the motorcycle exists to justify a narrower range, and headroom avoids clipping while the signal is unknown. |
| Gyroscope range | ±1024 dps (32 counts/dps, 0.031 dps per count) | Same: the vendor default. Resolution is ample for later lean-angle work; the range is wide enough that a tip-over would not clip. |
| Output rate | 125 Hz, both sensors | The vendor's table has no 100 Hz; 125 Hz is the entry nearest the 100 Hz in #150 (the vendor's own default is 250 Hz). It halves the 250 Hz volume while keeping a 62.5 Hz Nyquist limit, enough for the first uses (acceleration, lean, event timing). **It is not enough for engine vibration** (see Log size); that is a later owner decision. |
| Filters | off | The raw record should show what the sensor produced; filtering can be done offline. |
| Sampling | one task, polled every 4 ms (twice per output period) | The sensor and the MCU clocks are not synchronised; one poll per period would sooner or later skip a sample. The cost: if reading the data does not clear the ready flag, the extra poll logs a re-read of the same sample (see Not verified). |

Range and rate are `Config` in `imu.hpp`; changing them is one line, and the log header records what was written and what read back.

## Bus design

The shared bus (port 0, GPIO47/48, 400 kHz, set in `panel.c`) is unchanged and stays at 400 kHz. Today the only serialization is the LVGL lock: the touch callback runs inside it and the RTC callers hold it (`rtc.hpp`). Sampling an IMU at 125 Hz under that lock would add 125 lock acquisitions per second to the rendering path, so the sampler does not take it.

- A bus mutex (`i2c_bus.h`, `i2c_bus.c`): `mfd_i2c_lock(timeout_ms)` / `mfd_i2c_unlock()`. The touch callback takes it around `getTouch` (20 ms wait; on timeout that poll reports "released"), every RTC function takes it around its transfers (50 ms wait; on timeout it returns `ESP_ERR_TIMEOUT`; `rtc_set` holds it for its whole stop, write, release sequence), and the IMU's bus adapter takes it around each transaction (20 ms wait).
- Lock order: a caller holding the LVGL lock may then take the bus lock; the IMU task takes only the bus lock and never the LVGL lock, so there is no cycle. The mutex is not recursive; `rtc.cpp` uses an unlocked internal helper where one public call used to call another.
- **Without `MFD_IMU` the three functions are inline no-ops** (`lock` returns true), so `live` and every other image keep the LVGL lock as their only serialization. Evidence below.
- Wire time, calculated (not measured): at 400 kHz a byte with its acknowledge is 9 bits, 2.5 µs per bit. A status read is 4 bytes plus start and stop, about 98 µs; the 17-byte burst read is 20 bytes, about 458 µs. At 250 status polls and 125 bursts a second that is about 82 ms per second, 8.2 % of the bus, plus driver overhead. Touch reads every LVGL input poll and the RTC reads at boot and on demand use far less. Whether this delays touch is a bench measurement.

## Provider

`include/mfd/imu.hpp` (portable, no RTOS, rendering or logging; time is an argument):

- `RawSample`: six `int16` counts, the 24-bit sensor timestamp and the temperature count, kept exactly. `decode_burst` decodes registers 0x30–0x40.
- Conversion to units is separate: `to_g(counts, AccRange)`, `to_dps(counts, GyrRange)`, `to_celsius(counts)`, using the cited scale factors. It needs the range, which the log header and `Config` carry.
- `Monitor` holds the state. **Missing**: no sample since boot (the probe failed, or nothing read yet). **Ok**: the newest sample is at most 10 output periods old (80 ms at 125 Hz; a design choice, not a measured limit). **Stale**: a sample was taken but none for longer than that. A Stale or Missing reading still carries the last real sample (all zero while Missing); callers must test the state first.
- `Provider` is the poll interface; `Qmi8658` is the register-level driver over an abstract `Bus`; `MockProvider` produces deterministic synthetic samples with `source() == Mock` and can be told to fail or drop out. The driver never configures a part whose WHO_AM_I is not 0x05.

Firmware (`MFD_IMU`, `imu_task.cpp`): the task probes at boot (three attempts per address, retried three times 200 ms apart, because the sensor's power-up time is not in the sources used), prints `imu: probe ok address=… who_am_i=… revision=… … verified=…` or `imu: state=missing …`, then samples. If the sensor does not answer the task ends and the image runs as before. It prints `imu: state=…` on a state change and a status line every 60 s; nothing is shown on the display.

## Raw log

`MFD_IMU_LOG` (needs `MFD_IMU` and `MFD_SD_LOG`; `imu_log_task.cpp`) writes `/LOGS/LOGnnnnn.IMU`, next to the boot's `LOGnnnnn.TXT`. It does not touch `sd_log.c`: it waits for the text log to be active, takes the highest `LOGnnnnn` index in `/LOGS` (this boot's text log; `sd_log.c` numbers the next file from the highest index of any name, so they stay paired), and creates no file if no sensor answered. `sd ls` lists it and `sd get LOGnnnnn.IMU` sends it, unchanged. The ring between the sampler and the writer holds 256 samples (2 s); if the card stalls longer, samples are dropped, counted, and reported in the next block. Data is flushed and synced every 2 s, like the text log.

**Format** (defined in `include/mfd/imu_log.hpp`): a text header of `key=value` lines ending with `data=blocks`, then binary blocks of 25 samples (200 ms at 125 Hz). A block is a 17-byte header (sync 0xA5, count, block number, host milliseconds, first and last sensor timestamp, temperature, samples lost before it), the samples as `i16` little-endian ax, ay, az, gx, gy, gz (12 bytes each), and a CRC-16/CCITT-FALSE. The header records the format version, the address, WHO_AM_I and revision as read, range and scale (`acc_range_g`, `acc_lsb_per_g`, `gyr_range_dps`, `gyr_lsb_per_dps`), `odr_hz`, the five control registers as read back, `config_verified`, the block and sample size, the axis note (`sensor_frame,mounting_not_calibrated`) and the app version. Raw counts are stored; physical units are computed from the header, never stored.

**Size.** Plain text at 100 Hz is about 20 MB per hour (an estimate made when this slice was scoped, about 55 bytes a line), against about 10 MB for today's whole log. The binary block is 319 bytes per 25 samples, 12.76 bytes per sample (5.7 % overhead for sync, timestamps, CRC and loss counting):

| Output rate | Bytes per second | MB per hour (10^6) |
|---|---|---|
| 31.25 Hz | 399 | 1.44 |
| 62.5 Hz | 798 | 2.87 |
| **125 Hz (chosen)** | **1,595** | **5.74** |
| 250 Hz | 3,190 | 11.48 |
| 500 Hz | 6,380 | 22.97 |

Alternatives considered and not taken: a lower logged rate with min/max per window (smaller, but loses the waveform that every later idea is to be developed from); a compressed form such as deltas with variable-length integers (it could well halve the volume, but nothing says how compressible real data is, and it adds a decoder that must be right; it can be added behind the format version once a real log exists); a text form (above). Engine vibration of a parallel twin lies well above 62.5 Hz at running speed, so a vibration study needs 500 Hz or more, about 23 MB per hour with this format; that is a separate decision.

The decoder is `tools/imu/decode_imu_log.py`: it converts with the file's own header scale, reports CRC failures, skipped blocks, samples the board dropped, the host-time rate against the declared rate and identical consecutive samples, and writes a CSV on request. `tools/bike/fetch.py` downloads the file with the others, but its `--latest` option takes the newest name, which sorts to the `.TXT`: fetch without it.

## Results

### Host tests

Run in the project's pinned image (`mfd-idf:dev`, the same ESP-IDF v5.5.6 container as the builds, g++ of Ubuntu 24.04) with `g++ -std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include`:

| Command | Result |
|---|---|
| `imu_test` | `imu_test: ok` |
| `imu_log_test` | `imu_log_test: ok` |
| every test in `firmware/test` (28 files, including the two above) compiled with the flags above and run | all passed |
| `python3 -I -m unittest discover -s tools/imu -p "test_*.py"` | 18 tests, OK |
| `python3 -I -m unittest discover -s firmware -p "test_*.py"` | 35 tests, OK (includes the variant table and manifest tests) |

What they cover: register constants against the vendor values; the 17-byte burst decode; the scale factors at every range (full scale times scale is exactly the 16-bit range) and unit conversion; the missing, ok and stale monitor, including that stale follows the output rate; the driver's exact write sequence over a fake register-file bus, the probe at 0x6a and 0x6b, an unknown WHO_AM_I never configured, no write to the reset, CTRL8 or CTRL9 registers, polling (no data, either ready bit, bus error); the mock provider, deterministic and with failures and dropout; the encoder and block decoder round trip including partial blocks, loss saturation, block-number wrap, and rejection of every single flipped bit; the sample ring (full ring drops and counts, never overwrites, wraps); a golden block whose bytes were produced by an independent Python encoder and are checked by both the C++ encoder test and the Python decoder test. The fake bus is a register file, not a model of the part.

### Emulator

Which emulator models what: the [virtual-targets record](verification-virtual.md) already states that Espressif QEMU has no I²C controller on the ESP32-S3 (transfers time out) and that esp-emu has an I²C master with register-file devices only when given `--i2c-dev`, with an absent address NACKing. Neither models a QMI8658 or any device at 0x6a by default. Images: `qemu-imu`, the QEMU endurance image plus `MFD_IMU`, built by `firmware/build.sh qemu-imu`; baseline `qemu-endurance` built from `main` (`7e4dca2`). esp-emu v1.3.0 (SHA-256 `b4b7a4b5…feac2`, checked), QEMU `esp_develop_9.2.2`, both through `firmware/virtual/espemu_run.sh` and `qemu_run.sh` in the pinned container with no network and no devices.

| Run | Result | File |
|---|---|---|
| esp-emu, no device at 0x6a, 60 s | Boots. `imu: state=missing no device answered at 0x6a or 0x6b; image continues without it` at 888 ms. `clock: rtc=bus-error error=ESP_FAIL` as on `main`; the 60 per-tick `labels=` lines are identical to `main`'s (same checksum); 61 refreshes each. The log differs from `main`'s only in compile time, image segment sizes, the heap start address and the one `imu:` line. Free internal heap at tick 1: 96,963 B against 97,323 B on `main` (the finished task's stack; the 125 Hz ring exists only with `MFD_IMU_LOG`). | `docs/evidence/2026-12-06-imu/espemu-qemu-imu-console.txt` |
| QEMU, no controller, 60 s | Boots. `imu: state=missing …` at 2,418 ms (each transfer waits out its timeout). `clock: rtc=bus-error error=ESP_ERR_TIMEOUT` as on `main`. 58 ticks each; one of the first 55 `labels=` lines differs from `main`'s (tick 19, the mock timeline's phase against QEMU's unsynchronised clock; not an IMU effect), the log otherwise differs only as above. | `qemu-qemu-imu-uart.txt` |
| esp-emu with a register file at 0x6a (`--i2c-dev 0:0x6a,fill=0,reg=0x00=0x05,reg=0x01=0x7c,reg=0x2e=0x03,reg=0x39=0x00,reg=0x3a=0x10`), 75 s | **An emulator model of a register file, not the sensor.** `imu: probe ok address=0x6a who_am_i=0x05 revision=0x7c acc=+-8g gyr=+-1024dps odr=125Hz verified=1 ctrl1=0x60 ctrl2=0x26 ctrl3=0x66 ctrl5=0x00 ctrl7=0x03`, then `state=ok`. The file stores writes, so the read-back matched. Because the model's STATUS0 is a constant 0x03, every 4 ms poll finds data: 15,001 samples in 60 s (250 a second), which shows the polling rate and the "re-read" case, not a sensor rate. The RTC still reads as a bus error; touch is not polled in the emulator image. | `espemu-qemu-imu-regfile-console.txt` |

What the emulator does not show: the real part's answers, the logging path (the emulator images have no SD card, so `MFD_IMU_LOG` is covered by the host tests and the build only), touch behaviour (the virtual panel image skips touch polling), real bus timing or any contention. The comparison with `main` is the record that an IMU-less run changes nothing visible; it is not a timing comparison.

### Builds

`firmware/build.sh live live-imu qemu-imu`, from a clean checkout at `85e688e94665a1019798008beefa371aa62aa4dd` (`dirty: false`, version `v0.1.0-26-g85e688e94665`), container `interceptor650-mfd-idf:ctx-a6b159735be447f3`, ESP-IDF v5.5.6, vendor commit `39154b6`. The `main` baseline is `7e4dca2`, built the same way (version `v0.1.0-23-g7e4dca202cce`).

| Image | App size (B) | App SHA-256 | Notes |
|---|---|---|---|
| `live` at this commit | 2,343,248 | `b89aaf3238009aeb88aec8b28fbce09b01617442ffb4b3f06559d714aa61aabb` | `sha256_excluding_build_time` `2027e53c…b549` |
| `live` at `main` `7e4dca2` | 2,343,248 | `513d13db38e021183a83b6f86de4d056e04f538cd7f9a4e6ba9d249446c4bf44` | `sha256_excluding_build_time` `1bc27601…baaf` |
| `live-imu` (`MFD_IMU`, `MFD_IMU_LOG`) | 2,349,888 | `0f27da906df1ec2397da63ed2b49cebddc8a84665fdcf45131bf12685a4c3a7b` | **+6,640 B (+0.28 %) over `live`**; 74.7 % of the 3,145,728 B application partition |
| `qemu-imu` | 975,152 | `cfb849c053b35b5c3b72dbf588d30a9c9325d8d4c50e6cc002282b9c27d5297b` | emulator only; +4,000 B over `main`'s `qemu-endurance` (971,152) |

The app SHA-256 changes on every rebuild (compile time is embedded); the manifests are in `firmware/waveshare/builds/<variant>/mfd-build-manifest.json` (not committed). `live-imu` adds static RAM: the 256-sample ring (about 6 KB), the 3 KB encoder buffer, a 4 KB file buffer and two task stacks (4 KB each) are the largest; the internal-heap floor under `live-imu` is not measured.

**`live` is unchanged in behaviour; its bytes are not identical.** `live` at this commit and at `main` have the same size, the same `sdkconfig` SHA-256 (`687658c4…730e9b`), and symbol tables whose 6,838 uniquely named symbols all have the same sizes. Compared instruction by instruction (`objdump -d` of both ELFs, 295,288 lines each), exactly 18 instructions differ, every one a `movi` of a constant between 0x10a and 0x28e: the source line numbers that `assert` and `ESP_ERROR_CHECK` embed in `panel.c`, moved by the lines added there (4 near the top, 9 after the touch callback). Other differences are the version string, build time and digests. The no-op lock calls compile away. This is a reading of the disassembly, not a bench result.

### Bench results (2026-12-06, owner-authorised; board on the desk, still)

Measurements first, hypotheses marked as such. `live-imu` built at `ee32185b404d` (clean; the version string `v0.1.0-30-gee32185b404d`; app 2,854,256 B, SHA-256 `363cd042…8d54`) was written to `ota_1` (0x800000) only, with esptool 5.7.0, hash-verified. `ota_1`, `nvs` and `otadata` were backed up first outside the repository. The board's `otadata` was blank, so it booted `factory`; a valid `otadata` entry selecting `ota_1` (sequence 2) was written to make `ota_1` boot. Console captured without toggling DTR/RTS. Raw captures are kept privately; the decoded summary below is from `LOG00027.IMU`.

**Measured**
- Probe: `imu: probe ok address=0x6b who_am_i=0x05 revision=0x7c acc=+-8g gyr=+-1024dps odr=125Hz verified=1 ctrl1=0x60 ctrl2=0x26 ctrl3=0x66 ctrl5=0x00 ctrl7=0x03`. The sensor answered at **0x6b**, not 0x6a, with the CTRL1 = 0x60 configuration (no interrupt enables) and no soft reset; all five registers read back as written.
- Rate: 13,350 samples in 120.3 s of host time = **110.8 Hz, not the declared 125 Hz**. Zero repeated samples, zero block-number gaps, zero samples dropped by the board, zero CRC failures, zero bus errors (`imu: status state=ok samples=6642 errors=0` at 60 s). The sensor's own timestamp advanced exactly 1 count per sample. So reading the data does clear the ready flag, and every sample the sensor produced was logged.
- Static readings, 13,350 samples, converted with the header's scale: mean ax −0.0103 g, ay −0.0041 g, az −1.0224 g; acceleration magnitude mean 1.0224 g (min 1.0135, max 1.0296); gyro mean gx −0.006, gy +0.987, gz −0.227 dps (standard deviations 0.077, 0.080, 0.256); one excursion of −18.7 dps on gz, 6 samples above 2 dps in magnitude. Sensor temperature 34.3 to 36.4 °C over the capture.
- Log: 170,761 bytes for about 125 s on the card, `sd get` and the decoder worked over USB with `tools/bike/fetch.py`'s `Board` class (no new setup). SD write errors 0, slowest write 5 to 8 ms (`health` lines).
- Memory (`health` lines at about 25 s, internal heap): `live-imu` free 61,607 B, low-water 18,460 B; `live` from main at 3558092 free 96,147 B, low-water 40,864 B; `live` from main at `c28155c` free 87,587 B, low-water 40,500 B. PSRAM free is the same (about 5.45 M). Different builds, so the difference of 26 to 35 KB free and about 22 KB of low-water is not a clean A/B, but it is larger than the static additions estimated above (about 23 KB). No CPU figure was taken.
- A first run of the same image overflowed the 4 KB stack of the `imu_log` task (`***ERROR*** A stack overflow in task imu_log`, panic reset); the header buffer was moved off the stack and the stack raised to 6 KB, and the run above is after that fix (no overflow in 110 s).
- Restore: `ota_1` and `otadata` rewritten from the backups, verified (`ota_1` hash `c2ecbe2f…c3682`), and the board boots `factory` (`v0.1.0-25-gc28155c56b8b`) with `health` lines, as found. `nvs` was never written by esptool; its contents differ from the backup because the running app writes it.

**Touch with the IMU polling (second bench run, 2026-12-06, owner touching and swiping the screen).** Same image, written to `ota_1` again, restored afterwards as before. During about 100 s of handling the display mode changed 27 times (`mfd: step=… mode=` runs 0, 1, 2, 3 and back), so touch worked. In that boot: `imu: state=ok` with no state change, no panic, no stack overflow, no I²C or RTC error lines, `sd_werr=0`, slowest SD write 10 ms. `LOG00029.IMU` (11,800 samples, 106.3 s): 110.80 Hz, no gaps, no repeated samples, no board drops, no CRC failures, the same rate as the still run. Internal heap low-water 18,548 B. This shows no touch or IMU fault at this level; it does not measure touch latency or frame times, and the bus conflict case (a touch poll landing on a transaction) is not observable in these logs.

### Rate analysis (2026-12-06, from the two bench logs above; no new board run)

Source: QST *QMI8658C Datasheet*, Rev 0.6, 13 January 2021 (marked advance information; Waveshare's hosted copy, SHA-256 `5518afa3…a305`, kept outside the repository). From it: CTRL2/CTRL3 output-rate code `0110` selects 125 Hz (as the vendor driver's code 6 does); the rate tables carry the note that all frequencies are ±5 % and synchronized to the gyroscope oscillator; STATUS0 data-available bits mean "no updates since last read"; the 24-bit timestamp is incremented by one for each sample set. The revision register's datasheet default is 0x79; the board reads 0x7c.

**Measured.** The sensor's own timestamp counts sample sets, so counts per second of host time is the sensor's data-ready rate independent of polling and logging. Across the first and last block of each log: `LOG00027.IMU` 110.802 counts/s (least-squares slope 110.803), `LOG00029.IMU` 110.801 (110.800). Over 10-block windows the mean is 110.80 and the standard deviation 0.05 in both, minimum 110.62 and maximum 110.82. Inside every block the timestamp steps by exactly 1 per sample, and between blocks no counts are skipped (0 in 1,006 block joins). The two runs are separate boots at 34.3 to 36.7 °C and agree to 0.001 Hz. The host clock is the ESP32's `esp_timer` (crystal based).

**Conclusions from those measurements.** The poll loop (every 4 ms, 250 polls a second) and the logger are not the limit: no sample set the sensor made was missed or dropped, so the logged rate equals the sensor's rate. The sensor produces 110.80 sample sets per second at ODR code `0110`, 88.6 % of 125 Hz, a deviation of −11.4 %, outside the datasheet's ±5 % note (typical values at VDD = VDDIO = 1.8 V, 25 °C; the board runs at its own supply and 35 °C).

**Hypotheses, not measured.** The part's internal oscillator on this unit runs low, or its divider is not exactly the nominal ratio; the rate may scale with ODR code (110.80 × 2 = 221.6 Hz at code 5), or may not. Whether it moves with supply or temperature beyond the 2.4 °C seen here is unknown. A repeat at another ODR code, which this branch does not do, would show whether the factor is constant; it needs a configuration change and the owner's decision. Nothing was changed: the configured rate stays at code `0110`, and the log header's `odr_hz=125` is the configured value, not the measured one. Any use of the log's time axis must use the measured 110.80 sets/s (or the host time stamped on each block), not 125.

### Six-position static runs (2026-12-06, owner placing the board; `LOG00031.IMU`)

One continuous log, 53,625 samples over 483.9 s (no damaged blocks, no gaps, none dropped). The owner held the board screen up, screen down and on four edges (12, 3, 6 and 9 o'clock at the top) for about 40 s each, propped by hand against a support. The log was split into stationary stretches automatically (1 s windows with accelerometer standard deviation under 0.004 g, magnitude within 0.06 g of 1 g and low gyro rate), grouped by which sensor axis carried gravity. Units are the header's scale (4096 counts/g, 32 counts/dps). Readings in g are accelerometer output on that axis with that axis pointing up (+ means the output read +1 g).

| Axis up | Seconds | ax (g) | ay (g) | az (g) | \|a\| (g) | gx (dps) | gy (dps) | gz (dps) | Temp (°C) |
|---|---|---|---|---|---|---|---|---|---|
| Z− (screen up, start) | 3–21 | −0.0073 | −0.0048 | −1.0222 | 1.0223 | −0.087 | +0.785 | −0.216 | 34.4 |
| Z+ (screen down) | 51–95 | −0.0196 | −0.0244 | +0.9954 | 0.9959 | +0.000 | +0.418 | −0.246 | 34.2 |
| X− | 124–152 | −0.9968 | +0.1568 | −0.0043 | 1.0090 | −0.075 | +0.529 | −0.265 | 33.4 |
| Y− | 167–212 | −0.0231 | −1.0105 | −0.0128 | 1.0109 | +0.021 | +0.415 | −0.226 | 32.9 |
| X+ | 264–296 | +0.9852 | −0.1032 | −0.0920 | 0.9948 | −0.072 | +0.698 | −0.195 | 32.9 |
| Y+ | 341–375 | +0.0213 | +0.9885 | +0.0178 | 0.9889 | −0.080 | +0.627 | −0.233 | 33.1 |
| Z− (screen up, end) | 396–482 | −0.0045 | −0.0093 | −1.0219 | 1.0220 | −0.162 | +0.758 | −0.224 | 33.2 |

Other stationary stretches of the same poses agree: X− at 107–118 s (−0.9933 g, with the board still settling, gyro standard deviation up to 1 dps), X+ at 238–254 s (+0.9882 g) and 306–321 s (+0.9796 g), Y+ stretch at 380 s too short. A second screen-up stretch at 31–42 s was tilted (ax +0.060, ay +0.078 g) with the board being handled (gyro standard deviation 0.95 dps) and is excluded below. Per-run standard deviations at rest are 0.0005 to 0.001 g (accelerometer, flat poses) and 0.07 to 0.10 dps (gyro, flat poses); on the propped edge poses they are larger (up to 0.011 g and 1.0 dps), which is the support moving, not the sensor.

**Accelerometer bias and scale from the ± pairs** (bias = (plus + minus)/2, scale = (plus − minus)/2 per 1 g; screen-up runs averaged, the handled stretch excluded):

| Axis | Plus reading (g) | Minus reading (g) | Bias (g) | Scale (ideal 1) |
|---|---|---|---|---|
| X | +0.9843 (3 stretches) | −0.9951 (2 stretches) | −0.0054 | 0.9897 |
| Y | +0.9885 | −1.0105 | −0.0110 | 0.9995 |
| Z | +0.9954 | −1.0221 (2 runs) | −0.0133 | 1.0087 |

**How far to trust these.** The edge poses were propped by hand and are tilted: the off-axis components reach 0.09 to 0.17 g (the X− pose has ay +0.157 g, about 9°), and the support moved. A tilt of θ lowers the dominant-axis reading by 1 − cos θ (1.2 % at 9°), so the X and Y scales and biases carry a systematic error of about that size and the X and Y figures are rough; the Z figures, from flat poses on the desk, are the cleanest. Single runs, one pose each (Y, and Z plus), so no repeat spread exists. The magnitude of the acceleration vector differs between poses (0.989 to 1.022 g), which a single scale and bias per axis only partly explains; it was not fitted further. This is the six-position check the issue asked for in a reduced form: it is not a calibration and no correction is applied anywhere.

**Gyro bias per run** is in the table. gx −0.16 to +0.02 dps, gy +0.42 to +0.79 dps, gz −0.27 to −0.20 dps across poses at 32.9 to 34.4 °C; the earlier still run read gy +0.99 dps at 35 to 36 °C. The same pose gave gy +0.785 dps at the start and +0.758 dps at the end of the log (screen up). Sensor temperature fell from 34.4 to 32.9 °C during the run as the board was moved around (it is warmed by the board electronics). Hypotheses, not measured: gy bias depends on temperature and on orientation (g-sensitivity) and the two cannot be separated from these runs, and the board's warm-up state differs between the desk runs.

**Orientation fact for the mount.** With the screen up the board reads az ≈ −1.02 g, so the sensor's +Z axis points out of the back of the board (down when the screen is up). The X and Y axes' placement on the round board (which edge each points to) was not recorded against the 12, 3, 6, 9 o'clock positions, only their sign against gravity; the order the owner used is above, but the log carries no marks.

**Hypotheses, not measured**
- Gyro bias of about 1 dps on y and 0.2 dps on z is the sensor's offset at rest; the −18.7 dps spike on z could be the desk or handling. Unknown without repeats.
- The 2.2 % excess of the acceleration magnitude over 1 g is scale or offset error or local gravity; not separated here.

**Not done on the bench** (listed in the lists below): the real adapter and phone, frame times, touch latency, vibration.

### Adapter coexistence, CPU, heap and the 67-minute run (2026-12-06/07, owner-authorised bench runs)

Method: each image written to `ota_1` only (temporary `otadata` entry), the board on the desk and still, the OBD adapter simulator `tools/obd/vgate_sim.py` on the PC, console captured without DTR/RTS toggling. `live` and `live-imu-cpu` ran 7 minutes each; `live-imu` ran 4,000 s. Raw console captures and the card files are kept outside the repository (they contain the machine's BLE addresses).

**Adapter link and CPU/heap, short runs (7 min each).**

| | `live` (`c28155c`) | `live-imu-cpu` (`85949ce`) |
|---|---|---|
| OBD link | up once, no timeouts, no desyncs, no drops | same |
| Free internal heap in steady state (mean of `health` lines) | about 81.5 KB (lowest 79.0 KB) | about 49.2 KB |
| Internal-heap low-water (lifetime) | 40.5 KB | 10.1 KB |
| `imu` task CPU | – | 30 per mille of one core (3.0 %) |
| `imu_log` task CPU | – | 4 per mille of one core (0.4 %) |
| Idle share, core 0 / core 1 | not measurable (see below) | 91.8 % / 97.5 % |
| Stack bytes left, `imu` / `imu_log` | – | 1,212 of 4,096 / 3,092 of 6,144 |
| Samples dropped, `imu` errors | – | 0, 0 |

Limits: `MFD_RESOURCE_MONITOR` is refused beside `MFD_OBD_PHONE`, so there is no `live` image with run-time statistics and no idle-share baseline for plain `live`. `live-imu-cpu` also carries the run-time-statistics code, so its heap difference from `live` overstates the cost of the sensor code alone; the comparison without it is the long run below against `live`.

**Long run, `live-imu` with the simulator, 4,000 s of console (`LOG00034.IMU`; decoder summary in `docs/evidence/2026-12-06-imu/long-run-decode-summary.txt`).**

- Log: 18,365 blocks, 459,125 samples, 5,858,850 bytes, host time span 4,143.2 s. Damaged regions 0, block-number gaps 0, samples dropped by the board 0, CRC failures 0. Block interval from the host clock: median 224 ms, maximum 264 ms (25 samples at 110.8 Hz is 225.6 ms), no interval above 500 ms. Mean rate 110.81 Hz, the same as the short runs. Identical consecutive samples 11 of 459,124 (about 2.4 per 100,000).
- Size: 5,858,850 B over 4,143.2 s is 5.09 MB per hour. The calculation at 125 Hz is 5.74 MB per hour; scaled by the measured 110.8/125 it is 5.09 MB per hour. The size follows the measured sample rate, not the nominal one.
- Sensor and writer: `imu: state=ok`, `errors=0` in every one of the 66 status lines to 3,961 s; `imu_log: dropped_total=0`; no I²C error, panic or stack-overflow line in 79,039 console lines. `sd_werr=0` in all 399 `health` lines; `sd_wslow_ms` median 8 ms, maximum 69 ms (the slowest write of that 10 s window); no trend over the run.
- Stack bytes left at the end: `imu` 1,004 (the figure was 1,212 in the 7-minute run, so it is not final after 7 minutes), `imu_log` 2,948 of 6,144, OBD task 3,436. Both IMU tasks have headroom; `imu` has the least, about 1 KB of 4 KB.
- Heap: free internal heap about 63 KB at 15 s, 60.7 KB at 11 min, then 52.5 to 53 KB from about 22 min to the end (median 57.6 KB over the run, lowest 52.5 KB). The lifetime low-water of 10,352 B was set in the first 4 s, at the BLE link-ready line `VGATE mem phase=ready int_free=28603 int_min=10352`, before the first dashboard; it did not fall afterwards. Against `live` at the same point (low-water 40.5 KB, steady state about 81.5 KB) `live-imu` has about 24 KB less steady free heap and a 30 KB lower boot low-water. The step at about 22 min is not explained. Hypothesis, not tested: the boot low-water is the transient of BLE bring-up while the sampler and writer stacks, buffers and ring already hold their memory.
- Sensor temperature (per block) 32.4 to 36.4 °C; the `chip_temp_c` of the ESP32 in `health` lines 34.9 to 37.9 °C.
- Gyro bias against temperature, from the 18,297 blocks whose gyro standard deviation is below 0.5 dps (68 blocks were disturbed, starting at about 920 s into the file, by the board being handled; the owner's actions during the run were not logged): means by 0.5 °C bin run from −0.16 to −0.07 dps (x), 0.74 to 0.81 dps (y) and −0.26 to −0.24 dps (z). Linear slopes against temperature: x +0.016, y −0.005, z +0.001 dps per °C. The first 5 minutes against the last 5 minutes at rest: x −0.169 to −0.132, y 0.737 to 0.811, z −0.235 to −0.253 dps. The range is only 4 °C, almost all of it spent between 32.5 and 33.5 °C, and temperature rises with time, so temperature and elapsed time cannot be separated, and the bin means above 34.5 °C rest on 50 to 180 blocks each. Hypothesis: the bias is stable to within about 0.1 dps over this range; it is not a drift characterisation, which needs a wider temperature sweep.

**Adapter link in the long run.** `obd_disc` reached 9 and stayed there. All nine drops, and all nine `timeouts`/`desyncs`, fall in the first 200 s; the tenth link came up at 231 s and stayed up to the end of the capture (about 3,770 s) with no further timeout, desync, drop or disconnect, OBD readings valid to the last line (`rpm`, `oil`, `intake`, `voltage`). In the simulator's log the first `subscribed` event is at 06:42:05, which is the tenth link; the board's first nine links (4 s each, `write_fail status=270` on the first) were made before the simulator had a subscriber, so they were not to the simulator. Cause not established; hypothesis: the previous run's simulator process had just been killed and Windows still advertised its GATT service for a short time. The two 7-minute runs, which started with the simulator already running, had one link, no drops. #151's 12-minute run is the other reference (0 disconnects, 0 timeouts, median free internal heap 92,135 B with `MFD_HEALTH_LOG`; a different image, so its heap is not comparable to the figures above).

**Board restored (2026-12-07).** `ota_1` (4 MiB) and `otadata` rewritten from the backups taken before the first bench run, read back and byte-identical (SHA-256 matches). Boot: `slot=factory`, app `v0.1.0-25-gc28155c56b8b`, `health` lines with `int_free=87587 int_min=40500` (the same as the earlier factory capture), `sd_werr=0`. The `nvs` partition (read-only for me) no longer matches its backup byte for byte; it was never written by these steps, and the apps write it as they run, which is the likely cause, not checked.

**What this does and does not show.** At rest on the desk with the simulator, the sensor sampler and the 125 Hz log ran for 67 minutes with no dropped sample, no SD write error and no effect on the OBD link after it connected to the simulator, and the log size follows the measured rate. It does not show behaviour under vibration or riding, the real adapter's radio conditions, power cut at ignition-off, frame times or touch latency, or the effect of the roughly 24 KB lower free heap on a long real ride with the phone link.

### Start-up memory: where the 26 KB went and what fixed it (2026-12-07, owner-authorised bench runs, simulator on the PC)

The first slice left `live-imu` with a boot internal-heap low-water of 10.3 KB against 40.5 KB for `live`, and about 26 KB less free heap in steady state (section above). The owner asked for it to be fixed. Method as before (each image written to `ota_1` only, temporary `otadata`, console captured without DTR/RTS, `tools/obd/vgate_sim.py` on the PC; restored afterwards). Raw captures and the card files are kept outside the repository. Every number in the table below comes from the board's `health` lines (internal and PSRAM free, lifetime minimum, largest free internal block), one run per row, 3.9 minutes, except the two 10-minute rows.

**Accounting of the IMU's internal RAM (measured 2026-12-07, baseline run, `live-imu` as in the first slice).**
- Static (`.bss`), from `sizeof`: sample ring 6,156 B, block encoder 3,108 B, stdio buffer 4,096 B, header text 1,024 B: 14,384 B. Not visible at run time; it shows as less free heap from the first line.
- Two task stacks and control blocks: `imu_start` took the free internal heap from 216,007 B to 205,047 B, 10,960 B (4,096 + 6,144 B of stack and the two control blocks).
- Together 25.3 KB. At the first display step (`mfd: step=0`) `live` has 145,079 B free and `live-imu` 119,403 B: 25.7 KB less. The two figures agree.
- The boot has a memory peak that has nothing to do with the sensor: in `live` the free internal heap falls from 145 KB to 57 KB at the BLE link-ready line (`VGATE mem phase=ready`), lifetime minimum 40.5 KB, while the startup animation and the radio start run in parallel, and recovers to about 80 KB by the first dashboard (6 s). The IMU's 25 KB was held across that peak, which is why the low-water fell by about 30 KB (to 10.3 KB, set at that line in every run) and why the largest free block was 23.0 KB instead of 31.0 KB. **Hypothesis from this accounting, confirmed by the runs below:** the low point is the IMU allocations stacked on the start-up transient, not growth over time.

**What was changed** (`firmware/waveshare/main/imu_mem.h` holds one switch per step; each is printed at start-up as `imu: config ...`):
1. *Delayed start* (`MFD_IMU_DELAY_START`): `imu_start()` is called in `panel.c` after the startup animation and the parallel radio start, instead of before LVGL. As a consequence the maintenance (Wi-Fi) boot, which returns earlier, no longer starts the sensor.
2. *PSRAM data buffers* (`MFD_IMU_PSRAM_DATA`): the ring, the encoder and the header text come from `heap_caps_malloc(MALLOC_CAP_SPIRAM)` when the tasks start; no sdkconfig change (the static-in-PSRAM attribute was not needed).
3. *PSRAM file buffer* (`MFD_IMU_PSRAM_IOBUF`): the 4 KB `setvbuf` buffer. IDF v5.5.6 `components/sdmmc/sdmmc_cmd.c`, `sdmmc_write_sectors`: when the source buffer is in external RAM and `SOC_SDMMC_PSRAM_DMA_CAPABLE` is not defined (it is not for this target), the data goes through a temporary DMA-capable buffer, allocated per call from internal memory (`allocate_dma_buf`, halving its size until it fits) or the host's `dma_aligned_buffer`. So the card path stays correct but allocates a few hundred bytes to a few KB of internal RAM transiently at each 2 s flush. Measured: `sd_werr=0` everywhere, `sd_wslow_ms` median 8 ms in every variant and maximum 10 to 40 ms (73 ms in `live`); no slowdown or dip was seen at this resolution.
4. *PSRAM stacks* (tried, removed): see "PSRAM stacks" below.

**Result table** (1 KB = 1,024 B; one run each unless stated; **measured** = read from the `health` lines, **computed** = difference of measured numbers; all taken 2026-12-07, board on the desk, adapter simulator, no sampler error in any run). "Steady free" is the median of the `health` lines after 30 s. "IMU internal use" is `live`'s steady free minus the row's; "saving" columns are the row minus `live-imu` (no fix); "PSRAM used" is `live`'s free PSRAM minus the row's (about 1.7 KB of it is present in the no-fix row, where the IMU uses no PSRAM, so treat it as ±2 KB).

| Variant | Boot low-water, internal (measured) | Steady free, internal, median (measured) | Largest internal block (measured) | IMU internal use vs `live` (computed) | Saving vs no fix: boot low-water (computed) | Saving vs no fix: steady free (computed) | PSRAM used by IMU (computed) | Samples lost | Minutes |
|---|---|---|---|---|---|---|---|---|---|
| `live` (no IMU) | 39.6 | 77.1 | 31.0 | 0.0 | +29.5 | +25.4 | 0.0 | n/a | 3.9 |
| `live-imu`, no fix (first slice) | 10.1 | 51.8 | 23.0 | 25.4 | 0.0 | 0.0 | 1.7 | 0 | 3.9 |
| Delay only | 28.9 | 51.4 | 31.0 | 25.7 | +18.8 | −0.4 | 1.8 | 0 | 3.9 |
| PSRAM data buffers only (early start) | 18.3 | 61.4 | 31.0 | 15.7 | +8.2 | +9.7 | 11.2 | 0 | 3.9 |
| PSRAM file buffer only (early start) | 19.1 | 62.0 | 31.0 | 15.1 | +9.1 | +10.3 | 5.8 | 0 | 3.9 |
| PSRAM data + file buffers (early start) | 28.9 | 65.4 | 31.0 | 11.7 | +18.8 | +13.7 | 15.2 | 0 | 3.9 |
| **Delay + PSRAM data + file buffers (recommended; final build)** | **39.4** | **65.8** | **31.0** | **11.3** | **+29.4** | **+14.0** | **15.1** | **0 of 70,125 (decoded)** | **10.6** |
| Same, earlier build of the same configuration | 39.4 | 72.3 | 31.0 | 4.8 | +29.4 | +20.6 | 15.1 | 0 of 72,425 (decoded) | 10.9 |
| Delay + PSRAM buffers + PSRAM stacks | 38.9 | 78.1 | 31.0 | −0.9 | +28.8 | +26.3 | 25.3 | 0 | 3.9 |
| PSRAM buffers + PSRAM stacks (early start) | 38.9 | 79.1 | 31.0 | −2.0 | +28.8 | +27.4 | 25.3 | 0 after the reboot | 3.8 (**panic**, below) |

Notes on the numbers:
- The two "recommended" rows are the same configuration; the first is the build committed to the PR, the second an earlier build of it. **Boot low-water 39.4 KB against `live`'s 39.6 KB in both (the goal was close to `live`).** Steady free internal heap is 11.3 KB below `live` in one and 4.8 KB in the other: run-to-run variation of the steady median is about ±6 KB (`live` itself read 81.6 KB on 2026-12-06 and 77.1 KB here), so differences under 6 KB are within it. Against the first slice the recovered steady heap is 14.0 KB (final) or 20.6 KB (earlier build), of about 25 KB.
- The remaining roughly 11 KB is, by the accounting above, the two task stacks and control blocks (10.9 KB measured at `imu_start`); they are the only large internal allocation left.
- Delay only fixes the low-water (+18.8 KB, to 28.9 KB) and the largest block, but does nothing for the steady state (−0.4 KB, within variation). The PSRAM buffers alone recover part of the steady state (+9.7 to +13.7 KB) but not the low-water, because the stacks still sit on the peak. Only the combination recovers both.
- Stack bytes left (high-water, measured): `imu` 1,076 to 1,228 B of 4,096 and `imu_log` 2,956 to 3,244 B of 6,144 in every row; unchanged by the PSRAM buffers. No stack was shrunk.
- Largest internal block 31.0 KB in every variant with the delayed start or the PSRAM buffers, as `live`; 23.0 KB in the first slice (the 18.3 and 19.1 KB rows still had the 31.0 KB block at the steady state).
- The decoded logs (`tools/imu/decode_imu_log.py`): final build 70,125 samples over 632.6 s, 2,805 blocks, 0 damaged regions, 0 block gaps, 0 samples dropped by the board, 110.81 Hz, 2 identical consecutive samples of 70,124; the earlier build 72,425 samples over 653.4 s, same result. A log written through the PSRAM file buffer therefore decodes with no CRC failure. The other rows report `imu_log: dropped_total=0` at the last 60 s status line, not a decoded file.
- CPU, `live-imu-cpu` with the same configuration, 3.9 minutes: `imu` task 28 to 31 per mille of one core, `imu_log` 4 per mille, idle 858 to 920 per mille (core 0; the first window includes boot) and 967 to 976 per mille (core 1). The first slice read 30 and 4, idle 918 and 974: no change.
- OBD link in the final run: one link, 0 timeouts, 0 desyncs. In two other long runs (the earlier 10-minute build and the 67-minute run of 2026-12-06) the board's first 8 to 9 links, each 4 s, were made before the simulator had a subscriber and dropped; one stable link followed after about 200 s. They did not occur in the short runs; cause not established (hypothesis: the previous run's simulator still advertised). It does not depend on the memory configuration (it occurred in the first slice).
- `live` is unchanged: its app is 2,847,536 B in the baseline, the intermediate and the final build. The app SHA-256 differs between builds because the compile time is embedded; the baseline and the final `live` images differ in 101 bytes (compile time, version hash and source line numbers). The `live` row of `firmware/build.sh` and `live`'s options were not touched: `MFD_IMU` and `MFD_IMU_LOG` stay off there, and the new header and the `panel.c` lines are compiled only with `MFD_IMU`.
- Single runs: every row except the two long ones is one 3.9-minute run, and the PSRAM-stacks rows are two runs, one of which panicked.

**PSRAM stacks: not safe here, not adopted.**
- What the documentation says. ESP-IDF v5.5.6 `docs/en/api-guides/external-ram.rst` ("Support for External RAM", restrictions): when the flash cache is disabled (for example a flash write) external RAM is inaccessible and any access raises an illegal cache access exception; by default `xTaskCreate` allocates internal memory for stacks and control blocks; `CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM` allows a stack in external memory only through `xTaskCreateStatic` with a stack buffer from external memory. `components/freertos/Kconfig` (`FREERTOS_TASK_CREATE_ALLOW_EXT_MEM`, default `y` on the ESP32-S3 and `y` in `live`'s sdkconfig) says the option should only be used for tasks where the stack is never accessed while the cache is disabled. Neither IMU task calls flash, NVS or OTA functions (they use the I²C driver, the card through FATFS, the log and the timer). That does not show the stack is never accessed with the cache disabled: other tasks in this image write NVS and flash, and interrupts that run while the cache is off can touch the interrupted task's stack.
- What was measured. The stacks were allocated with `heap_caps_malloc(MALLOC_CAP_SPIRAM)` and the tasks created with `xTaskCreateStatic` (control blocks internal). With the early start the board took `Guru Meditation Error: Core 0 panic'ed (Interrupt wdt timeout on CPU0)`, "Core 0 was running in ISR context", about 11.6 s after boot; it reset (`RTC_SW_CPU_RST`) and the second boot ran for the rest of the run. With the delayed start (otherwise identical) one 3.9-minute run had no panic. One panic in two runs; the backtrace was not decoded and the cause is not established (hypothesis: a flash or NVS write by another task, the OBD link persists its identity around that time, while an interrupt used the PSRAM stack). Risking a watchdog reset for the last 11 KB is not justified now that the boot low-water matches `live`, so the switch was removed from the code (the experiment is commit `fdfce38`, which can be rebuilt for a decoded backtrace). A longer soak with flash writes forced during logging would be needed before reconsidering.

**Host tests** (2026-12-07, in the pinned `mfd-idf:dev` image, `g++ -std=c++17 -Wall -Wextra -Werror -pedantic`): all 30 programs in `firmware/test` compile and pass; `tools/imu` 18 tests OK; `firmware` 35 tests OK. The firmware changes are in files the host tests do not compile (`panel.c`, `imu_task.cpp`, `imu_log_task.cpp`), covered by the image builds above.

**Board restored (2026-12-07).** `ota_1` (4 MiB) and `otadata` written back from the backups taken before the first bench run; read back, SHA-256 equal; factory boot confirmed (`slot=factory`, `v0.1.0-25-gc28155c56b8b`, `health` lines with `int_free=87587`, `sd_werr=0`). No other partition was written.

**Not covered:** the real adapter and phone link with the log; behaviour on a ride; memory with Wi-Fi maintenance active (the IMU no longer starts in the maintenance boot).

## Findings for the owner

- The vendor example uses address 0x6b and the board answers there under project firmware (measured 2026-12-06); the earlier bench note had 0x6a. The firmware tries both.
- `tools/bike/fetch.py --latest` would fetch only the `.TXT` of a boot, because `.IMU` sorts before `.TXT`; and it labels only the text log as "current". Fetch without `--latest`. Not changed here, since it belongs to the logging path another branch is editing.
- `live-imu` repeats `live`'s options (minus `MFD_OBD_FAST_PROFILE`) in the variant table; if `live`'s line changes, `live-imu` needs the same change. Since 2026-12-07 `live` itself carries `MFD_IMU` and `MFD_IMU_LOG`; `live-imu` and `live-imu-cpu` are kept as bench variants (fast profile off; resource monitor).

## Not verified

Everything below needs the board, which this work did not touch. Owner direction (2026-12-06): #150 stays open until the hardware is wired in, mounted on the bike and tested there; the real testing happens on the bike. This PR is the first slice and does not close it.

### (a) Bench checks, after the hardware is integrated

- ~~WHO_AM_I and address under project firmware~~ measured 2026-12-06: 0x05, revision 0x7c, address 0x6b (see Bench results).
- That the written configuration works as the vendor's does, in particular CTRL1 = 0x60 without the interrupt enables, no soft reset and no CTRL8 write; and that the read-back matches.
- Whether the sensor needs a power-up wait longer than the three probe attempts allow.
- ~~Whether reading clears the ready flag~~ measured: it does (no repeats). Whether the accelerometer and gyroscope ready bits set together is still open.
- The unit of the sensor timestamp (logged raw).
- Bus timing with touch active (touch worked and nothing faulted, see above; still open:) touch latency, whether touch ever misses a poll, that the mutex waits stay short, that the 8 % wire occupancy does not disturb the RTC or touch, and the effect on frame times.
- ~~Bias and scale in six orientations~~ measured (see Six-position static runs); temperature drift over a wider sweep than the 4 °C of the long run; noise.
- ~~Writing at 125 Hz to the real card~~ measured for 67 minutes (0 dropped, 0 write errors, 5.9 MB `.IMU` fetched over USB with checksum). Still open: the real adapter radio and the phone link together with the log.

### (b) On-bike tests, once the unit is wired and mounted

First ride recorded 2026-12-08, before the enclosure: orientation, vibration, usable signal, dropped samples and log size are measured in the [ride record](verification-ride-2026-12-08.md#imu-on-the-bike-150-measured). The unit rotated about 16° in its mount during that ride. The memory floor with the phone and a power cut tail are still open.

- The mounting orientation of the sensor frame against the motorcycle (the log's axes are the sensor's).
- Vibration level and content, and whether 125 Hz is usable for any of it.
- A recorded ride: the `.IMU` log of a real ride, its usable signal, and dropped samples over the ride.
- Log size in a real ride. On the bench it is 5.09 MB per hour, the calculated 5.74 scaled by the measured 110.8 Hz.
- The memory floor in a real ride with the phone link: on the bench with the simulator, after the start-up memory fix `live-imu` has the same boot low-water as `live` (39.4 against 39.6 KB) and about 5 to 11 KB less steady free internal heap (table in the start-up memory section).
- A power cut at ignition-off: how much of the `.IMU` tail is lost (the design flushes every 2 s, as the text log does; see the [power-loss research](research/sd-logger-power-loss.md)).

## Board steps for the owner, later

1. Build `firmware/build.sh live-imu`; flash the app only (as for `scanner`: bench kind, `live` partition layout), with a card fitted. (Superseded 2026-12-07: `live` now carries the IMU; flash `live`.)
2. Boot with the unit still. The console should print `imu: probe ok address=0x6a …` (or `0x6b`); record the line, including `verified=`. Then `LOGnnnnn.IMU` should appear beside the boot's text log.
3. Rest the unit in six orientations (each face up) for about a minute each, noting the times; download with `python3 tools/bike/fetch.py` (no `--latest`) and `python3 tools/imu/decode_imu_log.py <file> --csv <out>`. Check the host rate, repeated samples and dropped samples in the summary first.
4. Handle the touch screen continuously for a few minutes while it logs; compare touch behaviour and the `bench` frame times with `live`.
5. Capture the heap and stack low-water lines of `live-imu` against `live` over a normal session (done on the desk for 67 minutes; a ride is still open).
6. Only then decide the range and rate for the vibration question and which of the four ideas to build.
