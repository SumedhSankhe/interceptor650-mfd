# Fill-up trip counter

Design record. Owner decisions of 2027-01-01; the choices marked **chosen here** were made while building it and are open to change. Evidence: [verification/obd/fill-up-counter.md](../verification/obd/fill-up-counter.md).

## Why

The ECU gives neither an odometer nor a fuel level: `012F` is unsupported ([vgate-bench](../verification/obd/vgate-bench.md)), the `0x22` identifier sweep was refused ([did-scanner](did-scanner.md)), and the fuel level sensor is wired only to the instrument cluster. It does give vehicle speed (`010D`, km/h), which the firmware already polls. So the board integrates speed into a distance since the last fill-up. No request is added; OBD stays read-only.

## What the rider sees

| Step | Behaviour |
|---|---|
| Counter | `TRIP 137.2 mi` under the clock on the Telemetry fuel-trim page (gen3 Tuning; `Screen::FuelIgnition` in the gen2 names). `TRIP -- mi` until the stored value has been read. |
| Reset | Hold 3 s in the centre of that page (90 px radius, as the other holds). A counter shows after 0.7 s. No engine or speed condition (owner). |
| Distance | A nudge wheel over the face, starting at the board's count: whole miles and tenths, 0.0 to 999.9. Drag up to raise, down to lower (24 px a step); a tap below the middle adds one step, above takes one off. `Next` goes on; nothing is stored yet. |
| Fuel | A second wheel for the fuel added at the pump, in US gallons, 0.00 to 9.99, with a column each for gallons, tenths and hundredths. It starts at the last amount entered, or 3.00 if none was (**chosen here**). |
| Save | `Save` stores the record with the fuel amount and zeroes the counter. `Skip` does the same with the amount not entered, for a partial fill (owner). A button acts on a press that starts and ends on it (**chosen here**). |
| Cancel | `Cancel`, or 60 s without a touch, at either wheel (**chosen here**). Nothing is stored, the distance included, and the counter keeps running. |

The page does not rotate while a finger holds or a wheel is open; afterwards it has the time it had left. A swipe, or a finger that leaves the centre, abandons a hold. Labels are placeholders. A counter above 999.9 mi shows 999.9; the record keeps the full board distance. No miles per gallon or range is computed or shown.

**Units.** Miles (owner). The firmware's distance preference is metric in `live` and has no control that changes it, so the counter does not follow it (**chosen here**; `mfd::fillup::entry_unit`). Storage is in metres, and each record names the unit the rider's number is in.

**While a wheel is open** it covers the face, phone alerts included, for at most 60 s after the last touch.

## Integration (`mfd/trip_distance.hpp`)

- Two consecutive valid `010D` readings at most **9 s** apart add their mean speed times the real time between their acquisition times. 9 s is the staleness limit of the default 3 s poll tier `010D` is in. `live` polls it about every second (fast profile; 0.78 Hz and a longest gap of 3.6 s on the [2026-12-08 ride](../verification/obd/fast-profile.md)), so the longer limit keeps a short link hiccup from losing distance (**chosen here**).
- A longer interval adds no distance. It is counted as **gap time**, stored with the counter and in each record. Gap time includes the start-up wait before the first reading of each power-on, and any time powered without an adapter. Time unpowered is not counted.
- Distance is accumulated in integers, so rounding does not build up.
- The result is ECU speed, not a calibrated distance. How far it is from the bike's trip meter is what the stored pairs are for.

## How the tank was ridden (`mfd/ride_stats.hpp`)

Stored for a later range estimate (owner); nothing displays it. From readings the firmware already polls:

| Value | PID | Stored as |
|---|---|---|
| Engine speed | `010C` | average rpm |
| Calculated load | `0104` | average, tenths of % |
| Throttle | `0111` | average, tenths of % |
| Manifold pressure | `010B` | average, tenths of kPa |
| Vehicle speed | `010D` | average, tenths of km/h, standing time included |
| Engine running | `010C` | seconds with both ends of an interval above 0 rpm |
| At zero speed | `010D` | seconds with both ends of an interval at 0 km/h |

- Averages are time-weighted over **fresh** readings only: two readings further apart than the parameter store's staleness limit for their tier add nothing. With `live`'s fast profile that limit is 3 s for all five; with the default intervals it would be 9 s for all but engine speed. The board takes the limits from the same poll configuration (`obd_parameters.hpp`).
- An average with no data is `0xFFFF`, not zero.
- Each signal has its own covered time, so one that stops answering does not change the others.
- The running sums are saved with the distance and start again at a confirmed fill-up.

## Saving (`mfd/trip_counter.hpp`)

NVS namespace `fillup`, not the SD card: clearing ride logs does not touch it. The totals (distance, gap time, the sums above; 84 bytes, version 2) are written:

