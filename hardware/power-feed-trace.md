# Accessory-socket feed trace (#5, draft)

Draft dated 2026-12-05 (Pacific). Desk work: it reads the UK Euro 4 wiring sheets in [interceptor-650-uk-euro4-wiring.pdf](interceptor-650-uk-euro4-wiring.pdf) (PR #129) against the readings already in the repository. Nothing here was measured on a bike or a bench. It does not change the [harness design](power-harness.md), tick any box in #5, or select any part. The owner treats the sheets as authoritative for this motorcycle, so they are used as given.

Status words used in every table:

| Word | Meaning |
|---|---|
| **Diagram** | Drawn on a sheet. The sheet is named (S1–S6, in file order) |
| **Record** | A measurement or report already in the repository, with its document |
| **Hypothesis** | A reading that fits the diagram and the records but is not shown by either |
| **Unknown** | Not on the sheets and not in the records |

## 1. The sheets and what they cannot give

| Sheet | Title on the sheet |
|---|---|
| S1 | Main circuit diagram |
| S2 | Wiring harness, starting system |
| S3 | Wiring harness, starting, charging and ignition (EFI) system |
| S4 | Wiring harness, signalling system |
| S5 | Wiring harness, lighting system |
| S6 | Wiring harness, ABS modulator |

The file has no text layer. The wires were followed by drawing the vector sheets at high magnification, so a reviewer can check each reference by opening the PDF at the place named. Where a wire was not followed to its end, the table says so.

The sheets do not give: connector part numbers or faces, relay ratings, the accessory branch's wire gauge, the rating of fuse 7, or any mention of the Tripper. They call the connector **ACCESSORY**. Treating it as the yellow Tripper socket is an identification by name, supported by the records: two contacts, red and black wires, and a feed that is live only with the engine running (section 3).

## 2. Trace

```mermaid
flowchart LR
    BAT["Battery +<br/>S1, S2"] --> SOL["Starter solenoid<br/>battery post<br/>S1, S2"]
    SOL --> BCON["BATTERY +VE inline connector<br/>R 2.50, S2"]
    BCON --> SP01["Splice SP-01 / SP-02<br/>S1"]
    SP01 --> F7["Fuse 7, terminals 13 to 14<br/>no rating printed"]
    F7 -->|"BR"| R9["ACC RELAY terminal 9"]
    R9 -. "contact, closed by the coil" .-> R10["ACC RELAY terminal 10"]
    R10 -->|"R"| ACC1["ACCESSORY pin 1<br/>S1"]
    ACC2["ACCESSORY pin 2<br/>grey wire, S1"] --> SP24D["Splice SP-24D<br/>S1"]
    SP04["Splice SP-04<br/>main relay output rail"] -->|"BR"| R8["ACC RELAY terminal 8<br/>coil +"]
    R6["ACC RELAY terminal 6<br/>coil -"] -->|"L"| ECM["ECM connector 2, pin 245<br/>S3"]
```

### 2.1 Positive feed

| Step | Element | Where on the sheets | What the sheet shows | Status |
|---|---|---|---|---|
| 1 | Battery positive terminal, 12 V 12 Ah | S1 bottom left; S2, S3, S5 | Red wire from the positive post | Diagram |
| 2 | Starter solenoid, battery-side post | S1 left; S2 right of the battery | The battery red wire lands on the solenoid post, and a second red wire leaves it | Diagram |
| 3 | Inline connector "BATTERY +VE", cavity 1, wire R 2.50 | S2 (labelled); S1 (unlabelled small connector on the same red wire) | Joint between the solenoid post and the fuse box. S2 draws it ending at fuse box terminal 3 (fuse 2) | Diagram |
| 4 | Splice SP-01 (also SP-02) | S1 under the fuse box | SP-01 joins the input terminals of fuses 1, 7, 8 and 9 (terminals 1, 13, 15, 17). SP-02 joins terminal 3 and the regulator-rectifier unit. Both sit on the battery red wiring, upstream of fuse 2 | Diagram |
| 5 | **Fuse 7**, fuse box terminals 13 (in) and 14 (out) | S1 and S3 fuse box symbol | The only fuse on this path. **No rating is printed anywhere**: the legend on S1 reads "FUSE 7 –", and S2, S3, S4, S5 and S6 show "F7 –" | Diagram; rating **Unknown** |
| 6 | Wire BR from terminal 14 to ACC RELAY terminal 9 | S1 (left side, runs up from the fuse box to the relay); S3 (same wire at the relay) | One wire with no splice dot and no other load. Gauge not printed | Diagram; gauge **Unknown** |
| 7 | ACC RELAY, contact between terminals 9 and 10 | S1 top left; S3 right-hand relay column | A four-terminal relay symbol: coil 8–6, contact 9–10. Part number and ratings not printed | Diagram; ratings **Unknown** |
| 8 | Wire R from terminal 10 to ACCESSORY pin 1 | S1 top left | Red wire, no splice | Diagram |
| 9 | ACCESSORY connector, 2 pins | S1 top left | Pin 1 red, pin 2 grey | Diagram |

Nothing else switches the contact side. The ignition switch, kill switch, side stand and fuse 4, 5 and 6 circuits are not on this wire. **Fuse 7 and relay terminal 9 are fed straight from the battery side, so they are live with the ignition off.** Only the relay contact keeps the socket dead.

### 2.2 Return

| Step | Element | Where | What the sheet shows | Status |
|---|---|---|---|---|
| 1 | ACCESSORY pin 2, grey wire | S1 top left | Runs a short way to splice **SP-24D** and stops there | Diagram |
| 2 | Splice SP-24D | S1 | The SP-24 family (A, B, C also appear on S1) is a grey ground splice set. The sheet does not draw SP-24D joining SP-24A–C | Diagram for the splice; the join to the others is by label only. **Not followed** |
| 3 | "BATTERY −VE" inline connector, cavity 1, wire B 2.50 | S2 (labelled), S1 (unlabelled) | Battery negative post to the connector, then to the ground symbol | Diagram |
| 4 | Chassis ground eyelet | S3, S4, S6 | One eyelet drawn with a B wire | Diagram. Its tie to SP-24D is not drawn |

Black wires are drawn grey on these sheets (the B 2.50 battery lead is grey). That matches the owner's naming of a black-wire contact and a red-wire contact ([diagnostics.md](../docs/diagnostics.md#yellow-socket-at-idle--2026-12-05-pacific)). The diagram therefore agrees with the idle reading: red positive on pin 1, return on pin 2.

### 2.3 What closes the relay

| Terminal | Wire | Goes to | Status |
|---|---|---|---|
| 8, coil + | BR | Splice **SP-04** (S1). SP-04 also takes MAIN RELAY terminal 9 and FUEL PUMP RELAY terminals 3 and 4. S3 shows the same junctions on one brown rail | Diagram |
| 6, coil − | L (blue) | **ECM connector 2, pin 245** (read on S3 at high magnification; the pin is second from the right end of the connector) | Diagram |

The MAIN RELAY (S2) takes R 1.00 on terminal 10 from fuse 3 (the EFI fuse, 15 A on the legends) and puts BR 1.00 on terminal 9. Its coil is driven from ECM connector 1 (wire V, pin not read). So the diagram's order is:

1. The ECU closes the main relay with the ignition on, which puts the SP-04 rail, and so the ACC relay's coil +, at battery level. (The link from the main fuse output to fuse 3's input is a brown wire; it was not followed end to end.)
2. The ECU's output at ECM connector 2 pin 245 sinks the coil current. That closes the contact and puts the socket at battery voltage.

