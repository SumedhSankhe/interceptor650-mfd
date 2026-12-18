# ECU map fit: what the first ride shows about the factory calibration (issue #127)

Date: 2026-12-05 (analysis of the 2026-12-03 ride). Status: measurements and a first reading. No firmware is judged or changed by this note; nothing here is a tuning recommendation.

Measurements, interpretation and the list of what cannot be concluded are kept in separate sections. Interpretation is hypothesis unless it says otherwise.

## Setting (owner facts, 2026-12-05)

- The ECU (Bosch ME17.9.71, CAN 11-bit 500 kbit/s, responder `7E8`) runs its **factory maps**, never modified.
- Mechanical changes: a high-flow air filter, NGK spark plugs and a slip-on exhaust.
- No extra hardware: no wideband O2 sensor.
- Read-only diagnostics only.

## Method

- Source: `docs/evidence/2026-12-03-ride/20261203T203131Z-bike.log.gz`, the `OBD param ... q=valid ... raw=<hex>` lines (18,435 lines, one OBD link throughout; 59.6 min of RPM samples, 3,542 with the engine running).
- Script: [`tools/obd/map_fit.py`](../../tools/obd/map_fit.py) (tests: `tools/obd/test_map_fit.py`). Reproduce with:

  ```sh
  python3 tools/obd/map_fit.py docs/evidence/2026-12-03-ride/20261203T203131Z-bike.log.gz
  ```

- Each PID is decoded from its raw bytes with the SAE J1979 formulas the firmware uses. Quality `valid` only.
- The PIDs were polled on different intervals in this ride: RPM, oil, IAT about 1 s; MAP, load, throttle, speed, timing about 3 s; the four fuel trims every 10 s; `0103` (fuel system status) once a minute. A trim sample is paired with the nearest RPM, MAP, load, IAT and throttle sample within 1.5 s (RPM, IAT, oil) or 4 s (the 3 s PIDs). Coverage and timing tables use one row per MAP sample (3 s). Cells show the sample count so thin cells are visible; in a cell `(n)` is a sample count, and the coverage table is in seconds.
- Engine running means RPM >= 400. Bins: RPM 0/1200/1600/2000/2500/3000/4000/5000, MAP 30 to 90 kPa in 10 kPa steps. Bank 1 and bank 2 are as the ECU labels them; which cylinder is which bank is unknown.

## Measurements

The tables below are the unedited output of the script on the log above (headings demoted).

#### Samples

| PID | valid samples |
|---|---|
| 0103 | 60 |
| 0104 | 1192 |
| 0106 | 358 |
| 0107 | 357 |
| 0108 | 357 |
| 0109 | 357 |
| 010B | 1193 |
| 010C | 3580 |
| 010D | 1193 |
| 010E | 1192 |
| 010F | 3579 |
| 0111 | 1193 |
| 015C | 3580 |

Log span of RPM samples: 59.6 min. Engine-running RPM samples (>= 400): 3542.

- RPM: n=1181 min 1039.2, mean 2141.2, max 5073.5
- MAP kPa: n=1181 min 32.0, mean 59.4, max 92.0
- Load %: n=1181 min 7.5, mean 22.0, max 63.1
- Throttle %: n=1181 min 15.7, mean 19.0, max 47.8
- IAT degC: n=1181 min 18.0, mean 24.3, max 30.0
- Oil degC: n=1181 min 17.0, mean 91.3, max 118.0
- Speed km/h: n=1181 min 0.0, mean 20.3, max 102.0
- Timing advance deg: n=1181 min 3.5, mean 21.9, max 43.5

#### Coverage: seconds spent, RPM x MAP (MAP samples, 3 s each)