- when 100 m or more has been counted since the last write;
- else when the distance or the sums changed and 10 s have passed (so every 10 s while readings arrive, standing included);
- else when only the gap time changed and 60 s have passed.

**Loss at a power cut:** less than 100 m plus one sample interval of travel (about 140 m at 150 km/h with 1 s samples), at most about 10 s of the ride sums, and the interval not yet sampled.

**Wear (computed, not measured).** One write per 100 m above 36 km/h and one per 10 s below it: roughly 100,000 to 130,000 writes per 10,000 km. The blob takes about 5 NVS entries of 32 bytes, so about 25 writes fill a 4 KiB page: about 4,000 to 5,000 page erases per 10,000 km, spread by NVS over the pages of the 24 KiB partition (about 1,000 to 1,300 per page, less room when the history is large). SPI NOR flash is commonly rated for 100,000 erases; the rating of this board's part has not been checked. Each write stalls flash-resident code briefly; the `live` draw buffers are internal RAM, the case that ran with NVS writes in the [draw-buffer study](../verification/display/draw-buffers.md).

**Space.** A full history is 4,008 bytes, about 130 entries, and NVS holds old and new copies while it rewrites. The partition has five usable pages of 126 entries, shared with the other settings; the free space on a board has not been measured. A write that does not fit is reported as `Fill-up not saved` and the counter is kept.

A fill-up writes the record first and the zeroed totals second. The totals carry the sequence number of the fill-up they follow, so a power cut between the two is recognised at the next start and the totals are zeroed.

## History format and interface (`mfd/fillup_history.hpp`)

One NVS blob, namespace `fillup`, key `history`, little endian. Version 2 (version 1 existed only while this was being built and never ran on a board; it is not read):

| Offset | Size | Header field |
|---|---|---|
| 0 | 1 | `'F'` |
| 1 | 1 | version = 2 |
| 2 | 1 | record size = 40 |
| 3 | 1 | count, 0 to 100 |
| 4 | 4 | `next_seq` |

Then `count` records, oldest first:

| Offset | Size | Record field |
|---|---|---|
| 0 | 4 | `seq`: 1 for the first fill-up ever, then +1 |
| 4 | 4 | `board_m`: metres the board counted since the previous fill-up |
| 8 | 4 | `gap_s`: powered seconds without speed in that stretch |
| 12 | 4 | `unix_s`: UTC seconds at the confirmation, 0 if the clock is not set |
| 16 | 2 | `rider_tenths`: the rider's number, tenths of the unit (0 to 9999) |
| 18 | 1 | `rider_unit`: 0 km, 1 miles |
| 19 | 1 | `time_state`: 0 not set, 1 set but unverified, 2 trusted |
| 20 | 2 | `fuel_us_gal_x100`: fuel added, hundredths of a US gallon (0 to 999); `0xFFFF` not entered |
| 22 | 2 | `avg_engine_rpm` (`0xFFFF` no data, as for the four below) |
| 24 | 2 | `avg_load_pct_x10` |
| 26 | 2 | `avg_throttle_pct_x10` |
| 28 | 2 | `avg_map_kpa_x10` |
| 30 | 2 | `avg_speed_kmh_x10` |
| 32 | 4 | `engine_running_s` |
| 36 | 4 | `zero_speed_s` |

- **Capacity** 100 records (4,008 bytes). When full, a new record drops the oldest; `seq` keeps counting.
- **Unreadable history** (another version, or damaged): it is left untouched, a fill-up is refused (`Fill-up not saved`) and the counter is not zeroed.
- **The first record** covers only what was counted since this firmware first ran, not a whole tank.

Reading it:

- Board code: `bool fillup_history(mfd::fillup::History &out)` in [`fillup_board.hpp`](../../firmware/waveshare/main/fillup_board.hpp). It returns false until the store has been read, or if it is unreadable. `History` holds `next_seq`, `count` and `records[]` (oldest first). It is about 5 KB: keep it off small stacks.
- `History::longest_board_m()` and `History::longest_rider_m()` give the longest stored tank (metres; nothing with no records). `History::last_fuel_us_gal_x100()` gives the newest entered amount. `Record::rider_m()` converts the rider's number to metres; `Record::average` holds the five averages.
- Portable code and tools: `mfd::fillup::decode_history(bytes, size, history)` on the blob.
- The Wi-Fi maintenance boot does not run the OBD task, so the counter is not loaded there. A reader in that boot needs its own read of the blob.

No view or download is built.

## Renders

Off-board, from the face's own code (`tools/render/render.sh`); a mock-up with synthetic values, not a photograph of the panel, and without the 60 degree housing rotation.

![Fuel-trim page with the counter](fill-up-counter/telemetry-tuning-trip.png)
![The distance wheel](fill-up-counter/fillup-entry.png)
![The fuel wheel](fill-up-counter/fillup-entry-fuel.png)
