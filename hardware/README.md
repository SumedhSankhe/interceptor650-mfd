# Hardware and bill of materials

Last updated: 2026-11-30 (Pacific time). Prices in USD, before taxes and shipping. Procurement status and electrical/mechanical qualification are separate.

## Installation BOM

| Item | Qty | Price USD | Procurement / qualification |
|---|---:|---:|---|
| Waveshare ESP32-S3 1.43-inch AMOLED | 1 | 33.51 | Received. USB, 16 MiB flash, 8 MiB PSRAM and clock display verified. PCB revision pending ([bench record](../docs/verification-waveshare-usb.md), #3) |
| AMHTDOL RE six-pin to OBD-II passive adapter | 1 | 19.88 | Ordered; cavity mapping and compatibility unverified (#2) |
| Vgate iCar Pro Bluetooth 4.0 (seller Vgatemall) | 1 | 34.99 | Ordered; exact BLE variant, GATT and diagnostic compatibility unverified (#2/#15) |
| Three-port motorcycle USB charger, advertised 78 W, dual PD3.0 USB-C and QC3.0 USB-A | 1 | 15.98 | In cart; exact manufacturer/SKU, auto-on, 5 V output, protection and shared-load behavior unverified |
| Xilaghy right-angle USB-C flat FPC ribbon extension, male to female | 1 | 12.99 | In cart; orientation, dimensions, 5 V compatibility and routing unverified |
| Existing two-pin RE-compatible connector | 1 | — | Owned; owner reports physical fit with detached yellow Tripper connector; verify correct mating half for bike, terminals, polarity and locking |
| Original Tripper housing and mount | 1 | — | Owned; historical purchase price not recorded; fit/sealing not qualified |
| Short USB-C connecting cable | 1 | Unknown | Availability and fit unconfirmed |
| Mounting, strain relief and sealing materials | TBD | Unknown | Pending physical fit |

Known installation subtotal: $117.35, including $88.38 ordered and $28.97 in cart. Diagnostic adapter prices are owner-supplied order line items (2026-11-29); charger/ribbon prices are owner-supplied cart line items, not confirmed purchases. Exact retail SKUs are not visible in the supplied abbreviated titles.

## Development and diagnostic equipment

| Item | Qty | Price USD | Procurement / purpose |
|---|---:|---:|---|
| Wefomey variable-voltage 3–24 V, 3 A supply | 1 | 17.09 | Owned; bench prototyping, not a verified current-limited supply |
| BOCEUC miniature SMD grabber clips | 1 set | 7.99 | Owned; secure probe connections |
| Extended needle multimeter probes | 1 set | Unknown | Diagnostic probing; price not recorded |
| AstroAI multimeter | 1 | — | Existing equipment |

Known development subtotal: $25.08. Total known listed cost: $142.43 ($113.46 excluding items in cart). Excludes unpriced items, historical Tripper/owned equipment costs, taxes and shipping. A dash denotes existing equipment with no incremental price recorded, not an assertion that it was free.

## Enclosure

Photo-based estimates, not caliper-verified: outer diameter 54–55 mm; internal opening and original assembly 46–47 mm; depth approximately 25 mm. Central mounting stud and screw bosses reduce usable space. Nominal module body ~46 mm; check actual board variant, maximum width and connector clearance. Do not cut housing until test-fit. Preserve direct access to the native Waveshare touchscreen cover glass; do not reuse the original Tripper transparent lens. Housing and mount reuse remain conditional on fit. Original seal is compromised; weather protection must be restored and tested. Sunlight readability, vibration and heat require validation.

The original housing has a rear cable exit, whereas the selected display has a side-facing USB-C connection (owner-reported packaging constraint; verify on delivered revision). Proposed non-destructive solution: low-profile right-angle USB-C ribbon extension routed behind the PCB toward the existing exit, with the female end accessible to the supply cable. Verify actual plug projection, bend radius, clearance, cable strain relief, and sealing before any cutting or drilling.

[Waveshare board documentation](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43). Confirm exact board revision and presence of microSD/RTC before assuming features.

## Onboard peripherals and exposed connectors

Component inventory for the delivered ESP32-S3-Touch-AMOLED-1.43, compiled 2026-11-30. Sources: the [Waveshare guide](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43) interface table and its [FAQ](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43/FAQ) (both read 2026-11-30, no version shown), schematic V1.2 as cited in the [RTC record](../docs/verification-rtc.md#hardware-findings), and project source. Pin assignments are vendor documentation until a row of the [capability matrix](../docs/verification.md#current-waveshare-capability-matrix) verifies them; status lives only there. The printed PCB revision is obscured, so confirm it before relying on any pin.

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

Schematic V1.2 (vendor commit 39154b6) shows a PCF85063ATL RTC with a 32.768 kHz crystal (Y1, 2.0 × 1.2 mm) and 22 pF capacitors on OSCI/OSCO. It shares I²C (GPIO47 SDA, GPIO48 SCL) with touch and the IMU; its interrupt is GPIO15. The 3V3 rail feeds RTC VDD through Schottky D1 (B5819WS) with 1 µF (C5) on VDD. Two-pin J2 ("RTC") feeds VDD through D4, and 3V3 also feeds J2 pin 1 through D3 and 4.7 kΩ (R32), which is a charging path into any cell fitted there. Waveshare's FAQ gives an SH1.0 connector and a 1.5–3.3 V RTC battery range, but no cell type. The charge path suggests a rechargeable cell; a primary lithium cell would receive current from 3V3. No cell is fitted, selected or approved. Do not buy or connect one without owner approval. Measured behavior is in the [RTC record](../docs/verification-rtc.md); capability status is in the [matrix](../docs/verification.md#current-waveshare-capability-matrix).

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

Candidate implementation (2026-11-29): use a single off-the-shelf, hardwired motorcycle USB charger rather than a custom regulator PCB or separate converters. Fit its fused 12 V input to the existing compatible mating connector (verify polarity, locking, terminal crimp and fuse/wire ratings). Preserve the motorcycle harness and original Tripper cable. One USB-C port supplies the MFD at standard 5 V via the ribbon extension; the other USB-C and USB-A ports serve phone/accessory charging. The desired operating load is modest, not the advertised 78 W maximum; fast-charge output and total input current must remain within the qualified branch capacity. Do not assume the F5 10 A fuse establishes the connector capacity or routing.

```mermaid
flowchart LR
    OEM["OEM switched Tripper 12 V feed"] --> PLUG["Matching two-pin plug"]
    PLUG --> FUSE["Inline fuse"]
    FUSE --> USB["Protected motorcycle USB charger"]
    USB -->|"USB-C: standard 5 V"| RIBBON["Right-angle ribbon"]
    RIBBON --> MFD["Waveshare MFD"]
    USB -->|"USB-C"| PHONE["Phone"]
    USB -->|"USB-A"| SPARE["Accessory"]
```

Before installation (#5/#14): restore and load-qualify the vehicle feed and ground; verify actual ignition/kill-switch behavior and polarity. Bench-test charger automatic restart after power cycling (manual switch may be present), standard 5 V MFD supply, simultaneous intended loads, voltage drop, thermal behavior, cranking tolerance and documented automotive input/transient/reverse-polarity protection. Confirm fuse and branch capacity from evidence; restrict load if necessary. The charger voltage display may serve as a secondary comparison, not a calibrated reference. Keep all connectors protected from ingress, including with cables inserted.

Use integrated module functions once the delivered revision and capabilities are confirmed. The final protected supply is ignition-switched. External circuitry is limited to electrical compatibility and automotive power protection. No main backup battery, supercapacitor, external shutdown controller or custom shutdown circuitry. RTC backup is optional and deferred. Software assumes abrupt power loss and recovers on next boot. Card, RTC, regulator and cutoff behavior remain subject to bench verification.

## Diagnostic candidates

Six-position capped diagnostic socket with five wires physically identified with very high confidence. Verify exact US-model pinout before mating. Delivered 2026-12 (owner): Vgate iCar Pro BLE 4.0 (advertises `IOS-Vlink`; Feasycom FSC-BT826N BLE module; ELM327 v2.3) and an OBD-II female to 6-position cable. The cable's passive continuity was mapped off-bike: OBD 4+5, 6, 7, 14 and 16 reach five of its six terminals, and one terminal is unwired. See the [Vgate bench record](../docs/verification-vgate-bench.md). BLE (not Classic or Wi-Fi) is required for the selected prototype transport. USB power bank is temporary stationary test equipment, not a permanent backup battery. OEM Tripper connector positive feed suspected missing; #14 tracks repair. See ADR-012 and #2/#15.

## Deferred items and qualification

- Adjustable current limiting for original Tripper powered test.
- Diagnostic adapter/cable electrical qualification.
- USB charger and ribbon electrical/mechanical qualification as described above; neither is a verified installed component.
- Fuse/holder if not suitable as supplied, wire, heat shrink, mounting spacers, electronics-safe sealant after fit.
- Endurance microSD only if delivered board supports it.

Power the Waveshare board over USB initially. Never connect it directly to a motorcycle 12 V supply. No road use until applicable mounting, power and environmental gates pass.
