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

## Rules (from the handoff)

- Do not fetch a file that is still being written if you need it complete.
- Do not reset the board to clear a hang without asking the owner.
- Keep logs and route data out of the repository, issues and records. Quote counts and times, not locations.
