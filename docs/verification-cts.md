# Phone time over the Bluetooth Current Time Service

Status 2026-11-30 (Pacific): documentation review, portable decoding, host tests and a bench-only firmware image are complete, and the owner's iPhone (iOS 26.6.1) was tested on 2026-11-30. **Summary:** iOS Settings does not list the board, even with CTS and ANCS solicitation, so a one-time connection from a generic scanner app is needed to pair. After that, with no app, the iPhone serves trusted time over an encrypted bond. Reads land within a few tens of milliseconds of host UTC. The link survives a locked phone, the app being closed and zone changes. The board set its RTC from the phone. After an iPhone Bluetooth toggle, one tap in Settings reconnects; a board restart needs pairing again (RAM bonds). The test found and fixed a trust bug for notifications after a zone change. CTS cannot tell a hand-set phone clock from an automatic one. See [physical results](#physical-results-2026-11-30). Issue #28. This work builds on the rider clock and RTC driver in PR #25 (#23; [RTC record](verification-rtc.md), ADR-014) and the NimBLE configuration in ADR-013 ([BLE record](verification-ble.md)).

**Goal.** Without a backup cell, the PCF85063A loses time on any USB interruption (#27), so the rider clock shows `--:--` after every power-up. This bench tests whether the owner's iPhone can supply trusted UTC with no app and no internet connection, using the Bluetooth SIG Current Time Service (CTS). The clock must still work without a phone, and fabricated or unverified time must never be shown as valid.

## Sources

Read on 2026-11-30.

- Apple, *Accessory Design Guidelines for Apple Devices*, Release R32 Update 1 (page footers dated 2026-10-30), chapter 57 "Bluetooth Low Energy (BLE)" ([PDF](https://developer.apple.com/accessories/Accessory-Design-Guidelines.pdf)). Cited as ADG below.
- Bluetooth SIG, *Current Time Service* v1.1.0 ([HTML](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/CTS_v1.1.0/out/en/index-en.html)) and the *GATT Specification Supplement* (Current Time, Exact Time 256, Date Time, Day of Week, Adjust Reason, Local Time Information, Time Zone, DST Offset).
- Apple, *Apple Notification Center Service Specification* (2014-10-20), for the analogous app-less service.
- ESP-IDF `release/v5.5` NimBLE examples: `bluetooth/nimble/ble_cts/cts_cent`, `ble_cts/cts_prph` and `ble_ancs`. ESP-IDF 5.5.6 NimBLE headers and Kconfig in the pinned container.

## What is verified and what is assumed

*Documented* means stated in a source above. *Reported* means forum, issue or third-party reports. *Assumed* means a working hypothesis for the bench. Nothing in this table has been observed with an iPhone.

| Question | Status | Evidence |
|---|---|---|
| iOS serves CTS to accessories | Documented | ADG 57.12.4: devices make Battery Service, CTS and ANCS available to an accessory; CTS supports Current Time and Local Time Information. ADG 57.14: CTS is implemented internally by iOS. |
| iOS sends an Adjust Reason | **Documented: no** | ADG 57.12.4 says the service does not provide one. The firmware logs the byte but no decision depends on it. |
| Services present immediately after connection | **Documented: not guaranteed** | ADG 57.12.4 requires the accessory to handle Service Changed indications. The firmware subscribes to Service Changed and retries discovery. |
| Roles | Documented in part | ADG 57.1: the accessory is a peripheral. With 57.12.4 and 57.14 this places the iPhone as central and GATT server and the accessory as GATT client. ADG 57.10 covers "the device acts as a Central and a GATT server". |
| Discovery procedure | Documented | ADG 57.14: use Discover Primary Service By Service UUID, not Discover All Services. |
| When to pair | Documented | ADG 57.10: when the iPhone is central and GATT server it may reject a request with Insufficient Authentication, and the accessory should then start pairing. Whether iOS actually rejects an unencrypted CTS read is **unknown** and is measured by the bench. |
| Bond retention | Documented; **the bench deviates** | ADG 57.10: a paired accessory "shall retain the distributed keys". This bench keeps bonds in RAM (ADR-013 convention), so they are lost on restart. |
| Advertising | Documented | ADG 57.4: flags, TX power, local name and services; ADG 57.5: 20 ms for at least 30 s, then a listed longer interval (152.5 ms used). |
| Settings shows the accessory because it solicits CTS | **Not observed on iOS 26.6.1** (2026-11-30) | Neither Apple document mentions service solicitation. Adafruit's nRF52 `client_cts` example advertises CTS as a solicited UUID, and its guide pairs from iOS Settings with no app. On the owner's iPhone neither CTS solicitation nor CTS plus ANCS solicitation listed the board; see [physical results](#physical-results-2026-11-30). |
| iOS notifies Current Time changes to an app-less accessory | Unknown | CTS 1.1 makes Notify mandatory for Current Time; no Apple statement. |
| Reconnection after the accessory restarts | Unknown; reported unreliable (see physical results for an iPhone Bluetooth toggle) | A Nordic DevZone report (iOS 14.7/14.8) says a bonded CTS peripheral did not reconnect automatically. |
| Current Time is local time | Documented | CTS 1.1: the local date and time of the server. Local Time Information gives the standard offset (15-minute units, −48…+56, −128 unknown) and the DST offset (0, 2, 4, 8 = 0, 0.5, 1, 2 h; 255 unknown). UTC = local − (zone + DST). |
| CTS requires encryption | **Observed on iOS 26.6.1** | CTS 1.1 states no security requirement; ADG implies a paired link ("as long as it is paired"). |
| ESP-IDF example fit | Documented | `cts_cent` is a central that scans for advertisers of 0x1805; an iPhone does not advertise CTS, so it does not apply. `ble_ancs` is a peripheral acting as GATT client (security on connect, legacy pairing, persistent bonds). This bench follows its structure with Secure Connections, MITM and RAM bonds instead. |
| NimBLE build constraint | Verified in the container | `CONFIG_BT_NIMBLE_GATT_CLIENT` depends on `CONFIG_BT_NIMBLE_ROLE_CENTRAL`, so the image compiles the central role but never scans or initiates. `ble_hs_adv_fields` has `sol_uuids16`. |

## Bench design

**Build.** `-DMFD_CTS_BENCH=ON` with `MFD_REDUCED_DRAW_BUFFERS=ON` and `sdkconfig.defaults;sdkconfig.ble.defaults;sdkconfig.ble-cts.defaults`. CMake refuses to combine it with the RTC, Wi-Fi or BLE qualification benches and rejects persistent bonds, legacy pairing or a missing GATT client. It runs the interactive dashboard so the rider clock is visible. Wi-Fi is never initialized.

**Advertising.** Connectable undirected advertising with flags, TX power, the local name `MFD-CTS-BENCH` and a 16-bit service solicitation for 0x1805. The console command `solicit ancs` adds a 128-bit ANCS solicitation and moves the name and TX power to the scan response (ADG 57.4 allows this); `solicit cts` restores the baseline, as does any restart. The board never subscribes to ANCS. 20 ms for 30 s, then 152.5 ms. A new static random address at every start; the factory address is never used. Advertising starts at boot and resumes after every disconnection.

**Connection sequence** (`firmware/waveshare/main/cts_bench.c`):

1. The iPhone connects as central. The board discovers 0x1805 by UUID, its characteristics and the Current Time CCCD, then the phone's GATT service and its Service Changed characteristic. If CTS is absent, discovery is retried every 2 s, at most five times, and again on any Service Changed indication.
2. The board reads Current Time without encryption first. If iOS rejects it with Insufficient Authentication (0x05) or Insufficient Encryption (0x0F), the board requests pairing (ADG 57.10). If iOS answers, the value is reported as unverified and the board still requests pairing, because trust requires a bond.
3. Pairing is LE Secure Connections only, MITM required, display-only I/O capability, bonding with ID and encryption keys. The six-digit passkey is provisioned for one pairing over USB by the host tool and entered on the iPhone. It is never logged or stored. A link that is not authenticated within 60 s, or whose security fails, is dropped. Stale keys are deleted, as in the BLE bench.
4. On an authenticated link the board reads Local Time Information (0x2A0F), Current Time (0x2A2B) and Local Time Information again, subscribes to Current Time notifications and Service Changed indications, and logs the raw bytes and the decoded result. The offsets count as confirmed only when both Local Time Information reads are identical. A notification carries no offsets: it is logged with the last read offsets as unverified, then the three reads are repeated.

The board writes nothing to the phone except the two CCCDs. It never writes the phone's time.

**Conversion and trust** (`firmware/include/mfd/cts.hpp`, host-tested):

| Outcome | Condition | UTC produced | Clock quality |
|---|---|---|---|
| Rejected | Current Time not exactly 10 bytes, year/month/day unknown (0), any field out of range, Day of Week inconsistent with the date | No | Unknown |
| Rejected | Local Time Information absent, unreadable, not 2 bytes, zone or DST unknown, or a reserved value | No | Unknown |
| Rejected | UTC before the firmware floor (2026-11-01T00:00:00Z) or after 2099-12-31T23:59:59Z (RTC range) | No | Unknown |
| Unverified | Link not encrypted, not MITM-authenticated, not bonded or key shorter than 16 bytes | Yes (logged only) | Unverified |
| Unverified | Offsets not confirmed for that Current Time: a notification, or Local Time Information reads before and after Current Time that differ or failed. This is the default when a caller does not state otherwise | Yes (logged only) | Unverified |
| Unverified | RTC already trusted and phone UTC differs from it by more than 300 s (provisional bench limit) | Yes (logged only) | Unverified |
| Trusted | Otherwise | Yes | Trusted |

The fraction (1/256 s) is truncated to milliseconds. The phone's total offset is compared with the bench zone rule (US Pacific) and logged as `rule_match`; it is not adopted. Whether the phone offset should replace or update the configured zone rule is an owner decision (#28).

**Automatic RTC setting (owner-approved 2026-11-30, commit 5050361).** The first images were read-only, and the RTC was written only by `rtc`. After the iPhone tests, the owner approved automatic setting. Every fresh read result is offered to `mfd::cts::AutoSync` (host-tested) in its own task, so the BLE host task never waits on the bus:

| RTC state | Phone value | Action |
|---|---|---|
| Any | Not trusted (link, fields, offsets) | Ignore |
| Trusted | Trusted, \|difference\| ≤ 1 s (the RTC reference has one-second resolution) | Skip, in sync |
| Trusted | Trusted, 1 s < \|difference\| ≤ 300 s | Set (correct drift) |
| Trusted | Differs by more than 300 s | Ignore, jump refused |
| Not trusted (power loss) | First trusted value | Hold; read again after about 6 s |
| Not trusted | Second trusted value ≥ 5 s later (owner's choice, first 60 s), within 1 s of the first on the monotonic timeline | Set |
| Not trusted | Second value disagrees (phone clock jumped) | Hold again with the new value |

The two-read rule catches a phone clock that changes within those 5 s, which mainly guards against a bad read. It cannot catch a phone left steadily on a hand-set wrong time, because CTS does not say whether phone time is automatic. With an untrusted RTC, such a time would be written. `auto off` disables automatic setting until restart; `auto on` re-enables it. The write uses the same aligned path as `rtc`.

**Automatic setting results (2026-11-30, iOS 26.6.1, persistent-bond image).** Each run started with a USB unplug of about 10 s (`reset_reason=1`, power-on), so the RTC was `oscillator-stopped`. The owner then tapped the device in Settings once and typed nothing:

| Image | Link (encrypted with stored keys) | `auto` hold | `auto` set | Panel |
|---|---|---|---|---|
| Commit 5050361 (60 s confirmation) | 20:23:02.559Z | 20:23:03.393Z, `wait_ms=60000` | 20:24:05.560Z, `reason=confirmed` | `--:--` → time |
| Commit 3f64fd7 (5 s confirmation; image SHA-256 `DD0D92FE72CEDB8032C73F85B33DF88057B20C08F0640F788E838234502F74C2`) | 20:27:28.556Z (`secured=1` 0.4 s later) | 20:27:29.784Z, `wait_ms=5000` | 20:27:36.914Z: `auto set unix=1796070456 … reference=0 error=ESP_OK`, `auto-after state=synchronized` | `--:--` → time (owner) |

With the 5 s confirmation, trusted time reached the RTC and the panel 8.4 s after the tap, with no pairing and no command.

The explicit `rtc` console command remains available. It:

1. reads both characteristics again and waits up to 5 s for that fresh value;
2. reads the RTC and re-runs the trust decision with the RTC as reference when it is already trusted;
3. refuses unless the result is Trusted;
4. holding the display/I²C lock, waits until the phone-derived UTC is 0.492 s into a second and calls `rtc_set()`, so the PCF85063A's first increment (0.507813–0.507935 s after STOP release) lands on the next second;
5. reloads the dashboard clock and logs the RTC before and after.

The elapsed time between reception and release is added from the monotonic timer. The BLE read latency (half a round trip, not measured) is not compensated.

**Console** (USB Serial/JTAG; replies start with `CTS `): `status`, `key NNNNNN`, `read`, `rtc`, `auto on|off`, `clock` (RTC state), `adv`, `noadv`, `solicit cts|ancs`, `pair` (start pairing on the current link, one time; in `live` the only way to bond, after `key NNNNNN`), `forget` (disconnect and clear RAM bonds), `restart`. `tools/cts/bench.py PORT LOG` opens the port with DTR/RTS deasserted, timestamps every line with host UTC, writes a new private log, shows only `CTS` lines and board errors on screen (`--verbose` shows all), prints host − phone UTC for every result and generates the passkey for `key` without logging it.

**Privacy.** The firmware and tool never print peer addresses, the passkey or the phone's name. The iPhone's model and name are not needed; record only the iOS version. Keep logs outside the checkout.

## Host verification (2026-11-30)

| Check | Result | Command / environment |
|---|---|---|
| `cts_test` and the five existing C++ suites, simulator fixture | PASS | g++ 13.3 (`espressif/idf:v5.5.6` image) `-std=c++17 -Wall -Wextra -Werror -pedantic`; `cts_test` also with `-fsanitize=address,undefined` |
| `cts_test`, `clock_test` on Windows | PASS | MSVC 19.41 `/std:c++17 /W4 /WX /permissive-`; `cts_test` also with `/fsanitize=address` |
| Bench tool tests | PASS, 4 (`tools/cts`), 4 (`tools/rtc`) | `python -m unittest discover -s tools/cts` |
| Firmware: interactive, endurance, RTC bench, Wi-Fi bench, BLE central, BLE peripheral, CTS bench | PASS | The embedded workflow command in `espressif/idf:v5.5.6@sha256:bf72fe7a…`, vendor `39154b69`; dependency lock unchanged |
| CMake guards | PASS | `-DMFD_RTC_BENCH=ON -DMFD_CTS_BENCH=ON` and a CTS build on the peripheral-only configuration (no GATT client) both fail at configure with the intended messages |

| Image | Size | Note |
|---|---:|---|
| Endurance | 1,123,536 B | Same as PR #25; the CTS code is not in ordinary images |
| RTC bench | 1,126,112 B | Same as PR #25 |
| BLE peripheral bench | 1,411,440 B | Reference |
| CTS bench | 1,429,280 B | SHA-256 `10EDA356310E29FA770D74310E745E14C81AC33107FD0352379F2AA0C5100D82`; static DIRAM 147,703 B used (43.22 %) |

The resolved CTS configuration has `ROLE_CENTRAL`, `ROLE_PERIPHERAL`, `GATT_CLIENT` and `GATT_SERVER` set, `SM_SC` on, `SM_LEGACY` and `NVS_PERSIST` off. The central role also turns `ROLE_OBSERVER` on despite `sdkconfig.ble.defaults`; the firmware never scans. Runtime heap after NimBLE start is in [first boot](#flash-and-first-boot-2026-11-30); heap while connected is not yet measured (`status` reports it). These are host results, not hardware qualification.

## Flash and first boot (2026-11-30)

The CTS bench image (commit 308ffa0, 1,429,280 B, SHA-256 `10EDA356310E29FA770D74310E745E14C81AC33107FD0352379F2AA0C5100D82`) was written to the application partition at 0x10000 with esptool 5.7.0 and verified (digest matched). A 15 s boot capture, kept privately, showed:

- RTC `synchronized` at boot (trust marker present from the RTC session; the board had stayed on USB), so the rider clock showed time and the phone jump check will compare against it.
- First dashboard refresh at uptime 741,739 µs, 54 ms render.
- `CTS init us=102549 free=106063 largest=32768`: NimBLE start 102.5 ms; internal heap free 106,063 B, largest internal block 32,768 B after initialization.
- `CTS advertising=1 … interval_us=20000 solicit=1805`.
- `phy_init: … NVS has not been initialized`, expected: NVS is never initialized in radio benches, so no RF calibration is stored (as in the BLE record).

No phone had connected.

## Physical procedure (owner's iPhone)

Run only with the owner present. Record date, iOS version (Settings > General > About; version only), host time-sync status (`w32tm /query /status`), firmware commit and SHA-256. Keep logs private and outside the checkout. Do not record device names, addresses or serial numbers. On the iPhone, keep the time zone set automatically unless a step says otherwise.

**Preparation**

1. Build the CTS image in the pinned container (see [target README](../firmware/waveshare/README.md)). Flash only the application at 0x10000, as for the BLE images.
2. Start `python tools/cts/bench.py COM3 PRIVATE/cts-1.log`. Check `CTS boot` and `CTS advertising=1`. Run `clock` and note the RTC state; after a USB power-up it is expected to be `oscillator-stopped`, and the panel shows `--:--`.

**A. Discovery and pairing from Settings (no app)**

3. On the iPhone open Settings > Bluetooth. Note whether `MFD-CTS-BENCH` appears under Other Devices, and how long it takes.
4. Type `key` in the tool; it prints a passkey. Tap the device on the iPhone. Record the sequence of `CTS` lines. In particular, record the status of the first unencrypted read (`read chr=2a2b status=… att=…`), which `pairing-request reason=` follows, and whether iOS showed a pairing prompt.
5. Enter the passkey on the iPhone. Expect `secured=1 … auth=1 bonded=1 keysize=16`, then `discovery done`, `result … reason=trusted`, and `subscribe chr=2a2b status=0`.
6. If the device does not appear in Settings, record that. As a diagnostic only, a generic BLE scanner app could make the connection, but that no longer tests the app-less path; record it separately.

**B. Accuracy against host UTC**

7. Run `read` five times, a few seconds apart. Record each `host - phone` difference, the raw bytes, `fractions` and `adjust`. Expect a few tens of milliseconds plus host-clock error. Note whether Fractions256 is always 0.
8. Record `zone_min`, `dst_min` and `rule_match` against the iPhone's displayed time zone.

**C. Trusted RTC set**

9. Run `rtc`. Expect `rtc set … error=ESP_OK` and `rtc-after state=synchronized`. The panel should change from `--:--` to the local time.
10. Run `clock` and compare with host UTC. Optionally use `tools/rtc/bench.py` (RTC image) later for edge timing; do not flash it during this session.

**D. Time zone and automatic time**

11. With automatic time on, change Settings > General > Date & Time > Time Zone (turn off Set Automatically, choose a distant zone, for example one with a half-hour offset). Record any `notify` line, its raw bytes and adjust byte, and the following `result`. UTC must stay the same within the latency; only `offset_min` changes; `rule_match` becomes 0.
12. Restore the original zone and turn Set Automatically back on. Record notifications.
13. Manual time test: turn Set Automatically off and set the time 10 minutes ahead. Record notifications and results. Run `rtc`: expect `rtc refused=jump-from-reference` because the RTC is trusted and the difference exceeds 300 s. Restore automatic time and confirm a later result returns to within milliseconds of host UTC.

**E. Locked phone and link loss**

14. Lock the iPhone for 2 minutes. Run `read` and `status`. Record whether reads still succeed while locked and whether the link stays up.
15. Turn iPhone Bluetooth off in Settings (not Control Center), wait 30 s, turn it on. Record whether and when the iPhone reconnects by itself (`link=1`), and whether encryption resumes without a new passkey (`secured=1` with no `passkey-used`).
16. Move the phone out of range or into a metal box until `link=0`, then return it. Record the reconnection time.

**F. Board power cycle**

17. Unplug USB for about 10 s and reconnect. Restart the tool with a new log. Expected by design: the RTC shows `--:--` again (no cell), the board has lost its RAM bond and uses a new address, so the iPhone sees a new accessory. Record whether the iPhone reconnects automatically (not expected), and what Settings shows for the old entry.
18. Forget the old `MFD-CTS-BENCH` entry on the iPhone, pair again with a new `key`, and repeat steps 7 and 9. Record the time from USB power to the first trusted result.
19. Run `restart` (software reset) once and record the same.

**G. Clean-up**

20. On the iPhone, Forget This Device for every `MFD-CTS-BENCH` entry. Run `forget` on the board. Restore the ordinary interactive image and verify it, as in the [BLE record](verification-ble.md). Clear the RTC trust marker if a later image could misread it (see the [RTC record](verification-rtc.md) open limitations).

| Physical check | Result |
|---|---|
| Accessory visible in iOS Settings with CTS solicitation only | FAIL (iOS 26.6.1; advertising verified on air) |
| Accessory visible in iOS Settings with CTS and ANCS solicitation | FAIL (iOS 26.6.1; advertising verified on air) |
| Unencrypted CTS read rejected (ATT status) | PASS: rejected with 0x05 Insufficient Authentication (iOS 26.6.1) |
| Pairing from Settings with passkey, LE Secure Connections, bonded | Not possible from Settings (device not listed). PASS after a one-time scanner-app connection: SC passkey, MITM, bonded, 16-byte key |
| Current Time and Local Time Information read; UTC within latency of host UTC | PASS: trusted; phone UTC 24–41 ms after the host command in five reads |
| Fractions256 resolution; Adjust Reason content | Sub-second fractions present; Adjust Reason 0x02 on every read (contrary to ADG 57.12.4) |
| Current Time notifications on zone change | PASS: notifications on change to India (+5:30); fresh read gave unchanged UTC, `rule_match=0` |
| Notification converted with cached offsets | **FAIL in the first image: 13.5 h wrong UTC labelled trusted** (log only; not applied). PASS with commit 1a09ebd: notifications and a mid-change read were unverified; first trusted value correct |
| Current Time notifications on manual time change | PASS: notified within about 4 s; Adjust Reason still 0x02 |
| Trusted RTC set from the phone; panel shows local time | PASS: `rtc` wrote 19:39:57Z with the trust marker; RTC had lost 0.65 s since its bench set |
| Large manual-time jump refused | PASS when the RTC is already trusted (jump 3,583,673 ms refused). Not protected when the RTC is untrusted: manual phone time reads as trusted |
| Reads with iPhone locked | PASS (about 2 min locked) |
| Link kept after the scanner app is closed | Link stayed up; app closure not yet confirmed |
| Automatic reconnection after iPhone Bluetooth toggle | FAIL within ~90 s; one tap in Settings > My Devices reconnects with stored keys, no app or passkey |
| Automatic reconnection after range loss | Not run: owner decision (the phone stays next to the display in use) |
| Behavior after board restart (RAM bonds, new address) | As designed: no reconnection; forget and pair again once from the scanner app (observed after the reflash) |
| iOS version | 26.6.1 |

## Physical results (2026-11-30)

iPhone on iOS 26.6.1, owner present, board on USB within about 1 m. The phone's model and name are not recorded.

**Advertising on air.** Checked from the bench PC with bleak 3.1.0 (WinRT) during each attempt. The address was not recorded and changes at every start.

| Image / mode | Advertising PDU (type, data) | Scan response | RSSI at PC |
|---|---|---|---|
| Commit 308ffa0 image, CTS only | ADV_IND: `01 06` flags; `09` name `MFD-CTS-BENCH`; `0A 09` TX power; `14 0518` solicited 16-bit 0x1805 | empty | −34 dBm |
| Commit 3119a41 image after `solicit ancs` | ADV_IND: `01 06`; `14 0518`; `15 d0002d121e4b0fa4994eceb531f40579` solicited 128-bit ANCS | `09` name, `0A 09` TX power | −34 / −41 dBm |

**iOS Settings.** In both modes the owner looked under Settings > Bluetooth and did not see `MFD-CTS-BENCH`. None of the four private console logs from the session contains a `CTS link=1` line, and `status` reported `link=0`, so the iPhone never connected. On this iOS version, a service solicitation alone did not make an app-less accessory appear in Settings. Apple does not document that it should; the expectation came from older third-party reports.

**One-time connection from a scanner app** (`solicit cts`, passkey provisioned with `key`). The owner connected once from a generic BLE scanner app (nRF Connect for Mobile; Nordic's Device Manager app did not connect, as it looks for its own service). Everything after the connection was done by the board and iOS:

| UTC (host log) | Board log | Meaning |
|---|---|---|
| 18:46:09.480 | `link=1 itvl_us=26250 … enc=0` | iPhone connected as central |
| 18:46:09.681 | `discovery service=1805 start=61 end=66`; 0x2A2B value 63, properties 0x12 (read, notify); 0x2A0F value 66, properties 0x02 (read) | iOS serves CTS with Current Time and Local Time Information; no Reference Time Information |
| 18:46:10.097 | `read chr=2a2b status=261 att=5 enc=0` | **iOS rejects an unencrypted read with Insufficient Authentication (0x05)** |
| 18:46:10.097 | `pairing-request reason=att-rejected` | Board requests pairing as ADG 57.10 describes |
| 18:46:19.723 | `secured=1 … enc=1 auth=1 bonded=1 keysize=16` | LE Secure Connections passkey pairing, bonded; 9.6 s including passkey entry |
| 18:46:19.723 | raw `ea070b1e0a2e13019402`, LTI `e000` → local 10:46:19 + 148/256 s, zone −480 min, DST 0 → **UTC 18:46:19.578Z, trusted**, `rule_match=1` | |
| 18:46:19.7–19.9 | `subscribe chr=2a2b status=0`, `subscribe chr=2a05 status=0` | Current Time notifications and Service Changed indications enabled |

- **Adjust Reason.** Every value carried `adjust=0x02` (external reference time update), although ADG 57.12.4 says iOS does not provide an Adjust Reason. The firmware makes no decision on it.
- **Fractions256.** Values seen: 65, 148, 157, 165, 169, 206, 235, 253; the phone reports sub-second time.
- **Agreement with host UTC.** For five `read` commands, the phone's UTC fell 24–41 ms after the host sent the command (host clock synchronized by w32tm; its error was not measured in this session). Two to three connection events at 26.25 ms explain most of that. The console's own `host − phone` figures (+107 to +269 ms) include USB batching of the reply lines and overstate the difference. Phone UTC minus the board's `esp_timer` stayed within 0 to +21 ms over 133 s, consistent with connection-event quantization.
- **Scanner app closed.** The link stayed up and a later read (18:51:53Z) was trusted; whether the app had been fully closed by then is not yet confirmed. `MFD-CTS-BENCH` then appeared under Settings > Bluetooth > My Devices.
- **iPhone Bluetooth off and on** (Settings switch). At 18:53:34.780 iOS sent a Service Changed indication, rediscovery found CTS absent, and at 18:53:35.197 the link closed (`reason=531`, HCI 0x13, remote user terminated). The board resumed advertising. After Bluetooth was turned back on, iOS did **not** reconnect on its own for about 90 s. One tap on the device in My Devices reconnected it at 18:55:06.671 already encrypted with the stored keys (`enc=1 auth=1 bonded=1`, no passkey); the first trusted result followed at 18:55:07.521 (0.85 s after connection).


**Time zone change (first image, commit 3119a41).** With Set Automatically turned off, the owner chose India. The rider panel did not change, as designed: it shows the board's RTC with the bench US Pacific rule and does not adopt the phone's offset.

| UTC (host log) | Board log |
|---|---|
| 18:55:49.119 | `notify` raw `ea070b1e0a373001fb02` (10:55:48, still US Pacific), then a read: −480 min, UTC 18:55:49.050Z, `rule_match=1` |
| 18:55:57.545 | `notify` raw `ea070c01001939025602`: local **2026-12-01 00:25:57**, i.e. already India time |
| 18:55:57.546 | Same notification converted with the cached −480 min offset: **UTC 2026-12-01T08:25:57.335Z, `reason=trusted`** |
| 18:55:57.546 | Fresh read: Current Time `…0019390264 02`, Local Time Information `1600` (+330 min, DST 0) → UTC 18:55:57.390Z, trusted, `rule_match=0` |
| 18:56:05.335 | Further notifications and reads at +330 min, UTC continuous |

**Finding and fix.** A Current Time notification carries no offsets. When the zone changes, the new local time arrives before the board has new offsets, and pairing it with the cached ones produced a UTC 13.5 h late that the first image labelled **trusted**. Nothing used it: the `rtc` command takes only read results and the display never takes phone time. Separately reading the two characteristics leaves the same race at a smaller scale. The portable rule now treats offsets as confirmed only when Local Time Information read immediately before and after Current Time is identical, and anything else, including a caller that does not say, is unverified (`offsets-unconfirmed`, host-tested with the recorded bytes). The firmware reads Local Time Information, Current Time, Local Time Information in that order. This must be rechecked on the phone with the fixed image.

**Fixed image (commit 1a09ebd, SHA-256 `EB89BC9BE377E634E2281DCA3B708123535D2A82C6ED92B9CA1A3EB2330BB97A`).** Flashed at 0x10000 and verified at about 19:00Z. After the restart the board had a new address and no bond; the iPhone did not reconnect, as expected. The owner forgot the old entry and paired again once from the scanner app.

- **Pairing again.** 19:05:33.848 `link=1`; Local Time Information and Current Time both rejected unencrypted with 0x05; pairing requested; `secured=1 … bonded=1 keysize=16` at 19:05:41.453 (7.6 s including passkey entry).
- **First result.** LTI before `1600`, Current Time 2026-12-01 00:35:41 + 64/256 (phone still on India), LTI after `1600`, `confirmed=1` → UTC 19:05:41.250Z, trusted, `rule_match=0`. The panel kept US Pacific time, as designed.
- **Unprompted notifications.** With Set Automatically off, iOS sent a Current Time notification about every 40 s from 19:06:50 to 19:19:30Z, none from 19:19:30 to 19:32:04Z, and several from 19:32:04Z. The cause was not established. Every notification was evaluated `offsets-unconfirmed` (unverified) and each following read was trusted. The link stayed up for the whole 29-minute session (no `link=0`).
- **Phone clock while not set automatically.** Phone UTC minus the board's `esp_timer` fell steadily from 0 to −513 ms between 19:05:41 and 19:34:08Z (1,707 s, about −300 ppm). When the owner turned Set Automatically back on, it stepped back to +6.7 ms. Earlier, with automatic time on, the same difference stayed within 21 ms over 133 s. So, as an inference, the iPhone's clock drifted by about 0.3 ms/s with automatic time off, and the board's timer is not the cause.
- **Zone change back to automatic (US Pacific), 19:34:18Z.** This exercised the fix:

| UTC (host log) | Board log | Result |
|---|---|---|
| 19:34:18.334 | `notify` local 2026-12-01 01:04:18 (India) | `offsets-unconfirmed` |
| 19:34:18.334 | LTI before `1600` (+330) | |
| 19:34:18.334 | `notify` local 2026-11-30 11:34:18 (Pacific) with cached +330 → UTC 06:04:18Z, 13.5 h early | `offsets-unconfirmed` (**the first image would have labelled this trusted**) |
| 19:34:18.549 | Current Time 11:34:18 (Pacific), LTI after `e000` (−480), `confirmed=0` | `offsets-unconfirmed`: the zone changed between the two LTI reads |
| 19:34:18.766 | LTI `e000`, Current Time, LTI `e000`, `confirmed=1` → UTC 19:34:18.414Z | trusted, `rule_match=1` |

All 31 trusted results in the session lay on one continuous UTC timeline apart from the phone's own drift above. No wrong UTC was labelled trusted.

**Locked phone.** With the iPhone locked for about two minutes, `read` at 19:39:22.761Z returned a trusted value (UTC 19:39:22.695Z). No notifications arrived between 19:34:18 and 19:39:22Z while it was locked.

**Trusted RTC set from the phone.** `rtc` at 19:39:56.915Z:

| Board log | Meaning |
|---|---|
| Fresh read: local 11:39:57 + 20/256, −480 min, `confirmed=1` → UTC 19:39:57.078Z, trusted | Fresh value required by the command |
| `rtc-before state=synchronized unix=1796067596` | RTC already trusted from the 15:47Z bench set, so the jump check applied |
| `rtc set unix=1796067597 phone_utc=19:39:57.492Z age_ms=414 jump_ms=653 reference=1 error=ESP_OK` | Released STOP at 0.492 s into the phone second; phone minus RTC estimate +653 ms (RTC behind) |
| `rtc-after state=synchronized raw=000000a757391930011126` | 2026-11-30 19:39:57, trust marker A7h |

The +653 ms is the RTC's own loss since it was set about 3 h 52 min earlier. At the 45–54 ppm measured in the [RTC record](verification-rtc.md), that predicts 0.63–0.75 s. The RTC reference uses the middle of the register's whole second, so the figure is uncertain by ±0.5 s. The panel kept showing the same local time, as expected for a sub-second correction.

**Manual time jump.** The owner turned Set Automatically off, set the clock ahead (about 1 h rather than the 10 min suggested), ran `rtc`, and restored automatic time.

| UTC (host log) | Board log (fresh reads only unless noted) |
|---|---|
| 19:43:02.496 | Set Automatically off: the phone briefly reported the previously chosen zone, +330 min (India); UTC unchanged, trusted |
| 19:43:13.425 | Back to −480 min; UTC 19:43:13.136Z, trusted |
| 19:43:17.362 | Manual time set: local 12:43:00 → **UTC 20:43:00.144Z, `reason=trusted`**, about 1 h ahead of true time |
| 19:43:47.200 | `rtc`: fresh read UTC 20:43:30.093Z trusted; `rtc-before state=synchronized`; **`rtc refused=jump-from-reference jump_ms=3583673`**; RTC unchanged |
| 19:43:54.578 | Set Automatically on: UTC 19:43:54.578Z, trusted, continuous with the earlier timeline |

Every notification in this sequence was `offsets-unconfirmed`, including one 13.5 h early (UTC 06:13:13Z) as the zone moved from India back to Pacific.

**Finding: CTS cannot tell manual from automatic time.** Every value, including the hand-set one, carried Adjust Reason `0x02` (external reference). A manually set phone time therefore passes every link and field check and is labelled trusted. Only the jump check against an already trusted RTC stopped it. Without a backup cell (#27) the RTC is untrusted after every power-up, so there is no reference, and `rtc` would have written the wrong time. Two options, for an owner decision: accept this, since riders seldom set phone time by hand; or require agreement between two independent sources before trusting a first set (for example, two reads some minutes apart against the monotonic timer, which catches a jump in progress but not a steady manual offset).

## Persistent-bond variant (owner-authorized 2026-11-30)

After the RAM-bond results, the owner authorized a firmware variant that survives a restart. The J2 backup cell stays a later item (#27). Build it with `-DMFD_CTS_PERSIST=ON` and `sdkconfig.ble-cts-persist.defaults` (see the [target README](../firmware/waveshare/README.md)).

- **Bonds.** NimBLE stores bonds in the NVS partition (`CONFIG_BT_NIMBLE_NVS_PERSIST`). This is the only image allowed to; every other BLE build still rejects it.
- **Identity.** One static random address is generated on first start and kept in NVS (namespace `mfd_cts`), together with the `solicit` setting. The factory address is still never used.
- **New commands.**
  - `newid` drops the stored address; it takes effect at the next start, and phones must then forget the board.
  - `nvs-erase` erases the whole NVS partition and restarts.
  - `forget` now also removes the stored bonds.
- **NVS safety.** The firmware never erases NVS on its own. If `nvs_flash_init` fails, Bluetooth stays off and the console reports `persist-blocked=1`.
- **Existing NVS contents.** Read-only, before the first persistent flash: the 24 KiB NVS partition at 0x9000 already held entries from earlier firmware, namespaces `nvs.net80211` (Wi-Fi, 25 entries), `phy` and `bt_config.conf`, on 2 of 6 pages. Values were not printed, since the Wi-Fi entries can contain credentials. The variant adds its own entries alongside them.
- **Security limit.** Keys and the address are stored unencrypted in flash; NVS encryption and flash encryption are not enabled. Anyone with the board and a USB cable can read the bond keys.
- **What still needs testing.** Whether the iPhone reconnects by itself after a board restart and after a USB power cycle, or needs a tap in Settings, as after the Bluetooth toggle.

**Procedure.**

1. Flash the variant at 0x10000. Expect `nvs=ESP_OK` and `identity=new-stored persist=1 bonds=0`.
2. On the iPhone, forget any old `MFD-CTS-BENCH`. Pair once from the scanner app with `key`.
3. Type `restart`. Expect `identity=stored … bonds=1`. Record whether and when `link=1` appears without touching the phone, then `secured=1` with no `passkey-used`, then a trusted result.
4. Unplug USB for about 10 s, reconnect, reopen the console, and record the same. The RTC will show `--:--` (no cell) until `rtc`.
5. If it does not reconnect on its own within about 2 minutes, tap the device in Settings > My Devices and record that.
6. Optionally repeat steps 3 and 4 with `solicit ancs`, which persists, to see whether ANCS changes iOS reconnection.

**Results (2026-11-30, iOS 26.6.1).** Image commit baccb7e, 1,448,080 B, SHA-256 `FCA06878A17B97835DB0A8CE77DED3908599E83238233ECF51F812083A9ACC4A`; written at 0x10000 and verified.

- **Boot.** `nvs=ESP_OK`. A second boot reported `identity=stored`, so the address persisted. NimBLE started in 42–47 ms; without NVS it took about 100 ms, because RF calibration is now stored. Free internal heap after start was 97,907 B, against 106,063–114,827 B for the RAM variant.
- **Pairing.** Once from the scanner app: `link=1` at 20:00:48.521Z, both unencrypted reads rejected (0x05), `secured=1 … bonded=1 keysize=16` at 20:00:57.609Z, first result trusted (UTC 20:00:57.445Z).
- **Software restart at 20:01:44.880Z.** Boot showed `identity=stored persist=1 bonds=1`. The iPhone did **not** reconnect on its own: there was no link for about 92 s. The owner then tapped the device in Settings > My Devices. At 20:03:18.227Z `link=1` arrived already encrypted with the stored keys (`enc=1 auth=1 bonded=1`, no passkey), and the first result was trusted at 20:03:19.063Z (UTC 20:03:18.648Z).
- **With ANCS solicitation.** Sequence: `solicit ancs` (stored), the iPhone entry forgotten, `forget` on the board, then pairing again from the scanner app at 20:04:59Z, trusted. iOS showed **no notification-sharing prompt**, because the board never accesses ANCS. After `restart` at 20:05:46Z (`bonds=1 solicit=1805+ancs`), the iPhone stayed unlocked on the home screen with Settings closed and did not reconnect for about 3 min 16 s. A tap in Settings connected at 20:09:02.407Z. The link started unencrypted and was encrypted from the stored keys 0.42 s later, with no passkey; the result was trusted at 20:09:03.672Z.
- **USB power cycle (key-off stand-in).** The owner unplugged USB for about 10 s and reconnected it. A tap in Settings connected at 20:11:03.540Z, 26.6 s after boot by the board timer. The link was already encrypted with the stored keys (`enc=1 auth=1 bonded=1`, no passkey), and a trusted result followed at 20:11:04.358Z. `clock` at 20:12:29.922Z read `oscillator-stopped`, raw `00000000d3010001060100`, that is 2000-01-01 00:01:53, a power-on reset, and the panel showed `--:--`. `rtc` at 20:12:40.384Z:
  1. a fresh trusted read (UTC 20:12:40.410Z);
  2. `rtc set unix=1796069560 … reference=0 error=ESP_OK`, with no jump check possible;
  3. `rtc-after state=synchronized raw=000000a740122030011126`.

  The panel then showed the time. From power-up, the board reached trusted time with **one tap and one command**, without pairing again.
- **Conclusion.** Persistent bonds remove the need to pair again after a restart, with or without ANCS solicitation. iOS 26.6.1 did not reconnect by itself in either case, even unlocked; one tap in Settings > My Devices is enough. ANCS solicitation without ANCS use changed nothing. Actually subscribing to ANCS would deliver notification content to the board, which this project does not want, so it was not tried.

**Restoration (2026-11-30).** On the persistent image, `forget` (rc 0) cleared the stored bond, and `newid` removed the stored identity address. The `mfd_cts` namespace keeps only the `solicit` flag; the factory NVS entries were untouched. The ordinary interactive image was then built from this branch (Bluetooth disabled, 1,119,664 B, SHA-256 `8D8138C9E27B51E08E82F166442D35C6FE0CEA0EF692809AAEFA0CCA62A37FBA`; the size matches the RTC record's interactive image, and the hash differs by the embedded commit), written at 0x10000 and verified. Boot log: `shared I2C 400 kHz: ESP_OK`, `clock: rtc=synchronized` (the phone-set time with trust marker), first dashboard refresh at uptime 718,668 µs. The owner is to remove `MFD-CTS-BENCH` from the iPhone. The RTC will lose the time at the next power interruption, as recorded for #27.

## Open questions for the owner

- **Production bonds.** ADG 57.10 requires keeping keys; RAM bonds mean re-pairing after every key-off. The persistent-bond variant keeps the bond across restarts (verified), but iOS still needs one tap in Settings to reconnect. Production adoption, and flash or NVS encryption for the keys, are still open. Automatic reconnection would probably need an iOS companion app holding a pending Core Bluetooth connection (#7); this is an expectation, not tested.
- **Zone rule.** Whether the phone's offset replaces the configured POSIX rule, updates it, or only warns when they differ; and how DST transitions between syncs are handled.
- **Manual phone time.** CTS gives no way to tell a hand-set iPhone clock from an automatic one (Adjust Reason is always 0x02), so without a trusted RTC a wrong manual time would be accepted. Decide whether that is acceptable or a second check is wanted.
- **Jump limit.** 300 s is a provisional bench value. With a trusted RTC drifting about 45–54 ppm (about 4–5 s/day), it allows roughly two months between syncs.
- **Concurrency.** This image runs the phone link alone. Combining it with the OBD central (#15) and any navigation peripheral link is untested (ADR-013).
