# Startup animation, turned in advance

Bench variant `live-startup` (`MFD_STARTUP_TURNED`, default off), development board, 2026-12-30.

With the 60 degree housing rotation the startup animation could not keep its 60 frames/s: LVGL redrew each frame's bounding boxes (about
70,000 pixels) and every frame was then rotated. Here the 150 approved frames are rotated on the PC with the board's own filter, and the
board sends only the 32 x 12 pixel tiles that changed, without LVGL. At most 13,150 pixels change in a frame.

| | Before (one boot) | Turned (two boots) |
|---|---|---|
| Frames drawn | 86 of 150 (64 dropped) | all 150, of which 19 change nothing |
| Late frames / schedule slip | 52 / 1.00 s | 0 / 0 |
| Time to show a frame | about 45 ms in the busy part | 7.8 ms mean, 12.1 ms longest |
| Longest gap between moving frames | not measured | 19.4 ms |
| Ribbon frames in 0.9 s | 30, longest refresh 95 ms | 55, longest gap 27 ms |
| Whole startup | 4.86 s | 3.78 s |
| Asset | 1,015,082 B | 1,044,708 B |

"Before" is `live-pictures` at the same commit. The startup is shorter because the schedule no longer slips; the animation's own length is unchanged.

- **Frames:** `turn.py` makes the asset; `verify_turned.py` checks all 150 frames against the C++ rotation of `approved.bin`. They match exactly.
- **Ribbon:** the dashboard is drawn unseen while the last frame is held (86 ms), and the strips slide over a turned copy of it
  (`mfd/ribbon_turned.hpp`, host test). Strip edges are placed to the nearest pixel, not blended.
- **Angle:** the asset is right for 60 degrees only. Another angle needs `turn.py --degrees` and the build check changed.
- **Memory:** one more 434 KB buffer in PSRAM during the hold and the ribbon, freed afterwards.
- **Not checked:** the fallback when that memory is missing; the bike's board.

To remake the asset: `python firmware/virtual/startup75/turn.py --zopfli 5 --output firmware/virtual/startup75/startup_animation.turned.bin`

## Crashes seen while testing

Two interrupt-watchdog resets on `live-startup` on 2026-12-30 (`CD00365`, `CD00366`), the first between about 7 and 10 s after a start, after the
animation had ended. Both dumps: `InterruptWDTTimoutCPU0`, `task=btController`, stopped in the level-1 interrupt entry (`_xt_lowint1`), called
from the Bluetooth controller's `r_rwbtdm_isr_wrapper_hack` (`CD00366` decoded in full, `CD00365` has the same return address). `CD00313`, from an
image before this change, has the same cause and task and also stopped at that point. This is the pattern of issue 165, whose cause is open.

Afterwards 20 restarts of each image, 13 s each: 0 resets with `live-startup`, 0 with `live-pictures`. That does not show the rates are equal:
the resets are too rare for 20 starts to tell them apart.

Then one start of each image, left running for 3600 s with the console recorded (2026-12-30 to 2026-12-31, on the bench, `live-startup` first):

| | `live-startup` | `live-pictures` |
|---|---|---|
| Resets | 0 | 0 |
| Phone link | up from about 90 s, 0 disconnects | up from the first report (7 s), 0 disconnects |
| OBD link | down throughout | down throughout |
| Pictures screen open from | 1018 s | 925 s |
| Lowest free internal heap | 47,108 B | 46,672 B |

Neither image reset, so the two resets above were not reproduced and their cause is still open. One hour each does not show the rates are equal,
and with no OBD link this was not the load of a ride.