The sheets do not say **when** the ECU does step 2.

## 3. Why the socket is live only with the engine running

**What the diagram shows.** The socket is not a plain ignition-switched feed and not a direct battery feed. It sits behind an ECU-driven relay. No charging, oil-pressure, side-stand, clutch or kill-switch contact appears in the contact path or in the coil's ground path.

**Does it predict 0 V with the ignition on and the engine stopped?** It does not settle it. With the ignition on, the coil's supply side is present, so the result depends on whether the ECU pulls pin 245 low. The sheets give no condition for that. A 0 V reading is allowed by the diagram, and so is 12 V.

**Does the measured behaviour match?** It is consistent. The unplugged, unloaded socket read 0 V with the ignition on and the engine stopped (kill switch RUN and STOP, 2026-11-28 and 2026-12-05) and 13.25 V across the contacts at idle, red probe on the red-wire contact ([diagnostics.md](../docs/diagnostics.md#yellow-socket-at-idle--2026-12-05-pacific)). That is what an ECU that closes the relay only once the engine is running would produce. **Hypothesis:** the ECU closes the relay on an engine-running condition (for example engine speed). The diagram names the ECU as the only thing that can do it; it does not name the condition.

**The reversed-harness hypothesis.**

- The 0 V engine-stopped readings were taken at the bike's own unplugged socket. Nothing was mated, so a crossed Tripper harness cannot have caused them.
- The idle reading has the polarity the diagram draws (pin 1 red positive).
- So the symptom that opened #14, a Tripper that did not power with the engine stopped, is explained by the diagram and the records without any reversal. The hypothesis is not needed for it.
- It is not disproved either. Whether the Tripper's own harness is crossed relative to the socket was never tested. Measurements A1 and A2 in [power-harness.md](power-harness.md#5-ambiguities-and-the-measurement-that-resolves-each) still apply when the plug is fitted.

**What would settle the mechanism** (one session, relay accessible; its location on the bike is not recorded):

1. Back-probe ACC RELAY terminals 6, 8 and 9 to battery negative at three states: ignition off; ignition on, engine stopped; engine idling. The diagram predicts terminal 9 at battery voltage in all three, terminal 8 at battery voltage with the ignition on, and terminal 6 near battery voltage while the relay is open and near 0 V once it closes. If terminal 6 falls only at idle, the ECU is gating the relay.
2. Read the socket at the same moments, so the relay state and the socket voltage are on the same record.

## 4. What else shares the feed, and the fuse rating

**On the diagram.** Fuse 7's output wire goes to ACC RELAY terminal 9 and nowhere else, and the relay's output goes only to the ACCESSORY connector. No other load shares this fuse or this relay contact. The relay's coil is a small load on the SP-04 rail, which is fed through fuse 3 (EFI, 15 A) and the main relay.

**Not on the diagram.** The auxiliary lights and phone charger the owner reports on the feed (#5, power-harness.md section 7) are not drawn. Whether they are tapped from the socket pair, and what they draw, is unknown.

**The recorded fuse discrepancy, not resolved here.**

| Source | What it says |
|---|---|
| Fuse-box legend photograph ([fuse-box-legend.jpg](../docs/evidence/2026-11-28/fuse-box-legend.jpg)) | F5 "ACCESSORY 10A"; a 10 A mini-blade fuse is installed |
| 2026-12-05 readings | About 11.65 V at each F5 test point with the ignition on and the fuse installed; continuity passed on 2026-11-28 |
| Owner report | A shared 15 A fused feed |
| Sheets, S1 legend | F1 30 A RR unit, F2 30 A main, F3 15 A EFI, F4 10 A indicator, F5 10 A horn, F6 15 A lighting, F7 blank, F8 10 A ABS, F9 25 A ABS |
| Sheets, trace above | The accessory contact is fed through **fuse 7, no rating printed** |

The sheets' fuse numbers and labels do not line up with the photographed legend (F5 is horn on S1 and unlabelled on S2, S4 and S5; the accessory path is on fuse 7). Nothing in the repository ties a position in the photograph to a position on the sheets, so which physical fuse feeds the socket is unknown. The only 15 A fuses in the sheets' legends are F3 (EFI) and F6 (lighting). Neither is in the accessory contact path, and F3 carries only the relay's coil current. That is an observation, not an explanation of the owner's 15 A figure.

The fuse pull test in section 6.2 (item 2) is the measurement that ties the photographed F5 to the sheets' fuse 7.

## 5. Consequences for the display

| Event | What the diagram shows | Consequence | Status |
|---|---|---|---|
| Engine start, cranking | The contact is fed from the battery side through one fuse. Nothing on the sheets holds the relay closed or open for cranking. The relay is already open before cranking, by the records | The display is unpowered until the ECU closes the relay, so it cold-boots at every start and never sees a stationary-engine feed. Once closed, the feed follows battery voltage, so a cranking dip reaches the regulator if the ECU closes the relay during cranking. The sheets do not say whether it does. No cranking voltage is recorded | Diagram for the topology; timing and dip depth **Unknown** |
| Voltage step at start | Relay closes from 0 V to charging voltage | 0 V to about 13 V (13.25 V at idle, record). The converter's listed input range is 6.3–22 V, so 13.25 V is inside it; alternator voltage above idle is not recorded | Record; range from the owner-supplied listing |
| Stall | No hold-up element is drawn after the relay | Expect the feed to drop when the ECU opens the relay. The delay is unknown. The firmware already assumes abrupt power loss (ADR-008), and #116 requires harmless power loss during an update | **Unknown** timing |
| Kill switch | The kill switch (S2, RH switch module, terminals 8 and 9) joins R-W 0.75 to BR 0.75, and the sheet ties that BR line into the brown rail that also carries the main relay's output (via SP-29). It is not drawn in the ACC contact path. Whether the SP-29 rail and the SP-04 rail are one net was not established | The diagram does not show the kill switch cutting the socket directly. Any effect comes through the engine stopping, or through the coil supply if those rails are one net. Sheets cannot settle it | **Unknown** |
| Anything live on the connector with the ignition on | The ACCESSORY connector has two contacts, one positive and one return. No second feed | Nothing on this connector is live with the engine stopped | Diagram, with the 0 V records |
| Anything live nearby with the ignition on | Fuses 4, 5 and 6 are fed from the ignition-switched R-W line (S1), and the EFI loads are live through the main relay. None is drawn to a connector beside the ACCESSORY one | Engine-off maintenance cannot use the socket. The bench lead (section 8) covers it. This sheet reading is not a proposal to tap any of these circuits | Diagram |
| Contact side with the ignition off | Fuse 7 and relay terminal 9 stay at battery voltage | A tap on that side would drain the battery and bypass the ECU's gating. Not proposed | Diagram |

## 6. Draft for the unticked boxes in #5

### 6.1 Feed-to-board table

| # | Stage | Element | Basis | Status |
|---|---|---|---|---|
| 1 | Battery | 12 V 12 Ah battery, positive post | S1, S2 | Diagram |
| 2 | Cable to fuse box | Starter solenoid post, "BATTERY +VE" inline connector, R 2.50 | S1, S2 | Diagram. Connector type unknown |
| 3 | Fuse | Fuse 7, terminals 13–14. Rating unknown. Physical position and match to the photographed F5 unknown | S1, S3 | Diagram; rating **Unknown** |
| 4 | Switching element | ACC RELAY contact 9–10, closed by the ECU through ECM connector 2 pin 245 | S1, S3 | Diagram. Closing condition **Unknown**. Relay ratings **Unknown** |
| 5 | Socket pin, positive | ACCESSORY pin 1, red wire. 13.25 V to the black-wire contact at idle, 0 V engine stopped | S1; record (diagnostics.md) | Diagram and Record |
| 6 | Socket pin, return | ACCESSORY pin 2, grey (black) wire, to SP-24D | S1; record: black-wire contact read 12.6 V to battery positive with the ignition off | Diagram and Record. Join to battery negative by label only |
| 7 | Cavity orientation | Left/right cavity of pins 1 and 2 on the yellow housing | — | **Unknown** (not recorded; A1–A3) |
| 8 | Mating plug | The owner's two-way plug; connectors on order | power-harness.md | Record. Family, terminals and mating half **Unknown** |
| 9 | Proposed protection | A series fuse in the display lead near the plug, a reverse-polarity element and a transient clamp. **No rating or part is selected.** The recorded gap: the P6KE27A breaks down at 25.7 V, above the converter's 6.3–22 V range | power-harness.md section 7 | Proposed, open. Needs the display current (not recorded) and the lead rating |
| 10 | Regulator | DORHEA C120503, 6.3–22 V in, 5 V and 3 A maximum out, 15 W | power-harness.md evidence register | Record (owner listing). Vehicle transient and fault ratings **Unknown** |
| 11 | Cable to the pod | 2-core 20 AWG W2 | power-harness.md section 6 | Proposed in the harness design |
| 12 | Board header, positive | J1 pin 4 (VBUS, net USB_5V) | power-harness.md rows 8, 9 | Schematic; bench-run on 2026-12-03 without readings |
| 13 | Board header, return | J1 pin 6 (GND) | same | Schematic; same |

### 6.2 Measurements still needed before installation

1. Relay and socket voltages at the three states in section 3 (relay terminals 6, 8, 9, and the socket), including the relay's physical location.
2. Fuse pull test: with the ignition off, remove the F5 fuse and read relay terminal 9 (or the socket side of fuse 7's wire) to battery negative. Battery voltage that drops to 0 V with the fuse out ties the physical F5 to the diagram's fuse 7. Read the fuse itself for its stamped rating. If F5 does not change terminal 9, repeat for the other positions one at a time with the ignition off.
3. Socket under a representative load at idle: voltage across the contacts and from the return to battery negative. The 2026-12-05 table has a 0.30 V reading from the black-wire contact to battery negative with the ignition on and the engine stopped, which was not followed up. The existing 0.25 A bulb is a start; the loaded ready check in power-harness.md section 9 still applies.
4. Time record of the socket voltage through ignition on, cranking, start, idle, stall and a kill-switch stop, with the sampling interval noted. This gives the cranking dip, the delay from start to feed, and the fall time at stall.
5. Charging voltage at the socket above idle.
6. Display current at the regulator input, on a current-limited bench supply, at 12 V and at the highest voltage the bike reaches. None is recorded.
7. The regulator's low-voltage cut-in and cut-out, and its behaviour at the top of its range.
8. Cavity orientation, polarity through the owner's plug (A1, A2) and the plug's mating half and terminals (A3, A4).
9. What, if anything, is already tapped onto the socket pair (the reported lights and charger) and its current.
10. Wire gauge and connector rating of the accessory branch, which the sheets do not give.

### 6.3 Parts, by category

Part numbers appear only where the repository already records them. Quantities and links are in the [hardware BOM](README.md#display-power-harness-shopping-list).

| Category | Recorded in the repository | Not chosen |
|---|---|---|
| Mating housing | The owner's plug (family unknown); conditional line in the BOM, "no SKU until A4 is measured" | Housing, bike-side or lead-side |
| Terminals and seals | None | Family and sizes (A4) |
| Fuse holder | BK/HHL holder, named only for the optional charger branch | Holder and fuse for the display lead |
| Regulator | DORHEA C120503 (owned) | — |
| Wire | Alpha Wire 25052 BK199 (W2), Adafruit 1877 and 1881 (26 AWG), TE Raychem ATUM-6/2-0 heat shrink, J-B Weld 50112 epoxy | Gauge of the maintenance lead |
| Board plug | Samtec FTSH-107-01-L-D-RA, candidate | — |
| Protection | None | Reverse-polarity element, transient clamp, input capacitor |

## 7. Questions the sheets could not answer

- The ECU's condition for closing the ACC relay, and the delay after it.
- The rating of fuse 7, and which physical fuse it is.
- Whether the SP-04 and SP-29 rails are one net, which decides whether the kill switch reaches the coil supply.
- Whether the ECU releases the relay during cranking.
- The ACC relay's ratings and location, and the accessory wire gauge.
- Where SP-24D joins the ground network.

## 8. Bench maintenance lead (#116)

The owner plans to power the sealed unit on a bench through its own connector from a 12 V supply. Not built or tested.

| Need | Figure or fact from the repository | Status |
|---|---|---|
| Supply voltage | Regulator input 6.3–22 V (owner listing); the bike gives 13.25 V at idle (record) | Record. Use about 12 V |
| Supply ceiling | The owned Wefomey supply goes to 24 V, above the regulator's 22 V maximum. Set the voltage before connecting the lead. The supply is not established to be current-limited | Record. A caution drawn from two records |
| Polarity | The board header has no polarity protection (harness section 7). Whether the C120503 input is protected is not recorded. Assign red and black by measurement, as in A1 and A2, not by wire colour | Record; regulator protection **Unknown** |
| Fuse | A series fuse is needed at the supply end. Rating depends on the display current (not recorded) and the lead | **Unknown** |
| Current | Regulator output limit 3 A and 15 W (listing); display current not recorded | **Unknown** |
| Connector | The half that mates with the display harness's plug, which is the same kind as the bike's socket, not the owner's plug. Family and terminals unknown until A3 and A4 | **Unknown** |
| USB rule | Unplug the lead before connecting USB-C, and unplug USB-C before reconnecting it (harness section 7) | Record |
| Entry in maintenance mode | With no adapter linked, #116 describes a separate no-adapter entry path | Record (#116) |

Lead wire gauge, length and any strain relief are not specified.
