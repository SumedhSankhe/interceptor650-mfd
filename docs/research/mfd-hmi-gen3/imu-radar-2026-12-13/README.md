# IMU radar renders (2026-12-13)

Host renders of the Radar mode (`tools/render/render.sh`, LVGL 8.3.11, the face's own code, fonts and palettes). A mock-up, not a photograph of the panel: no rotation, no SH8601, clock fixed at 10:42.

Every motion is a **synthetic** stream from `firmware/test/radar_sim.hpp` (a rigid body with a coordinated turn, the gyro bias and noise measured on 2026-12-06) pushed through the real chain: raw counts, the axis rotation by `MFD_DISPLAY_ROTATION_DEG`, the tilt calibration, fusion, peaks, trail and envelope. It is not a measurement of a bike and the lean figures are the simulator's (its full-ride scene overshoots its nominal amplitude). Wording and ranges are placeholders. This set is of the enlarged layout without the clock, with the side numbers turned (2026-12-14).

| File | Scene |
|---|---|
| `radar-no-imu.png` | no sample yet: dashes, `NO IMU` |
| `radar-upright.png` | straight and upright, calibrated |
| `radar-lean-right-30.png` | steady 30 degree right-hand corner, 1.8 s after rolling in (trail from upright) |
| `radar-hard-braking.png` | 0.72 g braking past the red threshold (0.6 g): dot and braking peak in the alert colour, after a ride of leans |
| `radar-acceleration.png` | 0.45 g out of a left lean |
| `radar-full-envelope.png` | a long ride of mixed leans, braking and acceleration: the peak envelope with its body; lean peaks past the threshold in the alert colour |
| `radar-day-palette.png` | the same ride, day palette |
| `radar-alert-message.png` | a WhatsApp message over the radar: the takeover, as on Telemetry |
| `radar-after-alert.png` | the alert has run out: the radar scene is rebuilt |
| `radar-uncalibrated.png` | no tilt calibration: works, shows nothing extra |
| `radar-stale.png` | the data stopped for more than 500 ms: `NO DATA` |

`render-log.txt` is the harness output for the whole run (every scene, all `layout_conflicts=0` except the unchanged `maintenance-qr` of the image-cleanup record), and the `RADAR_COST` lines: wall time of a full draw and of one 100 ms tick on the host (x86 under Docker, not the board) and the screen share the tick flushed.
