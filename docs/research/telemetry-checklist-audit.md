# Telemetry checklist audit: issues #15 and #6 against existing evidence

Date: 2026-12-05. Read-only audit: no firmware change, no board access, no issue edits. Ticking boxes is the owner's decision; this note only says what the evidence supports. Measurements, inferences and verdicts are kept apart.

Verdicts: **SUPPORTED** (evidence cited), **PARTLY** (what is missing is stated), **NOT SUPPORTED** (what would close it, and whether it needs the bike, the board, or neither). A box the owner ticked on instruction is not counted as evidence for another box.

Ground rules from the owner (2026-12-05): no independent reference exists on the bike for oil temperature, intake air temperature or RPM, so the ECU value is the reference and that is not a gap here.

## What was run

Commands run from the repository root at `043699f`. No C++ compiler is installed on the audit machine, so the C++ tests ran in the repository's `mfd-idf:dev` container (g++ 13.3.0), with the flags from `.github/workflows/host.yml` (`-std=c++17 -Wall -Wextra -Werror -pedantic -Ifirmware/include`).

| Command | Result |
|---|---|
| `g++ …` then run, for `telemetry`, `navigation`, `pod_navigation`, `recording`, `application`, `clock`, `cts`, `ble_adv_gate`, `obd`, `obd_decision`, `obd_acquisition`, `obd_dtc`, `obd_parameters`, `obd_mode09`, `obd_view`, `uds_scan`, `hmi`, `hmi_navigator` (`firmware/test/<name>_test.cpp`) | 18 of 18 built warning-free and exited 0 |
| `g++ … simulator/obd_replay.cpp`, `simulator/fixture.cpp`; `python3 tools/obd/test_replay.py` (in the container) | built; 5 tests OK |
| `python -m unittest discover -s tools/ble -p "test_*.py"` (Windows, Python 3.13) | 85 tests OK |
| `python -m unittest discover -s tools/obd -p "test_*.py"` (container) | 41 tests OK, including `test_vgate_sim.py` (34) and `test_replay.py` (5) |
| same command on Windows | 7 `test_replay` failures: they need the Linux `obd_replay` binary (`FileNotFoundError`). An environment limit, not a code failure; `test_vgate_sim.py` alone passed (34) on Windows |

Not run: the `gen2_*`/`gen3_*` C++ tests, the simulator renderer, the Chromium tests, `tools/scanner`, `tools/fonts`. None bears on these boxes except where a clause says so.

## Logs

