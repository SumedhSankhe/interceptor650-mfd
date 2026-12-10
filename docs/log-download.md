# Downloading ride logs from the board

The `live` image writes its console to the board's microSD card, one set of files per boot (ADR-019). This page is the procedure for getting them off the card. Logs hold routes and device data: keep them outside the repository (default folder `~/mfd-private/card/`).

**Integrity policy (owner, 2026-12-08).** Downloads are not checked. No size check, no CRC check, no retry, no checksum comparison. A file is saved as it arrives. A transfer can come down short by a whole 1,536-byte line ([#161](https://github.com/SumedhSankhe/interceptor650-mfd/issues/161)); the analysis tools read what is there. If a result depends on every byte (for example one IMU block range), download that file again, or use the Wi-Fi route, and say in the record how it was fetched.

## Two routes

| Route | Use it for | Notes |
|---|---|---|
| USB, `tools/bike/fetch.py` | Everyday download at a PC | Needs the USB cable to the PC. Reads the card through the board's console with `sd ls` and `sd get`. |
| Wi-Fi maintenance page | Large files, or when USB misbehaves | The page lists the logs and offers a download of one log or all logs as a tar. Details and entry paths: [verification-wifi-maintenance.md](verification-wifi-maintenance.md). Maintenance is not used while riding. |

## USB: step by step

1. Connect the board's USB-C to the PC. Keep USB-C unplugged whenever header power is connected (see the power notes in [HANDOFF](HANDOFF.md)).
2. Make sure no other program holds the serial port (a terminal, a second fetch, a flasher). Run exactly one fetch process: two on one port take bytes from each other.
3. Run:

   ```sh
   python3 tools/bike/fetch.py            # every log not yet downloaded
   python3 tools/bike/fetch.py --latest   # only the newest stem (its .TXT and .IMU)
   python3 tools/bike/fetch.py --all      # every log again, overwriting the same boot
   ```

   The board is found by its USB vendor ID (Espressif, 0x303A); no port name is needed. The port is opened without resetting the board. Use `--dest <folder>` to save somewhere else.
4. Let it finish. **Do not kill a fetch mid-transfer.** On 2026-12-08 the next `sd ls` after an interrupted fetch took about 10 minutes to answer (one occurrence, cause not established).
5. Summarise and decode (they read the `.IMU` beside the `.TXT`):

   ```sh
   python3 tools/bike/summarize.py ~/mfd-private/card/LOG00064.TXT
   python3 tools/imu/decode_imu_log.py ~/mfd-private/card/LOG00064.IMU
   python3 tools/obd/map_fit.py ~/mfd-private/card/LOG00064.TXT
   ```

## What to expect

- **One boot, one stem.** `LOGnnnnn.TXT` and any `LOGnnnnn.IMU` belong to one boot and share its `boot_id`. "Newest" means the highest stem number.
- **Stem numbers repeat** after the card's logs are cleared over Wi-Fi. A download whose boot id differs from the local copy of the same stem is saved as `LOGnnnnn-<boot id>`; the earlier copy is left untouched. A file without a boot id (written before ADR-019) is overwritten only if the local copy is the start of the new one; otherwise it is saved as `LOGnnnnn-x<crc32>`. That CRC only names the file; it is not a check.
- **Skipped files.** A file is skipped as "already downloaded" when a saved copy has the same name and exactly the card's size. A file that came down short never matches the card's size, so the next plain run fetches it again. Use `--all` to refetch everything.
- **The newest file may still be growing.** The listing marks the file being written as current; it is downloaded as a snapshot and refreshed in place on the next run.
- **Short files and a stray line.** In the transfers seen, the console line `MAINT healthy=1 uptime_ms=30000 counts=0` stood in place of one data line, and the file ended up 1,536 B short. That text is printed by `maint_boot.c` 30 s after boot and is not in the card files. Why it lands inside a transfer is not established. On 2026-12-08, 7 of 36 files (`LOG00060` to `LOG00077`, text and IMU) fetched once came down short by whole 1,536-byte lines ([record](verification-ride-2026-12-08.md#usb-fetch-161-measured), [#161](https://github.com/SumedhSankhe/interceptor650-mfd/issues/161)). Whether a short IMU file explains a "damaged region" in the decoder is a hypothesis, not checked against a clean copy.
- **Hangs.** `fetch.py` waits while bytes keep arriving and gives up after about 10 s of silence. A transfer that never sends its end line is an error.

## Reading a crash dump (core dump)

`live` writes a core dump to the `coredump` partition (0x620000, 256 KiB, `partitions.csv`) when it panics, including an interrupt-watchdog (`INT_WDT`) reset, then resets as before. A dump exists only if the board runs a `live` built with `sdkconfig.coredump.defaults` and the partition table that has the `coredump` partition (one USB flash of the table, see [the waveshare README](../firmware/waveshare/README.md)). The next crash overwrites the dump. Wi-Fi updates and app-only flashes do not touch it.

The dump is decoded against the ELF of the exact build that crashed. **Keep `interceptor650_mfd.elf` and `mfd-build-manifest.json` of every image you flash** (release packages include them); the version string and `elf=` hash on the boot's reset line say which build it was. A different ELF gives wrong frames.

Reading the partition resets the board into the ROM loader, so ask the owner first and fetch the logs before. Nothing is written or erased; `read-flash` only reads.

1. Close every program that holds the serial port. Read the partition (0x40000 B = 262,144 B):

   ```sh
   python -m esptool --chip esp32s3 -p <port> read-flash 0x620000 0x40000 coredump.bin
   ```

   `read-flash` ends with a hard reset, so the board restarts into the application. Keep `coredump.bin` outside the repository (it holds task stacks and may hold device data).
2. Decode it (ESP-IDF's `esp-coredump`, `pip install esp-coredump`; the build container has it):

   ```sh
   esp-coredump --chip esp32s3 info_corefile --core coredump.bin --core-format raw interceptor650_mfd.elf
   ```

   The output gives the crashed task, the registers and a backtrace for each task. An erased partition (all 0xFF) means no dump was stored. `esp-coredump dbg_corefile` opens the same dump in GDB.
3. Record the version, the `elf=` hash and the decoded backtrace in the verification record of the crash.

Not measured yet: a real dump from this image, how long the dump takes before the reset, and whether an `INT_WDT` dump decodes to a useful backtrace (the other core is reported from its saved registers). The first test has to be a deliberate panic on the bench, with the owner's agreement.

## Proving the core dump on the real image (`live-coredump-test`)

`firmware/build.sh live-coredump-test` is `live` (same options and sdkconfig layers, including `sdkconfig.coredump.defaults`) plus `-DMFD_COREDUMP_TEST=ON`, which adds USB console commands that crash the board on purpose. It is a bench variant, local only, not built by CI: test only, never distribute, never ride with it. `live` itself does not contain the commands (`MFD_COREDUMP_TEST` is OFF by default and nothing is compiled in).

Console commands (USB console, one line each, same port as `scanner` and `live`):

| Command | Effect |
| --- | --- |
| `crash wdt` | Disables interrupts on the console task's core and spins in `mfd_test_int_wdt_spin`, so the interrupt watchdog (`INT_WDT`) fires. |
| `crash wdt1` | The same spin from a task pinned to core 1. |
| `crash abort` | Calls `abort()` from `mfd_test_abort`. |
| `dump info` | One `CDT ...` line each for `esp_core_dump_image_check()`, `esp_core_dump_image_get()` (address, size), the crashed task and PC, and the backtrace addresses of `esp_core_dump_get_summary()`. |
| `dump erase` | `esp_core_dump_image_erase()`. |

The boot prints `CDT test-build coredump_test=1`, so the log shows it is the test build.

Procedure (owner's bench, with the owner's agreement; the board is flashed and reset by hand):

1. Flash the test app only to `ota_0` at 0x320000 (the scanner slot; the app must fit the 3 MiB slot, see the build's manifest for the size). `live` stays in the factory slot. Do not erase the NVS or the `coredump` partition.
2. From the running `live`, send `scanner`: it selects `ota_0` as the next boot and restarts into the test build (the log shows `CDT test-build coredump_test=1`).
3. Send `dump info`. Record the lines (a blank or invalid image is expected before the first crash; `dump erase` first if an old dump is present).
4. Send `crash wdt`. The board resets by itself after the interrupt watchdog fires; wait for the new boot (`CDT test-build` line).
5. Send `dump info` again and record the `CDT` lines.
6. Read the partition and decode it against the ELF of this exact build:

   ```sh
   python -m esptool --chip esp32s3 -p <port> read-flash 0x620000 0x40000 coredump.bin
   esp-coredump --chip esp32s3 info_corefile --core coredump.bin --core-format raw interceptor650_mfd.elf
   ```

7. Repeat with `crash wdt1` and `crash abort` if wanted, then `dump erase`.
8. Send `live` to return to the factory slot. The test build in `ota_0` stays off the bike; erase it or flash the `scanner` image over it when done.

Record the version, the `elf=` hash, the `CDT` lines and the decoded backtrace in the verification record. Nothing here has been run on the board by the author of this section.

## Rules (from the handoff)

- Do not fetch a file that is still being written if you need it complete.
- Do not reset the board to clear a hang without asking the owner.
- Keep logs and route data out of the repository, issues and records. Quote counts and times, not locations.
