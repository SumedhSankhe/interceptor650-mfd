# SD ride logger under power loss, and the idle rule for maintenance entry

Status: research record, 2026-12-05. Read-only analysis for the sealed-unit gate in #116. No firmware was changed, no board was touched, nothing was flashed. Recommendations are not implemented.

Evidence classes used below:

- **Code** is read from `firmware/waveshare/main/sd_log.c` and `sd_card.c` on `main` at 917ffb3.
- **Doc** is a statement in ESP-IDF v5.5 source or in the FatFs documentation (URLs in [References](#references)).
- **Inference** is my reasoning from code plus docs. It is not measured. Each one says what would settle it.
- **Measured** is a number extracted from a log. Raw lines and ride timestamps are not reproduced here.

## Part 1. What a power cut does to the card

### 1.1 The write path, as built

| Stage | What the code does | Source |
|---|---|---|
| Capture | `sd_log_start()` is the first call in `app_main`. It swaps `stdout` for a `funopen` tee and routes `ESP_LOG` through it. Every console byte goes to the USB console unchanged, and a copy goes to a 128 KiB ring buffer in PSRAM with a `+SSSSS.mmm ` uptime prefix per line. Producers never wait on the card. A full ring drops bytes and counts them. | Code, `sd_log.c` |
| Writer task | `sd_log` task, priority 1, 4 KiB stack. It mounts the card, creates the file, then loops: sleep 500 ms, take up to 8 KiB chunks from the ring and `fwrite` them, and every 2000 ms call `fflush` then `fsync`. | Code |
| Mount | SPI mode on SPI3, SDHC/SDXC, 20 MHz (boot logs show `freq_khz=20000`). `esp_vfs_fat_sdspi_mount` with `format_if_mount_failed=false`, `max_files=3` (6 in the scanner image). `allocation_unit_size=32 KiB` is set but only used when formatting, and the logger never formats. The card is never unmounted. `disk_status_check_enable` and `use_one_fat` are left at their defaults (false). | Code, Doc |
| FatFs options | No FATFS option is set in any `sdkconfig*.defaults` file in `firmware/waveshare/`. The build therefore uses the ESP-IDF v5.5 defaults: `CONFIG_FATFS_IMMEDIATE_FSYNC=n`, `CONFIG_FATFS_PER_FILE_CACHE=y`, `CONFIG_FATFS_LFN_NONE` (8.3 names, which `LOGnnnnn.TXT` fits), codepage 437, `CONFIG_FATFS_VFS_FSTAT_BLKSIZE=0`. I could not read a generated `sdkconfig` (builds run in the Docker image), so this is "defaults of the Kconfig", not a dump of the built image. A `grep CONFIG_FATFS` of `firmware/waveshare/builds/live/` would confirm it. | Code (absence), Doc (defaults) |
| File | `fopen(".../LOGS/LOGnnnnn.TXT", "w")`: create or truncate, one new file per boot, never appended to, never closed during normal running. | Code |
| Flush and sync | Data reaches FatFs when `fwrite` runs (every 0.5 s when there is data). It is made durable only by `fflush` + `fsync` every 2 s (`SYNC_MS`). `fsync` maps to `f_sync`. Without `IMMEDIATE_FSYNC`, `write()` does not sync. | Code, Doc |
| Next number | `next_index()` scans `/sdcard/LOGS` with `readdir`, parses `LOG%5u`, returns highest + 1. If `opendir` fails it returns 1. | Code |
| Write error | `fwrite` short count: `fclose`, `stop("write-failed")`, ring freed, logging off for the rest of the power cycle. No retry, no remount. | Code |
| Card full | Same path as a write error (`write-failed`). The file name also stops working at `LOG99999`: `%05u` prints six digits, the name exceeds 8.3 and `fopen` fails (`open-failed`). | Code, inference for the 8.3 point |
| No card, or mount fails | `sd mount=fail err=...`, then `stop("no-card-or-not-fat")`: capture off, ring freed, task ends. One attempt, no retry. | Code |

Rates from the logs: the 64-minute ride log is 10.4 MB, about 2.7 KB/s of console text. Other bench logs run about 1.5 KB/s. At the higher rate the 128 KiB ring holds about 47 s of output, which is the budget for a stalled card.

Card in use during the bench logs (from the mount lines): `name=USD00`, 60 350 MB, SDHC/SDXC, FAT32 volume of 60 335 MB, about 60 GB free. A 60 GB card at 2.7 KB/s takes over 6 000 hours to fill. Capacity is not a practical risk. The cluster size on this card was not recorded.

### 1.2 What a power cut can lose or damage

Guaranteed by the code (no FatFs knowledge needed):

- Anything still in the ring or in the stdio buffer is lost. That is at most 0.5 s of output in the ring plus whatever the writer had not yet taken, plus up to the 2 s since the last `fsync` for data already handed to FatFs.
- The producers never block, so a stuck card cannot stall the display or telemetry. It costs log bytes after about 47 s.
- Nothing is ever deleted or overwritten while logging. Existing files are only touched by the one open file's appends. (Exception: the `opendir` failure case in 1.5.)

Documented FatFs behaviour (Doc):

- `f_sync` does what `f_close` does but leaves the file open. Without it, data written since the last sync is lost in a crash; with periodic syncs, only data after the last sync is lost.
- FatFs's own application note describes the critical section of a write. An interrupted write can leave: a rewritten file's data collapsed, an appended file reverting to its earlier state, a new file disappearing, a created file remaining with no content, and lost clusters. A cross-link is possible if the interruption lands in the part that updates the cluster chain. Files not open for writing are not affected.
- The FatFs pages I could read do not state which of the FAT, the directory entry and the sector cache are written when, because that is in figures I could not read. See the first inference below.

Inference (not measured; settle with the bench test in 1.7):

| Stage | Likely state after a cut | Why, and what would settle it |
|---|---|---|
| Unflushed data | Lost, up to about 2.5 s | Code arithmetic above. The bench test measures the real figure. |
| New file, just created at boot | Either absent, or present with size 0 and no cluster | FatFs writes the directory entry through its sector cache, and the first sync is 2 s away. Two zero-byte logs exist among the files copied off the card (LOG00247, LOG00249 of 67 files). I do not know why: those boots may have been reset within seconds by reflashing, and all file times on the PC are copy times. They are consistent with this row, not proof. |
| Directory entry size | Last synced size, not the real size | Size and cluster start are updated at `f_sync`/`f_close`. This is the main data-loss mechanism and is bounded by the 2 s sync. |
| FAT | Normally consistent. An interrupted cluster allocation can leave a chain with no owner (a lost cluster, at most one 32 KB-class cluster per ride) or a chain longer than the file size says. A cross-link needs a cut inside the short window where the chain is rewritten; the logger only appends, so it never frees chains. | FatFs doc critical-section note. ESP-IDF's default `use_one_fat=false` suggests two FAT copies, but the number of FATs on the existing card was not read, and which tool formatted it (`sd format` path) was not checked. A card reader plus `fsck.fat -n` on the real card settles both. |
| The SD card itself | The card's own controller can lose or corrupt a block it is programming when power drops. Firmware cannot influence this. | A cheap SDXC card with no power-loss protection is the dominant unknown. Only repeated cuts on the actual card measure it. |
| A partly written 512-byte sector | Possible, as with any block device. | Same. |

### 1.3 What the firmware does on the next boot, per damaged state

| Card state | `live` behaviour | Evidence |
|---|---|---|
| No card, or card init fails | `SD mount=fail`, `SD log=off reason=no-card-or-not-fat`, ring freed in under a second. The display, startup animation, OBD and phone links all run. No retry until the next power cycle. | Committed boot logs under `docs/evidence/2026-12-05-parallel-links/live/` show exactly this with an empty slot (`err=ESP_ERR_INVALID_RESPONSE`) and then the startup animation, first dashboard refresh and OBD status lines. Code: only the `scanner` image waits for the card (up to 20 s); `live` does not. |
| FAT not mountable (`FR_NO_FILESYSTEM`, disk error) | Same as above. `esp_vfs_fat_sdspi_mount` returns `ESP_FAIL` without formatting and cleans up (v5.5 source). The reason string does not distinguish "no card" from "corrupt". Nothing repairs or reformats. `sd probe` and `sd format` exist but need USB, which a sealed unit does not have. | Code, Doc |
| Zero-length or half-created file from the last boot | Ignored. `next_index` counts the name and the new log is numbered after it. The empty file stays on the card. | Code |
| Lost clusters | Not detected. FatFs does not check chains at mount. `esp_vfs_fat_info` (called by `print_card`) uses the FAT32 free-cluster hint, so the free space shown may be slightly wrong. The cluster stays lost until a `fsck` or a reformat. | Inference. Measured side: mount plus free-space query takes 0.08–0.23 s in every log of the 318-file card, so the hint has been trusted. After a cut it may be invalid and force a full FAT scan, which for a 60 GB card with a few MB of FAT over SPI at 20 MHz could take seconds. Not measured. It runs in the logger task, not the UI. |
| Cross-linked or corrupt FAT | Not detected. The next log's allocations follow the damaged FAT and could overwrite another file's clusters silently. | Inference |
| `LOGS` directory unreadable | `opendir` fails, `next_index` returns 1, and `fopen("w")` truncates `LOG00001.TXT` if it exists. See 1.5. | Code |

So: `live` boots and runs without a usable card, and it does so silently apart from the log line. A failed card is survivable for the display. What is missing for the sealed gate is any way for the unit to say so (the state is only visible on the console) and any recovery path other than a USB command.

### 1.4 What I could not measure

- No log on this machine shows a real power cut. The 318 files on the bench card were ended by reflash resets and USB unplugs, which skip `fclose` in the same way but do not drop power to the card. Every non-empty file ends on a newline, 0 files end mid-line, and `dropped_bytes` is 0 in every log, but that says nothing about a cut mid-`f_sync`.
- The on-bike run on 2026-12-05 (13.25 V accessory feed, per #116) has no log on this machine.
- The write latency of `fsync` on this card was never recorded (the `sd probe` line prints one fclose time; none is in the files I found). Cost figures below that depend on it are marked.
- The decay of the 12 V rail at the board when the accessory feed drops. The step-down module's hold-up time determines whether the board sees an instant cut or a brownout ramp; the ESP32-S3 brownout reset behaviour is also unverified here.

### 1.5 Code observations worth fixing independent of power loss

1. **`next_index()` returns 1 when `opendir` fails**, then `fopen(path, "w")` truncates any existing `LOG00001.TXT`. A damaged directory therefore destroys the oldest log instead of refusing. Cheap fix: create exclusively (`"wx"`), and treat `opendir` failure other than "does not exist" as an error.
2. **A transient mount failure disables logging for the whole ride.** The card powers up with the board, and the first init after a cold power-on can fail where a second succeeds. One attempt, then off.
3. **The log never says whether the card is healthy** except on the console. `sd_log_active()` exists; nothing shows it on screen or in the maintenance page.
4. **File names overflow at 99 999.** At the bench rate this is far off (318 files in three days of heavy bench work), but the failure is silent.

### 1.6 Recommendations, in order of value for effort

| # | Change | Effort | Cost | What it buys |
|---|---|---|---|---|
| 1 | **Mount retry with backoff** (for example 5 tries over about 10 s, in the logger task, plus a later retry every few minutes while the ring still has room or after dropping it), and a distinct reason code for "no card" vs "mount failed" vs "open failed". Expose the state to the UI and to the maintenance page. | Low | None in write latency or wear. A few KB of ring held during retries; at 2.7 KB/s a 47 s retry budget is the ring size, after which bytes drop. | Survives a cold-start init failure; makes a dead card visible; satisfies the "card failure is survivable" item. |
| 2 | **Exclusive create and safe `next_index`.** Use `"wx"`, and if the directory cannot be read, do not log rather than guess. | Low | None. | Stops silent destruction of an old log (1.5, item 1). |
| 3 | **Keep the 2 s sync; do not turn on `CONFIG_FATFS_IMMEDIATE_FSYNC`.** Shortening the sync interval buys less lost data but raises exposure to the corruption window in proportion: each `f_sync` rewrites the data sector, the directory sector and possibly FSInfo, and the cut can land in any of them. Immediate fsync would sync at the 0.5 s drain rate, four times as often. Sector-level wear is not a concern either way: about 3 sectors per sync is roughly 1 KB/s of extra physical writes on a card that sees 1.5–2.7 KB/s of data. If the owner wants less loss, 1 s is the cheapest step; I would not go lower. | Trivial | 1 s: about twice the sync traffic (~0.75 KB/s more physical writes), plus an `fsync` stall per second in the logger task only. Latency not measured. | Bounded loss of ≤ about 1.5 s instead of ≤ 2.5 s, at a corruption-exposure cost. Value is small; listed to settle the question. |
| 3a | **Start each ride's file with a short, immediate sync** after `fopen` (write the `SD log=on` line, `fflush`, `fsync`) so the directory entry and first cluster exist within the first second rather than the first 2 s. | Trivial | One extra sync per boot. | Shrinks the "zero-length file" window to the 0.5 s before the first sync. |
| 4 | **Pre-allocate the file** (fixed-size log, for example 16 MB, with the end found by scanning for the first NUL when reading), or log into a fixed ring of preallocated files. Allocation then happens once at boot, and appends later change only the directory size/date and data sectors, not the FAT. The VFS layer has `ftruncate`; whether FatFs's `f_expand` is enabled in ESP-IDF was not checked, and `ftruncate`-extend may leave unwritten cluster contents. | Medium | A one-time boot cost: 16 MB written at the card's effective SPI rate (unmeasured; at an assumed 1–2 MB/s that is 8–16 s of background writing and 16 MB of wear per boot). Readers (`fetch.py`, the Wi-Fi download) must handle the NUL tail; a pre-written zero fill adds the cost, a lazily-extended one may expose stale card data. | Removes the FAT-chain rewrite from the steady state, which is the cross-link and lost-cluster window. Still exposed during the boot-time allocation. |
| 5 | **A recovery path from a bad filesystem, reachable without USB**: on `FR_NO_FILESYSTEM` or repeated mount failure, offer "format card" in the Wi-Fi maintenance page (explicit owner action, never automatic), using `esp_vfs_fat_sdcard_format`. Keep the allocation unit explicit. | Medium (depends on #116's maintenance mode) | One full format: erase wear is negligible. All logs lost, so it must be explicit. | The only way to recover a corrupted sealed card. Without it, one bad cut ends logging permanently. |
| 6 | **Bound the number of files** only to keep the name range safe: wrap the counter or refuse cleanly at 99 999. Capacity itself needs no limit. | Low | None. | Removes the silent overflow. Low priority. |
| 7 | **Card choice** (hardware, not firmware): an industrial or SLC card with power-loss protection, and a smaller FAT32 partition (for example 8–16 GB) so the FAT and any scan stay small. | Money | None. | The dominant unknown in 1.2 is the card's own controller; this is the only mitigation for it. |
| 8 | **Feed-drop warning** (hardware): sense the 12 V rail through a divider and stop writing when it drops, or add a supercapacitor hold-up. | High | Board change. | Would turn the cut into a controlled stop. Not justified until the bench test shows damage. |

Not recommended: `use_one_fat` (documented as less reliable, and it only applies when formatting), `disk_status_check_enable` (meant for cards removed while mounted; slows IO).

### 1.7 Bench test procedure for the #116 acceptance item "power removed while the logger is writing"

**Goal.** Show that after repeated hard power removals during normal logging, the card mounts, no earlier log changes, and the loss per cut is within the documented bound.

**Rig.**

- The unit to be sealed (or the same board and card), powered from a 12 V supply through the same step-down module and connector that the bike lead will use.
- A relay or low-side MOSFET switch in the 12 V input, driven by a small controller (a spare microcontroller or a USB relay board) that cycles: power on, wait a random delay, power off, wait off-time, repeat. It writes one line per cycle to a file on the PC: cycle number, on-time, delay, off-time, from a single clock.
- Realistic load: the Vgate simulator (`tools/obd/vgate_sim.py`) and, if available, the phone, so the log runs at the ride rate (1.5–2.7 KB/s). A quiet board writes less and hits fewer sync windows.
- No USB cable. USB VBUS would keep the board powered through the cut and make the test meaningless. Capture is from the card.
- If a scope or logic analyser is available, record the 12 V rail and the 3.3 V rail decay once, so the test states which kind of cut it covered (hard cut versus slow decay). Run the whole test twice if the decay is measurably slow: once with the switch alone, once with the switch plus a bleed load.

**Cut timing.** Draw the delay after power-on uniformly at random so cuts land in every phase of the 0.5 s drain and 2 s sync cycles. Use these bands, with the counts below:

| Band | Delay after power-on | Purpose |
|---|---|---|
| A | 0.2–3 s | card init, mount, file creation, first sync |
| B | 3–60 s | steady logging, all phases of drain and sync |
| C | 60–300 s | a few long runs so more than one cluster is allocated before the cut |

**Repetitions.** 300 cycles: 60 in A, 200 in B, 40 in C. Zero failures in 300 trials bounds the failure rate below about 1% at 95% confidence (rule of three). That detects gross problems; it does not prove the card safe over years of daily rides, which is on the order of thousands of cuts. Say so in the record. At about 40 s per cycle the run is about 3.5 hours.

**What to check.**

Phase 1 (cycles 1–30): run every check below after every cycle.

1. Remove the card and image it first (`dd` or equivalent) and keep the image only on failure. Never let the host repair the volume before the check.
2. Read-only filesystem check on the image: `fsck.fat -n` (Linux or WSL) or `chkdsk` without `/f`. Record: clean, or each warning (lost clusters, cross-linked files, unreadable directory entries, dirty flag).
3. Manifest check: name, size and SHA-256 of every earlier log must equal the manifest taken after the previous cycle. The only file allowed to change is the file from the last cycle.
4. For the last cycle's file: it exists; its size is at least the data expected up to the last sync (see below); the tail has no NUL bytes or garbage; the last complete line parses as `+SSS.mmm ...`; the file's last timestamp `T_last` is close to the cut time. Loss estimate = (cut time − power-on time − boot offset) − `T_last`, where the boot offset (power-on to the firmware's uptime zero) is measured once on the rig, for example with a probe on the 3.3 V rail, because the logs only carry uptime. Pass if the loss is at most about 2.5 s (2 s sync + 0.5 s drain). Record the distribution, not just pass/fail.
5. Numbering: the next boot's file is the highest existing number plus 1. A zero-length file is recorded and counted, not failed, but its rate per band is reported (it should only occur in band A).
6. Boot after the cut: the next power-on's log shows `SD mount=ok` and `SD fs total_mb=... free_mb=...`. Record the mount-to-`SD log=on` time (from that file's first lines). A jump from the usual 0.08–0.23 s suggests a FAT scan.
7. `free_mb` consistency: free space decreases by about the sum of file sizes rounded up to clusters. A larger drop than expected is lost clusters.

Phase 2 (cycles 31–300): run in batches of 10 with a full check after each batch. If any batch fails, bisect that batch by repeating its cycles with a check after each.

**Pass criteria.**

- No volume that fails to mount on the board or the host, and no `fsck` finding of cross-links, unreadable directory entries or a damaged `LOGS` directory in any cycle.
- No earlier log changed.
- Loss per cut ≤ about 2.5 s in every cycle, and every cycle after a mount failure or open failure explained.
- Lost clusters, if any, counted. The owner decides the acceptable rate. For scale: one lost 32 KB-class cluster per cut for a thousand cuts is 32 MB of a 60 GB card.

**Fail.** Any non-mounting volume, any cross-link, any altered earlier log, or logging off on a boot after a cut that the card could have served. A single such event stops the test and goes to the owner with the image.

**Also run once, when the other branch lands:** cuts during a Wi-Fi log download and during a log clear. A clear deletes files, which is the only case where the logger-era code frees cluster chains, so it is the highest-risk window; it should be tested separately and with its own pass criteria.

### 1.8 Summary of the three findings from Part 1

1. The write path is sound for the display and telemetry: no consumer ever waits on the card, a missing or failed card turns logging off cleanly, and `live` boots and runs without it (committed no-card boot logs show it). The cost is that failure is silent and final for that power cycle.
2. A power cut loses at most about 2.5 s of log by design (2 s sync, 0.5 s drain). Corruption beyond that is determined by FatFs's cluster-chain update window (documented, not measured) and by the card's own controller (unmeasurable from firmware). Nothing in the firmware shortens that window, and nothing recovers a corrupted volume.
3. The most valuable cheap changes are mount retry with a visible card state, exclusive file creation with a safe `next_index`, and an explicit recovery path (format from the maintenance page). Changing the sync cadence is the least useful lever.

## Part 2. Idle rule for maintenance entry (RPM evidence and closed-throttle threshold)

### 2.1 Data

The only real-engine data on this machine is the 2026-12-03 ride log (about 64 minutes; the engine ran for about 59 of them). The other 2026-12-04 and 2026-12-05 logs (SD card files and USB captures) contain Vgate simulator values, which `tools/obd/vgate_sim.py` documents as synthetic, so they are excluded; no 2026-12-05 on-bike log exists on this machine. This is one motorcycle, one ride, in cool weather (intake air 18–30 °C, so no warm-ambient or freezing-start data), and one oil-temperature sensor.

Method: fresh OBD readings only (`q=valid`, `ok=1`) of RPM (PID 010C), speed (010D) and oil temperature (015C). Each RPM reading is paired with the latest speed reading at most 3 s older (the firmware's stale limit). A sample counts as stationary when that speed is 0 km/h. RPM = 0 (key on, engine off, 36 samples) is reported separately and excluded from the idle distributions. "Strict" additionally requires the next speed reading, if within 3.5 s, to be 0 as well, which removes launches and roll-aways. Speed readings arrive about every 3 s and are whole km/h, so "zero" means under 1 km/h.

Oil temperature is the only temperature logged; there is no coolant temperature, so warm versus cold is split on oil temperature, with 70 °C as an arbitrary line chosen from the step-down in the table below. Oil lags coolant.

### 2.2 Distribution (RPM at fresh zero speed, engine running)

| Group | n | min | median | p95 | p99 | max |
|---|---|---|---|---|---|---|
| All | 1182 | 350 | 1233 | 1992 | 2700 | 3566 |
| All, strict | 1080 | 350 | 1225 | 1604 | 1902 | 2536 |
| Cold, oil < 70 °C | 392 | 350 | 1511 | 1660 | 2234 | 2728 |
| Cold, oil < 70 °C, strict | 374 | 350 | 1506 | 1629 | 1675 | 2318 |
| Warm, oil ≥ 70 °C | 790 | 1050 | 1197 | 2169 | 2728 | 3566 |
| Warm, oil ≥ 70 °C, strict | 706 | 1050 | 1191 | 1288 | 1990 | 2536 |

By oil temperature (all samples):

| Oil °C | n | min | median | p95 | max |
|---|---|---|---|---|---|
| < 30 | 107 | 350 | 1587 | 1644 | 1777 |
| 30–50 | 178 | 1321 | 1500 | 1582 | 1668 |
| 50–70 | 107 | 1174 | 1359 | 2186 | 2728 |
| 70–90 | 157 | 1050 | 1201 | 1690 | 2486 |
| ≥ 90 | 633 | 1058 | 1195 | 2249 | 3566 |

Reading it:

- The one 350 rpm sample is the first reading after the engine caught, during cranking. Excluding it, the cold minimum is 1174.
- Fast idle is visible and continuous, not a step: the first 5-minute stationary period (oil 17–50 °C) has a median of about 1530, and the median falls through about 1385, 1277, 1240 to about 1180 as oil passes 55, 65, 75 and 80 °C. Steady warm idle is about 1050–1340. The longest steady hot stationary period in the ride (about 105 s, oil 115–118 °C) ranged 1112–1342.
- Everything well above 1700 is short. The 28 distinct episodes above 2000 rpm at zero speed are throttle blips at a stop, or rolling away between speed readings that are about 3 s apart.

### 2.3 An RPM limit was proposed and rejected

This section first proposed a 2000 rpm idle limit. The owner rejected it (2026-12-06): a limit that high is not idle, it is the throttle being opened to raise the idle. The data in 2.2 shows why no RPM figure works:

- Cold fast idle is automatic (the ECU raises it, not the rider) and reached 1777 rpm in this log.
- Warm idle is about 1050–1340 rpm.
- A limit low enough to mean "throttle closed when warm" (about 1400) refuses every cold start; a limit high enough to pass cold fast idle (about 1800 or more) allows a rider who is holding the throttle open to 1800–2000 rpm. One figure cannot be both.

The rule recorded in #116 is therefore: speed a fresh zero, throttle position (PID `0111`) fresh and closed, and RPM fresh and valid with no limit of its own. 2.4 is the evidence for the throttle threshold. The tables in 2.2 stay as the evidence against an RPM limit.

### 2.4 Throttle position at zero speed

Same ride log, same freshness rules as 2.1. Each stationary RPM sample (engine running, fresh zero speed) is paired with the latest `0111` reading at most 3 s older. n = 1182 samples, as in 2.2. `0111` is polled about every 3 s: the interval between readings is median 3.0 s, p99 3.09 s, maximum 3.23 s.

**The closed value.** `0111` is reported in steps of one count (0.39 %). In this log the closed throttle reads **15.7 % or 16.1 %**, which matches the Vgate bench record (15.7–16.1 %). Of the 1182 samples, 898 read 15.7 % and 221 read 16.1 %, so 94.7% read one of the two. The others are 9 at 16.5 %, 3 at 16.9 % and 51 samples at 18.0 % or more.

| Group | n | min | median | p95 | p99 | max |
|---|---|---|---|---|---|---|
| All stationary | 1182 | 15.7 | 15.7 | 16.5 | 27.3 | 29.8 |
| Cold, oil < 70 °C | 392 | 15.7 | 16.1 | 16.1 | 23.5 | 29.0 |
| Warm, oil ≥ 70 °C | 790 | 15.7 | 15.7 | 18.0 | 28.2 | 29.8 |

Throttle when RPM is at or below 1800 (idle, cold fast idle included; n = 1110), by oil temperature:

| Oil °C | n | min | median | p95 | max |
|---|---|---|---|---|---|
| < 30 | 107 | 15.7 | 15.7 | 16.1 | 16.1 |
| 30–50 | 178 | 15.7 | 16.1 | 16.1 | 16.1 |
| 50–70 | 93 | 15.7 | 15.7 | 16.1 | 18.0 |
| 70–90 | 150 | 15.7 | 15.7 | 15.7 | 16.1 |
| ≥ 90 | 582 | 15.7 | 15.7 | 16.1 | 28.2 |

Reading it:

- The closed value is stable to within one count, and cold fast idle does not change it: at the highest cold RPM the throttle still reads 15.7–16.1 %. That is what the owner's rule needs.
- There is a possible one-count shift with temperature: the cold bands sit on 16.1 %, the warm bands on 15.7 %. One log cannot say whether this is temperature, time or the sensor; it is the size of drift to expect and the reason to allow a margin.
- Samples above 16.1 % at idle-range RPM (the tails, up to 28.2 %) are the throttle being opened, between readings that were closed.

**`0111` during the episodes above 2000 rpm at zero speed.** There are 28 episodes (58 samples).

| Throttle reading in the episode | Episodes |
|---|---|
| Every reading in the episode ≤ 16.5 % (closed) | 17 |
| At least one reading at 18.0 % or more | 11 |

The highest throttle reading per episode in the 11 open episodes runs from 18.0 % to 29.8 %. So a closed-throttle threshold separates idle from those 11 episodes but not from the other 17. In the 17, the RPM was high while every throttle reading near it was closed. The log cannot say why; the likely reasons are a blip that fell between two readings 3 s apart, and RPM still falling after the throttle had closed. Neither can be confirmed without a faster poll.

### 2.5 Proposed closed-throttle threshold

**Throttle at or below 17.0 %** (closed value 15.7–16.1 % plus a margin of 0.9 percentage points, about two counts over the highest steady closed reading, 16.1 %). The next reading up in the data is 18.0 %, so the threshold sits in the gap between 16.9 % and 18.0 %.

| Measure at 17.0 % | Samples | Share |
|---|---|---|
| Stationary samples refused | 51 of 1182 | 4.3% |
| of which cold (oil < 70 °C) | 9 | |
| of which warm (oil ≥ 70 °C) | 42 | |
| Refused: all read 18.0 % or more (clearly open) | 51 | |
| Allowed although above the closed value (16.5 % and 16.9 %) | 12 | |
| Wrongly allowed: RPM above 2000 with throttle reading closed | 32 of 58 | 55% |
| Wrongly allowed: RPM above 1800 with throttle reading closed | 39 of 72 | 54% |

Of the 32 allowed samples above 2000 rpm, 27 have an open throttle reading immediately before or after them (a neighbouring poll within about 3 s), which fits a blip between readings. 5 do not (RPM 2054–2443 with the throttle closed on both sides). So a single fresh closed reading still allows entry during or just after a blip about half the time.

Cold fast idle is not wrongly refused: no sample at RPM 1800 or below with oil under 50 °C read above 16.1 %, so none of those would have been refused.

**Freshness window the rule needs.** With a poll interval of about 3 s and a worst case of 3.23 s, a reading can be up to about 3.3 s old before the next one arrives. The firmware's 3 s stale limit therefore already refuses an occasional healthy reading; the rule needs a window of about 3.5 s, or a faster `0111` poll while the press is held. To make a blip between polls unlikely to pass, require the press to span at least two consecutive closed readings, the one before and the one after the pressed moment (about 6 s). On this ride that rule passes 1023 of 1182 stationary samples, refuses 159, and lets through 5 samples above 2000 rpm (8 above 1800), from 32 and 39 with one reading. Evaluating it at the end of the hold and continuously during it are both possible; that is a design choice for #116.

### 2.6 Limits

- One ride, one motorcycle, one throttle body, intake air 18–30 °C. No warm-weather, freezing-start or second-bike data.
- The 15.7/16.1 % closed value is the sensor's reading at this idle-speed screw and throttle-body setting. A throttle-body cleaning or adjustment, a sensor replacement or a TPS relearn can move it. A threshold set from this log should be a configuration constant, and the closed value should be re-read from the first logs after any such work.
- The one-count difference between cold and warm closed readings hints at temperature drift. The margin above covers about two counts and not much more; a larger drift in other conditions would refuse entry (safe, but annoying), not allow a wrong entry.
- `0111` is not a throttle command. A rider blip faster than the poll interval is invisible to it, as the 17 closed episodes above show.
- Speed zero is a km/h integer read about every 3 s, as in 2.1.
- No 2026-12-05 on-bike log was found, so the accessory-feed (13.25 V) run is not covered.

## References

- ESP-IDF v5.5 `components/fatfs/Kconfig`: https://raw.githubusercontent.com/espressif/esp-idf/release/v5.5/components/fatfs/Kconfig (defaults: `FATFS_IMMEDIATE_FSYNC` n, `FATFS_PER_FILE_CACHE` y, `FATFS_LFN_NONE`, codepage 437, `FATFS_VFS_FSTAT_BLKSIZE` 0).
- ESP-IDF v5.5 `esp_vfs_fat.h`, `vfs_fat_sdmmc.c`, `vfs_fat.c` (mount config fields and defaults, mount failure and cleanup path, `fsync` → `f_sync`, `write` → `f_sync` only under `IMMEDIATE_FSYNC`): https://raw.githubusercontent.com/espressif/esp-idf/release/v5.5/components/fatfs/vfs/
- ESP-IDF FAT filesystem docs (no power-loss statement; `use_one_fat` is less reliable): https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/storage/fatfs.html
- FatFs `f_sync`: http://elm-chan.org/fsw/ff/doc/sync.html; `f_close`: http://elm-chan.org/fsw/ff/doc/close.html; `f_mount`: http://elm-chan.org/fsw/ff/doc/mount.html; `f_mkfs`: http://elm-chan.org/fsw/ff/doc/mkfs.html
- FatFs application note, "Critical Section" and "Limits": http://elm-chan.org/fsw/ff/doc/appnote.html
- Repository: [`firmware/waveshare/main/sd_log.c`](../../firmware/waveshare/main/sd_log.c), [`sd_card.c`](../../firmware/waveshare/main/sd_card.c), [#116](https://github.com/SumedhSankhe/interceptor650-mfd/issues/116), no-card boot logs in `docs/evidence/2026-12-05-parallel-links/live/`.