| RPM \ MAP | 0-30 | 30-40 | 40-50 | 50-60 | 60-70 | 70-80 | 80-90 | >=90 |
|---|---|---|---|---|---|---|---|---|
| 0-1200 | . | . | . | 558 | 33 | 15 | 15 | . |
| 1200-1600 | . | . | 15 | 489 | 360 | 36 | 9 | . |
| 1600-2000 | . | 12 | 45 | 36 | 66 | 48 | 42 | . |
| 2000-2500 | . | 117 | 51 | 63 | 51 | 90 | 84 | . |
| 2500-3000 | . | 159 | 57 | 69 | 96 | 111 | 99 | 3 |
| 3000-4000 | . | 141 | 78 | 75 | 96 | 123 | 84 | 3 |
| 4000-5000 | . | 6 | . | . | 3 | 6 | 90 | 6 |
| >=5000 | . | 3 | . | . | . | . | . | . |

Cells show seconds; `.` = never visited.

#### Short-term fuel trim, bank 1: mean % (n), RPM x MAP

| RPM \ MAP | 0-30 | 30-40 | 40-50 | 50-60 | 60-70 | 70-80 | 80-90 | >=90 |
|---|---|---|---|---|---|---|---|---|
| 0-1200 | . | . | . | +0.1 (53) | -0.3 (3) | -0.8 (2) | . | . |
| 1200-1600 | . | +0.0 (2) | +0.4 (4) | +0.0 (45) | -1.7 (36) | -2.7 (2) | +1.6 (1) | . |
| 1600-2000 | . | +0.0 (1) | -1.3 (3) | +0.0 (5) | -2.8 (9) | -1.8 (3) | -6.1 (4) | . |
| 2000-2500 | . | -1.9 (11) | -1.7 (7) | -0.7 (8) | +0.8 (7) | -2.0 (9) | -3.3 (9) | . |
| 2500-3000 | . | -1.3 (15) | -0.8 (5) | -1.9 (8) | -1.4 (5) | -2.8 (15) | -2.3 (10) | . |
| 3000-4000 | . | -0.8 (11) | -2.6 (9) | -4.4 (10) | -4.0 (12) | -2.0 (8) | +1.0 (9) | . |
| 4000-5000 | . | . | . | . | . | +0.8 (1) | -1.4 (11) | -0.8 (1) |
| >=5000 | . | . | . | . | . | . | . | . |

##### Bank 1: share of samples at exactly 0.0 % (an open-loop or held trim often reads 0; hypothesis only)

| RPM \ MAP | 0-30 | 30-40 | 40-50 | 50-60 | 60-70 | 70-80 | 80-90 | >=90 |
|---|---|---|---|---|---|---|---|---|
| 0-1200 | . | . | . | 26% (53) | 0% (3) | 50% (2) | . | . |
| 1200-1600 | . | 100% (2) | 50% (4) | 24% (45) | 25% (36) | 0% (2) | 0% (1) | . |
| 1600-2000 | . | 100% (1) | 33% (3) | 20% (5) | 11% (9) | 33% (3) | 0% (4) | . |
| 2000-2500 | . | 55% (11) | 29% (7) | 50% (8) | 29% (7) | 44% (9) | 22% (9) | . |
| 2500-3000 | . | 67% (15) | 40% (5) | 38% (8) | 0% (5) | 7% (15) | 10% (10) | . |
| 3000-4000 | . | 55% (11) | 0% (9) | 10% (10) | 0% (12) | 25% (8) | 33% (9) | . |
| 4000-5000 | . | . | . | . | . | 0% (1) | 9% (11) | 0% (1) |
| >=5000 | . | . | . | . | . | . | . | . |

Bank 1 STFT overall: n=354 mean -1.29 sd 2.42 min -10.2 p5 -5.5 p95 +1.6 max +5.5

#### Short-term fuel trim, bank 2: mean % (n), RPM x MAP

