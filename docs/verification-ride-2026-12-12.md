# Night ride, 2026-12-12

Record of the first ride with `live-alerts`. It checks what changed since the 2026-12-10 rides. Statements are kept apart: **measured** (from the log), **owner observation**, **inferred**, **not verified**. The raw log, its IMU file and the report from `summarize.py` are private (`~/mfd-private/ride-2026-12-12/`).

## Session

- **Image (measured).** `live-alerts` from `main` at `061725c` (`v0.1.1-22-g061725cab486`), ELF `578a5375…`, the same build flashed to `ota_2` earlier on 2026-12-12 (ELF and manifest kept privately). It includes #179, #180, #183, #185, #187–#190, #192 and #193.
- **Log.** `LOG00074.TXT` (15,048,993 B) and `LOG00074.IMU` (5,900,359 B), one boot (`POWERON`, boot id `9dadab1e`). Board clock 18:34:12 to 19:43:50 Pacific (69.6 min), set from the phone. Fetched over Wi-Fi maintenance, one named log ([procedure](log-download.md#wi-fi-one-named-log)); sizes matched the listing.
- Mounting and power were not recorded in the log; the owner described it as a night ride.

## Results by change

| Change since the 2026-12-10 rides | Result on this ride |
|---|---|
| Interrupt-watchdog resets with the IMU on (open, no fix merged) | **No reset in 69.6 min** (4,178 s of uptime), one boot, no error or crash lines. Earlier IMU-on boots reset after 566, 842, 1,045, 1,293 and 2,129 s. One ride is not evidence of a fix: nothing in the I2C path changed. See [I2C](#i2c-bus) |
| Structured `LINK`, `LINKSTAT`, `I2CSTAT` lines (#180) | **First seen in an SD ride log**: 835 `LINKSTAT` and 835 `I2CSTAT` lines (every 5 s), parsed by `summarize.py` |
| Phone bond and date over CTS (#179) | **Bonded on the ride**: `enc=1 auth=1 bonded=1 keysize=16` 2.5 s after boot; Current Time read `ct=ok`, RTC set from the phone at 13.2 s (`state=synchronized`) after the confirmation read |
| Crash dump copy to the card (#183) | Not exercised: no crash, and no `COREDUMP` line (a blank partition prints nothing, as designed) |
| Bike status on the face (#185) | 830 valid `0101` reads, warning light off, 0 stored codes throughout. `0103` (below) shows undefined values more often than closed loop on some stretches |
| Phone alerts, Stages 1–4 (#187–#190) | ANCS discovered and subscribed at 3.9 s; 163 notification events (85 added, 78 removed), **none from WhatsApp, iMessage or Teams**, so no message or call alert was drawn and none was drawn by mistake. All were category 0 (Other) except one category 8. The alerts' drawing, duration and the missed-call badge are not verified on a ride |
| Display rotation 60° (#192) | No log evidence; see owner observations |
| Phone battery logging (#193) | Read 47 % at 4.8 s, then 11 notifications down to 37 % at 4,077 s (about 8.8 % an hour with the RE app navigating; not attributable to the board) |

## Links

- **Phone (measured).** One connection for the whole ride, 0 disconnects; ID reply at +45.2 s, directions from +160.1 s; 3,813 navigation frames (3,800 `active`, 13 `rerouting`). Longest gap between frames 113.6 s while connected (33 `LINKSTAT` lines with a frame age over 30 s).
- **OBD (measured).** One connection, ECU answering in 830 of 835 status lines. One drop, at 19:43:26, `0x208` (supervision timeout), at the end of the ride. 4,148 values each for RPM, oil, intake and voltage (about 1/s); oil 19 to 123 °C, RPM up to 4,441.
- **Voltage dips (measured, explained).** 11.5 to 11.8 V from 2,535 s with RPM 0 (engine stopped), and 10.1 V once at 2,727.8 s with RPM 0 between 1,153 and 528 RPM (a restart). Not adapter faults.

## I2C bus

- **`int_st=0x8` (measured).** Four `I2CSTAT` lines (350.9, 380.9, 2,030.9, 2,830.9 s) read the I2C interrupt status as `0x8`, the `END_DETECT` bit that both ride crash dumps held in `a5`. Each was a single line; the board kept running. **Inferred:** the status the crashes stopped on occurs on rides without always ending in a reset.
- **A 1 s touch transfer (measured).** One touch transfer took 1,000,029 µs (the `I2CSTAT` line at 305.9 s). In the same window the IMU went `stale` at 300.3 s and `ok` again at 301.2 s, its errors rose from 5 to 49 (44 lock failures, longest lock wait 20,004 µs), and the IMU file has one gap of 111 sets (about 1.0 s) at block 1305 (300.1 s). After this the counters did not move again for the rest of the ride. **Inferred:** the touch read held the shared bus for about 1 s, which looks like a driver timeout. Why is not known.
- IMU otherwise: 462,375 samples at 110.81 sets/s, 0 lost, 0 damaged regions, boot id matches.

## Bike status: `0103`

Fuel system 1 values (measured, 4,146 reads): `02` closed loop 3,486; `44` 592; `21` 43; `65` 17; `04` open loop 5; `40` 2; `20` 1. Only `21` had been seen before. The face shows the undefined values as `LOOP ?` and the raw byte, which on this ride was 16 % of reads. Meanings of `44`, `65`, `40`, `20` are not established.

## Navigation distances (measured; owner observation below)

The RE app sends feet (unit 4) only up to 492 ft (values 0 to 492 in steps of about 33 ft, that is 10 m), then tenths of a mile (unit 3, 0.1 to 1.7 mi). `0xFFE0` in feet (50 frames) is the "no distance" value already handled. The board converts both to metres and `display_distance` (`display_format.hpp`) shows feet for anything under 5,280 ft. A "0.4 mi" from the app is therefore drawn as "2110 ft". **Inferred:** this is the "2000 ft" the owner found odd.

## Roundabouts (measured)

Roundabout icons seen: `0x33` (counter-clockwise, exit 2) in 52 frames and `0x32` (exit 1) in 8 frames.

## Owner observations (2026-12-12, spoken)

- The navigation cruise view works as expected.
- The roundabout icons need a redesign.
- Distances such as "2000 ft" feel odd; compare with how other navigation apps show distance.

## Not verified

Message and call alerts on a ride (none arrived), the missed-call badge, the crash-dump copy after a real crash, the rotation from the log, the battery voltage against a meter.
