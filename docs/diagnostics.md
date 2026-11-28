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

Conclusion: original module is capable of booting and rendering navigation independently of motorcycle/ECU. Suspect vehicle-side power, ground, fuse, connectors or intermittent wiring/module behavior; no specific defective conductor identified. Inspect vehicle connector and compare unloaded and loaded voltage with verified pin orientation. Preserve original module and avoid destructive modifications. Photos retained privately; no route or personal details published.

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
