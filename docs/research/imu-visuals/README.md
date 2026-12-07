# IMU display concepts (design only)

**2026-12-06 · design exercise on top of #153 · no firmware, no build option, no board touched · every value drawn is illustrative**

Seven ways (plus six variants of the seventh) the QMI8658 motion data could appear on the gen3 display, drawn at the panel's size so the owner can choose before anything is built. Open [gallery.html](gallery.html) for all of them at 1:1 and at 1.43 in.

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
| 7 | **Attitude horizon with g tape (HUD)** (`hud-*`), the owner's pick to develop | concept 5 plus an aircraft-HUD style vertical g tape on the right: thin scale, filled bar, pointer, readout below, small peak marker | roll and pitch as concept 5, plus longitudinal acceleration with gravity removed (or load factor) | level cruise, hard braking with slight nose-down, corner exit (left 30°, +0.3 g), load-factor alternative, sensor missing |

### Concept 7: which g the tape shows

- **Default, `LON` (states cruise, braking, exit, missing):** longitudinal g, zero at the centre, acceleration up, braking down, scale ±1 g. A filled bar from zero plus a pointer give the value, the readout sits under the bar, and a small triangle on the right of the tape marks the peak (peak braking −0.80 g here). It adds information the horizon and lean readout do not have.
- **Alternative, `LOAD` (state `hud-load`):** the aircraft-style load factor, centred on 1.0 with a 0.5 to 1.5 scale. In a steady turn it equals 1/cos(lean) (1.15 at 30°), so it repeats the lean readout; it is drawn only so the two can be compared. The peak triangle (1.30) is the same idea as the lean peaks.
- The tape is short (±84 px) and set at x = 396 so it stays inside the round mask. The roll scale is drawn only near the top in this concept so it never meets the tape; concept 5 is unchanged. The horizon line does cross the tape, as a HUD's does. Positions of everything and the two g conventions are open design choices. It depends on fusion and mounting calibration like concept 5 (and needs gravity removed for g). The clock is not shown, as in 5.

### Concept 7 variants, 7a to 7f (`hud7a-*` to `hud7f-*`)

The owner asked for more options on the same idea. Every variant draws the same three states (level cruise at about 0 g; hard braking at about −0.8 g, nose down; corner exit, left 30°, about +0.3 g), uses the longitudinal `LON` g (acceleration up or right, braking down or left), and obeys one rule: **the horizon never crosses a g scale or a number**, by clipping, a backing plate or placement. The gallery opens with a comparison grid (rows variants, columns states). Concept 7 is kept as drawn for comparison. All values are illustrative; all need fusion and mounting calibration; labels are placeholders.

| Variant | Idea | Trade-off |
|---|---|---|
| 7a Curved rim tape | g scale is an arc on the right of the rim, pointer and bar slide along it; horizon in an inner disc | cleanest separation, gauge-like; smaller horizon (r 172 of 233) and roll scale loses its 45° ticks |
| 7b Centre ladder | black capsule over the horizon centre with the bike mark and a short vertical g ladder | all in one glance at the centre; hides the horizon centre and pitch ladder, small ladder |
| 7c Split frame | horizon in a rounded window above, horizontal g bar below (braking left), readouts in a lower band | no overlap by construction, biggest numbers; window is about 55 % of the circle, no roll scale |
| 7d Minimal HUD | horizon and roll scale only; stems on the bike-mark wings rise for acceleration and hang for braking, one small number | calmest, least ink; stem length is less precise than a scale |
| 7e Bold readout | very large g number, thin bar, dimmed horizon in a lower band | best at a glance for g; attitude becomes secondary (a strip) |
| 7f Left panel tape | concept 7 mirrored to the left, scale and readout on an opaque panel | closest to an aircraft HUD; a hard block on the left hides part of the horizon |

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

Last run: 2026-12-06 (after the concept 7 update), Python 3.13, Microsoft Edge on Windows 11; 41 PNGs, all 466 × 466.

## Licence

Apache-2.0 like the rest of the repository. No third-party files were added: the fonts are used by name from the system and are not bundled, so `NOTICE` is unchanged.
