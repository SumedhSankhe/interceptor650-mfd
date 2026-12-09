# v2 navigation firmware (local branch `v2/wifi-nav`, never merged to main, never pushed)

A separate ESP-IDF project for the Waveshare board: it acts as the Royal Enfield Tripper Dash toward the TripperDash++ iOS app
(Wi-Fi access point `RE_V2NV_000001` at 192.168.1.1, K1G control plane on UDP 2000, RTP H.264 on UDP 5000). Version 1 rules
(for example "no Wi-Fi while moving") do not apply here (owner, 2026-12-08). Scope: navigation only; OBD over BLE is planned.
Joystick, call, message and music records are never read, shown or logged.

- `main/main.cpp`: access point, K1G handshake (RSA-1024), heartbeat replies, navigation records, RTP receiver.
- `main/video.cpp`: RTP depacketising (single NAL, STAP-A, FU-A), Espressif software H.264 decoder, I420 to RGB565.
- `main/display.cpp`: 466x466 round AMOLED, LVGL 8; text layout, or the map in the middle band when video flows.
- `../include/mfd/k1g.hpp` and `../test/k1g_test.cpp`: portable packet framing and navigation-record decoding, with a host test.

Build: `bash firmware/v2/build.sh` (needs Docker). Flash the app only, at 0x10000, which leaves the bootloader, the partition table
and v1's NVS alone: `python -m esptool --chip esp32s3 -p COM3 -b 460800 write-flash --flash-mode keep --flash-freq keep
--flash-size keep 0x10000 firmware/v2/build/mfd_v2_nav.bin`. Restore v1 by building and flashing `live` from `main`.

Status (2026-12-08, bench, one iPhone and the TripperDash++ App Store build): handshake, heartbeats, navigation records and the
decoded map verified on the board (photo, counters in the console). Protocol layouts are read from the TripperDash++ code and are
not otherwise verified. Not done: turn arrows, OBD, the Wi-Fi calibration warning, power-loss behaviour, any on-bike test.
Console logs hold route data (the destination text) and stay in a private folder, never in the repository.
