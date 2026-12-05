# Original Tripper diagnostics

## Hardware

Royal Enfield / Visteon Tripper, label 1100494/G, 12.10/25341, manufactured 2023-11-16. Purchased used; previously never observed booting until the 2026-11-28 bench test below. Original LCD, PCB, bezel, lens and housing removed without intentional destruction. PCB has six connector pins provisionally labelled A–F: far row A B C, near row D E F, in the original inspection orientation (connector at top, silver capacitor lower left). These are local labels, not manufacturer pin numbers.

## Unpowered measurements (2026-11-26)

Meter: AstroAI AM33D, manual range. Shorted-probe reading reported as 0.03; treat near-zero readings as continuity, not precision resistance. A displayed 1 indicates over-range/OL, not 1 ohm. Probe contact was corrected before final measurements.

| Test | Observed result | Interpretation |
|---|---|---|
| A–D, B–E, C–F, bare PCB | OL | No continuity at tested range |
| Zero-ohm jumper | Near zero | Continuous |
| Component marked 3BZ/12/M | 584 mV forward, OL reverse | Basic diode behavior, exact identity unverified |
| Across 220 uF 20 V capacitor terminals | ~1700–1920 ohms, fluctuating | No obvious hard short; ESR/capacitance untested |
| MICRO GND to capacitor negative | Near zero | Common ground |
| MICRO GND to E | Near zero | Ground pin |
| MICRO GND to A/B/C/D/F | OL | No direct continuity |
| MICRO 3.3 V to GND | ~1400 ohms | No obvious hard short |
| Cap positive to A/B/C | OL | No direct connection established |
| Cap positive to D/E/F | Brief ~55/77/71 then OL | Transient readings; not proof of function |
| Yellow two-pin harness ground to MICRO GND | Near zero | Ground continuity |
| Yellow other terminal to D and F | Near zero to each | Both tied by harness |
| D to F, with harness attached | Near zero | Harness bridges two pins |

Harness: motorcycle-side yellow two-pin plug, Tripper-side three populated wires red/black/red. E is ground; D/F are tied to the other terminal. Positive polarity is inferred from wiring and must be verified before energizing. Harness continuity does not prove power delivery under load. Passive checks have not identified a definitive failure.

## Powered bench observations (2026-11-28, Pacific time)

Owner-performed stationary test, reported in the project conversation; clock and active navigation independently visible in owner-supplied photographs. Original harness and variable-voltage adapter used; meter AstroAI AM33D.

| Test | Observed result | Interpretation |
|---|---|---|
| Adapter set to 12 V, separate bulb load | 0.25 A on 10 A DC range | Adapter supplied approximately 250 mA to bulb, not Tripper |
| Same bulb load, voltage measurement | 11.9 V | Approx. 3 W load supported; no maximum-current or regulation qualification |
| Original Tripper on nominal 12 V via original harness, no motorcycle/ECU | Boot and clock display | Standalone power-on demonstrated |
| iPhone with Royal Enfield app | Turn-by-turn guidance displayed | Phone-to-Tripper navigation works on bench |
| Start navigation in standalone Google Maps app | Instructions did not appear automatically on Tripper | RE app required in tested setup; no direct Google Maps interface demonstrated |

Additional owner-reported observation: the already-running Tripper needs somewhere above 8.25 V to stay powered on. Treat this as an approximate low-voltage sustain boundary, not an exact shutdown or cold-start threshold; measurement point (adapter display versus Tripper terminals), sweep direction, duration, repeatability and restart hysteresis were not documented. No rated minimum input voltage or cranking immunity established.

Setup deviations: no inline fuse or independently verified current limiting; insufficient secure wiring to insert ammeter safely. Owner stopped the current-measurement attempt. No Tripper input current (startup or steady state), loaded input voltage, internal rail voltage, idle drain, or locked-phone reliability measured. The 0.25 A reading is solely from the bulb. This is functional evidence, **not** a completed protected V01 electrical qualification. Do not repeat unprotected bench wiring.