| RPM \ MAP | 0-30 | 30-40 | 40-50 | 50-60 | 60-70 | 70-80 | 80-90 | >=90 |
|---|---|---|---|---|---|---|---|---|
| 0-1200 | . | -9.4 (1) | +0.0 (1) | +1.5 (56) | +2.3 (1) | -0.8 (1) | . | . |
| 1200-1600 | . | -0.4 (2) | -1.0 (3) | +1.4 (41) | +2.1 (34) | +0.9 (5) | . | . |
| 1600-2000 | . | +0.0 (3) | -3.1 (3) | +1.0 (3) | +0.1 (8) | -2.3 (4) | -1.0 (3) | . |
| 2000-2500 | . | -1.6 (9) | -3.3 (5) | -1.5 (15) | +0.7 (9) | -0.2 (8) | -1.9 (12) | . |
| 2500-3000 | . | -1.7 (15) | -1.6 (5) | -3.6 (7) | -2.2 (8) | -0.7 (9) | -2.7 (7) | . |
| 3000-4000 | . | -1.5 (14) | -3.8 (7) | -4.8 (11) | -3.2 (11) | -1.0 (13) | +1.5 (7) | +3.9 (1) |
| 4000-5000 | . | . | . | . | . | . | -2.3 (10) | -1.6 (1) |
| >=5000 | . | . | . | . | . | . | . | . |

##### Bank 2: share of samples at exactly 0.0 % (an open-loop or held trim often reads 0; hypothesis only)

| RPM \ MAP | 0-30 | 30-40 | 40-50 | 50-60 | 60-70 | 70-80 | 80-90 | >=90 |
|---|---|---|---|---|---|---|---|---|
| 0-1200 | . | 0% (1) | 100% (1) | 7% (56) | 0% (1) | 0% (1) | . | . |
| 1200-1600 | . | 50% (2) | 67% (3) | 7% (41) | 15% (34) | 20% (5) | . | . |
| 1600-2000 | . | 100% (3) | 33% (3) | 33% (3) | 50% (8) | 25% (4) | 0% (3) | . |
| 2000-2500 | . | 67% (9) | 0% (5) | 13% (15) | 33% (9) | 25% (8) | 0% (12) | . |
| 2500-3000 | . | 67% (15) | 40% (5) | 14% (7) | 25% (8) | 22% (9) | 29% (7) | . |
| 3000-4000 | . | 50% (14) | 14% (7) | 18% (11) | 9% (11) | 31% (13) | 0% (7) | 0% (1) |
| 4000-5000 | . | . | . | . | . | . | 10% (10) | 0% (1) |
| >=5000 | . | . | . | . | . | . | . | . |

Bank 2 STFT overall: n=353 mean -0.40 sd 3.19 min -10.9 p5 -7.0 p95 +3.9 max +8.6

#### Long-term fuel trims

- 0107: +0.8 % x357
- 0109: -2.3 % x357

#### Fuel system status (0103), raw first byte

`0200` (CL) x55, `2100` (?) x1, `4400` (?) x4

Each 0103 sample with its aligned RPM and MAP (0103 is polled about once a minute, so this is sparse):

| raw | RPM | MAP kPa |
|---|---|---|
| 4400 | 2602 | 35 |
| 4400 | 2235 | 36 |
| 4400 | 1848 | 44 |
| 4400 | 2181 | 38 |

(plus 55 samples of `0200` closed loop that are not listed)

#### Short-term trim and timing by intake air temperature

| IAT degC | n (MAP rows) | mean STFT1 % | mean STFT2 % | mean timing deg | mean MAP kPa | mean RPM |
|---|---|---|---|---|---|---|
| 15-20 | 156 | -2.59 | +0.32 | 19.2 | 62 | 1692 |
| 20-25 | 355 | -1.79 | -1.02 | 24.3 | 61 | 2447 |
| 25-30 | 618 | -0.73 | -0.28 | 22.1 | 58 | 2145 |
| 30-35 | 52 | -0.60 | +0.29 | 12.4 | 52 | 1354 |

#### Short-term trim by oil temperature (the only temperature the ECU reports; 0105 coolant is unsupported)

| oil degC | n STFT1 | mean STFT1 % | share 0.0 % | n STFT2 | mean STFT2 % | share 0.0 % |
|---|---|---|---|---|---|---|
| -50-40 | 19 | -2.84 | 11% | 19 | +0.90 | 26% |
| 40-70 | 36 | -2.30 | 25% | 36 | -0.02 | 8% |
| 70-90 | 55 | -1.86 | 27% | 55 | -0.82 | 25% |
| 90-100 | 74 | -1.17 | 22% | 74 | -0.23 | 22% |
| 100-110 | 94 | -0.84 | 28% | 93 | -0.71 | 18% |
| >=110 | 76 | -0.69 | 34% | 76 | -0.36 | 26% |

