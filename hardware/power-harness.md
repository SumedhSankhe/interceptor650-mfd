# Display power harness (#5)

Proposal dated 2026-12-01 (Pacific time). A first owner bench check on 2026-12-03 (section 10) powered the board through J1 with a temporary connection; no harness has been built and nothing has been fitted to the motorcycle. Purchase lines and totals are in the [hardware BOM](README.md#display-power-harness-shopping-list). Firmware and the OBD/telemetry harness (#2) are out of scope.

## 1. Recommended build

The owner confirms that the original Tripper plugged directly into the bike’s yellow socket through its own lead. The replacement harness uses that same connection point and adds the DORHEA converter to supply 5 V to the Waveshare display.

**Yellow socket → owner's mating plug → vehicle input protection (pending review) → owned DORHEA C120503 → rear-entry 5 V cable → J1 pin 4 (VBUS) and pin 6 (GND).**

- The side USB-C port is not used in the installation. It stays the bench and flashing port, and is **never connected while the harness is powered**. Section 7 explains why.
- Remaining harness materials are estimated at $30 before tax, shipping and conditional items ([BOM](README.md#display-power-harness-shopping-list)).
- The build cannot be energized on the bike until the #14 feed repair passes the ready check in section 9.

Figures:

| Figure | Content |
|---|---|
| [wiring.svg](power-harness/wiring.svg) | End-to-end wiring diagram with every joint, splice and termination |
| [connector-views.svg](power-harness/connector-views.svg) | Face views of the bike socket, owner's plug, board J1, harness plug P1 and regulator |
| [routing.svg](power-harness/routing.svg) | Assembly and routing sketch, with measurements M1–M7 |
| [j1-header-annotated.jpg](power-harness/j1-header-annotated.jpg) | J1 in the owner's board photograph, power pins marked |
| [yellow-housing-annotated.jpg](power-harness/yellow-housing-annotated.jpg) | The only repository photograph of the yellow two-way housing, with callouts |

## 2. Evidence register

Each identification and its source. "Visible label" means printed text seen in a photograph. "Documented function" means a vendor schematic or datasheet. "Measured" means a recorded reading on this hardware.

| Item | Identification | Source | Status |
|---|---|---|---|
| J1 silkscreen, outer row | IO0, IO7, IO17, IO16, GND, VBUS, BAT, left to right with USB-C to the right | [board-component-side-lit.jpg](../docs/evidence/waveshare-board/board-component-side-lit.jpg) (labels below the header); IO0 from [board-component-side.jpg](../docs/evidence/waveshare-board/board-component-side.jpg) | Visible label |
| J1 silkscreen, inner row | IO1, IO2, IO3, IO5, IO6, DN, DP | [board-component-side-closeup.jpg](../docs/evidence/waveshare-board/board-component-side-closeup.jpg) | Visible label |
| J1 pin numbers and nets | Pin 1 U_P, 2 VBAT, 3 U_N, **4 USB_5V**, 5 IO6, **6 GND**, 7 IO5, 8 IO16, 9 IO3, 10 IO17, 11 IO2, 12 IO7, 13 IO1, 14 IO0 | [Waveshare schematic](https://files.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.43/ESP32-S3-Touch-AMOLED-1.43-Schematic.pdf), "OUTPUT" block, J1. Downloaded 2026-12-01, SHA-256 `3c0f6c55e586b91048b6ab54298928f0dae73c3dd95404edac861e3309f6ffe4`, one page, no version string | Documented function. It agrees with the silkscreen at all 14 positions, which places pin 1 at the DP/BAT end beside RTC connector J2. Not measured yet (checklist step 1) |
| USB_5V net | USB-C J4 VBUS (A4/B9, A9/B4) connects straight to USB_5V. USB_5V feeds D2 MBR230LSFT1G (Schottky) to VCC, then U3 MP1605GTF-Z buck (VIN 2.3–5.5 V, 3.314 V out, 2 A max). USB_5V also feeds U6 ETA6098 charger VIN, with ISET 82 kΩ = 2 A. Q1 AO3401 switches VBAT to VCC only when USB_5V is absent | Same schematic: "Type-C Interface", "POWER" and "BAT" blocks | Documented function |
| Header as a power input | J1 pin 4 sits on the same net as USB-C VBUS, upstream of D2, the buck and the charger. 5 V applied there is electrically the same as USB power | Inferred from the schematic. The Waveshare guide and product page neither document nor prohibit header power input. Owner bench check 2026-12-03 (section 10): 5 V at J1 pin 4/6, USB-C unused, board booted and rendered | Schematic plus an owner-reported functional check. No voltage or current reading |
| Leads supplied with the board | 2 × "SH1.0 4PIN cable ~100mm" | [Waveshare product page](https://www.waveshare.com/esp32-s3-touch-amoled-1.43.htm), package contents (read 2026-12-01). Not photographed in the repository | Vendor listing |
| SH1.0 connectors they mate | J10 UART: UART_RXD, UART_TXD, GND, 3V3. J8 I²C: 3V3, GND, SDA, SCL | Schematic "OUTPUT" block; silkscreen in [board-component-side-closeup.jpg](../docs/evidence/waveshare-board/board-component-side-closeup.jpg) | Documented and visible |
| Yellow two-way housing | Inline two-way housing with an external cantilever latch, a wide latch-side body and a narrow stepped wire-entry body. Red and black wires run to the black Tripper cable | [tripper-harness-bench.jpg](../docs/evidence/2026-11-28/tripper-harness-bench.jpg), side view only, annotated in [yellow-housing-annotated.jpg](power-harness/yellow-housing-annotated.jpg) | Visible. Maker, series, terminal size, gender and cavity numbering are not identifiable: the mating face is not photographed and no part marking is legible |
| Bike socket polarity | Battery + to one socket cavity read 12.5 V, so that cavity has a ground reference. Across the socket read 0 V with ignition ON in both STOP and RUN. Both cavities read 0 V to battery − | [diagnostics.md](../docs/diagnostics.md) (2026-11-28 vehicle-side table); #14 | Measured, unloaded. Which physical cavity is which was not recorded |
| Tripper harness ground | The yellow harness ground runs to Tripper MICRO GND (E). The other terminal runs to D and F | [diagnostics.md](../docs/diagnostics.md) (2026-11-26 table) | Measured, continuity only |
| Upstream protection | Legend reads F5 "ACCESSORY 10A", and a 10 A mini-blade fuse is installed | [fuse-box-legend.jpg](../docs/evidence/2026-11-28/fuse-box-legend.jpg); F5 continuity passed and 11.8 V at F5 ([diagnostics.md](../docs/diagnostics.md)) | F5 to yellow-socket routing is **not verified** (#14). The owner identifies a shared 15 A feed. Reconcile the fuse positions during #14 |
| Owner's yellow-compatible plug | Owner reports it physically fits the yellow Tripper connector | [PROJECT_STATE](../docs/PROJECT_STATE.md) (2026-11-29 checkpoint); BOM | Not photographed. Mating half, terminals, wires and seals are unknown |
| Enclosure | Opening about 46–47 mm, depth about 25 mm, central stud and screw bosses, rear cable exit | Photo-based estimates in the [hardware README](README.md#enclosure); the OEM cable leaves the rear of the pod in [tripper-navigation-bench.jpg](../docs/evidence/2026-11-28/tripper-navigation-bench.jpg). Owner trial fit 2026-12-03 (section 10) | Estimated. No interior photographs and no caliper readings. Trial fit: the board seats and runs in the housing; no room for vertical header pins at J1; a fitted microSD card's overhang conflicts with the housing |
| Regulator | DORHEA C120503, 6.3–22 V input, 5 V / 3 A maximum output, 15 W | Owner-supplied listing and case label | Owned. Waterproof per listing. Vehicle transient and fault ratings unverified. |
| Harness plug P1 | **Revised 2026-12-03:** 2 × 7 male, 1.27 mm pitch, **right-angle** through-hole, e.g. Samtec FTSH-107-01-L-D-RA (RS 179-8994 lists 3.05 mm mating pins, 2.29 mm tails) or a generic equivalent. The vertical FTSH-107-01-L-DV-K is dropped: the owner's trial fit found no room for vertical pins | Distributor listings ([RS 179-8994](https://uk.rs-online.com/web/p/pcb-headers/1798994), [LCSC C6620882](https://www.lcsc.com/product-image/C6620882.html)); no Samtec drawing reviewed for the -RA variant | Candidate only. Not purchased; height under the housing and seating in the board's unbranded female header are checked by trial (step 3) |

## 3. What the owner already has, and what can be reused

| Item | Reuse? | Reason |
|---|---|---|
| **Owner's two-way plug that fits the yellow Tripper connector** | **Yes, if it passes three inspections.** It is the detachable joint (Joint A) | (a) **Correct mating half.** It must latch onto the *bike-side* socket. The 2026-11-29 record says it fits "the detached yellow Tripper connector", which could mean the Tripper cable's own plug. If so, it is the same half as the bike socket and will not mate with it. Offer it to the bike socket first. (b) **Both cavities hold a terminal with a crimped wire.** Look into the wire-entry end, then tug each wire gently; neither may move. (c) **Terminals match the socket.** It must click home, and the latch must hold under a firm pull. If any check fails, buy from "conditional on inspection" in the BOM. Its wire colours are unknown, so polarity is assigned by measurement (section 5, A1), never by colour |
| Waveshare SH1.0 4-pin leads (×2, about 100 mm) | **No, not for power.** Keep them for UART/I²C work | They mate only with J8 (I²C) and J10 (UART). Those carry the board's *output* 3V3 rail and GND, not USB_5V. Feeding 3.3 V there would back-drive U3's output and bypass D2 and the buck. The leads are 28–32 AWG-class SH1.0 wire. Their contents are known only from the vendor listing; no repository photograph shows them |
| OEM Tripper cable (yellow plug, black jacket, red/black/red into the pod) | **No.** Preserve it | The BOM and ADR-005 preserve original parts. It is a known-good mate for the bike socket, so it is the reference sample if the yellow family must be identified |
| Three-port USB charger (in cart, not ordered) | **Not for the display.** Optional phone charging only, on its own branch (BOM, priced separately) | The display route is header power. The charger's advertised 78 W exceeds anything the unverified Tripper branch is known to carry |
| Xilaghy right-angle USB-C ribbon (in cart) | **No. Remove it from the cart** | Header power removes the need to bring USB-C to the rear exit |
| AstroAI AM33D, needle probes, grabber clips | Yes | All checklist measurements |
| Wefomey adjustable supply | Yes | Bench supply for assembled harness |
| DORHEA C120503 and cable ties | Yes | Owner has both. Adapter load behavior already checked by owner. |
| Bulb load used on 2026-11-28 (about 0.25 A at 12 V) | Yes | Load for the feed ready check (section 9) |

## 4. Pin-to-pin wiring table

Cavity names P/G (bike socket) and P′/G′ (owner's plug) are **our functional callouts**. G is the cavity that shows a ground reference, and P is the other one. Maker cavity numbers are not visible in any photograph. Views are in [connector-views.svg](power-harness/connector-views.svg). Use "looking into the mating face, latch up" for the yellow parts, and for J1 "looking into the sockets from the component side, board edge down, RTC connector J2 on the right".

| # | From | To | Function, polarity | Nominal voltage | Conductor | Termination | Label vs. function |
|---|---|---|---|---|---|---|---|
| 1 | Bike socket cavity **P** | Owner's plug cavity **P′** | Switched +12 V supply | 12 V (11.8–14.8 V running). Measured across the unloaded socket: 0 V with engine stopped, 13.25 V at idle ([2026-12-05 readings](../docs/diagnostics.md#yellow-socket-at-idle--2026-12-05-pacific), #14) | OEM terminal pair | Existing crimp contacts; latched housing (**Joint A, detachable**) | Function inferred: the cavity *without* a ground reference. Confirm mating-cavity mapping and polarity at converter input |
| 2 | Bike socket cavity **G** | Owner's plug cavity **G′** | 0 V return | 0 V | OEM terminal pair | As row 1 | Measured ground reference (12.5 V from battery +), unloaded, not load-qualified |
| 3 | P′ | Input protection decision → red IN | Switched positive | 12 V | Confirm lead gauge | Insulated splice S1 | Section 7 |
| 5 | G′ | Input-side black | Return | 0 V | Factory converter lead | Insulated splice S2 | Case label |
| 6 | Yellow OUT | W2 red → S3 → 26 AWG red | Display feed | 5 V | 20 AWG then 26 AWG | Insulated splices | Case label |
| 7 | Output-side black | W2 black → S4 → 26 AWG black | Return | 0 V | As above | Insulated splices | Case label |
| 8 | 26 AWG red | P1 tail in the **outer row, 2nd from the J2 end** → **J1 pin 4, "VBUS"** | +5 V **into** board net USB_5V | 5.0 V | 26 AWG | Solder to the P1 tail, sleeve, epoxy-pot after step 3 | Silkscreen "VBUS" visible; USB_5V from the schematic; not yet measured (step 1) |
| 9 | 26 AWG black | P1 tail in the **outer row, 3rd from the J2 end** → **J1 pin 6, "GND"** | 0 V | 0 V | 26 AWG | As row 8 | Silkscreen "GND" visible; schematic GND; not yet measured (step 1) |
| — | J1 pin 2 "BAT" and the other 11 P1 positions | No connection | — | — | — | P1 pins present for retention and to prevent offset, tails unwired | — |

## 5. Ambiguities and the measurement that resolves each

| ID | Open point | Smallest measurement that resolves it |
|---|---|---|
| A1 | Which yellow socket cavity (L or R, looking into the face with the latch up) is P and which is G | Ignition OFF. Meter red on battery +, black probing L, then R. The cavity that reads about battery voltage is **G**. Mark it with a paint dot. This repeats the #14 reading with the position recorded |
| A2 | Which owner-plug wire is P′ | Mate the plug with the socket. Check continuity from each plug wire end to cavity G, with the plug disconnected from power, tracing its terminal to the cavity that mates with G. That wire is G′; mark the other red as P′ |
| A3 | Whether the owner's plug is the bike-mating half and fully populated | Offer it to the bike socket, look into the wire-entry end and tug each wire (section 3). No photograph of it exists in the repository, so this is the first inspection to do |
| A4 | Yellow connector family, only if A3 fails | Calipers on a terminal of the *OEM Tripper cable plug*: blade or pin width and thickness, plus whether the rear has individual wire seals. 0.64 mm square, 2.3 mm (090) and 2.8 mm (110) blades point to different families, and only that reading selects a terminal SKU. Photograph the mating face, latch up, with any moulded marks |
| A5 | J1 header function | Checklist step 1 |
| A6 | Header plug fit and depth | 2026-12-03: vertical pins do not fit (owner trial, no reading). Remaining: M3 against the right-angle P1 height, and a trial insertion (section 6) |

## 6. Assembly and routing

See [routing.svg](power-harness/routing.svg).

**Bike side.**
1. Resolve the vehicle protection questions in section 7 before bike installation.
2. Identify each input and output pair by its case label. Insulate and strain-relieve the splices.
3. Secure the converter away from heat and steering movement using the mounting tabs and existing cable ties. Owner plan (2026-12-03): outside the pod, on the underside of the gauges, with sheathing over the wiring. Point wire exits down with a drip loop, keep the case itself unwrapped so it can shed heat, strap it by its tabs rather than hanging it on its leads, and check slack at full left and full right lock.

**Detachable joint.** Joint A, the latched yellow socket and plug, is the only routine disconnection. To remove the display: unplug Joint A, cut the route ties, and unbolt the pod. The module and cable leave with the pod. The P1 plug on the header is a service joint only.

**Cable.** Use one 2-core 20 AWG jacketed cable (W2, 5.3 mm OD) from the module to the pod. A round jacket is what lets a gland or grommet seal the entry. Tie it every 100–150 mm. Leave a service loop so the cable is slack at full left and full right lock and never runs across the steering stop or the yoke pinch point. At the expected load (section 7), voltage drop over 2 m of 20 AWG is under 0.1 V.

**Housing entry and strain relief.** Use the original rear exit (the OEM cable is removed intact and kept):
- If M4 suits a gland, use a PG7/M12 nylon gland (3–6.5 mm clamping).
- Otherwise, build the jacket up with adhesive-lined heat shrink to an interference fit in the existing hole, then seal it with neutral-cure, electronics-safe silicone.

Inside, anchor the *jacket* with a cable tie to a boss or adhesive tie mount, so a pull on the cable stops at the anchor. Make splices S3/S4 just past the anchor.

**To the header.** Run the 26 AWG pair 80–120 mm from S3/S4, flat along the rear of the PCB and away from the antenna connector and the BOOT/RST keys. Leave one slack S-loop, then seat P1 in J1 at the lower edge beside RTC connector J2.
- P1 is right-angle (revised 2026-12-03). Choose the tail direction (off the board edge or back across the board) so the tails and solder joints clear J2 and the housing. VBUS and GND are both in the outer row; solder only those two tails.
- Before buying, a straight 2 × 7 header with its tails bent 90° by hand is an acceptable fit mock-up. It is not the installed part.
- Paint-stripe P1 and the board at the J2 end.
- After checklist step 3, pot the P1 tails and the first 10 mm of wire with epoxy. Do not let epoxy touch the board.
- Nothing crosses the front of the display, and the touchscreen stays clear.
- Steering movement is taken by the external loop and stopped at the anchor. The header only ever sees the loose S-loop.

**What the photos establish, and what to measure before cutting.** The photographs establish:
- the J1 position, beside J2 on the board edge;
- the yellow housing's latch style and two-wire count;
- a rear cable exit on the pod.

They do **not** show the socket's location on this bike, how the pod mounts, the housing interior or any dimension. Measure:

| ID | Measure | Decides |
|---|---|---|
| M1 | Where the yellow socket sits (frame or fork side). Photograph it in place | Whether the loop must absorb steering, and module placement |
| M2 | Route length from socket to pod rear exit, at full left **and** full right lock | Cut length of W2 = the longer reading + 100 mm |
| M3 | Clearance from the PCB component side at J1 to the housing rear wall, with the board seated | 2026-12-03 owner trial: no room for vertical pins (the ≥ 8 mm case fails; no reading taken). Measure the clearance and compare it with the right-angle P1 body plus the soldered wire. If even that does not fit, solder directly to the J1 pins and strain-relieve with epoxy |
| M4 | Diameter of the OEM rear-exit hole | Gland (hole of about 12–12.5 mm or more) versus a sealed heat-shrink build-up |
| M5 | OEM cable OD at the exit | The build-up thickness needed for an interference fit |
| M6, M7 | Stud and boss clearance to the S-loop and to P1 | Plug orientation and loop path |

## 7. Electrical suitability

**Header input.** J1 pin 4 is the USB_5V rail itself, so 4.8–5.2 V there is within what USB supplies. Downstream, D2 drops about 0.3 V and U3's VIN limit is 5.5 V. **The header input has no polarity protection**, so a reversed or offset plug can damage the board. That is why the full 2 × 7 plug is used and step 3 is a continuity check before power.

**USB must be disconnected while externally powered.** USB-C VBUS connects straight to USB_5V with no diode or switch (schematic J4). A PC or charger on USB-C while the harness is live would place two 5 V sources in parallel and back-feed one into the other. Rule: **unplug Joint A before connecting USB-C, and unplug USB-C before reconnecting Joint A.** A VBUS-blocking USB data adapter would allow flashing in place, but none is specified.

**No Li-ion cell on BAT.** If a cell were fitted, U6 could draw up to 2 A from USB_5V through one 1.27 mm contact and the 26 AWG pair. The project already excludes a main battery (ADR-008).

**Load.** The owner reports the adapter supplies the required current. No numerical display-current measurement was supplied. Step 4 checks the newly assembled harness under display load.

**Feed trace (draft).** The Euro 4 sheets' route from the battery to the socket, what closes the accessory relay, the consequences for the display and the open measurements are in [power-feed-trace.md](power-feed-trace.md).

**Vehicle input protection (open).** The owner reports that the yellow socket shares a 15 A fused feed with the auxiliary lights and phone charger. Available current depends on their simultaneous draw and the ratings of the socket, contacts and wiring. Before connecting to the bike, trace the factory accessory fuse to the socket and compare its rating with the smallest input lead and connector rating. If the factory fuse cannot protect the branch, select a suitable branch fuse near the takeoff. Confirm transient protection for the converter’s advertised 6.3–22 V input range. The P6KE27A starts breakdown at 25.7 V, above that range. No external diode or capacitor has been selected.




During cranking or a deep sag, the output drops and the board may brown out. The firmware already assumes abrupt power loss (ADR-008). Temperature, vibration and sealing remain V10 gates.







## 8. Shopping

See the [hardware BOM shopping list](README.md#display-power-harness-shopping-list). It is split into owned/reuse, buy and conditional on inspection, with phone charging priced separately.

**Pre-crimped pigtail.** A ready-made pigtail would avoid buying both terminals and a crimp tool, but only once the yellow connector family is known (A4). None can be selected from the current photographs. If the owner's plug passes A3, no crimping is needed at all.

## 9. Feed ready check and first-power checklist

**The one check that the #14 repair is ready.**
- Connect the 2026-11-28 bulb across bike socket cavities P and G, through the owner's plug or with needle probes.
- Ignition ON, kill switch RUN, wait 60 s. Meter red on P, black on G: **+11.8 V or higher, within 0.5 V of the battery voltage measured at the same time, with the bulb lit.**
- Ignition OFF: **0 V**.

A positive reading confirms polarity. Loaded voltage within 0.5 V shows the feed and ground carry current. The OFF reading shows the feed is switched. Record the kill-switch STOP reading too; it is information only.

**First power** (measure at the two named points; meter on DC volts unless stated):

| Step | Setup | Measure between | Expect | If not |
|---|---|---|---|---|
| 0 | Board alone | — | BAT (MX1.25) connector empty | Remove any cell |
| 1 | Board on USB-C from a PC; harness **not** connected | J1 outer row, 2nd from J2 (VBUS) → red; outer row, 3rd from J2 (GND) → black; needle probes in the sockets | +4.75 to +5.25 V | Stop. The header assignment is wrong; do not build P1. Then unplug USB-C |
| 2 | Harness complete, P1 **not** in the board. Bench supply set to 12.0 V into P′(+)/G′ | P1 +5 tail (red) → 0 V tail (black) | +4.80 to +5.20 V. A negative sign means the pair is swapped at S3/S4 | Fix before step 3 |
| 3 | Supply off, USB-C unplugged. Seat P1 with the stripe at the J2 end | Harness black at module GND → USB-C receptacle shell (Ω range) | < 1 Ω. Then red → black reads no dead short (rising as capacitors charge) | Open: P1 is rotated or offset. Reseat |
| 4 | Bench power via completed harness, USB-C disconnected | Voltage at P1 under display load | Board boots and P1 stays within the project target of 4.80–5.20 V | Stop and investigate |
| 5 | On the bike, after the section 7 protection review and ready check pass. Joint A mated | P1 tails with ignition ON, then OFF | ON: board boots, 4.80–5.20 V. OFF: 0 V and board off | — |
| 6 | After 3–5 pass | Pot the P1 tails, then repeat step 3 | Same as step 3 | — |

Record the results in a dated verification record before any road use. Mounting, sealing, vibration and heat remain V10/#5 gates.

## 10. Bench record

### 2026-12-03 — first header-power check (owner-reported)

| Item | Result |
|---|---|
| Setup | Bench 12 V supply → the owned 12 V → 5 V step-down module → temporary connection to J1 pin 4 (VBUS) and pin 6 (GND). USB-C not connected. Board seated in the original Tripper housing |
| Outcome | Board booted and rendered the gen3 face |
| Readings | None. Header voltage, input and load current, ripple, run time and temperature were not recorded |
| Fit findings | No room for vertical header pins at J1 (P1 revised to right-angle; M3 above). A fitted microSD card's overhang conflicts with the housing, so a card cannot stay in the closed unit (ride-log storage, #56) |

This is a functional check only. It does not pass any first-power step in section 9: steps 1–4 still need their readings, and steps 5–6 wait for #14 and the section 7 review.