Conclusion: original module is capable of booting and rendering navigation independently of motorcycle/ECU. Suspect vehicle-side power, ground, fuse, connectors or intermittent wiring/module behavior; no specific defective conductor identified. Inspect vehicle connector and compare unloaded and loaded voltage with verified pin orientation. Preserve original module and avoid destructive modifications. See the [powered navigation](evidence/2026-11-28/tripper-navigation-bench.jpg) and [yellow bench harness](evidence/2026-11-28/tripper-harness-bench.jpg) photographs.

## Remaining protected bench and vehicle checks

- [ ] Obtain suitable adjustable current limiting; the ordered variable-voltage supply's 3 A rating is not selectable current protection.
- [ ] Verify supply voltage and polarity independently with the meter. Verify connector orientation.
- [ ] Place original electronics on an insulating surface; secure insulated leads with supply off.
- [ ] Connect through the original harness, not crowded PCB pins. Use verified 12 V and conservative current limiting appropriate to the device. Stop if unexpected current, heating or odor.
- [x] Observe standalone boot, clock and navigation (functional test only; see deviations above).
- [ ] If needed, record input voltage/current, capacitor rail and labelled MICRO 3.3 V rail with suitable protected setup; defer until connections are secure.
- [ ] Never inject power at the 3.3 V pad or connect a jump starter directly.
- [ ] If boot succeeds, inspect motorcycle-side fuse, connector engagement, polarity and voltage under load.
- [ ] If no boot, determine whether 3.3 V is present before further regulator or logic/display investigation.

A successful bench boot narrows the fault to the vehicle-side supply/connection or an intermittent condition; it does not prove a specific defective harness. A functional powered test has been performed; protected electrical characterization and vehicle-side diagnosis remain open.

## Motorcycle-side unloaded voltage tests — 2026-11-28 (Pacific)

Owner measurements, AstroAI AM33D on DC voltage range except isolated fuse continuity. Original Tripper not connected to motorcycle; battery left connected.

| Test | Raw result |
|---|---|
| F5 accessory 10 A fuse continuity | Passed (numeric resistance not recorded) |
| Voltage at F5, ignition ON / kill RUN | 11.8 V (individual fuse test points not separately documented) |
| Across yellow socket, ignition ON / kill STOP | 0 V |
| Across yellow socket, ignition ON / kill RUN | 0 V |
| Each yellow terminal to battery negative | 0 V on both |
| Battery positive to one yellow terminal | 12.5 V; other terminal did not show 12.5 V |

Interpretation: missing positive feed strongly suspected; one pin has a ground reference through an unqualified path. No load, continuity of downstream wiring, fuse input/output pair, battery baseline at time of F5 measurement, or exact circuit routing verified. F5 is a candidate, not a proven feed; no conclusion about kill-switch gating of yellow socket. Check probe contact and exact wiring diagram. Owner defers battery disconnection and wiring tracing to mechanic; do not reconnect disassembled Tripper. Track repair and representative protected load test in #14. This supersedes the earlier broad vehicle-side suspicion, not the unfinished protected V01 test. The adhesive joints/weather seal were compromised on disassembly; preserve OEM hardware, restore seal separately if returned to service.

## ECU and diagnostic connector inspection — 2026-11-28

Previous ECU label: RE2A050P1EU4003 / RAC00312/a; cross-reference Bosch ME17.9.71, HW 0261S18895, SW 10SW052973 (not live readback). Owner photos today show two Bosch lever-lock harness housings 1928405160 and 1928405161 (56 positions each, not proof all pins populated). ECU not unplugged or opened. Under-seat separate capped diagnostic branch: six-position 2-by-3 face, apparently five metal terminals; wire-entry photo shows five wires and one blanking plug; tethered protective cap with seal. Very high confidence DOL identification from configuration and location; exact connector manufacturer, pinout, voltage, CAN/K-line transport and live PID support not verified. The original photographs are retained privately. No energized diagnostic probing was performed. See #2 and #15. Ordered cable and BLE dongle require delivery inspection and electrical verification before connection.

## Functional diagnosis closure — 2026-11-28

