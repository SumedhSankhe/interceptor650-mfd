# Interceptor 650 MFD display design sprint

**2026-11-28 Pacific · desktop design evidence · physical validation pending**

Start the stationary AMOLED comparison with **Minimalist digital** and **Warm minimalist**. They share one layout, so the owner can compare the cool and warm palettes at matched panel drive. Include **Instrument-inspired** to test whether radial marks and serif figures improve the fit beside the stock dials. Keep **Technical digital** as the comparator for reading source and data quality. Select a production design after the owner reviews the candidates on the mounted display. [PR review](https://github.com/SumedhSankhe/interceptor650-mfd/pull/18#pullrequestreview-6101882996)

[Open the reproduction instructions](#run-the-gallery) · [Browse the captures](#rendered-evidence) · [Use the physical validation checklist](#physical-amoled-validation)

## Baseline and scope

Synchronized to GitHub main at [`42d378e`](https://github.com/SumedhSankhe/interceptor650-mfd/commit/42d378eb7e431a2d5ca8083bef2dc665d09f9ee8). The live inventory showed zero open PRs and open issues #2–#7, #14 and #15. Read the [repository guidance](../../AGENTS.md), [checkpoint](../PROJECT_STATE.md), [handoff](../HANDOFF.md), [requirements](../requirements.md), [architecture](../architecture.md), [runtime contract](../runtime.md), and [ADRs](../adr/README.md). ADR-001/004/007/010 govern the host-first experiment and snapshot ownership. ADR-005 and ADR-012 frame the stock cluster, physical fit and stationary USB work. Design research fits the hardware-validation freeze. V02 remains open for USB and V08 for the stationary installation.

| Merged evidence reviewed | What it establishes | Design question carried forward |
|---|---|---|
| [#9](https://github.com/SumedhSankhe/interceptor650-mfd/pull/9), [original SVGs](../../simulator/screenshots/) | Clear central oil temperature, explicit units and data source, honest missing values, circular viewport | The 13 px source/quality labels and 15 px mode labels were set for a host face. Which labels can a rider read at installed distance? |
| [#10](https://github.com/SumedhSankhe/interceptor650-mfd/pull/10), [browser record](../verification/display/v02-browser.md), [normal telemetry](../../simulator/screenshots/browser/telemetry.png) | Chromium confirmed browser controls, circular bounds and responsive host layout. Normal telemetry shows a clear size step from oil to intake and voltage. | A responsive browser and a full-size development canvas provide different evidence than a 36 mm panel. |
| [#11](https://github.com/SumedhSankhe/interceptor650-mfd/pull/11), [Phase 1B record](../verification/phases/phase-1b.md), [combined degradation](../../simulator/screenshots/phase-1b/combined-degraded.png) | Distinct maneuver glyphs, distance, rerouting, arrival and explicit suppression of expired directions. The degraded face correctly retains placeholders. | How quickly can a rider distinguish a stale field from a link failure? How much arrow and secondary text can the hybrid face carry? |
| [#12](https://github.com/SumedhSankhe/interceptor650-mfd/pull/12), [Phase 1C record](../verification/phases/phase-1c.md), [ride without phone](../../simulator/screenshots/phase-1c/ride-without-phone.png) | Telemetry and recording survive phone absence. The US roundabout arrow circulates counterclockwise. Recording details sit outside the riding face. | Can a rider recognize that telemetry still works when the navigation area has no guidance? |
| [#13](https://github.com/SumedhSankhe/interceptor650-mfd/pull/13), [Phase 1D record](../verification/phases/phase-1d.md), [hybrid screenshot](../../simulator/screenshots/phase-1d/runtime-hybrid.png) | One owned snapshot supplies renderer and diagnostics. ECU loss can leave independent battery voltage and active guidance intact. | Can an owner distinguish a battery reading from ECU voltage in a quick look? Does the view compete with the adjacent instruments at night? |

The current renderer's 72 px oil value, 44 px distance, 32 px secondary values and 13–16 px annotations establish a useful comparison. The navy palette, header and mode footer are consistent across states. The gallery reclaims simulator-only copy inside the face and preserves the synthetic-data disclosure in the surrounding desktop UI. The baseline evidence leaves mount angle, lens reflections, minimum night brightness, glyph recognition, glove operation and the visual fit beside the 2023 US cluster open.

## Research and design implications

| Source and scope | Application in this experiment |
|---|---|
| ISO 15008:2017 specifies visual-presentation test procedures for dynamic passenger-car information. | Use its emphasis on character legibility, visual angle, ambient conditions and colour recognition to structure the physical test. This sprint makes no ISO compliance claim. [ISO scope](https://www.iso.org/standard/62784.html) |
| NHTSA's final visual-manual guidelines are voluntary, with a defined light-vehicle and original-equipment scope. The two-second individual-glance and 12-second task criteria concern secondary visual-manual tasks in the guideline's acceptance protocols. | Minimize search and avoid interaction during riding. Test the next maneuver and distance as one reading task. Record times and errors during stationary trials. The NHTSA figures have no role as motorcycle pass criteria in this sprint. [Final notice](https://www.govinfo.gov/content/pkg/FR-2013-04-26/html/2013-09883.htm) |
| A motorcycle simulator study compared dashboard and data-glasses turn indications while riders completed a lane-change task. A second motorcycle instrument study examined pointer, graduation and layout effects. | Treat maneuver recognition and display location as separate variables. Explore fixed label positions and recognizable arrows. Test whether radial marks cause a mistaken expectation of a safe operating scale. Both studies inform hypotheses. Neither measures this screen or mounting position. [Dual-task motorcycle study](https://www.sciencedirect.com/science/article/pii/S1369847822001668) · [Motorcycle panel study](https://doi.org/10.1080/02522667.2012.10700168) |
| Kim et al. evaluated touch-key sides from 7.5 to 27.5 mm in simulated car driving, with benefits leveling around 17.5 mm in that setup. | Treat 17.5 mm as a stationary prototype target to try with the owner's gloves. Wet capacitive behavior and reach with motorcycle gloves require bench evidence. [Touch-key study](https://pubmed.ncbi.nlm.nih.gov/23759791/) |
| W3C WCAG 2.2 describes sRGB text contrast and using more than colour to convey meaning. | Use a 4.5:1 software contrast floor for every meaningful text pair and 3:1 for the maneuver glyph as desktop checks. Test glyph shape, text and dashes in greyscale. The ratios exclude ambient reflection, display output and adaptation. [WCAG 2.2](https://www.w3.org/TR/WCAG22/#distinguishable) |
| US FMVSS No. 123 governs specified motorcycle controls and displays. UN Regulation No. 60 covers identification and operation of specified two-wheel controls, tell-tales and indicators in its type-approval scope. | Maintain clear sight lines to the installed OEM instruments and keep the experimental MFD supplemental. Any future alteration to a regulated control or display requires separate applicability and compliance review. [US regulation](https://www.govinfo.gov/link/cfr/49/571?link-type=pdf&sectionnum=123&year=mostrecent) · [UN regulation](https://treaties.un.org/Pages/showDetails.aspx?clang=_en&objid=080000028000f293) |
| Royal Enfield diagrams show twin round analogue speed and RPM dials and the original tell-tales. | Design for the MFD as a third, smaller instrument. Compare visual dominance and colour at the installed angle, with both stock dials illuminated. Images in the manuals are a cluster reference. Confirm the actual 2023 US bike and mounting arrangement with the owner. [Interceptor instrument cluster, p. 40](https://www.royalenfield.com/content/dam/open-pdf/royal-enfield-interceptor-650-owners-manual-euro-4-uk.pdf) |

### Physical size and typography

Waveshare specifies a circular 1.43-inch, 466 × 466 AMOLED. Using the nominal active diameter of 36.322 mm gives 0.07794 mm per display pixel, about 326 pixels per inch. The active circle and any part obscured by the delivered cover or enclosure still need measurement. Use eye-to-screen distances of **500, 650 and 800 mm** to bracket possible riding postures before measuring the actual installation. At those distances the complete circle subtends about 4.16°, 3.20° and 2.60°. For a feature of height `h` mm at distance `d` mm, angular height is `2 × atan(h / (2d))`; convert to degrees and multiply by 60 for arcminutes. These estimates assume the display faces the eye. Foreshortening, vibration and glare reduce what the rider can resolve. [Waveshare module specification](https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.43)

Nominal sizes use the font em. **Visible ink** uses Windows Chromium 159 Canvas `actualBoundingBoxAscent + actualBoundingBoxDescent` at weight 700 and the given sample. The slash-separated values represent 500 / 650 / 800 mm. Resample after choosing the actual LVGL font.
Warm minimalist uses the same glyph sizes and positions as Minimalist digital.

| Role and sample | Font and em px | Visible ink px / mm | Approx. ink angle (arcmin) |
|---|---:|---:|---:|
| Baseline source/quality, nominal em | Arial 13 | 13 / 1.01 (em) | 7.0 / 5.4 / 4.4 (em) |
| Instrument oil, `108` | Georgia 101 | 74 / 5.77 | 39.7 / 30.5 / 24.8 |
| Minimalist oil, `108` | Arial 132 | 98 / 7.64 | 52.5 / 40.4 / 32.8 |
| Technical oil, `108°C` | Consolas 44 | 30 / 2.34 | 16.1 / 12.4 / 10.0 |
| Instrument distance, nav / hybrid, `400 m` | Georgia 66 / 59 | 48 / 3.74 · 43 / 3.35 | 25.7 / 19.8 / 16.1 · 23.0 / 17.7 / 14.4 |
| Minimalist distance, nav / hybrid, `400 m` | Arial 76 / 67 | 56 / 4.36 · 49 / 3.82 | 30.0 / 23.1 / 18.8 · 26.3 / 20.2 / 16.4 |
| Technical distance, nav and hybrid, `400 m` | Consolas 51 | 35 / 2.73 | 18.8 / 14.4 / 11.7 |
| Instrument / minimalist hybrid oil, `108°C` | Georgia 39 / Arial 42 | 27 / 2.10 · 30 / 2.34 | 14.5 / 11.1 / 9.0 · 16.1 / 12.4 / 10.0 |
| Technical secondary voltage, `14.2V` | Consolas 37 | 24 / 1.87 | 12.9 / 9.9 / 8.0 |
| Maneuver text, `Turn right` | Arial 23 | 22 / 1.71 | 11.8 / 9.1 / 7.4 |
| Small data quality, `Stale` / `Unsupported` | Arial 20 | 15 / 1.17 · 19 / 1.48 | 8.0 / 6.2 / 5.0 · 10.2 / 7.8 / 6.4 |

Separation of small glyphs, such as the decimal point, degree sign and slashed zero, needs direct inspection. A large label like `Unsupported` gains bounding-box height from its descenders but its individual letters remain small. Size the arrow and large digits for the first glance. Treat precise source and detailed quality text as secondary and test it independently.

### Comparative design matrix

Ratings describe desktop evidence. **3** means strongest among these prototypes against the stated criterion, **2** means a visible design trade-off, and **1** flags a specific concern to test. **Pending** requires physical evidence. Scores are kept per criterion because a good stylistic fit cannot compensate for a missed turn or a misread value.

| Criterion and what to look for | Instrument-inspired | Minimalist digital | Warm minimalist | Technical digital |
|---|---|---|---|---|
| **Primary glance hierarchy** · One dominant oil reading or arrow + distance with nearby units | **2** · Clear centre. Radial ticks and varying serif numeral heights add detail. | **3** · Largest primary text and most open space around the arrow. | **3** · Identical geometry to Minimalist digital. | **1** · Three similar telemetry rows compete and the arrow requires a lateral read. |
| **Secondary association** · Match voltage to its source and identify which field failed | **2** · Paired fields and local quality labels. Arc to metric mapping needs discovery. | **2** · Open columns and local labels. A detached primary unit may require a second look. | **2** · Same label and unit placement as Minimalist digital. | **3** · Bounded rows pair names, quality/source and right-aligned values. The smallest secondary digits need scrutiny. |
| **Hybrid scan** · Identify the next turn first, then oil or voltage without losing place | **2** · Central turn and a divider before the two fields. Dial plus labels increase visual detail. | **3** · Strong vertical order and clear blank space between route and telemetry. | **3** · Same scan path and spacing as Minimalist digital. | **2** · A route panel separates turn from measurements. Several panels occupy most of the circle. |
| **Colour-independent interpretation** · Text, arrow shape and dash suffice with hue removed | **2** · Dashed unavailable arcs and exact quality text. Dim ticks alone may be ambiguous. | **3** · Arrow, dash and labels convey the complete state without a separate code. | **3** · Same arrow, dash and status text. | **3** · Text supplies exact state, with cell intensity as a secondary cue. Test whether three blocks are mistaken for a percentage. |
| **Day/night colour and glare** · Compare sRGB pairs, then inspect in sun and darkness | **2 / Pending** · Warm day to amber night. Fine, low-contrast marks may disappear first. | **3 / Pending** · Strong glyph contrast and low filled area. Large bright numerals may compete at high drive. | **3 / Pending** · Warm palette with low filled area. Compare amber arrow visibility at matched drive. | **2 / Pending** · Adequate calculated text contrast. Filled panels and cool colour may dominate beside stock lamps. |
| **Cluster compatibility** · Mount beside the existing twin pods and compare at both brightness extremes | **3 / Pending** · Bezel, ticks and warmth echo a dial. Check whether riders infer a measurement scale. | **2 / Pending** · Round silhouette stays quiet. Digital typography differs from the OEM faces. | **2 / Pending** · Cream and amber may fit the cluster. The numeric face remains digital. | **1 / Pending** · Three card boundaries and cool accents differ most from the stock dials. |
| **Glove and touch** · Identify a target at normal reach and actuate once without false input | **Pending** · Zero in-face targets. | **Pending** · Zero in-face targets. | **Pending** · Zero in-face targets. | **Pending** · Zero in-face targets. |

Compare the two minimalist palettes at 800 mm and at the owner's measured seating distance, using the same fixtures and panel drive. Then compare Warm minimalist with Instrument-inspired, which holds the palette steady while changing typography and dial marks. Include Technical digital when comparing source and fault association during stationary diagnostics.

### LVGL handoff tokens

Coordinates are panel px from top left. Text positions refer to the SVG baseline. Translate them using actual LVGL font ascent and label alignment. Place the circle at `(233,233)`, radius 233. Keep meaningful text and arrow centreline within a radius of 226 (7 px inset). Recheck arrow stroke extents, font metrics and cover mask on the board. Preserve the position of neighbouring fields on degradation and let the state text replace the maneuver panel atomically. Use regular geometry, reusable labels, three-pixel dial arcs, simple paths or pre-rasterized glyphs, and no animation in the experiment.
Warm minimalist uses the Minimalist digital geometry and the Instrument-inspired background, primary, secondary and accent tokens. Its layout has zero tick marks or radial scales.

| Layout token | Instrument-inspired | Minimalist digital | Technical digital |
|---|---|---|---|
| Typography | Georgia bold for figures, Arial bold for labels. Evaluate a licensed lining-figure serif with comparable weight for the port. | Arial bold for figures and text. Match cap height and digit spacing with a licensed sans. | Consolas bold for figures, Arial bold for text. Use a licensed monospaced face with distinguishable zero. |
| Telemetry | Centre `x=233`, oil baselines 106/225/266 (label/value/unit and source), sizes 23/101/24. Divider `y=287`. Lower columns `x=147,319`, labels `y=309`, values `y=348`, sources `y=375`. | Centre `x=233`, oil baselines 106/239/280, sizes 26/132/30. Lower columns `x=147,319`, baselines 323/362/389 and sizes 21/43/20. | Title at `(233,95)`, 21 px. 77 px row height, 8 px corner radius, 10 px vertical gaps. Rows use bounds `x=71…395, 58…408, 83…383` and anchors `y=159,246,333`. |
| Active navigation | Arrow anchor `(233,169)`, scale 1.27, stroke ≈15 px. Distance/caption baselines 294/335, sizes 66/23. | Arrow anchor `(233,160)`, scale 1.43, stroke ≈17 px. Distance/caption 299/343, sizes 76/23. | Route panel `x=64…402, y=131…307`, radius 12. Arrow anchor `(145,205)`, scale 0.76, stroke ≈9 px. Distance `(218,204)`, 51 px, left aligned. Caption at `(233,276)`, 23 px. |
| Hybrid | Arrow anchor `(233,136)`, scale 0.91. Distance/caption `y=231/262`, sizes 59/23. Divider at 282. Lower columns 147/319, baselines 313/352/379, sizes 21/39/20. | Arrow anchor `(233,133)`, scale 0.94. Distance/caption `y=235/266`, sizes 67/23. Lower columns 147/319, baselines 323/362/389, sizes 21/42/20. | Route panel at `(64,112)`, 338 × 130, arrow anchor `(145,167)`. Distance/caption `y=185/224`. Two rows `x=63…403,92…374` at anchors `y=291,373`. |
| Row and state details | Paired fields use labels 21 px, values 39–40 px, source/quality 20 px. Radial segments use radius 217, small ticks at radii 203–209. Fixed solid/dashed segments in telemetry mode are availability only. Rings in navigation and hybrid are decorative. | No decorative scales. Degraded navigation headline 43 px and reason 23 px, same as Instrument. Degraded values occupy their existing positions as dashes. | Row value at `right−13, y+13`, size 44 for oil and 37 otherwise. Label and quality 20 px at `left+24, y−3 / y+22`. Three 5 × 6 px cells mark data presence, with explicit text. Degraded navigation headline 41 px, reason 23 px. |

Use the original simulator [maneuver geometry and distance formatter](../../simulator/render.py). The [experimental renderer](../../simulator/design_gallery/render_designs.py) is the exact coordinate and palette reference. Long distance strings contract to fit the available width and need particular attention in the technical design. On-device text measurement should match font advances. Test °C/°F, metres/km, feet/miles, battery versus ECU source, the dash glyph, roundabout exit digits, and the longest permitted strings. Preserve the existing runtime’s validity, freshness and link-generation decisions. If a gauge with measurement positions is considered later, calibrate its meaning from documented limits before adding any needle or fill.

| Appearance | Background / panel | Primary / secondary / accent / decorative rule | sRGB contrast primary / secondary / accent |
|---|---|---|---|
| Instrument day | `#10100E` / — | `#FFF6DF` / `#D9CAA9` / `#FFC080` / `#71604C` | 17.69 / 11.77 / 11.89 |
| Instrument night | `#080706` / — | `#EFD2AA` / `#C09C77` / `#E49C62` / `#55402D` | 13.87 / 7.92 / 8.85 |
| Minimalist day | `#080C0D` / — | `#F2FAF8` / `#BECBCC` / `#A9F5DA` / — | 18.53 / 11.79 / 15.68 |
| Minimalist night | `#050909` / — | `#C7DAD6` / `#9DB0AC` / `#9FCEB9` / — | 13.75 / 8.80 / 11.44 |
| Technical day | `#07111B` / `#0F1E2D` | `#EDF6FF` / `#BBCEDF` / `#87D9FF` / `#3F647B` | 15.46 / 10.46 / 10.77 |
| Technical night | `#060B12` / `#101923` | `#C9DCED` / `#9FB7CA` / `#84BBDC` / `#35546A` | 12.61 / 8.52 / 8.54 |

Ratios use `(Llighter + 0.05) / (Ldarker + 0.05)` with linearized sRGB. The technical ratios use the lighter panel as the more conservative background. Warm minimalist has the Instrument ratios. All meaningful text and arrows clear the desktop floors on both palettes. Night palettes lower foreground intensity in the source colours. Measure emitted luminance at the actual panel drive and assess cover reflections under ambient light. Day/night is a manual palette selector. Automatic ambient sensing would require separate hardware and behavior verification. Validate after quantization if the driver uses RGB565. Use text and shape for state, and keep fine rules and ticks decorative.

### Touch and glove operation

Every face is display-only. All gallery controls sit outside the circle and represent desktop controls. For a separate stationary hardware input probe, try one central **224 × 224 px** target (17.46 × 17.46 mm) with visible feedback and no neighbouring action. Two side-by-side targets of that size would put their outer corners beyond the active circle even before adding separation. Compare gloves against the module's native touchscreen cover glass and measure the needed margin from the fitted bezel. Mode selection while parked is a hypothesis. The sprint leaves the actual mode-switch mechanism and any separate physical control for owner review.

## Run the gallery

Build the existing `simulator/build/fixture` (or `fixture.exe`) using the [simulator build instructions](../../simulator/README.md) or [native Windows MSVC commands](../verification/phases/phase-1d.md#reproduction). From the repository root:

```sh
python simulator/design_gallery/serve_gallery.py --port 8766
```

Open `http://127.0.0.1:8766`. Choose a single design or **Compare all four**. Use **Scenario** to select a matched mode and fixture pair. **Edit inputs** allows independent telemetry and navigation state, maneuver, distance, roundabout exit and units. The day/night choice persists across scenarios. Each render uses one native synthetic snapshot shared by all four faces. The gallery starts on a separate loopback port and uses the simulator's Python standard library bridge and C++ fixture. Daily gallery use requires neither Node nor a browser-test install.

For size comparison, open **Calibrate with a ruler** below the faces. On the same monitor and at the intended browser zoom, measure the distance between the end marks and adjust until it equals 50 mm. Then select **Physical scale** and verify the visible diameter is approximately 36.32 mm. The CSS diameter is the calibrated line width multiplied by `36.322 / 50`. Recalibrate after a zoom, monitor or display-scaling change. Use the wider desktop view when the line or faces exceed the viewport. Calibrated desktop viewing approximates size and viewing angle only.

## Rendered evidence

[Gallery screenshot](../../simulator/design_gallery/screenshots/gallery.png). Each comparison image contains eight native **466 × 466** Chromium renders. Columns show Instrument-inspired, Minimalist digital, Warm minimalist and Technical digital. Rows show day and night. All variants share the same snapshot per row.

| Preset | Expected display behavior |
|---|---|
| [Normal telemetry](../../simulator/design_gallery/screenshots/normal-telemetry.png) | Synthetic 108 °C oil, 32 °C intake and 14.2 V, source marked Mock. |
| [Active navigation](../../simulator/design_gallery/screenshots/active-navigation.png) | Right turn at 400 m, without telemetry in this mode. |
| [Active hybrid](../../simulator/design_gallery/screenshots/active-hybrid.png) | Right turn at 400 m above 108 °C oil and 14.2 V. Intake appears in telemetry mode. |
| [Stale telemetry](../../simulator/design_gallery/screenshots/stale-telemetry.png) | The runtime expires all three readings. Dashes and Stale replace them. |
| [Missing telemetry](../../simulator/design_gallery/screenshots/missing-telemetry.png) | Native cold-boot replay after power loss. Measurements start missing and the ECU is offline. |
| [Unsupported oil](../../simulator/design_gallery/screenshots/unsupported-telemetry.png) | Oil is unsupported while intake and voltage remain current. |
| [ECU disconnected](../../simulator/design_gallery/screenshots/ecu-disconnected.png) | ECU-derived fields clear. Independent synthetic 12.6 V remains identified as Battery. Navigation continues. |
| [Phone disconnected](../../simulator/design_gallery/screenshots/phone-disconnected.png) | Turn and distance clear. The phone-offline reason is explicit, while oil and voltage remain current. |
| [Rerouting](../../simulator/design_gallery/screenshots/rerouting.png) | Waiting for new route. No previous maneuver or distance. |
| [Arrival](../../simulator/design_gallery/screenshots/arrived.png) | Destination reached. No active turn or distance. |
| [Combined degraded](../../simulator/design_gallery/screenshots/combined-degraded.png) | Expired telemetry and phone offline coexist. No numeric telemetry value, arrow or distance remains. |
| [Expired guidance](../../simulator/design_gallery/screenshots/stale-navigation.png) | Connected phone and expired guidance. Turn and distance clear. |

### Reproduction and results

Windows x64, Visual Studio 2022 MSVC, Python 3.13.14, Node.js 22.20.0, npm 10.9.3, Playwright 1.65.1, Chromium 159.0.8154.6.

| Command or recorded check | Actual result |
|---|---|
| Native C++ commands in [Phase 1D reproduction](../verification/phases/phase-1d.md#reproduction), with `/W4 /WX` | Fixture built. Telemetry, navigation, recording and application assertion executables all passed. |
| `python simulator/test_render.py` | All 7 production renderer/HTTP regression methods passed, including 168 combinations and three historical SVG files. |
| `npm --prefix simulator test` | All 20 existing Chromium regression cases passed. The existing test launcher owned and stopped its server. |
| `node simulator/design_gallery/capture.js` with screenshot output enabled | 96 faces passed shared-copy, value visibility and circular bounds checks. Checked that Warm minimalist matches the Minimalist digital geometry and uses the instrument palette. Also passed all nine maneuver shapes, roundabout exit, zero and maximum input distance with imperial formatting, Fahrenheit conversion, selection, width calibration arithmetic, 320 px gallery layout and invalid HTTP input. The runner captured 12 comparison sheets and one gallery UI screenshot. |
| Visual inspection | Reviewed the capture matrix and inspected key faces at native size. Compared baseline telemetry and hybrid/degraded evidence with the experimental telemetry, hybrid and ECU-loss sheets. After review, reproduced all sheets with Warm minimalist beside the original faces. |

To repeat the gallery checks and screenshots, install the simulator's pinned Playwright tools if needed. From the repository root:

```sh
npm --prefix simulator ci
cd simulator
npx playwright install chromium
cd ..
GALLERY_SCREENSHOTS=simulator/design_gallery/screenshots node simulator/design_gallery/capture.js
```

On PowerShell set `$env:GALLERY_SCREENSHOTS = 'simulator/design_gallery/screenshots'` and run `node simulator/design_gallery/capture.js`. Set `SIMULATOR_PYTHON` to the Python executable if needed. With no `GALLERY_SCREENSHOTS` variable, the script checks the gallery without writing images. Chromium screenshots capture host fonts and colors. Desktop regression checks do not establish mounted-display readability or rider performance.

## Physical AMOLED validation

Complete V03 USB bring-up first, then use the stationary V08 setup and synthetic fixtures. The enclosure preference is direct access to the Waveshare native touchscreen cover glass, with the original Tripper transparent lens excluded. Reuse of the housing or mount depends on fit and access to the full active surface. Treat weather resistance as unverified until the assembly and perimeter are tested. Review the shortlist in counterbalanced order with the bike stopped and OEM instruments in view. Keep personal routes and identifiers out of the evidence. [Enclosure preference in the PR review](https://github.com/SumedhSankhe/interceptor650-mfd/pull/18#pullrequestreview-6101882996)

- [ ] **Record setup.** Board/revision, rendered commit, font glyph height, active diameter, native cover glass and bezel clearance, mount coordinates and tilt, and the rider's eye-to-panel distance sitting upright and in their normal riding posture. Confirm the OEM speed, RPM and tell-tales remain unobstructed. Repeat at 500/650/800 mm where practical, and at the measured distance.
- [ ] **Day and glare.** Compare overcast/shade, front or oblique sun, and sun behind the rider. Check common head angles, visor up/down and polarized eyewear if worn. Record ambient lux and panel luminance if instruments are available, brightness setting, angle, and which elements wash out. Inspect movement of reflections over the arrow, decimal and quality text.
- [ ] **Night and transitions.** After dark adaptation, sweep from the lowest usable brightness to the owner's preferred level beside the illuminated OEM cluster. Record bloom, loss of fine marks, distracting brightness and contrast in shade-to-sun transitions. Compare day and night palettes under the same ambient condition at matched drive settings, then compare preferred brightness.
- [ ] **Timed recognition while stationary.** First look ahead, then briefly reveal one randomized fixture and return to the forward reference. Speak the first item noticed, then report oil value/unit or maneuver/distance. Use a separate trial for source, Stale versus Missing versus Unsupported, and phone versus ECU loss. Record viewing time, correct responses, repeats, confusions and subjective effort. Start with 0.75 and 1.25 s exposure probes for comparison, then allow a free viewing trial. These are sprint test settings.
- [ ] **Colour-independent and degraded states.** Repeat recognition in a greyscale preview and on the panel. Confirm dashes never read as zero, stale values and old arrows clear at the transition, battery voltage remains distinguishable during ECU loss, rerouting cannot be mistaken for a turn, and arrival cannot be mistaken for navigation failure.
- [ ] **Perimeter sealing.** Inspect the bezel-to-cover-glass joint, the housing seams and cable entry. Document gasket or seal design, fit and a suitable ingress verification method. Treat sealing evidence separately from whether the touchscreen registers a wet touch.
- [ ] **Gloves and wet touch.** With a separate single-target probe, record first-touch success, retries, false/missed touches and time for bare hands, summer and insulated gloves at the actual reach. Repeat on the moistened native cover glass only with a setup qualified for that exposure. Observe whether water, vibration or proximity to the rim generates false input. Record glove types, surface condition and any change in grip or reach. Keep the riding faces display-only during this evaluation.
- [ ] **Decision and evidence.** Record per concept, distance, lighting and task the setup, first-glance accuracy, numeric/arrow confusions, stated preference and reason. Treat wrong direction, wrong units, healthy/degraded confusion and obscured OEM instruments as blockers for that candidate. Repeat after adjusting type, spacing, mount or brightness. Add stationary evidence to the relevant verification record and issue before deciding. Use the repository's separate V11 release gate for any road work.