#### Timing advance (010E), degrees before TDC: mean (min..max) (n), RPM x MAP

| RPM \ MAP | 0-30 | 30-40 | 40-50 | 50-60 | 60-70 | 70-80 | 80-90 | >=90 |
|---|---|---|---|---|---|---|---|---|
| 0-1200 | . | . | . | 11.3 (11.0..15.5) (186) | 13.0 (10.5..18.0) (11) | 19.8 (16.5..23.0) (5) | 10.5 (6.5..17.0) (5) | . |
| 1200-1600 | . | . | 13.7 (11.0..18.5) (5) | 11.5 (11.0..17.0) (163) | 16.5 (9.5..21.5) (120) | 16.8 (9.5..30.0) (12) | 15.7 (6.0..32.0) (3) | . |
| 1600-2000 | . | 22.0 (19.5..24.5) (4) | 15.1 (11.0..31.5) (15) | 13.5 (11.0..21.0) (12) | 17.7 (11.0..23.0) (22) | 15.5 (10.5..22.5) (16) | 11.2 (3.5..21.0) (14) | . |
| 2000-2500 | . | 22.9 (11.0..33.5) (39) | 22.9 (11.0..33.0) (17) | 21.0 (11.0..29.0) (21) | 23.4 (17.0..28.5) (17) | 23.1 (15.5..31.5) (30) | 21.1 (6.5..33.0) (28) | . |
| 2500-3000 | . | 32.9 (29.0..36.5) (53) | 32.8 (28.5..36.0) (19) | 32.3 (29.0..34.5) (23) | 29.6 (25.5..34.5) (32) | 28.6 (24.5..33.5) (37) | 26.9 (18.0..33.0) (33) | 10.5 (10.5..10.5) (1) |
| 3000-4000 | . | 37.9 (16.5..42.5) (47) | 37.6 (34.5..42.0) (26) | 37.9 (35.0..42.5) (25) | 37.4 (33.0..41.0) (32) | 36.6 (27.5..42.0) (41) | 32.9 (22.5..42.5) (28) | 24.0 (24.0..24.0) (1) |
| 4000-5000 | . | 42.2 (41.0..43.5) (2) | . | . | 31.5 (31.5..31.5) (1) | 41.8 (41.0..42.5) (2) | 34.0 (30.0..40.5) (30) | 28.8 (27.0..30.5) (2) |
| >=5000 | . | 30.0 (30.0..30.0) (1) | . | . | . | . | . | . |

#### Timing advance spread inside well-populated cells

| RPM bin | MAP bin | n | min | max | sd |
|---|---|---|---|---|---|
| 0-1200 | 50-60 | 186 | 11.0 | 15.5 | 0.78 |
| 1200-1600 | 50-60 | 163 | 11.0 | 17.0 | 1.28 |
| 1200-1600 | 60-70 | 120 | 9.5 | 21.5 | 2.79 |
| 1600-2000 | 40-50 | 15 | 11.0 | 31.5 | 5.05 |
| 1600-2000 | 60-70 | 22 | 11.0 | 23.0 | 3.04 |
| 1600-2000 | 70-80 | 16 | 10.5 | 22.5 | 3.80 |
| 2000-2500 | 30-40 | 39 | 11.0 | 33.5 | 5.55 |
| 2000-2500 | 40-50 | 17 | 11.0 | 33.0 | 5.51 |
| 2000-2500 | 50-60 | 21 | 11.0 | 29.0 | 6.24 |
| 2000-2500 | 60-70 | 17 | 17.0 | 28.5 | 3.47 |
| 2000-2500 | 70-80 | 30 | 15.5 | 31.5 | 3.52 |
| 2000-2500 | 80-90 | 28 | 6.5 | 33.0 | 5.13 |
| 2500-3000 | 30-40 | 53 | 29.0 | 36.5 | 2.01 |
| 2500-3000 | 40-50 | 19 | 28.5 | 36.0 | 1.98 |
| 2500-3000 | 50-60 | 23 | 29.0 | 34.5 | 1.66 |
| 2500-3000 | 60-70 | 32 | 25.5 | 34.5 | 2.11 |
| 2500-3000 | 70-80 | 37 | 24.5 | 33.5 | 2.09 |
| 2500-3000 | 80-90 | 33 | 18.0 | 33.0 | 4.44 |
| 3000-4000 | 30-40 | 47 | 16.5 | 42.5 | 4.03 |
| 3000-4000 | 40-50 | 26 | 34.5 | 42.0 | 1.59 |
| 3000-4000 | 50-60 | 25 | 35.0 | 42.5 | 1.81 |
| 3000-4000 | 60-70 | 32 | 33.0 | 41.0 | 1.76 |
| 3000-4000 | 70-80 | 41 | 27.5 | 42.0 | 2.97 |
| 3000-4000 | 80-90 | 28 | 22.5 | 42.5 | 4.65 |
| 4000-5000 | 80-90 | 30 | 30.0 | 40.5 | 2.80 |

