# Architecture decision records

Each record carries its own status. ADR-001 to ADR-010 began as proposed Phase 0 decisions; later records note the owner decision and date where there is one. Supersede with new ADRs rather than silently rewriting accepted history. Each record states context, alternatives, decision, consequences and evidence needed.

## ADR-001 — Modular, phone-optional instrument

**Status:** proposed. **Context:** telemetry originally motivated the project; navigation is an extension. **Alternatives:** single monolithic loop; phone as mandatory processing hub; independent providers on ESP32. **Decision:** choose independent telemetry and navigation domains with common state reducer, single-owner renderer and optional logger. **Consequences:** more explicit contracts and test fixtures; degraded operation remains possible. **Gate:** host and bench tests prove phone failure cannot block telemetry.

## ADR-002 — Navigation provider selection deferred

**Status:** proposed, provider unresolved. **Context:** iOS external display needed; Google SDK policy commercial-use only; MapKit external-display permissions uncertain. **Alternatives:** Google SDK, MapKit, MapLibre/Valhalla, GPX-only. **Decision:** mock provider and BLE protocol first; prioritize open-source routing feasibility spike, no provider adoption until policy, cost and real-device behavior reviewed. **Consequences:** no live navigation in initial phase; avoid vendor lock-in. **Gate:** [research](../research/navigation.md), issue #7, locked-phone test and provider/license review.

## ADR-003 — Read-only ECU transport and evidence-first selection

**Status:** proposed. **Context:** exact 2023 US ECU and connector unknown. **Alternatives:** verified ELM-compatible Wi-Fi/BLE; wired interface; independent sensor where necessary. **Decision:** choose only after identification and read-only response evidence; avoid Bluetooth Classic on ESP32-S3. **Consequences:** delays live telemetry but avoids unsupported purchases. **Gate:** issue #2 and voltage-source validation.

## ADR-004 — Host simulation before hardware integration

**Status:** proposed. **Context:** board revision and framework not yet verified. **Alternatives:** hardware-only sketch vs portable state model + host tests + board HAL. **Decision:** host-first state/decoder tests and circular LVGL simulation, then vendor-example bring-up; pin actual framework after verification. **Consequences:** faster iteration but simulator cannot prove brightness, touch, timing or electrical behavior. **Gate:** issue #3 and #4.

## ADR-005 — Preserve original enclosure and protect power

**Status:** proposed. **Context:** salvageable OEM electronics and estimated fit; vehicle transients and sealing unknown. **Alternatives:** cutting housing now; external enclosure; non-destructive test fit. **Decision:** diagnose original first, verify actual dimensions, design protected ignition-switched power, retain original cluster. **Consequences:** mechanical integration delayed until measurements. **Gate:** issues #1, #5 and #6.

## ADR-006 — Local and privacy-conscious logging

**Status:** proposed. **Context:** useful thermal trend data; storage/clock unverified and navigation content may be restricted. **Alternatives:** cloud-first, local file, no logging. **Decision:** optional local telemetry files with source/time-quality metadata; GPS opt-in, no provider-owned map content persisted. **Consequences:** export and power-loss recovery required; storage failure must not stop display. **Gate:** V09 and licensing review.

## ADR-007 — Exercise navigation packets in the host simulator

