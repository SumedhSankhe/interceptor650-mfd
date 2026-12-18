# MFD display design language, second generation

**2026-12-02 · desk design exploration under Epic A (#50), issue #3 · not implemented, not run on hardware**

> **Superseded in part, 2026-12-03.** The [third-generation record](mfd-hmi-gen3.md) replaces this record's layouts for every mode, its rotation rules and its oil chips, shows RPM as a number, and adds a Speed and RPM mode. Palettes, the clock and the unavailable-value rules here still apply.

This record sets out one rider-facing design language for the 466 × 466 AMOLED, grounded in what the motorcycle actually reports ([on-bike discovery, 2026-12-02 UTC](../verification/obd/vgate-bench.md#on-bike-pid-discovery-results-2026-12-02-utc)). It follows the [first design sprint](mfd-ui-ux-sprint.md) and the [physical three-face comparison](../verification/display/physical-mfd.md).

It is a design record only. No firmware, renderer, provider, reducer or simulator code changed. Nothing here has been drawn by LVGL or seen on the panel, so it establishes no readability, timing or memory result. The existing Cool minimalist, Warm minimalist and Instrument-inspired prototypes are untouched and remain available for comparison.

## How to read this record

Three kinds of statement are kept apart:

- **Owner decision**: stated by the owner on 2026-12-02 during review.
- **Proposal**: drawn by the designer and not yet accepted or rejected.
- **Provisional**: a placeholder value used so a layout could be judged. It is not a validated limit.

The owner reviewed the designs on a private design canvas. The [render gallery](mfd-hmi-gen2/gallery.html) in this repository redraws them from the same tokens as a standalone page, and the images under [Renders](#renders) are captures of it. They are browser drawings in Arial, which is metric-compatible with the Liberation Sans the firmware embeds. They are not photographs of the panel.

## Owner decisions (2026-12-02)

| Topic | Decision |
|---|---|
| Direction | One face only: Warm minimalist. Two other explorations (an oil-temperature perimeter band, and a cool palette with a link-health ring) were dropped. |
| Reference palette | Night. Day is unresolved; a paper-ground day palette "looks alright" and will be revisited after testing on the board. |
| Voltage label | The reading is battery voltage and is labelled BATTERY, not ADAPTER. |
| Vertical swipe | Changes mode. |
| Telemetry pages | Rotate automatically. No manual paging. |
| Dwell | 10 s on every telemetry page. |
| Rotation hold | While an oil warning or a lost link is showing, rotation holds on the Oil page and resumes when it clears. An out-of-range battery does not hold the rotation. |
| Position marks | Page dots and a mode rail were drawn and removed. The swipe layout is known to the rider. Skipped for now; revisit only if someone else needs to learn it. |
| Trouble codes | Shown in the UI as their own mode on the vertical swipe, present in the cycle only while codes exist. |
| Battery accuracy mark (later on 2026-12-02) | No tilde. BATTERY shows the corrected value plainly ([ADR-016](../adr/README.md), amended). |
| Rotation hold conditions (later on 2026-12-02) | Hold on the Oil page while oil is above the hot edge, the adapter is not linked, or the ECU is stale. Cold oil does not hold. |
| Permanent codes (later on 2026-12-02) | Mode `0A` codes are listed with `PERMANENT` beside them, alongside `STORED` and `PENDING`. |
| Themes (later on 2026-12-02) | Both night and day (paper ground) ship in the flashed image. Night runs 17:00–07:00 local time, day 07:00–17:00, switched automatically by the rider clock; both times are settings. No manual switch: the horizontal swipe does nothing. |
| Time source (later on 2026-12-02) | The flashed image includes phone time over Bluetooth (Current Time Service) alongside the adapter link, so the schedule has a trusted clock after power loss. |
| Earlier faces (later on 2026-12-02) | Cool minimalist, Warm minimalist and Instrument-inspired stay in the repository as source only. No flashed image and no CI variant builds them. |
| Open proposals (later on 2026-12-02) | The first port uses every proposal below as drawn, each as an easily changed setting, night palette only. They stay proposals until seen on the panel. |
| Value colour | Battery, with the engine running: an alert colour below 12.5 V or above 15 V, green otherwise. Oil temperature uses colour in place of the words HOT and COLD. |

## Proposals awaiting a decision

- The vertical cycle order: Telemetry, Hybrid, Navigation, then Codes when any exist, wrapping. Returning to Telemetry restarts the rotation at Oil.
- ~~Horizontal swipe switches between night and day.~~ Superseded: the theme follows the clock schedule and the horizontal swipe does nothing (owner, 2026-12-02).
- Taps do nothing on any screen.
- Which metrics sit on telemetry pages 2 and 3 (listed below as drawn).
- The night ground moves from `#080706` to `#000000`, so unlit AMOLED pixels hide the panel edge.
- Black ground as the day default, with paper ground as the candidate to try outdoors.
- A count pill in the footer of the other screens while trouble codes exist.
- In-range oil temperature drawn green. This puts a green 132 px numeral on the main screen; keeping in-range oil neutral and colouring only cold and hot is the alternative.
- Label wording throughout is placeholder. The owner intends to redo all labels.

## Telemetry basis

| Use on the display | Source | Status |
|---|---|---|
| Oil temperature, primary reading | ECU `015C` | Confirmed on the motorcycle |
| Intake air temperature | ECU `010F` | Confirmed |
| Engine state (running or stopped) | ECU `010C` | Confirmed. RPM is not shown as a number; the stock tachometer remains the rev counter. |
| Battery voltage | Adapter `ATRV` | Available. Shown as `ATRV + 1.0 V` ([ADR-016](../adr/README.md), decided 2026-12-02); an on-bike ±0.2 V check against a meter at the battery is still to run. |
| Rider clock | RTC set from iPhone CTS | Bench demonstrated |
| Load, throttle, manifold pressure, ignition advance, fuel trims | ECU `0104`, `0111`, `010B`, `010E`, `0106`, `0107` | Confirmed. Drawn on telemetry pages 2 and 3. |
| Vehicle speed | ECU `010D` | Confirmed, not shown. It duplicates the stock speedometer. |
| ECU voltage, coolant, fuel level, run time | `0142`, `0105`, `012F`, `011F` | Unsupported. No slot is reserved. |
| Trouble codes | Not yet read | Reading stored or pending codes has not been attempted on this motorcycle. |

## Screens

| Mode | Screens | Content |
|---|---|---|
| Telemetry | Oil | Oil temperature as the hero; intake and battery below |
| | Engine | Load, throttle position, manifold pressure |
| | Fuel and ignition | Ignition advance, short-term trim, long-term trim |
| Hybrid | One | Next turn and distance; oil and battery below |
| Navigation | One | Next turn and distance; telemetry appears only by exception |
| Codes | One, only while codes exist | Trouble codes with STORED, PENDING or PERMANENT beside each |

## Renders

Each tile is the 466 × 466 panel at actual pixel size; open an image for full resolution. The thin ring marks the panel edge in the gallery only and is not part of the face. Captions say whether a tile's values are RECORDED on the motorcycle, ILLUSTRATIVE, or MOCK navigation.

**Night, the reference palette**

![Night: the five screens](mfd-hmi-gen2/night-screens.png)

![Night: data quality and failure states](mfd-hmi-gen2/night-states.png)

![Night: trouble codes](mfd-hmi-gen2/night-codes.png)

![Night: value colour](mfd-hmi-gen2/night-colour.png)

**Day candidate, black ground**

![Day on black: the five screens](mfd-hmi-gen2/day-black-screens.png)

![Day on black: failure states](mfd-hmi-gen2/day-black-states.png)

![Day on black: value colour](mfd-hmi-gen2/day-black-colour.png)

**Day candidate, paper ground**

![Day on paper: the five screens](mfd-hmi-gen2/day-paper-screens.png)

![Day on paper: failure states](mfd-hmi-gen2/day-paper-states.png)

![Day on paper: value colour](mfd-hmi-gen2/day-paper-colour.png)

To redraw them, open `docs/research/mfd-hmi-gen2/gallery.html` in a browser; it needs no build step and no network. Add `?sheet=night-screens` (or another sheet id from the file) to show one sheet. The images were captured on 2026-12-02 with headless Microsoft Edge on Windows at 2490 px wide and device scale 1.

## Layout

Coordinates are CSS pixels from the top left of the 466 × 466 panel. `top` is the top of the line box, not the text baseline; translate with the actual LVGL font metrics. Text is centred on `x = 233` unless a column is given. Everything is Arimo bold in the drawings. Keep meaningful content inside radius 226, as in the first sprint.

| Slot | Top | Size | Notes |
|---|---:|---|---|
| Clock | 42 | 30 px | Every screen, same place. `--:--` until a trusted time exists. 24-hour as drawn. |
| Label | 90 | 22 px, 3 px tracking | Names the hero and carries its unit (`OIL °C`), so the numeral stands alone. |
| Hero numeral | 112 | 132 px | Oil temperature on the Oil page. |
| Exception slot | 258 | 23 px, 2 px tracking | Empty when all is well. |
| Lower pair, labels | 306 | 19 px, 2 px tracking | Columns `x = 61…233` and `233…405`. |
| Lower pair, values | 328 | 44 px | Units ride with the value. |
| Lower pair, notes | 378 | 17 px | Only when a reading is degraded. |
| List title | 90 | 22 px | Engine, Fuel and ignition, Codes. |
| List rows | 124, then every 62 | 21 px label, 44 px value | Three rows, `x = 76…390`, label left and value right. |
| List exception slot | 322 | 23 px | |
| Navigation arrow | 84 | 130 px box at `x = 168` | Stroke about 17 px. |
| Navigation distance, caption | 220, 308 | 76 px, 24 px | |
| Navigation exception slot | 354 | 23 px | |
| Hybrid arrow | 82 | 92 px box at `x = 187` | Stroke about 13 px. |
| Hybrid distance, caption | 174, 246 | 62 px, 21 px | |
| No-guidance headline, reason | 166, 226 (Navigation); 136, 190 (Hybrid) | 42 and 23 px; 38 and 21 px | Replaces the arrow, distance and caption together. |
| Code count pill | 402 | 16 px, outlined | Hidden on the Codes screen. |
| Mock-navigation label | 416, or 432 with the pill | 14 px | Diagnostic builds only. |

Nothing a rider must read is under 17 px. The firmware's embedded display fonts carry small glyph sets at fixed sizes, so a port needs glyph coverage checked for the status words, the tilde and the code strings.

## Palettes

Contrast is sRGB arithmetic against the ground, `(Llighter + 0.05) / (Ldarker + 0.05)`. It is not a measurement and says nothing about sunlight.

| Token | Night (reference) | Day, black ground | Day, paper ground |
|---|---|---|---|
| Ground | `#000000` | `#000000` | `#F2E8D5` |
| Primary | `#EFD2AA` · 14.47 | `#FFF8E8` · 19.84 | `#17140F` · 15.11 |
| Secondary | `#C09C77` · 8.26 | `#E8DCC0` · 15.43 | `#54483A` · 7.31 |
| Accent (maneuver arrow) | `#E49C62` · 9.23 | `#FFB056` · 11.60 | `#8F4308` · 5.81 |
| In range | `#9CCB7A` · 11.24 | `#A8E07E` · 13.63 | `#2F6B1F` · 5.33 |
| Alert | `#FF7A4D` · 8.14 | `#FF6B3D` · 7.42 | `#B3261E` · 5.38 |
| Cold | `#7FB8E6` · 9.90 | `#8CC8FF` · 11.82 | `#1F5C99` · 5.67 |
| Warning chip, fill and text | `#E49C62` on it `#000000` | `#FFB056`, `#000000` | `#17140F`, `#F2E8D5` |

The night and day-black primaries, secondaries and accents derive from the first sprint's warm tokens. Day on black keeps the night identity and the lowest power and heat, but depends on the panel out-shining its own reflections. Day on paper is dark on light, which lights every pixel: more power, more heat, more burn-in exposure, and glare at dusk. Which day palette works can only be judged on the panel outdoors.

## Value colour

| Reading | Condition | Colour |
|---|---|---|
| Battery | Engine running, 12.5 V to 15 V | In range (green) |
| Battery | Engine running, below 12.5 V or above 15 V | Alert |
| Battery | Engine stopped, or engine state unknown | Neutral (primary) |
| Oil | Below the cold edge | Cold (blue) |
| Oil | Between the edges | In range (green), a proposal |
| Oil | Above the hot edge | Alert |
| Any | Unavailable | Neutral dash |

Points to carry into any implementation:

- **The battery limits are the owner's, for true battery voltage.** They apply to the corrected value (`ATRV + 1.0 V`, ADR-016), never to raw `ATRV`, which reads about 1 V low.
- **The oil edges are provisional.** The drawings use 60 °C and 120 °C so the colours could be judged. No validated oil temperature limit is on record. They must not ship as limits without reference-instrument comparison under #6.
- **State rests on hue alone.** This replaces the first sprint's rule of conveying state by text and shape, by owner direction, to save space. Battery low and high share one alert colour; the number tells them apart. Red and green are the pair most often confused in colour-vision deficiency.
- **Engine stopped does not alarm.** The recorded key-on reading of 10.8 V stays neutral.

## State language

| State | Presentation |
|---|---|
| Normal | Values only. No source or quality word under a healthy reading. |
| Ignition on, engine stopped | `ENGINE OFF` in the exception slot. Derived from a fresh RPM of zero. Battery neutral. |
| Cold or hot oil | Colour of the oil value on the Oil and Hybrid screens. On screens that do not show oil (Engine, Fuel and ignition, Navigation), a filled chip reads `OIL HOT` with the value. |
| ECU stale | Oil and intake become a dash; `ECU STALE` in the slot. Battery voltage stays, because `ATRV` does not depend on the ECU answering. |
| Adapter disconnected | Oil, intake and battery become a dash; `NO ADAPTER`. Navigation continues. |
| Unsupported metric | A dash and `UNSUPPORTED`. |
| Battery accuracy | No mark (owner, 2026-12-02). The renders drawn before that decision show a tilde (`~13.2V`). |
| Navigation unavailable | Arrow, distance and caption clear together; `No guidance`, `No active route`. |
| Phone disconnected | The same, with `Phone offline`, `Navigation unavailable`. Telemetry is unaffected. |
| Unknown time | `--:--`. |

An unavailable reading is always a dash. It is never zero and never the last value.

## Trouble codes

- **Mode.** Codes are a fourth mode on the vertical swipe, in the cycle only while codes exist.
- **Content.** Each row is a code with `STORED` or `PENDING` beside it. With more codes than fit, two are listed and the rest are counted.
- **Unknown.** With the ECU stale the screen shows a dash, never `NONE`, and the count pill is hidden because the count cannot be trusted.
- **Read-only.** The interface lists codes and offers no way to clear them. Clearing codes is an ECU write and is outside this project's rules.
- **Relation to the stock lamp.** The pill supplements the stock warning lamp and does not replace it. A count is not a judgement of severity.
- **Unverified.** Reading codes has not been attempted on this motorcycle. The codes in the drawings are illustrative generic codes, not readings. The firmware reads stored, pending and permanent codes read-only since PR #71 (ADR-017); no on-bike read has run yet.

## What carried over from the earlier faces

| Earlier face | Kept | Dropped, and why |
|---|---|---|
| Warm and Cool minimalist | The geometry and the 132 px hero | The source word under every healthy value: it carried no news |
| Instrument-inspired | The warm palette | Ticks and arcs: they looked like a scale but only meant "available", and measured 76 ms a refresh against 50 ms on the board |
| Technical digital | Name-and-value rows, for the list screens | Three equal rows as the main face: no primary reading |
| Baseline simulator face | Honest missing values, explicit units | 13 px annotations (4 to 7 arcminutes at 500 to 800 mm) and the filled navy ground |

The dropped band exploration raised a question worth keeping: showing oil temperature both as a band and as a numeral is redundant on the telemetry screen. A band would only earn its place if the centre showed something else, and any zoned band is a claim about safe temperature that needs validated limits first.

## Data in the drawings

- **Recorded.** The "ignition on, engine stopped" and "cold engine" renders, and the Engine and Fuel and ignition pages, use the on-bike readings of 2026-12-02 UTC (17:55:21Z key on; 17:57:11Z idle).
- **Illustrative.** The normal (96 °C, 13.2 V), hot (128 °C), low-battery (12.1 V) and high-battery (15.3 V) values, the unsupported-oil case, and all trouble codes.
- **Mock.** All navigation data.

## Not established

- Readability at the mounted distance, in sun, at night, or beside the stock instruments.
- Either day palette on the panel.
- LVGL refresh time, memory use or font coverage for this layout.
- Glove or wet-glass operation of the swipes.
- Validated oil temperature limits, and the battery voltage correction.
- Whether this ECU returns trouble codes to the adapter.

The [physical validation checklist](mfd-ui-ux-sprint.md#physical-amoled-validation) from the first sprint still applies. Its colour-independence check now needs the owner's explicit acceptance, since this design language relies on hue for range.