#### Throttle position (0111) vs MAP: top of the ride

| TPS % | MAP kPa | RPM | load % | timing deg |
|---|---|---|---|---|
| 47.8 | 92 | 4440 | 62.7 | 27.0 |
| 44.3 | 90 | 4623 | 53.7 | 30.5 |
| 42.0 | 89 | 4422 | 52.9 | 30.0 |
| 41.2 | 89 | 3923 | 52.5 | 29.0 |
| 40.4 | 88 | 4637 | 49.0 | 32.0 |
| 39.6 | 89 | 4389 | 51.0 | 30.0 |
| 39.6 | 88 | 4440 | 48.6 | 31.5 |
| 39.2 | 88 | 4595 | 47.8 | 32.0 |


#### Extra facts read from the log

- `0103` raw values, with the aligned conditions: `2100` once at key-on (RPM 0, MAP 101 kPa, oil 17 degC); `0200` 55 times; `4400` four times, at 2602 / 2235 / 1848 / 2181 rpm, MAP 35 / 36 / 44 / 38 kPa, speed 39 / 26 / 21 / 24 km/h, throttle 16.1 / 16.1 / 16.1 / 15.7 % (the idle value), oil 92 to 105 degC.
- The highest values reached: RPM 5073.5 (one sample; 42 samples at or above 4500 rpm), MAP 101 kPa at key-on with the engine off and 92 kPa with the engine running, throttle (`0111`) 47.8 % with 5 of 1,193 samples at or above 40 %. The idle value of `0111` is 15.7 to 16.1 %.
- Intake air temperature stayed between 18 and 30 degC; oil from 17 to 118 degC.
- Long-term fuel trims never changed: `0107` +0.8 % (raw `81`) and `0109` -2.3 % (raw `7D`) in all 357 samples each.
- Coolant temperature (`0105`) and the fuel level, run time and module voltage PIDs are not supported by this ECU.

## Interpretation (hypotheses)