Owner approved closing #1 as completed after demonstrated standalone boot, clock, phone pairing and RE-app turn-by-turn guidance. Protected input-current/rail characterization is intentionally deferred, not passed, unless needed for later OEM reuse. V01 remains partial functional evidence; environmental sealing and road readiness not qualified. Vehicle positive-feed diagnosis and repair remain #14, enclosure/power #5. Two photographs of active navigation were inspected. The evidence directory contains the cropped copies. [Closure statement](https://github.com/SumedhSankhe/interceptor650-mfd/issues/1#issuecomment-7250020449).

## Wiring-document correlation and telemetry candidates

Sources reviewed: Royal Enfield Euro IV UK owner's manual (RAM00010/A, April 2019), printed pp. 113–115 wiring and p. 107 MAP/EOT/TPS troubleshooting; Interceptor/Continental GT 650 overall schematics, edition 22-11-2024, p. 1 Euro V and p. 2 Euro 5+. Later schematic is corroborating evidence, not proof of exact 2023 US harness routing. Both diagnostic/telematics branches are depicted; owner reports five wire colours (two red, dark/black, blue, orange), consistent with inspected connector. Page renders were insufficient to certify exact cavity numbering. Do not connect adapters until exact socket and cable mapping are verified. CAN is the documented 650 Twin family architecture and leading candidate; live target protocol/bitrate not yet tested.

Sensor architecture includes engine and intake temperature, throttle, gear, lambda and wheel-speed signals. Euro IV manual corroborates EOT, MAP and TPS. Sensor presence does not establish diagnostic exposure. Candidate standard requests: 015C oil temperature, 010F IAT, 0142 ECU voltage, 010C RPM; 010B MAP, 0111 throttle, 010D speed, 0104 load, 010E ignition advance, 0106/0107 fuel trims, 012F fuel level, 011F runtime. Validate supported-PID bitmaps, actual values and semantics. No invented oil temperature, no ECU writes. See #2 and #15.

See the [2026-11-28 diagnostic photographs](evidence/2026-11-28/README.md) for the [Bosch 1928405161 marking](evidence/2026-11-28/ecu-connector-1928405161.jpg), [dual ECU housings](evidence/2026-11-28/ecu-dual-connectors.jpg), [diagnostic mating face](evidence/2026-11-28/diagnostic-connector-face.jpg), [wire-entry side](evidence/2026-11-28/diagnostic-connector-wire-entry.jpg), and [fuse-box legend](evidence/2026-11-28/fuse-box-legend.jpg).

## Yellow socket at idle — 2026-12-05 (Pacific)

Owner-reported DC multimeter readings on the motorcycle. The yellow two-pin socket was unplugged throughout.

| Bike state | Probe placement | Reading |
|---|---|---|
| Ignition ON, RUN, engine stopped | Across battery posts | 11.95 V |
| Same | Each F5 test point to battery negative, fuse installed | Approximately 11.65 V at each |
| Same | Black-wire contact, then other contact, each to battery negative | 0.30 V, then 0 V |
| After a brief engine run | Battery positive to black-wire contact | 12.4 V; ignition position not explicitly confirmed for this reading |
| Ignition OFF | Battery positive to black-wire contact, then to red-wire contact | 12.6 V, then 0 V |
| Ignition ON, engine stopped | Across socket, red probe on red-wire contact, black on black-wire contact | 0 V in RUN; 0 V in STOP |
| Engine idling | Across socket, same probe arrangement | 13.25 V |

The owner initially described the second contact as yellow and later identified it as red. The connector housing is yellow. Left/right cavity positions were not recorded. These tests establish that voltage was present at idle. The 0 V engine-stopped readings alone do not establish a broken feed. Both F5 points had voltage; the route from F5 to the socket remains unconfirmed.

The owner reports the board and harness powered up on the bench. A crossover at the mating plug is a hypothesis. With the harness unplugged from both the bike and converter, trace the contacts that mate with the bike's positive and return to the leads intended for converter IN+ and IN−, respectively. Record orientation looking into each mating face, latch up. Then verify signed voltage at the converter input and supply/return under a protected representative load. No repair or loaded on-bike result was reported.
