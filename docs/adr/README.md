# Architecture decision records

Status: proposed Phase 0 decisions, pending owner review. Supersede with new ADRs rather than silently rewriting accepted history. Each record states context, alternatives, decision, consequences and evidence needed.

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

**Status:** owner preference recorded 2026-11-28; technical selection unresolved. **Context:** working OEM Tripper shows RE-app navigation, but standalone Google Maps did not forward guidance in the tested configuration. **Decision:** prioritize Google Maps-only feasibility if possible, starting with a native iPhone ANCS experiment after board bring-up. Supersedes ADR-002's research priority, not its provider permission gate. **Alternatives:** permitted Google Navigation SDK companion; non-Google options only if owner revisits preference. **Consequences:** no companion app or live integration yet; ANCS data availability and transport design unverified. Existing host contract remains intact. **Gate:** issue #7, provider terms and V06/V07; see [research](../research/navigation.md).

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