1. **Part-load closed-loop fuelling looks well matched.** In closed loop the ECU adds a short-term trim on top of the long-term trim. Over the ride the short-term trims average -1.3 % (bank 1) and -0.4 % (bank 2), with 90 % of samples between about -5.5 and +1.6 % (bank 1) and -7.0 and +3.9 % (bank 2). Adding the constant long-term trims, the total correction averages about -0.5 % and -2.7 %. These are small. They give no sign that the air filter, plugs and exhaust pushed the sampled operating points outside what the closed loop absorbs. The direction (mostly negative) says the ECU was, on average, taking a little fuel out, not adding it.
2. **The deepest correction is mid-RPM, mid-load.** At 3000 to 4000 rpm and 40 to 70 kPa both banks average -2.6 to -4.8 % (about 10 to 12 samples per cell), more than at idle or low cruise. A mild enrichment in that region relative to the commanded target is one explanation. With 10 s sampling and about ten samples per cell this is a lead to check on the next rides, not a finding.
3. **Bank differences are small and look systematic at idle.** Around idle (below 1200 rpm, 50 to 60 kPa) bank 2 reads +1.5 % and bank 1 +0.1 %, in the same direction as the 3.1 point gap between the fixed long-term trims (+0.8 vs -2.3 %). We cannot say from this data whether that is cylinder-to-cylinder airflow, an exhaust difference or sensor offset.
4. **The long-term trims are constant to the last digit over an hour and across a full warm-up.** A live, adapting LTFT would normally move. Either adaptation is frozen, disabled or not used on this calibration, or the PID reports a stored value. Which of these is true cannot be told from the log. If the ECU's learning is not active, the short-term trim above is the whole live correction.
5. **Short-term trim of exactly 0.0 % is common at low MAP and falls with load.** Bank 1 reads exactly zero in 55 to 100 % of samples at 30 to 40 kPa, against 0 to 45 % at 60 to 90 kPa (cells with at least 7 samples). Together with the four `0103 = 4400` samples (closed throttle, 21 to 39 km/h, 35 to 44 kPa, 1850 to 2600 rpm, which is what engine-braking overrun looks like), this is consistent with the ECU leaving closed loop on overrun and holding the trim at zero. Only four `0103` samples show it, so the share of the ride spent in overrun is not measured. The raw value `0x44` is not a one-hot J1979 value (`0x04` alone would be "open loop, engine load or fuel cut"); the extra bit `0x40`, and `0x21` at key-on, have no meaning in the table the firmware uses. The firmware shows them as unknown. They are kept raw here.
6. **Timing follows the expected shape.** It is about 11 degrees before TDC at idle, rises with RPM to 33 to 38 degrees at 2500 to 4000 rpm for 40 to 70 kPa, and falls as load rises: about 33 degrees at 80 to 90 kPa and 25 to 29 degrees in the few samples at 90 kPa and above. Inside well-populated steady cells the spread is small (standard deviation about 1.6 to 2.1 degrees at 2500 to 4000 rpm). Larger spreads (4 to 6 degrees) sit in cells that the ride crossed in transitions (2000 to 2500 rpm, 80 to 90 kPa).
7. **IAT and warm-up effects are confounded.** Trims are more negative while the engine is cold (oil below 70 degC: -2.3 to -2.8 % on bank 1) and move toward -0.7 % when the oil is above 110 degC, but the cold samples are mostly low RPM and mid MAP, and the IAT bins are the same segments. IAT never left 18 to 30 degC, so heat-soak and hot-day behaviour are not covered.

## What this ride covered and did not cover

- **Covered well:** idle and light cruise (0 to 1600 rpm, 50 to 70 kPa) and the mid-RPM band (2000 to 4000 rpm, 30 to 90 kPa, 50 to 160 s per cell).
- **Thin:** 1600 to 2000 rpm; 4000 to 5000 rpm (mostly one cell, 80 to 90 kPa); MAP of 90 kPa and above (about 12 s in total with the engine running).
- **Never visited:** RPM of 5000 and above (one sample at 5073 rpm); MAP above 92 kPa under load; throttle (`0111`) above 47.8 %, so **no wide-open throttle** at any speed; IAT above 30 degC and below 18 degC; oil temperature below 17 degC (the start was already 17 degC, so a true cold start is not covered).
- `0103` was read once a minute (59 samples). It says little about how long the ECU spends outside closed loop.

## What cannot be concluded

