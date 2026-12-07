# IMU display concepts (design only)

**2026-12-06 · design exercise on top of #153 · no firmware, no build option, no board touched · every value drawn is illustrative**

Six ways the QMI8658 motion data could appear on the gen3 display, drawn at the panel's size so the owner can choose before anything is built. Open [gallery.html](gallery.html) for all of them at 1:1 and at 1.43 in.

## What this is not

- Not firmware and not LVGL. Nothing here has been drawn on the panel.
- Not measurements. The numbers (lean 38°, braking 0.86 g, pitch +21° and so on) are invented to fill the layouts. None comes from a ride log; no ride log with IMU data exists in the repository yet.
- Not working today. **Lean, pitch and g-force from the raw sensor need sensor fusion and a mounting calibration that do not exist.** The raw log holds accelerometer and gyro counts in the sensor's own frame (`sensor_frame,mounting_not_calibrated`).
- Labels and tile text are placeholders the owner will redo.

## Panel and mask: what was confirmed, and from where

| Fact | Source |
|---|---|
| 466 × 466 px | `EXAMPLE_LCD_H_RES` in `firmware/waveshare/main/panel.c`; Waveshare product page (docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43), read 2026-12-06: "Display Size 1.43 inch, Display Resolution 466 × 466" |
| Visible area is a circle | The gen3 gallery masks every face to a circle (`border-radius: 50%`) with a 1 px edge ring; [mfd-ui-ux-sprint.md](../mfd-ui-ux-sprint.md) speaks of the "circular viewport" and a "36 mm panel"; [verification-physical-mfd.md](../../verification-physical-mfd.md) records photographs where labels "fit inside the circle". **Not confirmed from the vendor page:** its text gives the size and resolution but I found no wording about a round panel, and no active-area diameter. The circle is the inscribed circle of the 466 px square, as in gen3. |
| 1.43 in is the circle's diameter | 1.43 in = 36.3 mm, matching the 36 mm panel in the sprint record. The brief said "diagonal"; a round panel has no diagonal, so 466 px across is taken as 1.43 in (about 326 px per inch). If the owner's unit differs, the physical-size images need rescaling. |

In every image the face is clipped to that circle and a thin ring (`#4A4A44`) marks the edge, in the images only, as in gen3. Content stays inside the rim ring used by gen3 (radius 199 to 221).

## Style

Gen3 night palette (taken from `docs/research/mfd-hmi-gen3/gallery.html`), true-black ground, Arial and Arial Black standing in for Liberation Sans Bold and Orbitron Black, as the gen3 gallery does. The rim uses gen3's segment language. Day palette not drawn. The motion views leave out the clock to make room; the two that carry the gen3 layout (summary, hybrid) keep it. Two colours are placeholders, not limits: the lean zone starting at 45° (`LEAN_ZONE`) and the wheelie colour at +15° (`PITCH_ZONE`).

## Concepts

| # | Concept | What it shows | Data it needs | States drawn |
|---|---|---|---|---|
| 1 | **Lean with peak memory** (`lean-*`) | 5° rim segments over ±60°, big live angle, peak tick and value per side | roll angle; per-side peak kept for the ride | rest, hard left, right past the zone, sensor missing |
| 2 | **G-meter with trail** (`gmeter-*`) | friction circle (0.5 g, 1 g), fading trail, peak braking and acceleration | longitudinal and lateral acceleration with gravity removed; per-ride peaks | rest, hard braking, corner exit |
| 3 | **Pitch** (`pitch-*`) | side-view line art on a ground line, angle, peak dive and lift. The drawn tilt is exaggerated 2× up to 10° (schematic); the numeral is the true value. Dive tilts the body on fixed wheels; nose-up beyond 8° pivots the whole bike on the rear tyre | pitch angle (sign depends on mounting) | level, braking dive, wheelie |
| 4 | **Ride summary** (`summary-*`) | after the ride: max lean L and R, max braking g, max acceleration g, ride time | peaks stored over the whole ride | after a ride, no data (dashes) |
| 5 | **Calm attitude horizon** (`attitude-*`) | dim horizon, roll scale on the rim, fixed bike mark, small readout | roll and pitch | level, left lean with slight dive, sensor missing |
| 6 | **Speed and RPM with lean** (`hybrid-*`) | gen3 Speed and RPM face; lean needle with peak ticks replaces the charge meter | roll angle, plus the existing speed and RPM | upright cruise, left corner, lean missing |

