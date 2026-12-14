# live-nav: first phone stream on the bench (2026-12-14)

Board: Waveshare ESP32-S3 1.43in AMOLED (bench, not mounted), `live-nav` from the `ota_1` slot, USB power. Phone: iPhone with
TripperDash++, joined to `RE_V2NV_000001`, a short route started in the app. No Vgate. iPhone BLE link (alerts, battery) up.
Raw serial logs are kept privately outside the repository.

## Faults found and fixed

| # | Build | Symptom | Cause | Fix |
|---|---|---|---|---|
| 1 | `695b384` | Reboot about 200 ms after each phone join (3 times): `A stack overflow in task sys_evt has been detected` right after `NAV wifi ev=station_join` | The Wi-Fi event handler logged; the log goes through the SD log tee (`vfprintf` into a `funopen` stream), deeper than the 2,304 B system event task stack | `72f7b79`: the handler only counts; the K1G task logs the joins and leaves and ends the session. `NAV stack` now reports `sys_evt` |
| 2 | `72f7b79` | Session up, records flowing, Nav++ shows `NO MAP`: `rtp_frames` rising, `decoded=0`, every keyframe `decode_fail` | The RTP task allocated the access-unit copy for the decoder queue but never copied the data into it; the decoder got uninitialised PSRAM (diagnostic line: `rc=-1 idr=1 size=15172 ... nals=` with no start codes) | `c5828bb`: `memcpy` of the assembled unit; the first decode calls and the first 20 failures are logged with their NAL unit types |

| 3 | `185cec1` | One reboot during a phone join: `A stack overflow in task wifi has been detected` right after the driver's `wifi:<ba-add>` / `wifi:<ba-del>` lines; backtrace ends in `esp_netif_receive` (`esp_netif_lwip.c:1424`) | The Wi-Fi driver's own information lines are printed on its task's stack through the SD log tee | `e64ecff`: the `wifi` log tag at warning level (the K1G task logs joins and leaves without the station address); `NAV stack` reports `wifi` |

## Stream measurements, `c5828bb` (about 2 min on Nav++)

| Measure | Value |
|---|---|
| Fault 1 | gone: two joins, no reset; `NAV stack sys_evt=1604` B left |
| Handshake | `session up ssid_match=1`; route start jumped Telemetry to Nav (ADR-024 rule) |
| Access units | keyframe `7,8,6,5` (SPS, PPS, SEI, IDR) 26 to 36 KB; P pictures 80 B to 6.4 KB; largest 54,976 B |
| Decoded | 341 of 343 assembled, `decode_fail=0`, map shown (`map=live`), `frame_age_ms` about 210 |
| Decode / convert time (mean) | 183 ms / 58 ms per picture: about 241 ms against the 250 ms of 4 pictures a second |
| RTP | 4,114 packets, `rtp_lost=97` (2.4 %), `rtp_dropped=31`, `rtp_waiting=67` (pictures skipped while waiting for a keyframe) |
| Load | core 1 49 % to 90 % (`h264` 35 to 69 %, LVGL 14 to 25 %, rotation 7 to 13 %); core 0 19 to 31 % |
| Task watchdog | 4 reports `IDLE1 (CPU 1)` not fed for 5 s with `h264` running (not a reset: the task watchdog does not panic in this image) |
| IMU | 110.8 sets/s, `lost=0 missed=0` throughout (sampler priority 6 above the decoder) |
| Memory | internal free 35,395 B steady, lowest 14,212 B (start-up), largest 12,288 B; DMA lowest 6,424 B; PSRAM lowest 3,360,620 B |
| Stacks left | k1g 4,380, rtp 3,400, h264 5,352, sys_evt 1,604 B |

## Decoder load, `185cec1` (about 4 min on Nav++)

Changes: one tick (`vTaskDelay(1)`) after each picture; no conversion while a newer unit waits and the screen had a picture in the
last 500 ms; conversion of only the pixels the 466 px round glass shows (131,176 of 160,512 for 528 x 304; host test
`yuv_rgb_test`); a 60 s `NAV video` line with decode time by picture kind.

| Measure | `c5828bb` | `185cec1` (four 60 s windows) |
|---|---|---|
| Task watchdog reports | 4 in about 2 min | 0 |
| Decode, IDR pictures, mean / max | (not split) | 123 to 131 ms / 159 to 167 ms |
| Decode, P pictures, mean / max | (not split) | 72 to 119 ms / 182 to 256 ms |
| Decode, all pictures, mean (`NAV stat`) | 183 ms | 86 ms |
| Conversion, mean | 58 ms | 51 to 53 ms |
| Pictures converted per 60 s | | 95 (window started mid-session), 204, 170, 214 |
| Conversions skipped per 60 s | | 0 to 2 |
| `frame_age_ms` | about 210 | 42 |
| RTP after about 4 min | | 7,497 packets, 112 lost (1.5 %), 40 dropped, 105 waiting |
| Load, core 1 | 49 to 90 % | 63 to 86 % (`h264` 38 to 56 %, LVGL 20 to 25 %) |
| IMU | 110.8 sets/s, 0 lost | 110.8 sets/s, 0 lost |

TripperDash++ sends at most 4 pictures a second (app-side limit), so about 3.5 shown per second is close to the source rate.

## Reconnects, `e64ecff`

| Case | Result |
|---|---|
| Phone joins with the app (2 times) | no reset; `NAV stack sys_evt=1604 wifi=1448` B left |
| Phone Wi-Fi off and on, app running | the phone leaves (`station_leave`, `link ev=down reason=station_left`) and does not join again: no join attempt reaches the board until the app is restarted. TripperDash++ (`AppStatus.swift`, `BikeLink.swift`): the reconnect loop waits for iOS to auto-join; a Connect tap during `reconnecting` joins the Wi-Fi itself. Not tried yet: the Connect tap, the iOS Auto-Join switch for the network |
| Board reset, phone joined and app running | access point up 6.4 s after reset; phone joined 4.5 s later; session up 11.8 s after the join, without touching the phone |

## Open

- Core 1 stays at 63 to 86 % with the stream (decoder about half of it). No watchdog report after `185cec1`.
- Lowest internal RAM and DMA RAM are below the targets (24,576 B and 8 KB).