- **Open-loop, high-load mixture.** The narrowband O2 sensor reports only around stoichiometric, and the ECU exposes only a trim derived from it. Full-throttle air-fuel ratio cannot be measured without a wideband sensor, which the owner has ruled out. The ride never reached wide-open throttle anyway. Conclusions about the map at full load can only be indirect (how often and where the ECU leaves closed loop, MAP, load, timing).
- **Knock retard.** `010E` is the ECU's current advance. Without the reference calibration's base timing table, a low reading cannot be told apart from planned timing or from knock retard. The low minimums in some cells coincide with transitions, which is not evidence either way.
- **Whether the long-term trim is frozen or only reported as a stored value.** See interpretation 4.
- **Which cylinder is bank 1 or 2.**
- **Whether the calibration is the stock one.** That needs the calibration ID and CVN. Both were read on 2026-12-05 (see the [addendum](#addendum-2026-12-05-mode-09-and-a-stationary-cold-start-pr-128-build)); the CALID matches the ECU label, but without a public stock CVN stock-versus-modified is still open.
- **Anything about durability or emissions.** This note judges neither.

## Next data to collect

- Mode 09 `0900`, `0904` and `0906` once per boot (the #127 firmware change), to identify the calibration.
- Trims, loop status, MAP, load, throttle, RPM and timing at a faster and more uniform rate. The ride log paired 10 s trims with 3 s MAP and a 60 s loop status. The #127 change polls the short-term trims and `0103` every 3 s; the long-term trims, which never moved, stay at 10 s.
- Rides that include a warm-up from a true cold start, a hot day, and 4000 to 5500 rpm in the mid to high load cells. Do not ride to produce data.

## Addendum 2026-12-05: Mode 09 and a stationary cold start (PR #128 build)

First data from the #127 firmware (`live` built from `778d86b`, `elf=4b71002c`), stationary, no riding. Raw SD logs `LOG00232` to `LOG00235` stay private. Times are board seconds from boot unless a wall time is given (the board clock was set by the phone).

### Measurements: Mode 09

- **The ECU answers Mode 09.** In both boots where the Vgate linked (`LOG00233`, `LOG00234`) `0900`, `0904` and `0906` were each requested once, 80 to 120 ms apart, 1.7 s (`LOG00233`: link up 2.28 s, replies from 4.01 s) and 1.0 s (`LOG00234`: link up 35.73 s, replies from 36.74 s) after the OBD link came up. All three had status `ok`, one responder (`7E8`) and the same bytes in both boots.
- **Format as received (first capture; before this it was unknown):**
  - `0900`: single frame, bytes `54 40 00 00`. That advertises Mode 09 PIDs `02`, `04`, `06` and `0A`. `02` is the VIN, which the firmware never requests. `0A` (ECU name) is advertised too and is not in the allowlist.
  - `0904`: first frame plus two consecutive frames, a number-of-data-items byte of `01` and one 16-byte item (layout 1, 17 payload bytes), ASCII with a trailing zero byte.
  - `0906`: single frame, a number-of-data-items byte of `01` and one 4-byte CVN (layout 1).
- **Calibration ID against the label.** The CALID read from the ECU is the same string as the ECU label already recorded in [docs/diagnostics.md](../diagnostics.md) (read by eye from the label, 2026-11). Method: string comparison of the logged ASCII with that record. The value itself is not repeated here.
- **CVN: not compared.** No public stock CVN for this part number is recorded in the repository, and none was looked up: searching for the value would send it to a third party. So stock or modified calibration is **not established**: the CALID only says which calibration the ECU reports, and the CVN is a checksum with nothing here to compare it with.

### Measurements: cold start and idle (`LOG00234`, 11:33:58 to 11:44:16 board time)

- Engine running from 62.5 s to 529.5 s (7.8 min), oil temperature 16 degC at start to 69 degC at 540 s (77 degC maximum), intake air 17 to 18 degC, speed 0. RPM 1200 to 2000 at idle (mostly 1400 to 1590), with blips to 3640 (461 s), 2930 (464 s) and 4020 (511 s). Throttle PID peak 23.1 % (idle 15.7 %), MAP peak 81 kPa with the engine running, calculated load peak 27.8 %. Battery (`ATRV`) 9.3 V while cranking and 13.6 V maximum.
- Trims, loop status, MAP, load, throttle and timing were read every 3 s as intended: 188 valid samples each over 564 s. Long-term trims every 10 s: 56 samples each.
- **Long-term trims did not move:** `0107` +0.78 % and `0109` -2.34 % in all 56 samples each, through a cold start and warm-up, as on 2026-12-03.
- **Loop status `0103`:** `2100` with the engine off (32 samples) and for the first 28 s after the engine started (9 samples, 64 to 88 s); `0200` (closed loop) from 91 s to the end of running (147 samples). Oil temperature at the first `0200` sample was 19 degC. `4400` never appeared (no overrun: the bike was stationary).
- **Short-term trims while idling, mean % by oil temperature (running samples):**

| oil degC | n | bank 1 mean (min..max) | bank 2 mean (min..max) |
|---|---|---|---|
| below 30 | 38 | -3.12 (-8.6..0.0) | +0.64 (-1.6..+2.3) |
| 30 to 45 | 42 | -1.08 (-4.7..+1.6) | +2.62 (0.0..+4.7) |
| 45 to 60 | 62 | -0.42 (-3.9..+1.6) | +2.66 (-3.9..+5.5) |
| 60 to 80 | 14 | -1.95 (-8.6..0.0) | +1.34 (-7.8..+4.7) |

- **Timing advance at idle**, mean degrees before TDC by minute after start: 20.4 (60 to 120 s), 18.8 (120 to 240 s), 16.6 (240 to 360 s), 15.9 (360 to 480 s), 17.7 (480 to 530 s, including the blips).
- Idle coverage: 51 s at 1200 to 1600 rpm and 50 to 60 kPa, 348 s at 1200 to 1600 rpm and 60 to 70 kPa; nothing above 3560 rpm or 81 kPa.

### Interpretation (hypotheses)

- **Open loop at cold start is short.** Closed loop began about 28 s after the engine started, at 19 degC oil. The raw `0x21` of the first 28 s (and of the engine-off key-on state) is probably the cold open-loop state (`0x01`) with an extra bit (`0x20`) the J1979 table does not define; this is a reading of the raw value, not confirmed.
- **The long-term trims are frozen or reported as stored values, now twice.** Over a cold start they did not change at all, so the 2026-12-03 observation was not a result of already being warm. The ECU's learned correction is either not active or not readable here.
- **Idle trims look small and the bank offset repeats.** Bank 2 reads 1 to 3 points above bank 1 at warm idle, as in the ride log (+1.5 vs +0.1 %), and bank 1 is more negative when the oil is cold (-3.1 % below 30 degC). Neither bank leaves about +-5 % apart from single samples. This is consistent with part-load fuelling that the closed loop corrects by a few percent, and says nothing about load above 81 kPa.
- **Timing falls as the engine warms at roughly the same RPM** (20.4 to 15.9 degrees over six minutes). The ride's warm idle (11.3 degrees at 50 to 60 kPa, 0 to 1200 rpm) is a different RPM and MAP bin, so the two are not directly comparable. Warm-up is not separated from RPM and MAP in this data.

### Still not covered

Only one cold start and 7.8 min of idle with 4 blips. Not covered: sustained warm idle past 77 degC oil, any load or speed, wide-open throttle, intake air above 18 degC. The conclusions in the earlier sections about higher load stand unchanged.

## Addendum 2026-12-08: first ride with the fast profile

A 47-minute ride with the fast profile gave 1,052 s at 4,500 to 6,000 rpm but only 3 s above 5,500 rpm, and 500 `0103 = 4400` reads. They occur on overrun and at 55 % throttle or more. That updates interpretation 5. Tables and caveats: [ride record](../verification/rides/ride-2026-12-08.md#map-fit-coverage-127-measured). `map_fit.py` counts 3 s per MAP sample, which overstates coverage about 3 times with the fast profile.

The 2026-12-08 evening ride (LOG00076, 59 min) adds 630 s at 4,500 to 6,000 rpm, 9 s above 5,500 rpm, `0103 = 4400` in 21 % of reads (100 % at 55 % throttle or more) and a bank 1 short-term trim of −1.0 % at 4,500 to 5,500 rpm and 80 kPa or more. [Record](../verification/rides/ride-2026-12-08.md#map-fit-coverage-evening-ride-log00076-127-measured). Region above 5,500 rpm stays thin on both rides; with the rider keeping below 6,500 rpm it may stay thin.