A HUD-style combined attitude and g display was explored on 2026-12-06 and rejected by the owner.

### Lean and longitudinal g together, concepts 8a to 8f (`c8a-*` to `c8f-*`)

The owner asked for one display showing lean and braking/acceleration together, without HUD symbology (no horizon, pitch ladder or flight-path marks). Each of the six draws the same three states: level cruise at about 0 g; hard braking at about −0.8 g, upright; corner exit, left 30°, about +0.3 g. Peaks drawn in every state, all illustrative: lean 47 L / 41 R, braking 0.86 g, acceleration 0.38 g. No line crosses a number. The gallery opens with a comparison grid. All need roll and longitudinal acceleration with gravity removed, so fusion and mounting calibration, which do not exist yet; labels are placeholders.

| Concept | Idea | Trade-off |
|---|---|---|
| 8a Two rim arcs | left lean on the left arc, right on the right, g as a bottom arc; big lean number, g below | gen3 rim language, both axes at the rim; arcs are short, so fine values rely on the numbers |
| 8b Rear-view bike | rider-and-bike silhouette from behind tilts with lean; peak and scale ticks around it; g bar under the tyre | most intuitive picture of lean; simplified art, takes space, numbers shrink to a bottom row |
| 8c Lean ring and friction dot | full lean ring around a small friction circle; lateral dot position is tan(lean), a steady-turn estimate, not a measurement | joins concepts 1 and 2; the lateral part is derived, the dot is small |
| 8d Typographic | two large numbers with a thin bar under each and peak ticks | calmest, largest numbers; least graphic, rate of change harder to see |
| 8e Tacho sweep | lean needle over the top half, g needle over the bottom, numbers in the hub | classic instrument feel; slim needles, smaller numbers, two needles from one pivot |
| 8f Concentric segments | outer segmented ring for lean, inner for g, coloured by magnitude, numbers in the centre | rich at a glance, pure gen3 segments; the two rings look alike and need colour and labels |

Where a value is unavailable the faces use the gen3 rule: a dash, not a zero. Concept 6 trades away the charge meter the owner chose for the Speed and RPM face; that is a cost of the idea, not a decision.

## Open dependencies (none of these exist yet)

1. **Sensor fusion.** Roll, pitch and linear acceleration need the gyro and accelerometer combined and gravity removed. Nothing in `imu.hpp` or the log does this. The gyro bias is about 0.2 to 1 dps and differs by pose and temperature ([verification-imu.md](../../verification-imu.md)); how that behaves over a ride is unknown.
2. **Mounting calibration.** The sensor frame is not the motorcycle frame. With the screen up the board reads az ≈ −1.02 g, so +Z points out of the back; which board edge X and Y point to was not recorded. The mounting on the bike decides every sign and axis here (which way is left lean, nose-up, braking). The g-meter convention drawn (dot toward the vehicle's acceleration: braking down, left cornering left) is a design choice to confirm.
3. **Time axis.** Use the measured 110.80 sample sets/s, not the configured 125 Hz.
4. **Peak memory** needs a rule for when it resets (ignition, ride start, button) and where it is stored. Not designed.
5. **Rider legibility** at riding distance, in sun, and the vibration level on a real mount are untested; these are pictures.
6. **Colour thresholds** (45° lean, +15° pitch) are placeholders with no source.

## Reproducing the images

```powershell
python docs/research/imu-visuals/render.py
```

`render.py` writes `svg/`, `png/` and `gallery.html`, and takes PNGs with headless Microsoft Edge (or Chrome; `--browser PATH` or `MFD_BROWSER` to choose) at device scale 1, then checks every PNG is 466 × 466. `--no-png` skips the capture. It needs no packages. Text relies on Arial and Arial Black being installed (Windows); on another system the fallback fonts change the metrics, so re-check the layouts. The illustrative values are all in the `CONCEPTS` table at the bottom of the script.

Last run: 2026-12-06, Python 3.13, Microsoft Edge on Windows 11; 36 PNGs, all 466 × 466.

## Licence

Apache-2.0 like the rest of the repository. No third-party files were added: the fonts are used by name from the system and are not bundled, so `NOTICE` is unchanged.
