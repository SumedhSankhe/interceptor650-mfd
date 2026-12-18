# Hardware and bill of materials

Last updated: 2026-12-05 (Pacific time; diagnostic adapter, cable and socket status brought up to the records). Prices in USD, before taxes and shipping. Procurement status and electrical/mechanical qualification are separate.

## Installation BOM

| Item | Qty | Price USD | Procurement / qualification |
|---|---:|---:|---|
| Waveshare ESP32-S3 1.43-inch AMOLED | 1 | 33.51 | Received. USB, 16 MiB flash, 8 MiB PSRAM and clock display verified. PCB revision pending ([bench record](../docs/verification/display/waveshare-usb.md), #3) |
| AMHTDOL RE six-pin to OBD-II passive adapter | 1 | 19.88 | Received. Continuity mapped off-bike; in use on the motorcycle it carries the diagnostic link. The socket pinout was not metered: the owner accepted the cable without it (#2, closed 2026-12-02). See [Diagnostic interface](#diagnostic-interface) |
| Vgate iCar Pro Bluetooth 4.0 (seller Vgatemall) | 1 | 34.99 | Received. BLE 4.0 variant, GATT layout identified on a bench supply; read-only discovery reached the ECU through it on the motorcycle ([Vgate bench record](../docs/verification/obd/vgate-bench.md), #2, #15). Adapter sleep is untested |
| Three-port motorcycle USB charger, advertised 78 W, dual PD3.0 USB-C and QC3.0 USB-A | 1 | 15.98 | In cart. Proposed 2026-12-01: optional phone charging only, on its own fused branch, not the display supply ([harness](power-harness.md#3-what-the-owner-already-has-and-what-can-be-reused)). Exact manufacturer/SKU, auto-on, protection and shared-load behavior unverified |
| Xilaghy right-angle USB-C flat FPC ribbon extension, male to female | 1 | 12.99 | In cart. Proposed 2026-12-01: remove. Not needed with header power ([harness](power-harness.md)) |
| Existing two-pin RE-compatible connector | 1 | — | Owned; owner reports physical fit with detached yellow Tripper connector. Proposed as harness Joint A, subject to inspection A3: bike-mating half, both cavities with crimped wires, latch holds. Not photographed. Polarity by measurement A1/A2 ([harness](power-harness.md#5-ambiguities-and-the-measurement-that-resolves-each)) |
| Original Tripper housing and mount | 1 | — | Owned; historical purchase price not recorded; fit/sealing not qualified |
| Short USB-C connecting cable | 1 | Unknown | Bench and flashing only; not part of the installed route |
| Display power harness | 1 | ≈30 (proposed) | Not ordered. See the [shopping list](#display-power-harness-shopping-list) |
| Mounting and housing sealing materials | TBD | Unknown | Pending physical fit; cable-entry parts are in the harness list |

Known installation subtotal: $117.35, including $88.38 for the three delivered items and $28.97 in cart. Diagnostic adapter prices are owner-supplied order line items (2026-11-29); charger/ribbon prices are owner-supplied cart line items, not confirmed purchases. Exact retail SKUs are not visible in the supplied abbreviated titles. The proposed display power harness (≈$30) is excluded until ordered.

## Development and diagnostic equipment

| Item | Qty | Price USD | Procurement / purpose |
|---|---:|---:|---|
| DORHEA C120503 | 1 | — | Display converter, owner reports load behavior checked |
| Cable ties | On hand | — | Routing and strain relief |
| Wefomey variable-voltage 3–24 V, 3 A supply | 1 | 17.09 | Owned; bench prototyping, not a verified current-limited supply |
| BOCEUC miniature SMD grabber clips | 1 set | 7.99 | Owned; secure probe connections |
| Extended needle multimeter probes | 1 set | Unknown | Diagnostic probing; price not recorded |
| AstroAI multimeter | 1 | — | Existing equipment |

Known development subtotal: $25.08. Total known listed cost: $142.43 ($113.46 excluding items in cart). Excludes unpriced items, historical Tripper/owned equipment costs, taxes and shipping. A dash denotes existing equipment with no incremental price recorded, not an assertion that it was free.

## Enclosure

Photo-based estimates, not caliper-verified: outer diameter 54–55 mm; internal opening and original assembly 46–47 mm; depth approximately 25 mm. Central mounting stud and screw bosses reduce usable space. Nominal module body ~46 mm; check actual board variant, maximum width and connector clearance. Do not cut housing until test-fit. Preserve direct access to the native Waveshare touchscreen cover glass; do not reuse the original Tripper transparent lens. Housing and mount reuse remain conditional on fit. Original seal is compromised; weather protection must be restored and tested. Sunlight readability, vibration and heat require validation.

The original housing has a rear cable exit; the display's USB-C faces sideways. The 2026-11-29 ribbon-extension idea is superseded by the proposed header-powered harness (2026-12-01, [power-harness.md](power-harness.md)). A 5 V cable enters through the rear exit and is anchored inside. A 26 AWG pair then runs to header J1 (pin 4 VBUS, pin 6 GND), and USB-C stays a bench port. Measure M3–M7 ([routing](power-harness.md#6-assembly-and-routing)) before any cutting or drilling.

Owner trial fit, 2026-12-03 (no caliper readings; [bench record](power-harness.md#10-bench-record)): the board seats and runs in the housing on header power. There is no room for vertical pins at J1, so the harness plug is now right-angle. The overhang of a fitted microSD card conflicts with the housing, so a card cannot stay in the closed unit. Options under discussion are a relief pocket in a (preferably spare) housing, a flex extender or remote socket on the header SD lines, or internal-flash logging (#56). Trimming the card itself was set aside: it risks the die and moisture ingress.

[Waveshare board documentation](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43). The delivered board has the RTC ([RTC record](../docs/verification/board/rtc.md)) and a working microSD slot, which the `live` image uses in SPI mode for its development ride log ([target README](../firmware/waveshare/README.md#sd-card-ride-log-development)). The printed PCB revision is still unconfirmed; per-peripheral status is in the [capability matrix](../docs/verification/README.md#current-waveshare-capability-matrix).

## Onboard peripherals and exposed connectors

Component inventory for the delivered ESP32-S3-Touch-AMOLED-1.43, compiled 2026-11-30. Sources: the [Waveshare guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43) interface table and its [FAQ](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43/FAQ) (both read 2026-11-30, no version shown), schematic V1.2 as cited in the [RTC record](../docs/verification/board/rtc.md#hardware-findings), and project source. Pin assignments are vendor documentation until a row of the [capability matrix](../docs/verification/README.md#current-waveshare-capability-matrix) verifies them; status lives only there. The printed PCB revision is obscured, so confirm it before relying on any pin.

| Item | Bus, address or pins | Source |
|---|---|---|
| ESP32-S3R8 (8 MiB octal PSRAM in package) | — | Guide; ROM identification |
| 16 MiB quad flash | Flash SPI bus | Guide; ROM-read JEDEC ID 20 40 18; package marking "XMC 25QH128DHIQ" in the 2026-11-30 [photographs](../docs/evidence/waveshare-board/README.md), i.e. XM25QH128D. The earlier XM25QH128C attribution matched the JEDEC ID to the C datasheet only |
| AMOLED 466 × 466 (SH8601 or CO5300 controller) | QSPI: CS GPIO9, CLK GPIO10, D0–D3 GPIO11–14, RST GPIO21. Guide also lists AMOLED_EN on GPIO42, which project firmware does not drive | Guide; [`panel.c`](../firmware/waveshare/main/panel.c) |
| FT3168 capacitive touch | I²C 0x38 on GPIO47 (SDA) / GPIO48 (SCL) | Guide; USB bench |
| QMI8658 IMU | I²C 0x6a; INT GPIO8 | Guide; USB bench |
| PCF85063ATL RTC, 32.768 kHz crystal | I²C 0x51; INT GPIO15 | Schematic V1.2 ([Real-time clock](#real-time-clock)) |
| microSD slot (rear) | Guide lists GPIO38–41 in SPI terms (CS 38, MOSI 39, MISO 40, SCLK 41); the factory firmware used the SDMMC driver. The same four pins are also labeled on the top header | Guide; USB bench; [header labels](#pin-headers) |
| Li-ion battery connector and charger | Battery voltage sense BAT_ADC on GPIO4 | Guide; FAQ gives a 3.7 V cell (PH1.25 or VBAT/GND pads) |
| USB-C | GPIO19 (D−) / GPIO20 (D+), native USB Serial/JTAG | Guide; USB bench |
| RTC backup header J2 | SH1.0, 1.5–3.3 V; charged from 3V3 through D3 and R32 | FAQ; schematic V1.2 |
| UART header | TXD GPIO43, RXD GPIO44 | Guide |
| I²C header | Shares GPIO47/48 with touch, IMU and RTC | Guide |
| Spare GPIO | GPIO1–3, 5–7, 16–18, 45, 46 listed as general purpose; GPIO3, 45 and 46 are ESP32-S3 strapping pins. All eleven are labeled on the two 2 × 7 headers | Guide; [ESP32-S3 datasheet](https://documentation.espressif.com/esp32-s3_datasheet_en.pdf); [header labels](#pin-headers) |
| Audio | None: no microphone, speaker connector, amplifier or codec. Absent from the guide's resource list and the vendor product listing, and no such part is visible in the 2026-11-30 component-side photographs | Guide; product listing (owner screenshot 2026-11-30); [photographs](../docs/evidence/waveshare-board/README.md) |
| BOOT and RESET keys | BOOT on GPIO0 (strapping pin); RESET on EN | Guide; FAQ |
| Charge and power LEDs | — | Guide |
| Antenna | Ceramic antenna; IPEX connector needs resoldering | Guide |

Text extracted on 2026-11-30 from the schematic PDF at [files.waveshare.com](https://files.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.43/ESP32-S3-Touch-AMOLED-1.43-Schematic.pdf) had no version string. It names a W25Q128JVSI flash and an ETA6098 charger. The delivered flash is an XMC part (marked 25QH128DHIQ), so either the PDF is a different revision from schematic V1.2 or the flash is second-sourced. Neither the guide nor the FAQ names the charger IC.

Other package markings read from the 2026-11-30 photographs, consistent with the inventory above: "ESP32-S3" on the SoC; "8658" on the IMU (QMI8658); ".063A" on the RTC (PCF85063A family). The printed PCB revision is not visible on the component side; the board-name silkscreen is partly hidden by the display ribbon and battery connector.

### Pin headers

Silkscreen labels on the two 2 × 7, 1.27 mm female headers (vendor listing: "2 × 14PIN"), read from the 2026-11-30 [photographs](../docs/evidence/waveshare-board/README.md) with the USB-C connector on the right. Columns run left to right. The outer row is the one nearer the board edge. Row and column assignment comes from where each label is printed; no pin has been continuity-checked, and pin 1 is not marked.

| Header | Row | Labels, left to right |
|---|---|---|
| Top (between RST and BOOT) | Outer | 3V3, TXD, RXD, GND, SDA, SCL, 3V3 |
| Top | Inner | IO45, IO46, IO41, IO40, IO39, IO38, IO18 |
| Bottom (beside RTC connector) | Inner | IO1, IO2, IO3, IO5, IO6, DN, DP |
| Bottom | Outer | IO0, IO7, IO17, IO16, GND, VBUS, BAT |

The first bottom-outer label is partly hidden in the new photographs. It reads IO0 in the earlier [component-side photograph](../docs/evidence/waveshare-board/board-component-side.jpg), and the guide's GPIO column lists exactly these sixteen GPIO plus TXD, RXD, SDA and SCL.

Constraints from the guide and datasheet, not from bench tests:

- IO38–IO41 are the microSD lines. They are free only if the card is unused.
- IO0, IO3, IO45 and IO46 are strapping pins; IO0 is also the BOOT key.
- TXD/RXD are GPIO43/44, the same signals as the UART connector. SDA/SCL are the shared GPIO47/48 bus with touch, IMU and RTC.
- DN/DP are USB D−/D+ (GPIO19/20), shared with the USB-C console.
- 3V3, VBUS and BAT are power rails. Their current limits are not documented here.
- With the card in use, the GPIO with no other onboard function are IO1, IO2, IO5, IO6, IO7, IO16, IO17 and IO18.

## Real-time clock

Schematic V1.2 (vendor commit 39154b6) shows a PCF85063ATL RTC with a 32.768 kHz crystal (Y1, 2.0 × 1.2 mm) and 22 pF capacitors on OSCI/OSCO. It shares I²C (GPIO47 SDA, GPIO48 SCL) with touch and the IMU; its interrupt is GPIO15. The 3V3 rail feeds RTC VDD through Schottky D1 (B5819WS) with 1 µF (C5) on VDD. Two-pin J2 ("RTC") feeds VDD through D4, and 3V3 also feeds J2 pin 1 through D3 and 4.7 kΩ (R32), which is a charging path into any cell fitted there. Waveshare's FAQ gives an SH1.0 connector and a 1.5–3.3 V RTC battery range, but no cell type. The charge path suggests a rechargeable cell; a primary lithium cell would receive current from 3V3. No cell is fitted, selected or approved. Do not buy or connect one without owner approval. Measured behavior is in the [RTC record](../docs/verification/board/rtc.md); capability status is in the [matrix](../docs/verification/README.md#current-waveshare-capability-matrix).

### RTC backup options (research 2026-11-30, nothing selected)

Without a J2 source the time is lost on every power-off (measured 2026-11-30). D1, D3 and D4 are all B5819WS Schottky diodes. The Waveshare 1.43-inch product page describes J2 as an "SH1.0 RTC battery header (supports charging)".

| Option | Fit with J2 and the charge path | Notes |
|---|---|---|
| ML-series rechargeable lithium manganese coin cell (for example Panasonic ML1220, 3 V, 17 mAh) | Candidate. Panasonic gives a 2.8–3.2 V charge voltage, 3.1 V standard; Maxell warns never to exceed 3.3 V and gives a protective resistor of at least about 1.1 kΩ for ML1220 at 3.1 V. R32 is 4.7 kΩ. | J2's float voltage is 3V3 minus the D3 drop at very low current, which may sit near the 3.2 V upper limit. Measure it before fitting. Datasheet temperature range is narrower than an enclosure in sun may reach. Needs tabs or leads to an SH1.0 plug, with the polarity checked against J2. |
| Coin-type supercapacitor (EDLC) rated at least 3.3 V | Electrically compatible with the resistor charge path. | Hold time is capacitance × voltage swing ÷ total drain current, so hours to days. Supercapacitors are excluded by the current power decision; this would need owner review. |
| Rechargeable Li-ion coin cell (LIR series, 3.6–4.2 V) | Not compatible. | Above the 1.5–3.3 V header range and not charged correctly at about 3.1 V. |
| Primary lithium coin cell (CR series) | Not compatible as built. | R32/D3 would charge it. Only usable if the charge path were removed, which is a board modification. |

Retention with a cell is set by the total drain: the RTC's 220–450 nA plus the reverse leakage of D1 (VDD into the unpowered 3V3 rail) and D3 (J2 into the same rail). B5819WS leakage is specified only at 40 V (200 µA to 1 mA maximum, depending on the manufacturer), not at the roughly 3 V seen here, and rises with temperature. The measured loss of time with C5 alone within at most 2.06 s implies a drain of the order of a microamp or more at room temperature (inference). Before choosing, measure the 3V3 rail and the open-circuit J2 voltage with USB connected. After fitting, repeat the USB-interruption tests over minutes, hours and overnight, and ideally measure the cell current with USB removed.

## Ignition-powered design

Proposed 2026-12-01 for owner review (#5), replacing the 2026-11-29 USB-charger candidate as the display supply. The full design, evidence, wiring table, routing and checklist are in [power-harness.md](power-harness.md).

```mermaid
flowchart LR
    OEM["Yellow bike socket, switched 12 V (#14)"] -->|"Joint A, detachable"| PLUG["Owner's mating plug"]
    PLUG --> PROT["Vehicle input protection under review"]
    PROT --> REG["Owned DORHEA C120503, 5 V output"]
    REG -->|"2-core 20 AWG via rear exit"| HDR["J1 pin 4 VBUS / pin 6 GND"]
    HDR --> MFD["Waveshare USB_5V rail"]
```

Key constraints, from the Waveshare schematic and documented in the harness file:

- J1 pin 4 is the same net as USB-C VBUS, so USB-C must never be connected while the harness is powered.
- The header has no polarity protection.
- No Li-ion cell may be fitted on BAT, because its charger could draw 2 A through the header.

The unplugged, unloaded socket read 0 V with the engine stopped and 13.25 V at idle ([2026-12-05 readings](../docs/diagnostics.md#yellow-socket-at-idle--2026-12-05-pacific)); #14 was closed on those readings. The feed under load, the route from F5 to the socket and the cavity orientation are not verified. Before installation, the loaded ready check and checklist steps 0–6 must pass (#5). Phone charging, if wanted, is a separate fused branch, priced separately below. The earlier F5 10 A observation did not establish which fuse feeds the socket.

Use integrated module functions once the delivered revision and capabilities are confirmed. The final protected supply is ignition-switched. External circuitry is limited to electrical compatibility and automotive power protection. No main backup battery, supercapacitor, external shutdown controller or custom shutdown circuitry. RTC backup is optional and deferred. Software assumes abrupt power loss and recovers on next boot. Card, RTC, regulator and cutoff behavior remain subject to bench verification.

### Display power harness shopping list

Estimates exclude tax, shipping and conditional purchases.

**Already owned / reuse**

| Item | Qty | Use |
|---|---:|---|
| Owner's two-way plug that fits the yellow Tripper connector | 1 | Joint A, if inspection A3 passes |
| AstroAI AM33D, extended needle probes, grabber clips | — | All measurements |
| DORHEA C120503 | 1 | Display converter, owner reports load behavior checked |
| Cable ties | On hand | Routing and strain relief |
| Wefomey 3–24 V supply | 1 | Harness bench test |
| Bulb load from the 2026-11-28 bench test (≈0.25 A at 12 V) | 1 | #14 ready check |
| Waveshare SH1.0 4-pin leads | 2 | Not reused for power (they reach 3V3/GND only); keep for UART/I²C |
| OEM Tripper cable | 1 | Preserved; reference sample for A4 only |

**Buy: minimum cart for the recommended build**

| Item | Manufacturer part number | Qty | US link | ≈ USD |
|---|---|---:|---|---:|
| Harness plug, 2 × 7 male, 1.27 mm, **right-angle** through-hole (one spare). Revised 2026-12-03: the vertical FTSH-107-01-L-DV-K does not fit the housing | Samtec FTSH-107-01-L-D-RA, or a generic 1.27 mm double-row right-angle strip cut to 2 × 7 | 2 | [LCSC C6620882](https://www.lcsc.com/product-image/C6620882.html), [RS 179-8994](https://uk.rs-online.com/web/p/pcb-headers/1798994); search Digi-Key for the part number. Avoid the surface-mount FTSH-107-01-L-DH-C | ≈6.00 |
| Cable W2, 2-core 20 AWG, PVC jacket, 5.3 mm OD, cut to length | Alpha Wire 25052 BK199 | 4 ft (M2 + 100 mm) | [Digi-Key](https://www.digikey.com/en/products/detail/alpha-wire/25052-BK199/3703717) | ≈4.00 |
| 26 AWG silicone wire, red and black, 2 m each | Adafruit 1877, 1881 | 1 + 1 | [red](https://www.adafruit.com/product/1877), [black](https://www.adafruit.com/product/1881) | 1.90 |
| Adhesive-lined 3:1 heat shrink: sized for the splices | TE Raychem ATUM-6/2-0 (check sizes in cart) | As needed | [Digi-Key search](https://www.digikey.com/en/products/result?keywords=ATUM-6%2F2-0) | ≈10.00 |
| 5-minute epoxy for potting the P1 tails | J-B Weld 50112 ClearWeld | 1 | [Digi-Key search](https://www.digikey.com/en/products/result?keywords=J-B%20Weld%2050112) or hardware store | ≈7.00 |
| **Minimum cart total** | | | | **≈30** |

Sleeving is not needed, because W2 is jacketed and the converter has its own housing. Splices are solder with adhesive heat shrink, which needs no crimp tool.

**Vehicle protection**

The owner reports that the yellow socket shares a 15 A fused feed with the auxiliary lights and phone charger. Available current depends on their simultaneous draw and the ratings of the socket, contacts and wiring. Before connecting to the bike, trace the factory accessory fuse to the socket and compare its rating with the smallest input lead and connector rating. If the factory fuse cannot protect the branch, select a suitable branch fuse near the takeoff. Confirm transient protection for the converter’s advertised 6.3–22 V input range. The P6KE27A starts breakdown at 25.7 V, above that range. No external diode or capacitor has been selected.

**Conditional on inspection or measurement**

| Trigger | Item | ≈ USD |
|---|---|---:|
| A3 fails (owner's plug has no terminals or wires, or is the wrong half) | Housing, terminals and seals of the yellow family. No SKU until A4 is measured. A pre-crimped pigtail, if one exists for that family, avoids the next row | TBD |
| A3 fails and no pre-crimped pigtail exists | Crimp tool for that terminal type (open-barrel 090/110 class, for example Engineer PA-09) | ≈40 |
| M4 hole suits a gland | PG7/M12 nylon cable gland, 3–6.5 mm clamping range. SKU after M4 | ≈3 |
| M4 hole does not suit a gland | Neutral-cure, electronics-safe silicone (for example Permatex 82180) | ≈9 |
| No boss inside the housing for the jacket anchor | Panduit ABMM-A-C adhesive tie mounts | ≈5 |
| No soldering iron on hand | Pinecil V2 iron + rosin-core solder | ≈35 |
| Right-angle P1 does not fit either (M3) | No plug; solder the pair directly to the J1 VBUS/GND pins and epoxy the wires down for strain relief | — |

**Optional phone charging (not part of the display build, priced separately)**

| Item | Qty | ≈ USD |
|---|---:|---:|
| Three-port USB charger already in cart | 1 | 15.98 |
| BK/HHL holder + fuse sized to the charger's measured input current | 1 | ≈3.50 |
| Feed | — | A separate fused source once branch capacity is established (#5). Not the Tripper socket, whose capacity is unverified |
| **Optional subtotal** | | **≈19.50** + feed wiring |

Removing the Xilaghy ribbon from the cart saves $12.99.

## Diagnostic interface

The motorcycle has a six-position capped diagnostic socket with five wires. The delivered parts (owner, 2026-12) are a Vgate iCar Pro BLE 4.0 adapter and an OBD-II female to 6-position cable.

- **Adapter.** It advertises as `IOS-Vlink`, uses a Feasycom FSC-BT826N BLE module and reports `ELM327 v2.3`. ELM327 traffic runs over GATT service `0x18F0` (write `0x2AF1`, notify `0x2AF0`). Bluetooth LE is required: the ESP32-S3 has no Bluetooth Classic.
- **Cable.** Passive continuity was mapped off-bike: OBD pins 4+5, 6, 7, 14 and 16 reach five of its six terminals, and one terminal is unwired.
- **On the motorcycle.** Read-only discovery reached the ECU on ISO 15765-4 CAN, 11-bit identifiers at 500 kbit/s, with one responder (`7E8`). The socket pinout works in use but was not metered; the owner accepted the parts without socket metering (#2). A custom wired CAN link would need its own electrical qualification.

Records: the [Vgate bench record](../docs/verification/obd/vgate-bench.md), ADR-012, ADR-016 and ADR-017 in the [decision log](../docs/adr/README.md), and #15. A USB power bank is temporary stationary test equipment, not a permanent backup battery.

## Deferred items and qualification

- Adjustable current limiting for original Tripper powered test.
- Diagnostic adapter and cable electrical qualification beyond use: socket metering, adapter sleep and parked current.
- Display power harness build and checklist ([power-harness.md](power-harness.md)); optional phone-charger branch qualification if pursued.
- Mounting spacers and housing perimeter sealing after fit.
- Ride-log storage for the sealed unit. The slot works, but a card in it does not fit the closed housing (2026-12-03, #56), so an endurance microSD needs a packaging route first.

Power the Waveshare board over USB on the bench, or at 5 V through the step-down converter into header J1, never both at once. Never connect it directly to a motorcycle 12 V supply. No road use until applicable mounting, power and environmental gates pass.