**Status:** proposed for Phase 1B review. **Context:** Static SVG fixtures left v1 decoding and stale guidance unverified. **Alternatives:** render synthetic state directly or build a hardware transport first. **Decision:** replay deterministic v1 snapshots, link events and a supplied monotonic clock through the portable decoder and model. Keep telemetry independent and use GitHub Actions to exercise the host build and browser. **Consequences:** HTTP requests can reproduce any fixture without shared server state. The runtime remains local with only the Python standard library and C++ fixture. **Gate:** V02/V05 host review, then V06/V07 transport and provider validation. See the [v1 host interpretation](../protocol/navigation-ble.md#host-interpretation-for-protocol-review).

## ADR-008 — Ignition-switched power and software recovery

**Status:** owner-approved Phase 1C design. **Context:** The motorcycle supply
can disappear without a final ECU update. **Decision:** Prefer capabilities
integrated into the verified Waveshare module. Use an ignition-switched supply
and limit external circuitry to compatibility and automotive protection.
Exclude a main battery, supercapacitor, external shutdown controller and
custom shutdown circuitry. Defer optional RTC backup. **Consequences:** Assume
abrupt power loss at any time. Use host-tested recovery and qualify the
actual power/storage behavior independently. **Gate:** NFR-005, V09 and V10,
Issue #6.

## ADR-009 — One recoverable ride session per ignition-powered boot

**Status:** Phase 1C host implementation for review. **Context:** Zero RPM can
mean several things, and an ECU failure provides no stop observation.
**Decision:** Use fresh RPM for engine state and use the power lifecycle for
session boundaries. An observed running-to-stopped transition requests
best-effort sync. Use versioned, checksummed CSV records with a readable
prefix and separate, replace-on-change settings. **Consequences:** The same
session continues through engine stops, ECU outages and phone disconnects.
Missing final records are inferred after reboot, and wall clock is optional.
**Gate:** ENG-001, LOG-001/003/004, V02 and V09. See the
[recording contract](../protocol/ride-recording.md).

## ADR-010 — Single-owner application state with bounded storage work

**Status:** Phase 1D host implementation for review. **Context:** Independent
fixtures and mutable model reads could disagree when integration introduced
worker delays. **Decision:** Serialize source events in a portable reducer,
publish latest-value snapshots, and transfer owned samples through a
fixed-capacity FIFO. Preserve stop sync through a tail barrier even when
the sample is dropped. **Consequences:** The owner has no storage I/O.
Workers preserve the schedule's capture order, and the host exercises
delay without adding threads. Archives and volume identity remain
storage-adapter concerns. **Gate:** RT-001/002, V02/V05/V09, Issues #4,
#6 and #7. See the [runtime contract](../runtime.md).

## ADR-011 — Prefer native Google Maps integration research

**Status:** owner preference recorded 2026-11-28; superseded for guidance by ADR-018 (2026-12-03), after native Google Maps sent no turn-by-turn over ANCS. **Context:** working OEM Tripper shows RE-app navigation, but standalone Google Maps did not forward guidance in the tested configuration. **Decision:** prioritize Google Maps-only feasibility if possible, starting with a native iPhone ANCS experiment after board bring-up. Supersedes ADR-002's research priority, not its provider permission gate. **Alternatives:** permitted Google Navigation SDK companion; non-Google options only if owner revisits preference. **Consequences:** no companion app or live integration yet; ANCS data availability and transport design unverified. Existing host contract remains intact. **Gate:** issue #7, provider terms and V06/V07; see [research](../research/navigation.md).

## ADR-012 — Independent USB prototype power and staged BLE telemetry

**Status:** owner-approved development sequence, 2026-11-28; transport compatibility pending. **Context:** original Tripper works on bench but motorcycle yellow socket reads 0 V with ignition ON; positive feed suspected. Physical diagnostic socket identified with very high confidence; owner reports ordering a six-pin RE-to-OBD-II cable and Vgate iCar Pro BLE 4.0. **Alternatives:** wait for vehicle wiring repair; wire ECU directly to display; independently powered USB prototype with bike-powered diagnostic dongle. **Decision:** after exact board verification, run vendor demo and portable dashboard on USB with simulated data. Verify cable pinout, delivered adapter variant and read-only diagnostic responses before implementing ESP32-S3 BLE central provider. Stationary live telemetry may use USB power bank, independent of OEM Tripper feed. **Consequences:** display development and diagnostic qualification can overlap; USB is test equipment, not an onboard backup battery. BLE roles/coexistence, actual PID availability, supply capacity, power-off behavior and physical mounting remain unverified. This refines ADR-003's procurement sequencing (ordered at risk, connection gate unchanged), and ADR-005/008's prototype sequencing; permanent protected ignition-switched design is unchanged. No ECU writes, unverified pin connections, direct 12 V to board or road testing with temporary hardware. **Gate:** #2/#3/#4/#15, V03/V04; #14/#5 and V08/V09/V10/V11 remain applicable before road use.

## ADR-013 — NimBLE as the qualified BLE host candidate

**Status:** bench-qualified 2026-11-30 in bench-only diagnostic images; production adoption awaits adapter and phone evidence and owner review. **Context:** the intended architecture needs the ESP32-S3 as a BLE central toward the OBD adapter and as a peripheral toward the phone, and PR #22 showed internal DMA-capable memory to be the limiting resource. **Alternatives:** ESP-IDF Bluedroid; Arduino wrappers around NimBLE; deferring the choice until the adapter arrives. **Decision:** use the ESP-IDF 5.5.6 NimBLE host with its dynamic memory in PSRAM, LE Secure Connections only, RAM-only bonds in the diagnostic, one connection and one role per image. Keep the NimBLE GATT server in central builds so a peer's own attribute requests are answered. **Consequences:** each role passed independently against a Windows peer with the 58-row draw buffers; BLE images cannot use the 116-row buffers; initialization costs about 37 kB of internal heap. Concurrent Wi-Fi, persistent bond storage and behavior with the real adapter and an iPhone remain unqualified; concurrent roles were bench-tested in #32 (ADR-015). **Amendment 2026-11-30:** the owner authorized one exception, the CTS phone-time bench variant `MFD_CTS_PERSIST`, which keeps bonds and a static random identity in NVS (unencrypted) to test reconnection after restarts (#28); all other BLE images remain RAM-only. **Gate:** NFR-006, V04, V06; Issues #3, #7 and #15. See the [BLE qualification](../verification-ble.md).

## ADR-014 — Rider clock from trusted UTC and an independent RTC

**Status:** proposed 2026-11-30 for owner review (#23); placement not selected. **Context:** the module carries a PCF85063A-family RTC on the shared I²C bus. The factory application rewrites it to 2024-09-01 on every boot, it has no backup cell fitted. On 2026-11-30 a USB interruption of at most 2.06 s stopped its oscillator, and it ran about 45–54 ppm slow against the bench PC over one hour. The portable snapshot already carries a UTC timestamp with unknown, unverified or trusted quality. **Alternatives:** display any readable RTC value; require phone or Wi-Fi time; omit the clock. **Decision:** store and record UTC only. Read the RTC once at boot and advance it with the monotonic timer. Trust a reading only when the oscillator-stop flag is clear, the registers decode, the time is not before a firmware floor and the RTC's RAM byte holds a marker written by a trusted set. RAM_byte resets with the oscillator on power-on reset, so the marker cannot outlive a loss of RTC power. Rider presentation applies a POSIX-style zone rule and a 12/24-hour preference and shows hours and minutes only. Unknown, unverified or unzoned time shows a dimmed `--:--`. The clock needs no phone, Wi-Fi or internet connection. A future phone synchronization supplies UTC and the zone rule through the same set path. **Consequences:** a board whose RTC loses power shows `--:--` until a trusted set. Flashing other firmware that writes the time without clearing RAM_byte could leave a stale marker; the bench procedure clears or rewrites it. Zone and hour-format persistence is not implemented. **Gate:** V02 host tests and clock study, V03 physical RTC results ([RTC record](../verification-rtc.md)), owner decisions on backup hardware and placement.

## ADR-015 — One NimBLE host for the adapter and phone links

**Status:** proposed 2026-11-30 for owner review (#32); bench evidence only.

**Context:** the product needs the board to be central and GATT client toward the OBD adapter and, at the same time, peripheral (GATT server, and GATT client for phone time) toward the phone. ADR-013 qualified each role alone. #32 ran both on one NimBLE host against two Windows stand-ins, with Wi-Fi off and 58-row draw buffers.

**Alternatives:**
- One role per boot or time-sliced links: loses concurrent telemetry and navigation.
- A second radio module: new hardware, excluded.
- Bluedroid: not qualified on this board.

**Decision:** use a single NimBLE host with `MAX_CONNECTIONS=2`, both GAP roles and both GATT roles, the host's dynamic memory in PSRAM, and these rules, each taken from a measured failure:
1. Route every GAP and GATT callback by link, and check the connection handle in every access callback. One GATT database serves both links, and the Windows peer read the phone service over the adapter link.
2. Replace NimBLE's round-robin bond eviction with a policy that never evicts the bond of a connected peer. The default policy disconnected the other link.
3. Pace notifications and unacknowledged writes, and retry or queue acknowledged requests on `BLE_HS_ENOMEM`. Both links share one mbuf pool, and an unpaced flood on one link failed requests on the other.
4. Do not drop a link after a single 3 s attribute timeout without considering peer congestion. After stress, that policy dropped both links.
5. Leave identity-key distribution and private addresses at their product defaults. The bench's separate advertising address and absent identity keys are bench workarounds for one PC acting as two peers.

**Consequences:**
- Representative 1 Hz and 5 Hz workloads on both links ran for 30 min with the dashboard and clock unaffected and no memory degradation.
- Static internal RAM rises 6,816 B over the central image, and initialization costs about 37.9 kB.
- The largest free internal block stays at 31,744 B, as with one role.
- Acknowledged 10 Hz exchanges need shorter connection intervals than were used.
- Concurrent Wi-Fi, the real adapter, an iPhone, RF loss and persistent bonds with two peers remain unqualified.

**Gate:** NFR-006, V04 and V06; issues #3, #7, #15 and #32. See the [concurrent BLE record](../verification-ble-concurrent.md).

## ADR-016 — Display adapter voltage with a labelled +1.0 V correction

**Status:** owner decision 2026-12-02 (#15, #6, Epic #51). On-bike confirmation is pending (see Gate).

**Context:**
- The motorcycle does not support `0142`, so the ECU cannot supply a voltage ([on-bike results](../verification-vgate-bench.md#on-bike-pid-discovery-results-2026-12-02-utc)).
- The Vgate's `ATRV` read 0.9 V low at 11.9 V and 1.1 V low at 14.5 V on the bench ([voltage sweep](../verification-vgate-bench.md#voltage-sweep-case-5)). The 11.9 V figure was the supply display; at 14.5 V the owner's meter agreed with it at the cable's bike-side terminals.
- A constant 1.0 V offset and a 7.6 % scale error both fit those two points. For true voltages of about 12.5–14.5 V the two models differ by 0.1 V or less, which is the resolution of both instruments. Another bench sweep cannot separate them where it matters.

**Alternatives:**
- Show raw `ATRV`, labelled. Correct by construction, but a 14.5 V charging voltage reads as 13.4 V and looks like undercharging.
- Scale by 1/0.924. Indistinguishable in the charging range; it diverges from the offset model below about 12 V, where neither is measured.
- Adapter calibration with `ATCV`. Rejected: it writes an adapter setting and is not easily audited or reversed.
- Separate battery sensing. New hardware, deferred.

**Decision:**
- The voltage tile shows `ATRV + 1.0 V`, labelled as corrected adapter voltage. It is never shown as battery-terminal or ECU voltage.
- The correction is one named constant in portable code, applied to the raw reading at one place in the telemetry path.
- The raw `ATRV` value and its acquisition time stay available to logs and recordings, with their own provenance, so the correction can be changed or removed later.
- No adapter setting is written.

**Consequences:**
- Expected agreement with the battery is roughly ±0.2 V over about 12–14.5 V. That estimate comes from two bench points measured at the cable, not at the OBD socket or on the bike.
- Below about 12 V the offset and scale models diverge (0.18 V at an adapter reading of 10.0 V), so low-voltage indications carry that extra uncertainty.
- The correction belongs to this adapter unit. A replacement adapter needs measuring again.
- It does not handle transient readings around a link or power loss, such as the 5.3 V brownout reading in the [Vgate and iPhone time record](../verification-vgate-cts-bench.md). Rejecting or flagging those is separate provider work (#15).
- TEL-003 is met for labelling only. "Validated against reference" waits for the Gate.

**Amendment, owner decision 2026-12-02 (gen2 display, [design record](../research/mfd-hmi-gen2.md)):** the rider-facing tile is labelled BATTERY and shows `ATRV + 1.0 V` with no tilde or other accuracy mark. This supersedes "never shown as battery-terminal voltage" for the display only. The data model still carries the source as corrected adapter voltage (`Source::AdapterCorrected`), recordings still store raw `ATRV`, and the Gate is unchanged: if the on-bike comparison misses ±0.2 V, revisit this decision.

**Gate:** one on-bike comparison at idle: a meter across the battery terminals read at the same moment as an `ATRV` logged by `tools/ble/vgate_probe.py pids`. Acceptance (owner, 2026-12-02): within ±0.2 V of `ATRV + 1.0 V`. If it fails, revisit this decision rather than tuning the constant silently.

## ADR-017 — Acquire every advertised Mode 01 PID and read trouble codes, read-only

**Status:** owner decision 2026-12-02 (#15, Epic #51). Extends ADR-003; it does not relax it.

**Context:**
- The motorcycle advertises 17 Mode 01 PIDs ([on-bike results](../verification-vgate-bench.md#on-bike-pid-discovery-results-2026-12-02-utc)): `0101 0103 0104 0106 0107 0108 0109 010B 010C 010D 010E 010F 0111 0112 011C 0121 015C`.
- Until now the provider polled only `010C`, `015C`, `010F` and the adapter's `ATRV`, the inputs to the four-slot telemetry model.
- The owner wants everything the Vgate can read from this motorcycle, with trouble codes included.

**Decision:**
- **Mode 01.** Acquire every Mode 01 PID that a bitmap read on the current link advertises and the firmware can decode with standard SAE J1979 formulas, plus `ATRV`.
  - Support stays bitmap-driven per link; this motorcycle's list is not hard-coded.
  - Bitfield and enumerated PIDs keep their raw bytes alongside the decoded fields.
- **Trouble codes.** Read stored (`03`), pending (`07`) and permanent (`0A`) codes, once per link and then on a slow interval.
  - "No codes" stays distinct from "not read" or "no data".
- **Still excluded:**
  - clearing codes (`04`) and every write, reset or actuator service;
  - the VIN (`0902`), which is private;
  - Mode 02 freeze frames, which await an owner decision.
- **Cadence.** RPM, oil temperature, intake temperature and `ATRV` keep 1 Hz. The others are tiered and configurable: every 3 s, rotating, for throttle, manifold pressure, load, timing and speed (owner, 2026-12-02: 1 s did not fit the link once replies averaged over about 110 ms); 10 s for fuel trims; once per link and every 60 s for status PIDs.
- **Data model.** The four-slot telemetry model and ADR-016 are unchanged. The other values go to a separate parameter store and a trouble-code store.
- **Scope for now.**
  - Ride recordings keep their current format; the extra values are live and logged only.
  - The display does not change. Showing the values and the codes needs a dedicated UI, designed with integration together with the reworked labels.
- **Trouble codes in the UI (owner, 2026-12-02).** The UI shows the code itself, for example `P0301`, and nothing more. No description table is shipped. Generic code meanings come from copyrighted standards, Royal Enfield's own codes are undocumented here, and third-party lists such as InDiag's forbid bulk reuse. Riders look codes up separately.

**Consequences:**
- Every new request joins the exact allowlist in both `obd.hpp` and `obd_discovery.py`, with a parity test.
- Trouble-code replies can span several CAN frames, so the parser must reassemble ISO-TP multi-frame replies.
- More requests share one serialized link, so the priority cadence must be shown to hold under measured reply latencies (59–254 ms).
- Values beyond the original three metrics have no reference comparison yet; they are reported as the ECU states them.

**Gate:** host tests for decoding, multi-frame reassembly and cadence; then the on-bike bench session with the `obd` image (#6), which also checks the trouble-code reads against the ECU.

**Amendment 2026-12-05 (#127, owner: more read-only requests and a lower per-metric rate are accepted; no extra hardware).**
- **Mode 09, three reads only.** `0900` (supported), `0904` (calibration ID) and `0906` (CVN) join the allowlist, requested once per boot after the Mode 01 discovery and logged as `OBD mode09 ...` lines with their raw bytes. `0904` and `0906` are requested only if `0900` advertises them. The VIN (`0902`) and every other Mode 09 PID stay excluded, with tests in C++ and Python. The reply format of this ECU is unknown: the parser accepts the J1979 layouts and records which one fit.
- **No new Mode 01 PIDs.** The ECU advertises 17 Mode 01 PIDs ([bitmaps](../verification-vgate-bench.md#on-bike-pid-discovery-results-2026-12-02-utc)); the firmware already polled all of them. There are no O2 sensor, fuel pressure or calculated-load-extension PIDs to add.
- **Fast profile (2026-12-05, for a high-RPM highway run, #127).** `live` reads the whole medium group (`010B`, `0111`, `0104`, `010E`, `010D`, `0106`, `0108`, `0103`) every 1 s (`MFD_OBD_FAST_PROFILE`, `obd::fast_profile`). The priority group is unchanged and served first. If the adapter saturates, `010B`, `0111` and `0103` are served before the rest and an item three intervals overdue is promoted, so none starves. On the host model every metric runs at 1 Hz with 62 ms replies; with 90 to 100 ms replies the key items hold 1 Hz and the others 0.55 to 0.66 Hz, and above about 110 ms the link saturates and values go stale ([record](../verification-fast-profile.md)). Not yet measured on the bike.
- **Cadence.** The short-term trims `0106` and `0108` moved from 10 s to 3 s and the fuel system status `0103` from 60 s to 3 s (medium tier), so loop status and trim can be binned against MAP and RPM. That is three more requests per 3 s, about 5.2 to 6.2 requests per second in all. The priority group is untouched and still served first; the long-term trims, which never moved in the 2026-12-03 ride, stay at 10 s. Host measurement with replies of 59 to 120 ms: every medium PID still reads every 3 s. With replies of 60 to 250 ms (mean 155 ms, wider than anything measured on the bike) the medium group falls to about 3.9 s per read and the priority group still holds 1 Hz.

## ADR-018 — Navigation and rider clock from the official Royal Enfield app, with the board as a Tripper pod

**Status:** owner decision 2026-12-03 (#7, Epic #54). Supersedes ADR-011's Google Maps preference for guidance, and amends ADR-014 and UI-003 for the clock source in the `live` image.

**Context:**
- Native Google Maps sends no turn-by-turn guidance over ANCS on iOS 26.6.1 ([ANCS record](../verification-ancs.md)).
- The owner wants Beeline-style guidance: the phone routes, the board shows the turn. No projection, and no custom navigation app.
- The official Royal Enfield app already drives the Tripper pod over an unencrypted BLE link. The board can stand in for the pod: the app pairs with a PIN on the board, reconnects without a PIN, sends navigation frames about every 1.3 s and sets the time ([pod record](../verification-tripper-pod.md)).
- The pod link is unencrypted, and a system-level iPhone bond makes the app report "Already connected". The iPhone Current Time Service, which needs an encrypted bonded link, is therefore not available alongside it.

**Decision:**
- The `live` image is the board's single everyday image. It includes the Tripper pod stand-in (`MFD_POD_LISTEN`) alongside the Vgate OBD client. The separate `pod` bench variant is retired; `ancs` remains a local bench variant.
- Navigation comes from the official app's pod frames, decoded with the community-documented icon and unit table. Unlisted codes show "unavailable", never a guessed arrow. Guidance goes stale 3 s after the last frame and clears on disconnect.
- The board never initiates Bluetooth pairing on the phone link. It replies only where the real pod replied: PIN, version `03`, identifier `30`.
- **Rider clock:** while no trusted time exists, the face shows the app's local hours and minutes (`50 hh mm`), advanced by the monotonic timer. It has no date, seconds or zone and is never written to the RTC; it may lag up to a minute and is lost at power-off until the app reconnects. Trusted CTS time still takes precedence if a bonded, encrypted link ever provides it.

**Consequences:**
- NAV-003 and UI-003 are amended (requirements). No custom iOS companion app is needed for guidance.
- The app's "then" next maneuver is not shown, because the v1 frame has no field for it.
- The app's terms on interoperability were not found; no conclusion is drawn.
- The OEM Tripper pod must be paired again in the app before it can be used with the app again.
- An ANCS or CTS bench needs the `ancs` variant and a system-level bond, which conflicts with the app's pod link.

**Gate:** the logged on-bike stationary session with the Vgate and the app linked together (#6, #15), then a ride as the navigation cross-check.

**Amendment 2026-12-13:** superseded for navigation and the rider clock source by [ADR-024](#adr-024--one-image-tripperdash-navigation-over-wi-fi-as-a-fifth-screen) when `live` switches to the merged image. Until then `live` keeps the pod path and this record applies unchanged.


## ADR-019 — One log convention, two formats: text console log plus binary sidecars for high-rate sensors

**Status:** **Accepted (owner, 2026-12-07)**: option (a) plus (d1), section 4 items 2 and 3(i)(ii), accepted by the owner asking for them to be implemented. Proposed in the study of 2026-12-06 (owner question: why does the IMU have its own binary format, and should one format serve all logs?, draft PR #156, which this record supersedes). The study touched no code. Item 3(iii), the #147 power-cut test with both files open, and the decision on vibration logging are still open (see "Implemented" at the end). The `odr_hz` question is decided (owner, 2026-12-07, below). Related: ADR-006, ADR-010, [SD power-loss research](../research/sd-logger-power-loss.md), [health log](../verification-health-log.md), [IMU record](../verification-imu.md), [implementation record](../verification-adr019-2026-12-07.md).

Evidence classes: **measured** (a reading from a build or the board, with its source), **code** (read from source at the commit named), **computed** (arithmetic on measured or code values), **hypothesis** (not measured; says what would settle it). Nothing in sections 1 to 4 was run on the board for the study; the implementation was run on the board ([record](../verification-adr019-2026-12-07.md)).

**Context:**

- *The text log (on `main`, `607cef7`).* `sd_log.c` replaces `stdout` with a tee: every console byte goes to the USB console unchanged (a synchronous `write()` in the caller's task) and a copy, each line prefixed `+SSSSS.mmm ` from `esp_timer_get_time()`, goes into a 128 KiB PSRAM ring. A priority-1 writer task (4 KiB stack, 8 KiB PSRAM chunk) drains it every 0.5 s and `fflush`+`fsync`s every 2 s, one file per boot, `LOGnnnnn.TXT`. A full ring drops bytes and counts them (code). The 64-minute ride log is 10.4 MB, 2.7 KB/s (measured, [power-loss research](../research/sd-logger-power-loss.md)); 9.75 MB/h (computed). The health line (#151) is 257 B typical and 342 B widest, every 10 s (host test), about 92 KB/h (computed).
- *The IMU record (PR #153, `claude/imu-150-ce4c38`, merged; on in `live` from the ride-image PR, owner decision 2026-12-07).* `LOGnnnnn.IMU`: a `key=value` text header ending `data=blocks`, then binary blocks: a 17-byte header (sync `0xA5`, count, block number, `host_ms`, first and last sensor timestamp, temperature, samples lost), 25 samples of 6 × `i16` (12 B each), CRC-16/CCITT-FALSE. 319 B per 25 samples (code). It is named after the boot's text log (highest `LOGnnnnn` index at open), is written by its own task (`imu_log`, priority 1, 6 KiB stack, 4 KiB `setvbuf` buffer, 3 KiB encoder, 256-slot sample ring), does not touch `sd_log.c`, and flushes and syncs every 2 s like the text log (code).
- *Why the IMU author chose binary* (stated in `docs/verification-imu.md` on that branch): about 20 MB/h as text at 100 Hz against 5.74 MB/h binary at the configured 125 Hz; raw counts must be kept exactly; text was listed as a rejected alternative; compression was deferred until a real log exists. The sensor was then measured at **110.80 sample sets/s** (110.802 and 110.801 in two logs; the sensor's own counter, so independent of polling and logging), 88.6 % of the configured 125 Hz. The header still says `odr_hz=125`, the configured value.
- *Both files already share one clock (code).* Text stamps and the IMU `host_ms` both come from `esp_timer_get_time()` since boot (`imu_task.cpp` stores `now / 1000` of the same timer). What they do not share is an identity: neither file names the other or carries a boot id, and the text log carries no wall clock except the `what=time detail=hh:mm` lines.

### 1. Why binary for the IMU: the numbers

All rows at the measured 110.80 sets/s unless marked. Text line widths are **computed** from a Python generator of plausible raw counts (±8 g at 4,096 LSB/g and ±1,024 dps at 32 LSB/dps; "still": two accelerometer axes within ±300 and the third near −4,180, gyro within ±40; "wide": all axes within ±12,000 and ±8,000), in the form `+SSSSS.mmm imu ax ay az gx gy gz\n`. **No text IMU log was ever written or measured**; the real width depends on real data, so read these as a range.

| Quantity | Binary (#153) | Text, raw counts | Source |
|---|---|---|---|
| Bytes per sample set | 12.76 (319 ÷ 25) | 31 to 53; mean 38.8 (still), 43.1 (mid), 47.5 (wide) | code; computed |
| Bytes per second | 1,414 | 4,300 to 5,270 | computed |
| MB per hour (10^6) | **5.09** (5.74 at the configured 125 Hz, which the sensor does not reach) | **15.5 to 19.0** (the scoping estimate, 55 B per line at 100 Hz, is 19.8) | computed |
| Ratio to today's whole text log (9.75 MB/h) | 0.52 | 1.6 to 1.9 | computed |
| Whole log per hour, both streams | 9.75 + 5.09 = 14.8 MB | 25 to 29 MB | computed |
| Hours of both streams on a 60 GB card | about 4,000 | about 2,100 | computed; capacity is not a limit either way |
| Wi-Fi download of one ride hour of IMU data | about 5 s | about 15 to 19 s | computed from 1,020 KiB/s measured on the 329-file set ([Wi-Fi record](../verification-wifi-maintenance.md)); the earlier 449 KiB/s would double these |
| Writes into the card path | 4.4 blocks/s of 319 B | 110.8 lines/s, about 55 per 0.5 s drain | computed |
| Ring headroom if the card stalls | IMU ring: 255 usable slots = **2.3 s**; the text ring is not involved | text ring 128 KiB at 2.7 KB/s alone is 48 s; with IMU text added (about 7.5 KB/s) **about 18 s** | computed |
| Console side effect | none: sidecar file only | `printf` goes through the tee, so each line is also written synchronously to the USB console in the sampler's task; USB-CDC behaviour at 4 to 5 KB/s with a host attached or detached was **not measured** | code; hypothesis |
| CPU to encode or format | **not measured** | **not measured.** Hypothesis: newlib `snprintf` of seven integers takes tens of µs on the S3, under 1 % of a core at 110.8 lines/s; settled by timing 1,000 calls on the board | hypothesis |
| At 500 Hz (the rate #153 says vibration needs) | 22.97 MB/h | about 77 MB/h at 43 B | computed |

Reading it: binary is about 3 to 4 times smaller than raw-count text, and the gap grows with rate. At today's rate neither size is a capacity problem on the 60 GB card, so size alone does **not** force binary. What binary buys at 110.8 Hz is (i) lower write and tee load on the one writer path `live` already depends on, (ii) fixed-width records with a CRC and a loss counter per block, and (iii) isolation: a stalled card or a burst in the IMU path cannot drop console lines, and the reverse. What it costs is the field readability and tooling below.

### 2. What each format does well or badly

| Concern | Text console log | IMU binary sidecar |
|---|---|---|
| Power cut ([research](../research/sd-logger-power-loss.md)) | Loses at most about 2.5 s (2 s sync + 0.5 s drain, by design). A torn last line is obvious and every earlier line still parses; no framing to rebuild. Damage beyond that is FatFs and the card, not the format. | The same 2 s sync. A torn tail loses at most one partial block (226 ms at 110.8 sets/s, computed) and the decoder resynchronises byte by byte on sync + CRC (code, host-tested in #153, not tested after a real cut). The two files are synced by two tasks on independent clocks, so their tails can differ by up to about 2.5 s (computed): align on the earlier of the two last stamps. A second open file doubles the `f_sync` calls per 2 s (hypothesis: each rewrites a directory sector). The #147 cut test has not been run with `live-imu`. |
| Reading in the field | `cat`, `grep`, any editor, a phone; `strings` works on a damaged card. `fetch.py` and `summarize.py` handle it. | Needs `decode_imu_log.py`; nothing shows the file is healthy without it. A hex viewer shows only the header as text. |
| `fetch` / `summarize` / Wi-Fi | `fetch.py --latest` and "current" work; `summarize.py` parses `+SSSSS.mmm` lines. Wi-Fi `/logs`, `/log/<name>`, `/all.tar` and `/clear` accept any `LOG*` name of at most 12 upper-case characters with one dot (`mfd_log_name_valid`, code). | `fetch.py --latest` takes the last name, which is the `.TXT` (`.IMU` sorts first), so the IMU file is skipped and not marked current (as #153 states). `summarize.py` ignores the sidecar: the ride summary does not say it exists, how long it ran or whether it lost samples. By the name rule, `LOGnnnnn.IMU` is already listed, downloaded and cleared over Wi-Fi; **not tested on the board**. |
| Timestamp alignment | `+SSSSS.mmm` uptime at the first byte of each line, 1 ms resolution. | `host_ms` (low 32 bits of the same timer; wraps at 49.7 days) of the first sample per block, plus the sensor counter. Alignment is possible today. Sample times inside a block come from the sensor counter at 110.80 per second, not from `host_ms` (the poll runs every 4 ms); a reader who used the header's `odr_hz=125` would be wrong. |
| Identity and pairing | The `SD log=on file=… elf=… compiled=…` line names the file and the build; the #151 reset-reason line names the boot cause. No boot id. | The header names the app version, not the text file or the boot. Pairing is by file stem only. **Stems repeat:** `next_index()` numbers from the highest index on the card, so after a Wi-Fi clear the next boot is `LOG00001` again (code). `fetch.py` skips a download when name and size match and otherwise overwrites by name in `~/mfd-private/card/`. A private archive that spans clears or cards can pair the wrong `.IMU` with a `.TXT` or overwrite an older log. This is an existing hazard of the text log that a second file makes worse. |
| Versioning | None: each line is free text. Fields were added as `key=value`, and `summarize.py` ignores what it does not know (the #151 precedent). | `mfd_imu_log=1` in the header; the decoder refuses an unknown version and tolerates extra header keys (code). A block layout change needs a version bump and a decoder branch. |
| Tooling cost | None new. | One decoder per binary format (258 lines plus 190 lines of tests on the branch). |
| Risk to `live` | n/a | None while `MFD_IMU` and `MFD_IMU_LOG` stay off (the `live` build differs only in 18 line-number immediates, per #153's disassembly comparison). With them on, internal heap free was 61,607 B against 96,147 B at 25 s in an unmatched pair of builds (measured, not an A/B), and `imu_log` overflowed its 4 KiB stack once until a 1 KB buffer moved off it (measured). |

### 3. Options

**(a) Keep two formats, add shared conventions.** One *session* is the set `LOGnnnnn.*` of one boot. Time base: `esp_timer` ms since boot in every file (already true; write it down). A boot id printed once in the text log and repeated in every sidecar header; the sidecar header names its text file; `fetch` and `summarize` work on the stem.
- Firmware: nothing in `sd_log.c`. The IMU header gains `boot_id=` and `text_log=` (additive keys; no version bump). The boot id is one `esp_random()` word on the existing reset-reason line (`health_log.hpp`, one field and its test): a `live` change.
- Tools: `fetch.py` groups by stem, `--latest` takes the newest stem, a stem collision with a different boot id is saved under a new name. `summarize.py` reads an adjacent sidecar through the decoder and prints one IMU section (samples, measured rate, lost samples, CRC failures, covered uptime range).
- Risk to `live`: none for conventions in sidecars and tools; the boot-id field is a one-line `live` change that needs the owner (freeze).
- Migration: existing `.TXT` files stay valid; bench `.IMU` files lack the new keys and pair by stem as they do today.

**(b) One framed binary container, text as a record type.**
- Firmware: replace the `sd_log.c` ring with a typed-record writer (sync, type, length, CRC). Console lines become type 1, IMU blocks type 2, health type 3. One writer, one fsync stream, one file per boot, one time base by construction.
- Tools: a container reader for everything. `fetch.py` could regenerate today's `.TXT` so `summarize.py` and the historical text files are untouched, but the Wi-Fi page would serve the container, so a phone could not read a log without the tool.
- Risk to `live`: **high.** It rewrites the one path every `live` ride depends on, to solve a problem `live` does not have. It couples failure domains (a high-rate burst competes with console lines for the same 128 KiB ring; ADR-010 and AGENTS.md ask for acquisition independent of logging) and gives up grep-ability and `strings` recovery from a damaged card. A framing bug would damage every diagnostic record, not only a sidecar.
- Migration: write the text file and the container side by side for a release, then drop the text; redo the #147 cut test for the new writer.
- Gain: no stem pairing and one sync stream. #153 already shows per-block CRC and resynchronisation work without a container.

**(c) Everything as text, IMU included.**
- Firmware: the sampler prints one line per sample (or 25 values per line). Ring and writer unchanged. A ring-only entry point would be needed to keep 4 to 5 KB/s off the USB console.
- Cost (computed, section 1): +15.5 to 19.0 MB/h; the whole log 25 to 29 MB/h, 2.6 to 3.0 times today's; the stall headroom falls from 48 s to about 18 s; formatting and tee work land in a task that reads an I²C sensor every 4 ms; 77 MB/h at 500 Hz. Decimated text (computed): 10 Hz of 6 means, 34 B per line, 1.2 MB/h; 10 Hz of mean, min and max per axis, 95 B per line, 3.4 MB/h. Both lose the waveform that #153 keeps because later analysis is to be developed from it.
- Tools: none new; `summarize.py` must skip or digest 110 lines per second. A text IMU file is the simplest to decode (`awk`).
- Risk to `live`: medium. It adds volume to the one console path, and the USB mirror has not been measured under that load.
- Migration: none for old logs.

**(d) Other approaches found.**
- **(d1) Text digest in the main log plus the binary sidecar.** The IMU writer prints one line every 10 s through the normal console, in the style of the health line: sidecar name, block range, sample count, lost samples, measured sets/s, accelerometer magnitude min and max, gyro absolute maximum, sensor temperature. About 150 B a line, 54 KB/h at 10 s (computed; the line is not designed and the width is an estimate). The ordinary text log then shows that the sidecar exists, was healthy and how long it ran; `summarize.py` can report it without the decoder; the raw file stays the data; the digest also repeats the boot id. Firmware: `imu_log_task.cpp` only, so IMU variants only, no `live` change.
- **(d2) Binary blocks as base64 lines in the one text file.** A 319 B block is 428 characters, about 445 B with a `+SSSSS.mmm imu ` prefix: 2.0 KB/s, 7.1 MB/h (computed; 40 % above binary, 54 to 63 % below raw-count text). One file, one fsync stream, one time base, CRC intact, grep-able framing, `fetch` and Wi-Fi unchanged. Costs: most of the log's bytes become encoded lines, the ring's stall headroom falls to about 28 s (computed, 128 KiB at 2.7 + 2.0 KB/s), the console mirror must be bypassed, and a person reading the log sees noise. A candidate if one file becomes a requirement.
- **(d3) Preallocated or segmented files** ([research recommendation 4](../research/sd-logger-power-loss.md)). Orthogonal to the format question; apply to whichever files exist if the cut test shows FAT-update damage.
- **(d4) Delta or variable-length packing** inside the sidecar (#153 estimates up to half the volume). Not worth a second decoder until a real ride log shows how compressible the signal is; the version key allows it later.

### 4. Recommendation (for the owner to accept, change or reject)

1. **Do not adopt a single format now.** Keep the console log plain text and keep binary for sample streams. The text log is the diagnostic record the project reads in the field and over Wi-Fi; at 110.8 Hz and above, a sample stream is 3 to 4 times smaller as binary and runs on its own writer. Neither (b) nor (c) fixes a problem that exists today.
2. **Adopt (a) plus (d1) as the convention for every future high-rate sensor:** one session is one boot is the files `LOGnnnnn.*`; the same `esp_timer` ms clock in every file; a boot id in the text log and in every sidecar header; the sidecar header names its text log and carries a format version, the nominal and measured rates, and a CRC per block; the text log carries a periodic digest of each sidecar. A sidecar is a text header plus CRC-framed blocks, so any decoder can resynchronise after a torn tail.
3. **Order of work, smallest risk first.** (i) IMU-variant-only, as a follow-up to #153 once the owner has merged or closed it: header keys, the 10 s digest line, `fetch.py --latest` by stem, a `summarize.py` sidecar section. (ii) With owner approval, since it touches `live`: the boot id on the reset-reason line. (iii) Run the #147 power-cut procedure on `live-imu` with both files open, before the sealed unit relies on an IMU log; check tail skew and the zero-length-file window for the second file.
4. **Revisit (b) or (d2) only on a trigger:** a third continuous stream; a rate of 500 Hz or more (23 MB/h) that strains the ring or the sync cadence; a cut test showing that the two-file layout causes damage a single file would not; or an owner requirement for one-file export.

**Decisions for the owner:**
- Accept two files with a shared convention (a plus d1), or choose (b), (c) or (d2).
- Whether a boot id may be added to a `live` line (freeze exception, one field).
- Whether the `fetch.py` and `summarize.py` changes ride on #153 or follow it as a separate PR (this study did not touch the #153 branch).
- Whether the sidecar digest belongs in the text log, and its interval (10 s proposed, as the health line).
- Whether vibration logging (500 Hz or more) is wanted: it changes the sizes and sets the trigger for revisiting the format.
- Whether the sidecar header's `odr_hz` stays the configured value or becomes the measured one, given 110.80 sets/s (a #153 header question).

**Consequences:**
- The text log stays readable, cheap and unchanged. Each sidecar costs one decoder and a pairing rule that the boot id makes safe.
- The stem-collision hazard after a Wi-Fi clear is documented and fixed by the boot id; no choice of format fixes it by itself.
- Two open files mean two sync streams: the cut test is required evidence.
- The digest adds about 54 KB/h (computed) in IMU builds only.

**Gate:** owner decision on this ADR; the #147 power-cut test on `live-imu`; host tests for `fetch.py` stem grouping and the `summarize.py` sidecar section; CPU and USB-console load measured on the board if (c) or (d2) is ever chosen.

**Not verified in this study:** formatting and encoding CPU cost; USB-console behaviour under a text stream; the real width of a text IMU line on ride data; `.IMU` files over Wi-Fi on the board; two open files across a power cut; the card's cluster size; the cost of computing the digest values in the writer task.

**Implemented (2026-12-07, owner request):**

- *Boot id.* `board_boot_id()` (`board_health.cpp`, `live` and every `MFD_HEALTH_LOG` image) draws one `esp_random()` word the first time it is called and keeps it until the next reset. The #151 reset-reason line gains one trailing field: `health reset_reason=<n> reset_name=<NAME> boot_id=<8 lower-case hex digits>` (`mfd/health_log.hpp`, tested in `health_log_test`). This is the only change to `live`. The id is an identifier, not a secret, and a repeat is possible (about 1 in 4.3 billion per pair of boots, computed).
- *Sidecar header.* `mfd::imu::header_text` takes an optional `Pairing` and writes `boot_id=<8 hex>` and `text_log=LOGnnnnn.TXT` after `app=` and before `data=blocks`. The format version stays `mfd_imu_log=1`; the decoder reads files with or without the keys. Without `MFD_HEALTH_LOG` (no boot id to pair with) the keys are omitted.
- *Digest line (IMU builds only).* Every 10 s the IMU writer prints `imu_digest file=… blocks=<first>-<last> samples=<n> lost=<n> missed=<n> repeated=<n> sets_per_s=<x.xx> a_min_g=<x.xxx> a_max_g=<x.xxx> gyro_max_dps=<x.x> temp_c=<x.x> boot_id=<8 hex>` through the console (`mfd/imu_digest.hpp`, `imu_log_task.cpp`; tested in `imu_digest_test`). `lost` is the sampler's ring drops; `missed` and `repeated` come from the sensor timestamp (sets skipped or read twice, assuming the counter advances by 1 per set, as the bench logs show), so the digest also reports the kind of outage the soak found. The widest possible line is 290 B (formatter bound 320); a realistic still-board line is 177 B, 210 B in the log with prefixes, 75.6 KB per hour at 10 s (computed in the host test; the study's estimate was 54 KB/h at about 150 B).
- *Decoder.* `decode_imu_log.py` reports sensor-timestamp jumps inside blocks and between consecutive blocks (missing and repeated sets, with the board time of each missing stretch), reads `boot_id` and `text_log`, and exits 1 when sets are missing. It reproduces the soak's block 38,974 (110 sets, 0.99 s) and the repeated set in block 31,918 from `LOG00049.IMU`.
- *Tools.* `fetch.py` groups files by stem; `--latest` takes the newest stem's `.TXT` and `.IMU`; a download whose boot id differs from the local copy of the same stem is saved as `LOGnnnnn-<boot id>`, and files without an id are overwritten only if the local copy is the start of the new one (otherwise `LOGnnnnn-x<crc32>`). `summarize.py` prints an "IMU sidecar" section when `LOGnnnnn.IMU` is beside the text log (samples, measured rate, lost, jumps, damage, board time covered, boot id and `text_log` cross-checks) and summarises `imu_digest` lines without the decoder.
- *Not done:* item 3(iii), the power-cut test with both files open; the Wi-Fi maintenance page and `/clear` are unchanged (a `.IMU` is served by name as before); no change to `sd_log.c`.

**Owner decision, 2026-12-07 (`odr_hz`):** "110 is fine". The sensor's measured output of about 110.8 sets/s on this unit, against the configured 125 Hz, is accepted. No configuration change is made. The header keeps `odr_hz=125` as the configured value. Readers time samples from the sensor counter at the measured rate, or from the digest's `sets_per_s`, never from `odr_hz`.

## ADR-020 — Extended navigation maneuver values

**Status:** Proposed, pending owner. Not accepted: nothing here is merged or released. Issue #167 (phase 1). Related: [ADR-018](#adr-018--navigation-and-rider-clock-from-the-official-royal-enfield-app-with-the-board-as-a-tripper-pod), [navigation protocol](../protocol/navigation-ble.md), [pod record](../verification-tripper-pod.md).

**Context:**
- The v1 navigation frame carries the maneuver in byte 2, with values 0 to 9. The pod's community icon table (ADR-018) names sharp turns, direction-specific U-turns and roundabouts, merges and exits that v1 cannot express, so they are drawn as the nearest arrow (issue #167).
- The pod icon meanings are community-documented, and sources disagree on some codes ([pod record](../verification-tripper-pod.md)). Nothing new has been checked on the bike.
- The firmware decoder refuses byte 2 above the last known value, so the byte's unused values 10 and up are not yet safe to send to firmware that predates this change.

**Alternatives:**
- (a) Stay on frame v1 and extend the maneuver byte to 10 to 19. The frame layout, the flags and the 0 to 9 meanings do not change. Cost: firmware built before this change refuses any frame with byte 2 of 10 or more, so a sender must not use the new values with it.
- (b) Bump the frame to v2, with a version byte for the extended vocabulary. This separates old and new firmware cleanly, but every sender and the board would need both decoders, and the v1 test vectors and the pod translator would be duplicated.
- (c) Keep the nearest arrows and add nothing. Rejected: exits, merges and the direction of U-turns and roundabouts are the cases the issue records on ordinary rides.

**Decision (proposed):** alternative (a). Maneuver values:

| Value | Maneuver | Value | Maneuver |
|---|---|---|---|
| 10 | Sharp left | 15 | Roundabout counter-clockwise |
| 11 | Sharp right | 16 | Merge left |
| 12 | U-turn clockwise | 17 | Merge right |
| 13 | U-turn counter-clockwise | 18 | Exit left |
| 14 | Roundabout clockwise | 19 | Exit right |

- Values 0 to 9 are unchanged. U-turn (4) and roundabout (5) remain valid and mean the direction is not given.
- No keep-straight fork value in this phase. Fork icons stay Keep left and Keep right, as do the soft and sharp off-ramp keep icons.
- Values above 19 stay invalid. The straight icon 1B stays Straight.
- The pod mapping in `firmware/include/mfd/pod_navigation.hpp` uses these values only where the community table names the meaning. Other icons stay on their nearest arrow, and unlisted codes stay unavailable.

**Consequences:**
- A sender must not write 10 or more into byte 2 for a board whose firmware predates this change. The old firmware refuses the whole snapshot, so the previous guidance stays until it goes stale.
- The roundabout direction on the board follows the community table: 0A to 13 (left-hand traffic) clockwise, 31 to 3A (right-hand traffic) counter-clockwise. It is not checked on the bike.
- The new meanings are community hypotheses until a ride or a capture confirms them. Glyph shapes are checked only as rendered images on the host.
- The gen2 and gen3 faces draw 20 glyphs (`firmware/waveshare/main/maneuvers.inc`), and the build fails if the count and `last_maneuver` differ.
- The ANCS guidance parser (`tools/ancs/guidance.py`) keeps its own v1 phrase table. It is unchanged by this decision.

**Gate:** owner acceptance of this ADR before any merge to `main`. Before a release that includes it: the new arrows checked on the panel, and a ride check of at least the exit, merge and roundabout codes the pod sends. Until acceptance, this change stays on `feat/167-maneuvers` with no PR merged.

## ADR-021 — Display rotation for the tilted mounting: one combined rotation in the flush path

**Status:** Enabled in `live` by the owner on 2026-12-13 (the same change turns on phone alerts, phone battery logging and the three-state link speed; ADR-022). The code is merged and has run on the board in `live-alerts` since 2026-12-12. Gate items still open at that decision, not claimed as done: swipes checked in all four directions (only "Level, works" is recorded), the QR code of the maintenance screen scanned from the panel, and the by-eye items 3 to 6 of the record's list (seams during a mode change, the startup animation's look, sharpness, alert and call overlays). Level picture, refresh cost, startup animation and ribbon figures and the internal-heap low point are recorded as measured (ribbon longest refresh is an accepted deviation). Record: [verification-display-rotation.md](../verification-display-rotation.md).

**Context:**
- In the housing the board's USB port points to about 4 o'clock (owner, 2026-12-11). Until now the picture was upright with the port at 6 o'clock.
- The panel's native orientation, with no rotation at all, is upright with the port at 9 o'clock. The shipped code adds a quarter turn through LVGL 8.3.11's `sw_rotate` with `LV_DISP_ROT_270`, which comes from the vendor example (`EXAMPLE_Rotate_90`) and has no other recorded reason. LVGL's software rotation only does 90, 180 and 270 degrees.
- The native orientation is derived from LVGL's rotation code and the owner's statement about 6 o'clock; it has not been checked on the board.
- Internal RAM is tight (low point about 32 KB on `live-alerts`), and LVGL objects already live in PSRAM.

**Decision:**
- Apply **one** rotation: 150 degrees clockwise from native, which is the old quarter turn (`wiring_deg = 90`) plus `MFD_DISPLAY_ROTATION_DEG = 60`. The user-facing angle is clockwise as the rider sees the screen, measured from the old upright, so 0 is today's picture exactly and 60 is the bike.
- LVGL's `sw_rotate` is off. LVGL draws upright straight into a 466 x 466 RGB565 frame in PSRAM (direct mode; there is no internal draw buffer and no copy). At the last flush of a refresh the changed areas are read from LVGL's invalid-area list and mark the dirty tiles (32 x 12 pixels of the panel's frame, whose source footprint they touch); only those tiles are rotated and sent, in runs of one tile row, through two small internal DMA strips (12 rows), with each strip split between both cores. Pixels outside the round panel are not sampled.
- The mapping is an inverse map in Q16 fixed point with bilinear sampling by default. Nearest-pixel is a compile-time option (`MFD_DISPLAY_ROTATION_NEAREST`) for timing comparison only. One filter is used for every update, so partial and full refreshes show no seams.
- Touch is mapped in the same header, because LVGL no longer turns raw touch (it did, with the `ROT_270` formula): the raw panel-frame point goes through the display's own inverse, so at 0 degrees it is LVGL's formula exactly and at 60 a swipe keeps its meaning for the rider.
- The maths is one portable header, `firmware/include/mfd/display_rotation.hpp`, shared by v1 and v2 (the same names and constant); the board glue is `display_rotation_flush.cpp` and the `MFD_DISPLAY_ROTATION` blocks of `panel.c`.

**Alternatives:**
- (a) LVGL `transform_angle` on a screen-sized container: draws through a full-screen layer per draw buffer and cannot fit the internal-RAM budget. Rejected.
- (b) Stack LVGL's 270 degrees and a 60 degree rotation: two rotations, the LVGL one needing its own rotation buffer. Rejected for the combined mapping.
- (c) LVGL rendering straight into a full PSRAM frame (direct mode), rotating from it: same PSRAM cost, slower drawing than into internal RAM. Not measured against the chosen design.
- (d) Rotate the artwork and fonts in advance: not possible for dynamic text.

**Consequences:**
- PSRAM: +434,312 B. Internal RAM: the first version added the two strips to the existing 58-row draw buffer (+22.6 KB, boot log) and broke the rule that internal RAM must not grow. The final design has no draw buffer: `internal_used` 28,816 B against 55,300 B (boot log, 2026-12-12), `int_min` 40,404 B against 32,124 B, the IRAM text +4,024 B.
- Flash: about +2.5 KB.
- A refresh costs more than the old picture's: measured on the board, a full-screen refresh takes 47 ms against 47 to 48 ms before (the SPI transfer is the floor, about 29.5 ms), mode-change redraws 43 to 58 ms against 47 to 81 ms, and the startup animation 4.84 s against 4.65 s: its frames cost more than their 16.7 ms slot, so the schedule may slip by at most 1.0 s and a late frame is then not drawn (it draws about 109 of 150 frames). A first version cost about 100 ms more per full frame and was reworked (record). Everything is bilinear.
- Text and thin lines are slightly softer than today's pixel-exact picture; this is judged on the renders and then on the panel.
- The round panel is an exact circle, so rotation about its middle loses no content: every visible pixel has a source pixel.
- Not yet verified: the direction and angle on the panel, touch directions, and the QR code of the maintenance screen scanned from the panel.

**Gate (met by the owner's decision of 2026-12-13, with the open items listed in Status):** owner acceptance before any merge to `main`. Before `live` turns it on: the picture checked level in the housing, swipes checked in all four directions, the refresh cost, startup animation and ribbon checked on the board, and the internal-heap low point read from a boot log.

## ADR-022 — Phone link speed in three states, asked of the iPhone within Apple's rules

**Status:** Proposed, pending owner. Option `MFD_LINK_SPEED`, on in `live-alerts` only; nothing has run on the board. Record: [verification-link-speed.md](../verification-link-speed.md).

**Context:**
- On the 2026-12-12 night ride the link stayed at 30 ms, latency 0, timeout 720 ms for 69.6 min, and iOS reported the Royal Enfield app at 20 % of the day's battery. The board is the peripheral and never requested anything else.
- Apple's *Accessory Design Guidelines* R32 Update 1, section 57.6 limits what an accessory may ask (supervision timeout 6 to 18 s, interval and latency rules). iOS may reject a request and ignores the Peripheral Preferred Connection Parameters characteristic.

**Decision (owner, 2026-12-12):** three states: Fast (engine running and the app navigating), Slow (engine running; alerts within about 1 s), Slowest (engine off for 45 s; the slowest Apple allows). The board sends connection parameter update requests, checks that the link then sits inside the request, falls back to a second candidate for Slowest, retries a refused state after 30 s, and logs every request and result. The supervision timeout is in Apple's range in every state (it was 720 ms).

**Alternatives:** (a) one slower setting for the whole ride: cheaper to build, slower alerts and navigation when navigating. (b) Using the Peripheral Preferred Connection Parameters characteristic: ignored by iOS. (c) A companion app deciding: not available.

**Consequences:** a 6 s detection time for a vanished phone instead of 0.72 s; navigation staleness (3 s) does not depend on it. The first ride must be read from the `speed_req` and `speed_res` lines to learn what iOS grants. The decision logic is portable and host-tested; the NimBLE side is a 1 s timer on the host task.

**Gate:** owner acceptance, then one ride with the lines read back; until then `live` does not carry it.

## ADR-023 — IMU radar: lean from sensor fusion, the axis chain, and a tilt calibration

**Status:** Proposed, pending owner. Nothing has run on the board: host tests and renders only. The mode is in every image that has the gen3 face (`live` and `live-alerts`); the data comes from the existing IMU sampler (`MFD_IMU`), which both images already build. Record: [verification-imu-radar.md](../verification-imu-radar.md), design: [gen3 record](../research/mfd-hmi-gen3.md#imu-radar-owner-decisions-2026-12-13).

**Context:**
- The board's QMI8658 is logged at about 110.8 sets/s since #153. The owner chose a friction-circle screen (lean against acceleration and braking) in the 2026-12-13 voice design session. The unit is not yet mounted, so every IMU ride log so far is from a jacket pocket and says nothing about lean on a bike.
- The accelerometer alone cannot give lean: in a steady corner the specific force points along the bike's own up axis (lateral acceleration is balanced by the lean), so its lateral component is about 0 at any lean.
- The sensor's axes are not the motorcycle's: the board is turned in the housing (ADR-021) and the housing is not exactly upright.

**Decision:**
- **Fusion.** A complementary filter on the unit vector of true vertical in the housing frame: the gyro propagates it; the accelerometer pulls it back with a weight that is the product of two Gaussians (angle between the accelerometer direction and the estimate, 3 degrees; distance of |f| from 1 g, 0.03 g), so it is trusted upright and steady and ignored in corners, braking and acceleration. While still (about 0.5 s of low rate and a quiet 1 g) the pull is fast and the gyro bias is learned. Lean (right positive) is the roll of that vector; longitudinal acceleration is the forward component of `f - up`, which removes gravity's share for any pitch. Both are low-passed (0.12 s) before they are drawn or counted.
- **Axis chain, sensor to bike** (each step marked in `mfd/radar_axes.hpp`):
  - sensor +Z out of the back of the board: **measured** (screen up reads az about -1.02 g);
  - sensor +X toward the USB port (6 o'clock in the bench pose) and +Y toward 9 o'clock: **inferred** from the order of the six-position run (12, 3, 6, 9 o'clock at the top gave X-, Y-, X+, Y+); right-handed with +Z out of the back; the log carries no marks, so this is not measured;
  - the housing turns the board `MFD_DISPLAY_ROTATION_DEG` (60 degrees anticlockwise as the rider sees it; the port at 4 o'clock): the sensor vectors are rotated by the same constant the display uses (`display_rotation::rotation_deg`), derived and tested (a vector along the port is at 4 o'clock at 60 degrees);
  - housing frame: x forward, y left, z up (right-handed; angular rate maps the same way as acceleration).
- **Tilt calibration.** One still second (110 samples within 0.03 g and 3 dps of spread) with the bike upright gives two small rotations, pitch about y then roll about x, that put gravity on +z; refused if more than 30 degrees off or the reading is not 1 g. Stored in NVS (namespace `radar`, key `tilt`, a 6-byte blob: magic, version, pitch and roll in hundredths of a degree); not stored means uncalibrated and the face says so. The calibration also seeds the filter's gyro bias from the same second. **Trigger: a USB console command** (`tilt cal`, `tilt`, `tilt clear`), so nothing on the face changes; alternatives below.
- **Rides and peaks.** Four peaks (most acceleration, most braking, most lean each side) and a 36-direction envelope, per ride. A ride ends after the engine has been off for `link::engine_off_hold_ms` (45 s, the number link speed's Slowest hold uses); the next running moment clears them. No RPM ever: per boot.
- **Plumbing.** No I2C is added: the sampler task feeds the samples it already reads to a `Radar` object (PSRAM) and publishes a view about every 50 ms through a seqlock; the face reads it. The face still renders once a second; a 100 ms timer ticks the radar while the mode shows, redrawing only the area it touches.

**Alternatives:**
- (a) Lean from lateral g (the accelerometer alone): wrong in every steady corner. Rejected by the owner.
- (b) Mahony or Madgwick with a magnetometer: the board has none; the heading is not needed for lean.
- (c) A fixed accelerometer weight instead of the Gaussian gating: a corner then drags the estimate to upright (time constant of the gain), or the gain must be so low that the filter never settles after a bump.
- (d) Trigger the calibration from maintenance mode, or automatically at the first stop with the engine on: a still moment on the side stand would become the reference (the stand leans the bike about 5 to 10 degrees, which would then read as zero lean). A console command has the rider's intent; the first-stop variant could ask on the face later.
- (e) Calibrate by riding (the long-term mean of a straight line): needs speed or GPS, which the owner excluded.

**Consequences:**
- Measured on the host with synthetic streams (the verification record): steady 15 to 45 degrees of lean within 0.05 degrees after a learned bias; 1.35 degrees worst over 6 s with no learned bias; braking at 0.7 g reads -0.699 g with a 3 degree dive.
- A wrong guess in the inferred axes swaps lean and braking or mirrors left and right. The first on-bike check is a lean to one side, then a brake.
- The gyro bias is learned only while still. On a bike whose engine vibration never lets the detector fire, the bias stays at the value from the last calibration (the stationary second seeds it) or zero. The thresholds are placeholders.
- Memory: about 0.7 KB of PSRAM for the radar and its view, +0.6 KB of internal RAM for the face's scene (static), +512 B of internal RAM for the sampler's stack (4096 to 4608; the interrupt-watchdog resets with I2C on rides are still unexplained, and the I2C path is unchanged). Flash: see the record.
- A calibration taken on a side stand or on a tilted bike sets a wrong zero. `tilt clear` removes it.

**Gate:** owner acceptance, then on the bike: the axis check (lean left, lean right, brake), a calibration, the stack high-water line of the imu task, and a recorded ride compared with the `.IMU` log replayed through the same code.

## ADR-024 — One image: TripperDash++ navigation over Wi-Fi as a fifth screen

**Status:** accepted by the owner 2026-12-13; implementation pending (#210). Research: PR #208 (read-only: nothing was built, flashed or run on the board). Supersedes ADR-018 for navigation and the rider clock source when `live` switches to the merged image; until then `live` keeps the pod path. Measured so far: the iPhone BLE reconnect check (Gate).

**Context:**
- `live` gets navigation from the official Royal Enfield app through the board's BLE Tripper-pod stand-in (ADR-018). The app sends a smaller navigation record set than the TripperDash++ app's K1G stream, and there is no map.
- v2 (branch `v2/wifi-nav`, PR #171, flashed to `ota_1`) runs the board as the Tripper Dash over Wi-Fi for the TripperDash++ iOS app: access point, K1G control plane on UDP 2000, RTP H.264 map video on UDP 5000. It is a separate image. Its evidence is bench evidence only (simulated OBD adapter, 35-minute video run, no on-bike run).
- Two images need a rollback to switch between them, and the rider has to stop and use the maintenance page to change image.
- The owner wants one image.

**Alternatives:**
1. Keep two images, switched by rollback (status quo). Rejected: switching needs the maintenance page while stopped.
2. Keep the pod path and add Wi-Fi navigation beside it. Rejected: two navigation sources, more RAM, and the app's data limits stay.
3. A K1G screen of arrows and text only, without video. Lower RAM and less to look at while riding, but no map.
4. One merged image: the pod path removed, TripperDash++ navigation over Wi-Fi added as a fifth screen. Chosen.

**Decision (owner, 2026-12-13):**
- Drop the Royal Enfield app path (the BLE Tripper-pod stand-in, `MFD_POD_LISTEN`) in the merged image. Keep every v1 screen and function.
- Add TripperDash++ navigation over Wi-Fi: the board acts as the Tripper Dash (access point, K1G control plane on UDP 2000, RTP H.264 map video on UDP 5000) and takes navigation records from K1G.
- **Screens.** The vertical swipe cycle is Telemetry, Speed, Hybrid, Nav. The TripperDash++ map (Nav++) is a new fifth vertical screen, before Codes, which appears only while trouble codes exist. Radar stays a horizontal page off Speed (ADR-023). Nav and Hybrid keep their v1 layouts and take their data from K1G navigation records.
- **Nav++ layout.** Amended by the owner 2026-12-14: the map fills the round glass (the centre square of the phone's 526 x 300 picture, scaled to the panel; the left and right edges of the picture are not shown) and Nav++ shows no clock, like Radar. On a display this size the route direction matters more than readable map text. The board shows the app's map unfiltered; the owner uses the app's dark map style (2026-12-14). Measured: about 2.6 to 3 map updates a second against about 3.5 with the unscaled band; accepted by the owner ([verification-live-nav-stream-2026-12-14.md](../verification-live-nav-stream-2026-12-14.md)).
- **Behaviour.** Auto-switch on route start, per-turn pull-back and the call banner keep their current behaviour. Amended by the owner 2026-12-13: a route returns the rider to whichever nav screen they last used, Nav++ included, and Nav++ is never pulled off (like Navigation and Hybrid). A start from any other screen still lands on Nav. The call banner stays on Nav and Hybrid only.
- **Phone link.** The iPhone BLE link stays, for ANCS message alerts and caller names: iOS gives TripperDash++ no message source. Phone time and phone battery can come over K1G.
- **Rider clock.** Rider time comes from the K1G connect time or CTS, whichever arrives (UI-003).
- **Two Wi-Fi classes.**
  - Maintenance Wi-Fi (the `MFD-MAINT` page, log download, update, clear) is unchanged: stopped-only, in its own maintenance boot, all entry gates unchanged.
  - Navigation Wi-Fi (K1G and RTP) is allowed while riding. It runs in the normal boot, carries no HTTP server and gives no log or SD card access. The maintenance server never runs in the normal boot.
  - For navigation Wi-Fi this supersedes the rule "never start Wi-Fi while moving". The rule is recorded in [verification-wifi-maintenance.md](../verification-wifi-maintenance.md), not in an ADR.
- **Partition table.** App slot sizes may change before sealing. This replaces the 2026-12-06 note that the table cannot change once sealed. After sealing only OTA slots can be written (no USB).
- **Approach.** Build on `main` as a separate variant `live-nav` (option `MFD_MAPNAV`, pod path off in that variant only). `live` stays unchanged until the owner switches it. Build every capability first, then measure and optimise.
- **Licence.** TripperDash++ (PolyForm Noncommercial) is read only to learn the protocol. No app code is copied; the firmware implements the protocol in its own code. `espressif/esp_h264` gets a third-party notices entry when it is added.

**Consequences:**
- The Royal Enfield app is no longer used for navigation. ADR-018's pod pairing note stops applying once `live` switches.
- NAV-003 and UI-003 are amended, and NAV-006 is noted, in [requirements](../requirements.md).
- The navigation path is unverified on the bike. The map stream is new content on the dash, and its glance check against V08 is a later UX item (NAV-006).
- The K1G session runs on every screen, so Nav and Hybrid stay live while Nav++ is not shown. Video decoding runs only while Nav++ is on screen.
- The image grows by the decoder and the K1G and RTP code. Its size is measured before any release. The factory slot is 3 MiB; a larger factory slot needs one partition table rewrite that keeps `nvs`, which holds the phone bond.
- Slots (owner, 2026-12-13): the stand-alone v2 build in `ota_1` is retired. `live-nav` builds go to `ota_1`; `live` dev and bench builds stay in `ota_2`; factory holds release-tagged images only.
- The decoder needs its notices entry and the NOTICE file must stay current (AGENTS.md).

**Gate:** the owner switches `live` after the measurements below are recorded in a verification record, with raw readings and dates. Status of each:
- iPhone BLE reconnect without the Royal Enfield app (power cycle and Bluetooth toggle): passed on the bench with `live` on 2026-12-13 ([record](../research/v1-v2-integration/7-b1-reconnect-2026-12-13.md)); to be repeated on `live-nav` with Wi-Fi up and after the BLE rename.
- Internal RAM: boot low-water over cold boots with the phone streaming, and steady state over 60 minutes. First measurement on the board, 2026-12-13, image `aeaf466` (first boot, USB reset, phone BLE bonded and connecting, no TripperDash++ client): 100.5 KB free after Bluetooth; `esp_wifi_init` and the access point took about 60 KB (40.2 KB free after, largest block 31.7 KB); with the RSA key and the K1G task 15.1 KB free (largest 7.7 KB), and the decoder task (12 KB stack) could not be created; after the startup animation freed its memory 39.4 KB, steady 35.0 KB, lowest 12.8 KB (the project floor is 24,576 B), largest DMA-capable block 12.8 KB, lowest DMA-capable free 5.0 KB. `live` runs about 107 KB free steady, lowest about 57 KB. The research estimate of 45 to 55 KB free steady with the decoder was wrong: the Wi-Fi alone cost about 60 KB (static Wi-Fi transmit buffers in internal RAM). The memory pass that followed is described in `firmware/waveshare/README.md`; its figures are to be measured on the board.
- Radio coexistence with a real Vgate and an iPhone (ANCS on), 60 minutes on the bench, then a ride. Video flows during these tests on non-map screens too.
- Nav++ core load: a per-core load line on Nav++.
- A logged TripperDash++ session: K1G record staleness, route start and route end.
- The first full build on the board, and the Wi-Fi rollback proof, before the housing is sealed.
- Swipe directions at 60 degrees on the new screen (ADR-021).
- INT_WDT resets (#165) are independent of this merge and stay tracked there.