- **Ride, 2026-12-03** (`docs/evidence/2026-12-03-ride/`, repository): analysed with `python tools/bike/summarize.py` plus a small script for gaps. Image `e07a1906…`: `live` before the SD logger, LVGL-in-PSRAM, retained scenes and parallel link start, and before the PR #93 reconnect fix.
- **Stationary runs with the real Vgate, 2026-12-05** (SD logs `LOG00232`–`LOG00235`): **not available to this audit.** They are private and the card is not on this machine. Everything below about them is from [verification/radio/parallel-links.md](../verification/radio/parallel-links.md#real-vgate-boot-and-connect-order-on-the-pr-128-build-2026-12-05-utc-owner-at-the-bike-stationary), cited as the record, not re-derived.
- Other private logs found (2026-12-03 bench and no-adapter runs) contain no Vgate readings and were not used.

### Measurements from the 2026-12-03 ride log (mine, reproducible with the commands above)

- Vgate link up 20:32:26 UTC, first `OBD status` with `link=1`: 20:32:27. Status stayed `acq=polling` until key-off at about 21:32:09; one `ble_drops=1` at key-off. Final counters: `timeouts=1 desyncs=0 late=0 write_fail=0 ev_dropped=0 internal=0 conn_fail=0 stuck=0`. After key-off: `failed_links=6`, alternating `connecting`/`waiting` with growing backoff, until the log ends at 21:35. No successful reconnect to the real adapter occurs in this log.
- Events per metric (`OBD ev`): RPM 3,580 valid; oil 3,579 valid and 1 error; intake 3,579; voltage 3,579; one voltage `unsupported` event (ECU `0142`). The spacing of `at=` stamps per metric: median 993 ms, 95th percentile 1,033 to 1,065 ms, maximum 1,190 to 1,209 ms, except one oil gap of 2,947 ms. That gap is the one request timeout.
- Ranges: oil 17 to 122 °C, intake 18 to 30 °C, RPM 0 to 5,073.5, raw adapter voltage 10.70 to 13.60 V.
- **No per-request reply time is logged.** `OBD ev at=` is the acquisition time; there is no request time, so request-to-reply latency cannot be derived from this log.
- Memory: 767 `VGATE mem` lines, `int_min=77548` B and `int_largest=36864` B on every one (flat), `dma_min=69760`. The `mfd:` heartbeat (0.5 s tick) never gapped by more than 0.507 s after startup, over 7,680 intervals. `OBD` task stack high-water mark: 4,332 to 4,620 B free of an 8,192 B stack (`obd_bench.cpp:287`). The phone link connected 10 times and dropped 8 times by radio loss during this period while the Vgate link stayed in `polling` (the summarizer's phone table; every status line from 20:32:31 to key-off shows `link=1`).
- Trouble codes: `03` and `07` read every minute, 766 times each, all `status=none layout=1` (count byte, then codes) with `n=0`; `0A` `status=no_data layout=0`. No code was ever present on the bike. Layout meaning: `obd_dtc.hpp:80`.
- Battery check typed notes: key off 12.58 V (no reading within 20 s); key on 12.01 V meter against acquired `ATRV` 10.70 V (raw difference −1.31 V, displayed `ATRV + 1.0` = 11.70 V, difference −0.31 V, outside the ±0.2 V gate). A second key-on note (11.94 V) gives −0.24 V per the state checkpoint. Running voltage was never metered.
- No theme text appears in the log.

## Issue #15

| Box | Clause | Verdict | Evidence |
|---|---|---|---|
| **5.** Qualify supported metrics as the ECU reports them; select and verify the voltage source | Firmware decodes RPM `010C`, oil `015C`, intake `010F` as the ECU reports them | SUPPORTED | `obd_acquisition_test.cpp:309` (`test_documented_runs`) feeds the measured key-on, idle-1 and idle-2 payloads from `tools/obd/reconstructed-64.tsv` through the acquisition code and asserts RPM 0 / 1622 / 1648.25, oil 17 / 19 / 28, intake 18. `obd_test.cpp` (41 shared classification vectors). `tools/obd/test_vgate_sim.py` `test_formulas_reproduce_tsv_decoded_values`, `test_encode_round_trips_through_firmware_formula`. Ride: 3,580 / 3,579 / 3,579 valid values, plausible ranges (measurement; plausibility only, which the owner accepts as the reference) |
| | Same, on the real adapter over time | SUPPORTED | Ride log, figures above (about 59 min, zero invalid values) |
| | Provenance preserved (ECU, adapter, corrected adapter kept apart) | SUPPORTED | `telemetry.hpp:11` (`Source`), `:38-48`, `:71`; `obd_acquisition_test.cpp:943` (`test_ecu_voltage_pid_stays_out_of_telemetry`: `0142` never reaches telemetry, telemetry stays `AdapterCorrected`); ride log carries `voltage_raw` and `voltage` as separate readings |
| | No inferred oil temperature | SUPPORTED | `obd_acquisition_test.cpp:487`: with the `015C` bit clear, or `0120` never answering, oil is `Unsupported` or `Missing`, never requested, no value event. Ride: every oil value is `src=ecu` |
| | Voltage source selected (ADR-016: `ATRV + 1.0 V`, raw kept in recordings) | SUPPORTED as implemented | `telemetry.hpp:48`; `obd_acquisition_test.cpp:309,943`; decision is ADR-016 |
| | Voltage source **verified** (on-bike ±0.2 V meter check) | NOT SUPPORTED (failed once) | Key-on: −0.31 and −0.24 V against ±0.2 V (above and PROJECT_STATE). Running voltage never metered. Bench: the adapter value reaches the tile in 2,474 of 2,474 frames (#47), which is the display path, not accuracy. Needs the bike and a meter at the battery under the same load; also the harness drop separately. |
| **6.** Handle partial replies, timeouts, reconnect, old-link rejection, unsupported PIDs, stale state; measure cadence and radio latency without blocking renderer/storage | Partial (fragmented) replies | SUPPORTED | `obd_acquisition_test.cpp:322`: prompt split at every chunk size 1 to 13 gives an identical event sequence. `:447`: 16 malformed or fault replies (short frame, wrong PID, 5,000-byte overflow, garbage) never become a value and never drop the link. `obd_decision_test.cpp:70` (`test_reply_grading`). `tools/ble/test_obd_vectors.py` |
| | Timeouts | SUPPORTED | `:340` silent peer detected at the deadline and recovered; `:367` replies late but inside grace drop the link after repeated timeouts; `:382` a late reply never yields a value; `:408` first-`0100` 8 s deadline. Real adapter: the ride's single timeout (`timeouts=1`, oil error event, 2.947 s gap) left the link up |
| | Reconnect | PARTLY | Host: `:340` (4 to 14 reconnects in 150 s, backoff bounded), `:572`, `:630`. Board with the simulator (#113): reconnect about 20 s after a simulator restart. Real adapter: connects on its own in either power order (#47); in the ride, after key-off the board retried six times and the adapter never returned. **Missing:** a real adapter returning after a loss, with its timing (the issue's own comment says this was "not measured"). Also #126: the adapter connect fails while a phone is linked; PR #141 merged 2026-12-06 03:02 UTC, #126 still open, the fix "awaits review and the real-Vgate check" (PROJECT_STATE). Needs the bike (key cycle) and the board |
| | Old-link rejection | SUPPORTED on the host, not on hardware | `obd_acquisition_test.cpp:572` (hand-driven and through the bench: link-1 bytes and a late link-1 disconnect are counted in `old_link_input` and change nothing), `:382`, `:959` (`test_stores_follow_the_link`). Hardware: the ride's `old_link=0`; the condition is not provokable on demand, so only the host test can close it |
| | Unsupported PIDs | SUPPORTED | `:487`; `obd_parameters_test.cpp`; ride: `0142` produced exactly one `unsupported` event and was not polled again; #64 for the real bitmaps (`B7BEC011`, `80000001`, `00000010`) |
| | Stale state | SUPPORTED | `obd_acquisition_test.cpp:922` (staleness follows the tier intervals), `:835-920` (priority metrics never stale at 59 to 250 ms replies), `:447` (an `Error` ages). Bench #47: stale 3.15 s after the adapter lost power. Ride config line: `stale_ms=3000` |
| | Cadence measured | SUPPORTED | Ride: about 1.00 Hz per metric, median gap 993 ms (figures above). Host: `:890,907` hold 0.97 to 1.03 Hz at 59 to 250 ms replies, `:907` at a constant 250 ms. Inference: those host numbers use a latency model, not board latency |
| | Radio latency measured | NOT SUPPORTED on the board | Measured off-board only: Mac to ECU 59 to 120 ms at idle, 91 to 254 ms key-on (`verification/obd/vgate-bench.md:355`); adapter identity commands 34 to 46 ms (`:8`); PC stand-in 66 to 86 ms median (PR #26 comment). The board logs no per-request time. Needs a firmware counter (board-free to write and test, board and bike to measure) |
| | Without blocking renderer | PARTLY | Acquisition runs in its own task (`obd_bench.cpp:287`, priority 3). Ride: the 0.5 s heartbeat never slipped more than 7 ms over 64 min with Vgate and phone active. That is a heartbeat, not a measure of render jitter. Board render timings (`verification/display/speedrpm-redraw.md`) used the simulator, not live ECU data |
| | Without blocking storage | NOT SUPPORTED here | The ride image has no SD logger. The 2026-12-05 real-Vgate SD logs reportedly show `timeouts=0 desyncs=0 late=0 write_fail=0 ev_dropped=0 internal=0` on every status line (record, raw not seen). Needs those logs read, or a new run |
| **7.** Deterministic transport/parser tests and hardware evidence; mock provider still works; coexistence as a #7 gate | Deterministic parser tests | SUPPORTED | `obd_test.cpp`, `obd_decision_test.cpp`, `obd_dtc_test.cpp`, `obd_parameters_test.cpp`, `obd_mode09_test.cpp`, `obd_view_test.cpp`, `tools/ble/test_obd_vectors.py`; all ran and passed today |
| | Deterministic transport tests | PARTLY | The state machine takes transport events as plain calls (`notify`, `link_up`, `link_down`) and `obd_acquisition_test.cpp` drives it with a scripted adapter, so the transport contract is covered. The NimBLE glue in `firmware/waveshare/main` has no host test. `tools/ble/test_obd_allowlist.py` and `tools/obd/test_vgate_sim.py` keep the simulator's wire set equal to the firmware's |
| | Allowlist, read-only | SUPPORTED | `obd_acquisition_test.cpp:976`; `tools/ble/test_obd_allowlist.py` |
| | Hardware evidence | PARTLY | Ride and discovery cover link, cadence, unsupported PIDs. Missing: reply times, reconnect after real loss, see above |
| | Mock provider still works | SUPPORTED (host) | `telemetry_test.cpp:33-35,113-122` (mock errors replace, mock cannot be mistaken for ECU data), `application_test.cpp:16,58`, `simulator/runtime_fixture.hpp`; all passed today. Not re-run on a mock image on the board (the board was out of scope) |
| | Coexistence recorded as a #7 gate | PARTLY (bookkeeping) | #7 closed 2026-12-03. Coexistence records exist: `verification/radio/coex-physical.md`, `verification/radio/ble-concurrent.md`, `verification/radio/parallel-links.md`. They are not linked from #7; whether that satisfies the clause is the owner's call |

## Issue #6

| Box | Clause | Verdict | Evidence |
|---|---|---|---|
| **1.** Board displays what the ECU reports | Logged ECU values equal the firmware's decoded values | SUPPORTED | `tools/obd/test_replay.py` `test_documented_runs` (Mac-logged ECU replies through the firmware code, same values); `obd_acquisition_test.cpp:309` |
| | The **displayed** value equals the recorded value | NOT SUPPORTED | No log records what the panel shows, and no host test goes from a raw reply to the face's text for the three metrics (I searched for `1622`: only the acquisition tests use it). Board-free closure: one host test, raw reply to `Application` to the gen3/gen2 face text. Panel by eye needs the board |
| **2.** Storage and clock support, ignition-off recovery, parked current | Clock | PARTLY | Ride: 5 clock sets from the app time, board showed the right Pacific time (`summarize.py`). The clock source is the app time (ADR-018); no standalone clock was tested here |
| | Storage | PARTLY | SD card mounted, logs written (record: four boots). Sealed-unit storage is #56, open |
| | Ignition-off recovery | PARTLY | Ride: at key-off the Vgate link dropped with one timeout and the board kept retrying without a fault. 2026-12-05 record: the ECU kept answering 71 s after the engine stopped. Power-cut recovery of the board itself is #5 |
| | Parked current | NOT SUPPORTED | No metering anywhere; the 30 to 45 s adapter after-run is an owner observation. Needs the bike and a current meter |
| **3.** Sunlight readability, thermal, mechanical | all | NOT SUPPORTED | No record. The ride had the board in a closed backpack. Needs the bike, sun, heat |
| **4.** Repeatable baseline data before fueling decisions | Repeatable | PARTLY | One 59 min ride plus a stationary cold start. `research/ecu-map-fit.md` lists what cannot be concluded and the next data to collect. Needs more bike runs |
| **Dec 2 list** Validate sustained acquisition and board display with explicit stale/unsupported states | Sustained acquisition | SUPPORTED | Ride log (not the owner-ticked #15 box) |
| | Explicit stale/unsupported on the display | PARTLY | Host: `obd_view_test.cpp:184` (`test_error_and_unsupported`), `telemetry_test.cpp`, `obd_acquisition_test.cpp:487`. Stale display on the panel with the real adapter: owner observation only ("worked as expected"), no log |
| Measure adapter input and battery-terminal voltage against a meter; offset and harness drop separately | | PARTLY | One key-on pair (meter 12.01 V, `ATRV` 10.70 V). Not at running voltage; harness drop not separated. #134 measured the socket (0 V unloaded, about 13.25 V at idle) but not simultaneously with `ATRV`. Needs the bike and two meter points under the same state |
| **Dec 2 capture** Reply times | | NOT SUPPORTED | See #15 radio latency |
| Link stability and reconnects | Stability with both links | SUPPORTED | Ride: Vgate link up about 60 min while the phone connected 10 times and dropped 8 times; `timeouts=1`, no desync. 2026-12-05 S2 record: about 564 s of 1 Hz samples across phone disconnects |
| | Reconnects | PARTLY | As #15 box 6. Connect with a phone already linked fails (#126, fix merged 2026-12-06, unverified on the real adapter) |
| Heap and stack headroom with both links | Heap | SUPPORTED, for two builds | Ride (no SD logger, before LVGL PSRAM): internal minimum 77,548 B, constant. 2026-12-05 PR #128 build (record): 42,244 / 44,472 / 42,560 / 42,236 B in four boots, with Vgate and phone linked in S1 and S2. The shipping `live` has since changed (retained scenes, PR #141); PROJECT_STATE lists "internal heap headroom with both links up and the SD logger running" as not verified for v0.1.0 |
| | Stack | PARTLY | OBD task: 4,332 B free at the lowest of 8,192 B (ride). The record states "the NimBLE host's stack headroom with a phone link" was not measured |
| Trouble-code reply layout | | SUPPORTED, for the empty case | Ride: real `03`/`07` replies are count-byte layout 1 (`n=0`); `0A` answers no data. Recorded as the parser's result, not raw bytes. A reply carrying codes was never seen (none stored on the bike): `obd_dtc_test.cpp` covers it with synthetic vectors, and PR #71 says so |
| ±0.2 V battery check | | NOT SUPPORTED (failed) | As #15 box 5 |
| Theme switches | | PARTLY | Host: `hmi_test.cpp:351,376,397,411,429` (boundaries, DST, minute-based schedule, unknown time). Board: owner saw the Day theme after the app reconnected at 11:17 Pacific, 2026-12-03 (`verification/phone/tripper-pod.md:149`); no log. The ride ran 12:31 to 13:35 Pacific, so no night switch was observed on the board |

## Recommended ticks (owner decides)

Each note is worded so the box cannot be read as covering more than it does.

1. **#6, "heap and stack headroom with both links"** (judgment call; leave open if the NimBLE stack matters to the owner).
   > Measured 2026-12-03 ride (Vgate and phone linked, image `e07a1906…`): internal heap minimum 77,548 B constant over 767 samples, OBD task stack at least 4,332 of 8,192 B free. 2026-12-05 PR #128 build, per verification/radio/parallel-links.md: internal minimum 42.2 to 44.5 KB over four boots. Not measured: the NimBLE host stack with a phone link; the current `live` with the SD logger running. See docs/research/telemetry-checklist-audit.md.
2. **#6, "a trouble-code reply layout"**.
   > Real replies on the bike, 2026-12-03 ride (766 reads each): `03` and `07` use the count-byte layout (`layout=1`) with no codes; `0A` answers no data. No code-bearing reply has been seen because no code was stored; that case is covered by synthetic vectors only. See docs/research/telemetry-checklist-audit.md.
3. **#15, box 7 (transport/parser tests, hardware evidence, mock provider)**, only if the owner accepts the NimBLE glue as board-tested and the coexistence records as the #7 gate.
   > Host suites passed 2026-12-05 (18 C++ tests, tools/ble 85, tools/obd 41). Parser and state-machine tests are deterministic; the mock provider path is covered by telemetry_test and application_test. The NimBLE glue has no host test; coexistence is recorded in verification/radio/coex-physical.md, verification/radio/ble-concurrent.md and verification/radio/parallel-links.md, not under #7. Hardware evidence for reply times and real-adapter reconnect is still open (boxes 6 and #6).

Do not tick: #15 boxes 5 and 6, and the #6 boxes on reply times, reconnects, battery check, theme switches, readability, baseline, parked current. Box 5 could be split so its first half (as the ECU reports, provenance, no inferred oil) is ticked and the voltage half stays open; that edit is the owner's.

## Board-free work that would close more clauses (smallest first)

1. **End-to-end display test (host).** Raw reply, through `Acquisition` and `Application`, to the face text for RPM, oil and intake, using the three documented runs. Closes the host half of #6 box 1.
2. **Ride-log regression test (host, Python).** Run the summarizer on the checked-in gzip and assert the cadence, timeout count, `layout` values and heap floor stated here, so the evidence is reproducible rather than prose. (Check first whether `tools/bike` already has tests.)
3. **Adapter-returns scenario (host).** The bench currently shows reconnect attempts while the adapter stays silent (`:340`) and backoff bounds (`:630`). Add: the adapter returns after N minutes of silence and values resume within `backoff_max_ms`, and old-link bytes from before the gap are ignored. Check against `:630` first for overlap.
4. **Per-request latency counter in `Acquisition` (host).** Request-to-prompt minimum, mean, maximum and a late count, exposed in `stats()` and tested in the bench. Writing and testing it needs no board; measuring it needs one flash and the bike. It is the smallest change that makes the "radio latency" clause answerable.
5. **Read the 2026-12-05 SD logs** (owner's machine). They would give heap, stack, `write_fail`, `conn_fail` and request timing for the PR #128 build with the real Vgate. Not board-free in the sense of access, but needs neither the board nor the bike.
6. **Pull the NimBLE event adaptor out of the C glue into portable code** so the transport contract has a host test. Larger; do only if the owner wants the transport clause closed by tests rather than by hardware.

## What still needs the motorcycle

- A meter at the battery and at the adapter under the same running state, to settle ADR-016 and the harness drop (#15 box 5, #6).
- Per-request reply time logged by the board (needs item 4 above and a flash).
- A real adapter returning after a loss (key cycle with the board powered), with timing; and the real-Vgate check of the #126 fix.
- Parked current, sunlight readability, thermal and mechanical checks (#6).
- More runs for a repeatable baseline (#6 box 4); a highway run is already planned in #133.
- A night-theme switch observed on the board with the real clock.
- A code-bearing trouble-code reply cannot be closed without a real stored code; do not induce one. The standard-based synthetic vectors are the evidence for that case.
