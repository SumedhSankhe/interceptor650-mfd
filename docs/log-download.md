# Downloading ride logs from the board

The `live` image writes its console to the board's microSD card, one set of files per boot (ADR-019). This page is the procedure for getting them off the card. Logs hold routes and device data: keep them outside the repository (default folder `~/mfd-private/card/`).

**Integrity policy (owner, 2026-12-08).** Downloads are not checked. No size check, no CRC check, no retry, no checksum comparison. A file is saved as it arrives. A transfer can come down short by a whole 1,536-byte line ([#161](https://github.com/SumedhSankhe/interceptor650-mfd/issues/161)); the analysis tools read what is there. If a result depends on every byte (for example one IMU block range), download that file again, or use the Wi-Fi route, and say in the record how it was fetched.

## Two routes

| Route | Use it for | Notes |
|---|---|---|
| Wi-Fi maintenance, one named log | **The default when you know which log you need** (owner, 2026-12-12) | Fetch only the stems you need with `tools/maint/maint_client.py get`. Steps below. Not for pulling every log: that is the tar. |
| USB, `tools/bike/fetch.py` | Small files, or when Wi-Fi is not available | Needs the USB cable to the PC. Reads the card through the board's console with `sd ls` and `sd get`. Downloads every stem it has not saved, not one chosen stem. |
| Wi-Fi maintenance page | **All logs: use the tar** (owner, 2026-12-16), or browsing | The page lists the logs and offers a download of one log or all logs as a tar. Details and entry paths: [verification/radio/wifi-maintenance.md](verification/radio/wifi-maintenance.md). Maintenance is not used while riding. |

**Why one named log over Wi-Fi (owner, 2026-12-12).** The owner clears the card's logs between sessions, so stem numbers start again and differ in boot id from the saved copies. A plain USB `fetch.py` then downloads every stem on the card again under `LOGnnnnn-<boot id>` names before it reaches the one you want. On 2026-12-12 it took about 3 minutes to get through 8 of 75 stems; over Wi-Fi the 15.0 MB ride log took 13.3 s (1,106 kB/s) and its 5.9 MB `.IMU` 4.6 s.

## Wi-Fi: one named log

1. Find the stem. The ride is usually the boot between the last bench boot and the one running now; `maint_client.py list` gives names and sizes, and a ride is the large one.
2. Enter maintenance: `maint` on the USB console (the board restarts into it; the access point `MFD-MAINT` is up about 1 s after boot). With no USB, the other entry paths in [verification/radio/wifi-maintenance.md](verification/radio/wifi-maintenance.md) apply.
3. Join `MFD-MAINT` from the PC. On the owner's Windows PC a saved profile exists: `netsh wlan connect name="MFD-MAINT"` (on 2026-12-12 the first request did not join; the second did). The password is the stored one or the one on the board's screen; never in this repository.
4. Download:

   ```sh
   python3 tools/maint/maint_client.py list
   python3 tools/maint/maint_client.py get LOG00074.TXT ~/mfd-private/<folder>
   python3 tools/maint/maint_client.py get LOG00074.IMU ~/mfd-private/<folder>
   ```

   `get` compares the size with the listing and prints the SHA-256 (a record, not a check against the card).
5. Leave: `python3 tools/maint/maint_client.py exit` (the board restarts into normal operation), then disconnect the PC from `MFD-MAINT` (`netsh wlan disconnect`).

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
- **Short files and a stray line.** In the transfers seen, the console line `MAINT healthy=1 uptime_ms=30000 counts=0` stood in place of one data line, and the file ended up 1,536 B short. That text is printed by `maint_boot.c` 30 s after boot and is not in the card files. Why it lands inside a transfer is not established. On 2026-12-08, 7 of 36 files (`LOG00060` to `LOG00077`, text and IMU) fetched once came down short by whole 1,536-byte lines ([record](verification/rides/ride-2026-12-08.md#usb-fetch-161-measured), [#161](https://github.com/SumedhSankhe/interceptor650-mfd/issues/161)). Whether a short IMU file explains a "damaged region" in the decoder is a hypothesis, not checked against a clean copy.
- **Hangs.** `fetch.py` waits while bytes keep arriving and gives up after about 10 s of silence. A transfer that never sends its end line is an error.

## Reading a crash dump (core dump)

`live` writes a core dump to the `coredump` partition (0x620000, 256 KiB, `partitions.csv`) when it panics, including an interrupt-watchdog (`INT_WDT`) reset, then resets as before. A dump exists only if the board runs a `live` built with `sdkconfig.coredump.defaults` and the partition table that has the `coredump` partition (one USB flash of the table, see [the waveshare README](../firmware/waveshare/README.md)). The partition holds one dump, so the next crash overwrites it; to keep every crash, the next boot copies the dump to the SD card (below). Wi-Fi updates and app-only flashes do not touch the partition.

### Dumps saved to the SD card (every crash kept)

About 5 s after boot a short task (`cd_save`, `coredump_save.cpp`) looks at the partition. It runs in `live` and any image with the board health log; it is not in `live-coredump-test` (that variant's `dump info` reads the dump, so the dump stays in flash there). What it does:

- **Blank partition:** nothing is printed.
- **A dump that fails its checksum** (`esp_core_dump_image_check()`): one line, `COREDUMP found=1 valid=0 check=<error name> saved=none reason=invalid-dump`. Nothing is copied or erased. The line repeats at every boot until a new crash overwrites the partition or the partition is erased by hand.
- **A valid dump:** it waits for this boot's ride log to be open, copies the raw dump into `/COREDUMP` on the card, reads the file back, and only if the length and the CRC-32 match the flash bytes erases the dump from flash. It then prints one `COREDUMP` line.

**Files.** The folder is `/COREDUMP`, separate from `/LOGS`, so `sd ls`, `fetch.py` without `--coredumps` and the Wi-Fi page's ride log list do not show it; the page's "Crash dumps" section does. `CDnnnnn.BIN` is the raw dump (the same bytes `esptool read-flash` gives, cut to the dump's length, about 31 KB). `CDnnnnn.TXT` is a sidecar of `key=value` lines (file, dump_bytes, found_in_log, exc_cause, exc_name, task, pc, vaddr, a0..a15, bt, app_sha256, panic_reason) so the matching ELF can be found without parsing the binary. `nnnnn` is the number of the log this boot writes: **the dump is of the boot before it**. `CD00012.BIN` is the crash that ended the boot of `LOG00011`, found while `LOG00012` was being written; the `COREDUMP` line is in `LOG00012.TXT`. An existing `CD` file is never overwritten: the next free number is used.

**The line** (one line in the ride log, after the logger's stamp and `I (ms) coredump: `):

```
COREDUMP found=1 valid=1 exc_cause=0x45 exc_name=InterruptWDTTimoutCPU0 task=IDLE0 pc=0x4037a1c2 vaddr=0x00000000 a0=0x8037a1c5 a1=0x3fc9a2b0 ... a15=0x00000000 bt=0x4037a1c2:0x40379f0e bt_depth=2 bt_corrupted=0 app_sha256=a1b2c3d4e dump_bytes=31204 saved=CD00012.BIN sidecar=1 erased=1
```

The example shows the format; the values are made up. `exc_cause` is what the dump records: an Xtensa EXCCAUSE below 64, or 64 plus the panic reason (`0x45` is 64 + 5, the interrupt watchdog on CPU 0). `a0..a15` are the registers of the faulting frame as the dump summary gives them, `bt` the first 8 backtrace addresses (the sidecar has up to 16). `app_sha256` is the ELF hash **as the dump records it: the first 9 hex digits** (`CONFIG_APP_RETRIEVE_LEN_ELF_SHA`), to be matched with the `elf=` hash on the `SD log=on` line of an earlier boot and the `app_elf_sha256` of the manifest. `summary=0` replaces the exception fields when the summary could not be read. Look the addresses up with `xtensa-esp32s3-elf-addr2line -pfiaC -e interceptor650_mfd.elf <address>`.

**When the copy does not happen** the dump stays in flash and the line says `saved=none reason=<why>`: `no-card` (the SD log is off: no card or not FAT), `card-timeout` (no log file after 120 s), `mkdir-failed`, `no-free-name`, `open-failed`, `read-failed`, `write-failed`, `sync-failed`, `size-mismatch`, `crc-mismatch`. A file that failed verification is removed. The next boot tries again (and prints the line again). If the copy is good but the erase fails, the line says `erased=0`; the next boot copies it again under the next free number (a duplicate, nothing lost).

**After a successful copy the flash partition is empty again** (`erased=1`): a read of the partition with esptool then shows no dump (all 0xFF in the first word), and the dump is on the card only. To read the card's copies:

```sh
python3 tools/bike/fetch.py --coredumps     # into ~/mfd-private/card/coredump/ (or <dest>/coredump/)
esp-coredump --chip esp32s3 info_corefile --core ~/mfd-private/card/coredump/CD00012.BIN --core-format raw interceptor650_mfd.elf
```

`--coredumps` uses the console commands `sd cdls` and `sd cdget <name>` (read-only, same transfer format as `sd ls` and `sd get`). A file already saved with the same name and size is skipped; a different file of the same name is kept and the new one is saved as `<name>.new`.

**Over Wi-Fi.** The maintenance page has a "Crash dumps" section: how many are on the card, all of them as one tar (`mfd-crash-dumps.tar`), and a list with each dump and its summary. "Clear all logs" does not delete them. From a PC on the board's access point:

```sh
python3 tools/maint/maint_client.py crashes
python3 tools/maint/maint_client.py get CD00012.BIN ~/mfd-private/<folder>
```

A crash is listed after the board has started normally once with the card in: that start copies the dump from flash to the card.

Not measured yet on the board: the time between boot and the line, how long the flash erase stalls other tasks, and the task's stack use (it logs `coredump_save stack_hwm_bytes=` after handling a dump; the task has 6,144 B). The reading of `a0..a15` and `app_sha256` from the dump summary is taken from the ESP-IDF 5.5.6 headers, not yet seen on a real dump.

The dump is decoded against the ELF of the exact build that crashed. **Keep `interceptor650_mfd.elf` and `mfd-build-manifest.json` of every image you flash** (release packages include them); the version string and `elf=` hash on the boot's reset line say which build it was. A different ELF gives wrong frames.

Reading the partition with esptool resets the board into the ROM loader, so ask the owner first and fetch the logs before. Nothing is written or erased; `read-flash` only reads. With the copy to the card above, this is needed only for a dump that was not copied (`saved=none` on the `COREDUMP` line, or a board with no card).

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

### Testing core dump on the bench (`coredump-test`)

Before the core-dump `live` is flashed, `coredump-test` proves the mechanism on this board: a console-only image (no display, radios, SD card or ECU) that panics on command. It is a local bench image, never distributed and not in the CI allowlist. It runs from the `ota_0` slot (0x320000, 3 MiB), the slot the `scanner` image uses, and is built with the same layers as `live` for the watchdog and core dump (`sdkconfig.defaults;sdkconfig.coredump.defaults`), so INT_WDT is 800 ms with CPU1 checked, as in `live`. The partition table with the `coredump` partition must already be on the board.

1. Build `firmware/build.sh coredump-test`. Flash only the app, with the board's own port (this does not touch `nvs`, `otadata` or the other slots):

   ```sh
   python -m esptool --chip esp32s3 -p <port> write-flash 0x320000 firmware/waveshare/builds/coredump-test/interceptor650_mfd.bin
   ```

   The board resets into the app that otadata names (`live`, unchanged).
2. In the running `live`, type `scanner` on the USB console. It remembers the running slot and selects `ota_0`; the board restarts into `coredump-test`, which confirms itself at once (the rollback bootloader would otherwise return to `live` at the next reset, which is every crash). The boot prints `CDT boot slot=ota_0 reset=...`, `CDT app version=... elf=...`, `CDT config ...` (check `coredump_to_flash=1 int_wdt_ms=800 int_wdt_cpu1=1`), `CDT partition coredump offset=0x620000 size=0x40000` and a first `CDT dump valid=...` line.
3. `dump info` on a clean boot. `valid=0` with an error in `check=` is expected on an empty partition (the exact error code is not verified). If an old dump is reported, run `dump erase` (erases only the `coredump` partition) and check again.
4. `crash wdt`. The image prints `CDT crash=int_wdt core=N ...`, masks interrupts on that core and spins in `crash_int_wdt_spin`; about 800 ms later INT_WDT fires, the dump is written and the board resets. `crash wdt1` does the same from a task pinned to core 1.
5. After the reset the boot reports the dump before the prompt: `CDT boot ... reset=int_wdt`, then `CDT dump valid=1 check=ESP_OK address=0x620000 size=<bytes>`, then the crashed task, PC and backtrace addresses. Run `dump info` again for the same lines.
6. Read the whole partition back and decode it against the ELF of this exact build (`firmware/waveshare/builds/coredump-test/interceptor650_mfd.elf`), as in the section above:

   ```sh
   python -m esptool --chip esp32s3 -p <port> read-flash 0x620000 0x40000 coredump.bin
   esp-coredump --chip esp32s3 info_corefile --core coredump.bin --core-format raw interceptor650_mfd.elf
   ```

   Good result: the decoded panic reason is the interrupt watchdog (`Interrupt wdt timeout on CPU0` or `CPU1`), the crashed task is `cdt_console` (or `crash_wdt1`) and its backtrace and PC are in `crash_int_wdt_spin`. The other core is reported from its saved registers. The `CDT dump` summary line gives the same task and PC without the tool; look the addresses up with `xtensa-esp32s3-elf-addr2line -pfiaC -e interceptor650_mfd.elf <address>`.
7. Other panic types, one at a time, each followed by a reset, `dump info` and the read-back: `crash abort` (`crash_abort`), `crash null` (a store to address 0 in `crash_null_deref`) and `crash stack` (a 1536 B task that recurses in `crash_stack_recurse` until the FreeRTOS stack canary trips). The stack overflow may corrupt a neighbouring block before it is caught, so a different crash is possible; it is the least predictable of the four.
8. The way back: type `live`. It selects `ota_2` explicitly with `esp_ota_set_boot_partition` and restarts; otadata is not erased (that would boot the `factory` slot). It sets the same `ret_slot` and `reselect` flags in `live`'s NVS namespace that `scanner` and the scanner's `live` use, so `live` confirms `ota_2` at its start and boots normally, without a maintenance boot. If `ota_2` holds no valid image it refuses and stays.

If the board will not answer on the console in `coredump-test`, erasing otadata (`python -m esptool --chip esp32s3 -p <port> erase-region 0x310000 0x2000`) boots the `factory` slot, which is the way out; the next `scanner` or Wi-Fi update writes otadata again. Record the app version, the `elf=` hash, the `CDT config` line and the decoded backtrace in a verification record. The procedure has not been run on the board yet.

## Proving the core dump on the real image (`live-coredump-test`)

`firmware/build.sh live-coredump-test` is `live` (same options and sdkconfig layers, including `sdkconfig.coredump.defaults`) plus `-DMFD_LIVE_COREDUMP_TEST=ON`, which adds USB console commands that crash the board on purpose. It is a bench variant, local only, not built by CI: test only, never distribute, never ride with it. `live` itself does not contain the commands (`MFD_LIVE_COREDUMP_TEST` is OFF by default and nothing is compiled in).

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

## Link and bus lines

Three line kinds were added to the ride log to find out why a link drops or the board resets, with one format each (`key=value`, one line, explicit units, lower-case names). They are logging only: they change no link, driver, lock or timeout. The examples show the format only; they are made-up values, not measurements. Each line is written through the normal log path, so on the card it starts with the logger's `+SSSSS.mmm ` stamp and the ESP-IDF `I (ms) <tag>: ` prefix. The older `POD state`, `POD rx/tx/nav`, `CTS link=` and `VGATE link ...` lines are unchanged; the new lines are additional. [`tools/bike/summarize.py`](../tools/bike/summarize.py) reads the old and the new lines; a log without the new lines gets a note instead of the section. The line formatters are portable and host-tested ([`link_stats.hpp`](../firmware/include/mfd/link_stats.hpp), [`i2c_stats.hpp`](../firmware/include/mfd/i2c_stats.hpp)).

### `LINK` (tag `link`, one per event)

`LINK src=<phone|obd> ev=<event> [key=value ...]`

```
I (123456) link: LINK src=obd ev=disconnect reason=0x208
```

`src=phone` is the Royal Enfield app (Tripper pod) link; `src=obd` is the adapter link. Event names are lower case; where a pod state name had a hyphen it is an underscore.

| src | ev | fields | meaning |
|---|---|---|---|
| phone | `connected` | | the phone connected |
| phone | `disconnect` | `reason=0x<hex>` or `reason=host_reset` | the link ended; `host_reset` is the BLE host being reset (no reason from the radio) |
| phone | `speed_req` | `to=<fast|slow|slowest> attempt=<n> itvl_ms=<min>-<max> latency=<n> timeout_ms=<n> rc=<n>` | `live-alerts` (`MFD_LINK_SPEED`): the board asked the phone for new link timing ([record](verification/phone/link-speed.md)); `rc` is the host's return code, 0 when sent |
| phone | `speed_res` | `to=<state> ok=<0|1> status=<n> itvl_ms=<n> latency=<n> timeout_ms=<n>` | the result: `ok=1` only when the link now sits inside the request; the three numbers are what the link uses now |
| phone | `speed_phone`, `speed_peer_req` | the same parameters | the phone changed the link on its own, or asked to (accepted) |
| phone | other pod states (`adv`, `phone_service`, `pin_ok`, `pin_bad`, `phone_char`, `stale_callback`, `error`) | `detail=<text>` when there is one | the same states as the `POD state what=` lines. The PIN and the phone clock (`what=pin`, `what=time`) are never repeated |
| obd | `connecting` | `rssi_dbm=<n> rc=<n>` | the adapter was found and a connect started |
| obd | `connected` | | connected, GATT discovery follows (LINKSTAT state `linking`) |
| obd | `ready` | `conn=<n>` | notifications subscribed, the link is usable (state `up`) |
| obd | `disconnect` | `reason=0x<hex>` | the link ended |
| obd | `drop` | `why=<text>` | the board ended the link itself (`liveness`, `discover_timeout`, `acquisition`; a refused pairing or failed discovery ends the link without this line) |
| obd | `connect_fail`, `discover_fail`, `scan_fail`, `connect_stuck`, `discover_timeout` | `status=`, `stage=`, `rc=`, `action=` | attempts that did not complete |

`reason` is the NimBLE disconnect code, `0x200` plus the HCI reason: `0x208` supervision timeout (radio lost), `0x213` remote user terminated (the phone or adapter ended it), `0x216` local host terminated (the board ended it), `0x23e` connection failed to establish.

### `LINKSTAT` (tag `link`, every 5 s)

`LINKSTAT phone=<state> phone_age_ms=<n|-> phone_rx=<n> phone_bad=<n> phone_connects=<n> phone_disconnects=<n> phone_last_reason=<0xH|-> obd=<state> obd_age_ms=<n|-> obd_rx=<n> obd_adapter_age_ms=<n|-> obd_connects=<n> obd_disconnects=<n> obd_last_reason=<0xH|->`

```
I (130000) link: LINKSTAT phone=up phone_age_ms=900 phone_rx=412 phone_bad=0 phone_connects=2 phone_disconnects=1 phone_last_reason=0x208 obd=up obd_age_ms=80 obd_rx=9000 obd_adapter_age_ms=40 obd_connects=1 obd_disconnects=0 obd_last_reason=-
```

- `state` is `down` (no link), `linking` (connected, not yet usable; the adapter during GATT discovery) or `up`.
- `phone_age_ms` is the time since the last pod frame the app wrote (valid or not); `obd_age_ms` the time since the last ECU value the application accepted (telemetry or parameter, not the adapter's own voltage); `obd_adapter_age_ms` the time since the adapter last answered anything, including `NO DATA`. A `-` means none since boot. State `up` with a growing age is a quiet link; state `down` is a dead one. An adapter that answers while the ECU value age grows is a silent ECU, not a dead adapter.
- `phone_rx` counts frames received, `phone_bad` those that failed the pod frame check; `obd_rx` counts accepted OBD values. Reconnects are `connects` minus 1. Counters are 32 bit since boot; ages come from a 32-bit millisecond clock and stay right across its wrap.
- The line is written by the OBD supervisor task (`obd_bench.cpp`), so images without it (the `scanner` image) do not write it.

### `I2CSTAT` (tag `i2c`, every 5 s, images with `MFD_IMU`, including `live`)

`I2CSTAT imu_n=<n> imu_err=<n> imu_tmo=<n> imu_lockfail=<n> imu_max_us=<n> imu_wait_max_us=<n> touch_n=<n> touch_err=- touch_tmo=- touch_lockfail=<n> touch_max_us=<n> touch_wait_max_us=<n> rtc_n=<n> rtc_err=<n> rtc_tmo=<n> rtc_lockfail=<n> rtc_max_us=<n> rtc_wait_max_us=<n> int_st=0x<hex>`

```
I (130000) i2c: I2CSTAT imu_n=16250 imu_err=0 imu_tmo=0 imu_lockfail=0 imu_max_us=420 imu_wait_max_us=35 touch_n=2100 touch_err=- touch_tmo=- touch_lockfail=0 touch_max_us=950 touch_wait_max_us=1800 rtc_n=3 rtc_err=0 rtc_tmo=0 rtc_lockfail=0 rtc_max_us=700 rtc_wait_max_us=5 int_st=0x0
```

- Devices share I2C port 0: `imu` (QMI8658), `touch` (FT3168), `rtc` (PCF85063A). `n`, `err`, `tmo` and `lockfail` are cumulative since boot; ok is `n - err - tmo`.
- `n` counts transfers issued after the bus lock was held. `tmo` counts `ESP_ERR_TIMEOUT` from the driver; `err` counts every other failure (a NACK, a bus error, an invalid state): the driver's error code is not kept, so a NACK cannot be told from the rest. `lockfail` counts bounded waits for the bus lock (`mfd_i2c_lock`) that gave up; no transfer was made.
- `max_us` is the longest single transfer and `wait_max_us` the longest wait for the bus lock (counted also for a wait that gave up), both in microseconds since the previous `I2CSTAT` line.
- **Touch cannot report `err` or `tmo`.** The touch controller is read by the vendor function `getTouch()`, which discards the driver's return code and makes one or two transfers per call with a 1000-tick timeout (the vendor source at the pinned commit; `CONFIG_FREERTOS_HZ` is 1000, so 1 s). For touch, `n` counts `getTouch()` calls, `max_us` is the whole call, and `err` and `tmo` print `-`. A `touch_max_us` near 1,000,000 would suggest a driver timeout; that is a reading of the number, not a count.
- `int_st` is a read of the I2C port 0 interrupt status register (`I2C0.int_status` in the ESP-IDF register header, the masked status, read-only there) at the moment of the line, taken without the bus lock. The driver's own interrupt handler reads the same register; clearing needs a write to a different register, which the board never does. Bit 3 (`0x8`, END_DETECT) is set briefly during a normal transfer, so a single `0x8` proves nothing; the same non-zero value on several lines in a row is what to look at. `-` means it was not read.

### `OBD bikestatus` (tag `obd`, when it changes, checked every 5 s; images with the OBD supervisor, including `live`)

`OBD bikestatus mil=<on|off|unknown> why=<none|no_engine_data|not_read|stale|error|unsupported> count=<n|-> mil_q=<quality> loop=<unavailable|motor_off|open_cold|closed|open_load|open_fault|closed_fault|undefined> loop_why=<...> loop_raw=<HHHH> loop_q=<quality> codes=<present|none|unknown> total=<n> list=<code/service,...|->`

```
I (65000) obd: OBD bikestatus mil=off why=none count=0 mil_q=valid loop=undefined loop_why=none loop_raw=2100 loop_q=valid codes=unknown total=0 list=-
```

- The bike status as the gen3 face decides it (`firmware/include/mfd/bike_status.hpp`): the warning light and stored-code count from `0101`, fuel system 1 from `0103` (`loop_raw` is both bytes as last stored; meaningful only with `loop_q=valid`), and the trouble-code summary. The example's values are the bike's own `0101` and `0103` replies from the start of the 2026-12-10 ride; the line itself has not yet been seen in a ride log.
- `why` says why the lamp or loop is unknown; a stale or failed value is never reported as `on`, `off` or a loop state.
- `codes=none` only when stored, pending and permanent were all read and empty; a service that answered NO DATA, timed out or was not read keeps it `unknown`. The bike answered NO DATA for permanent codes on 2026-12-03, so expect `unknown` there.
- The `OBD status` line carries `dtc_triggers=<n>`: how often a change of `0101` made the board re-read the codes at once.

## Rules (from the handoff)

- Do not fetch a file that is still being written if you need it complete.
- Do not reset the board to clear a hang without asking the owner.
- Keep logs and route data out of the repository, issues and records. Quote counts and times, not locations.
