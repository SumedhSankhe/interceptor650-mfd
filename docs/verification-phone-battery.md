# Phone battery logging (v1)

Status 2026-12-12: what the iPhone offers is measured on the board; the logging client is built and host-tested; **it has not run on the board**. The board check waits until the board is free (the bench pause until mounting, and other sessions using the board).

## Owner decisions (2026-12-12)

- Log the iPhone's battery percentage whenever the board is connected to the phone, to build a battery history as riding increases. v1 only (`live-alerts`), not v2.
- The controlled phone-battery comparison (board connected, nothing connected, screen on) is shelved until the board is mounted; the analysis is done afterwards from the ride logs.
- Approved the read-only probe below, run by another session once the board was free.

## What the iPhone offers (measured 2026-12-12)

Sources: Apple, *Accessory Design Guidelines for Apple Devices*, Release R32 Update 1 (2026-10-30), 57.12.4: devices make Battery Service, Current Time Service and ANCS available to an accessory. The guidelines do not list the Battery Service's characteristics, so the board was asked.

Probe: variant `live-alerts-batprobe` (local only, not merged; app SHA-256 `b247d39d67f87c337187797bd1334667b8604ae469ef1d3ac7375c874ceb842d`), flashed to `ota_2`, the owner's bonded iPhone, encrypted link, after the ANCS subscription; about 14:25–14:28 Pacific. Discovery and reads only. Raw serial log kept private.

| Item | Result (raw) |
|---|---|
| Battery Service 0x180F | handles 0x0019–0x001C |
| Characteristics | exactly one: 0x2A19 Battery Level, declaration 0x001A, value 0x001B, properties 0x12 (read, notify) |
| Descriptors | 0x2902 (CCCD) at 0x001C only |
| Read of 0x2A19 | 1 byte, `1c` (28 %) |
| Battery Level Status 0x2BED | **not offered**: the phone does not report charging |
| Device Information 0x180A | handles 0x000A–0x000E: 0x2A29 and 0x2A24 (read); Software Revision 0x2A28 absent, so the iOS version is not available |

After the probe, `ota_2` was restored from its backup and read back byte-identical (SHA-256 `767e451a…`); `otadata` read back unchanged; no other partition was written.

Consequence: charging can only be inferred (the percentage rises). A charger that only matches the drain leaves the percentage flat and needs a ride note.

## Design

`firmware/waveshare/main/phone_battery.c`, option `-DMFD_PHONE_BATTERY=ON`, on in `live-alerts`, off in `live`.

- On every phone link, once it is encrypted and authenticated: discover the Battery Service by UUID, Battery Level in it by UUID, and the CCCD after it; read Battery Level once (`src=read`); write the CCCD to enable notifications; log each notification (`src=notify`). iOS sends one when the percentage changes. Nothing is polled. The one CCCD write is the same kind of write the CTS and ANCS clients already make to the phone.
- Log lines (decoding and format in `firmware/include/mfd/phone_battery.h`, host-tested):
  - `PHONEBATT level t_us=<us> pct=<0..100|-> src=<read|notify> raw=<hex>`; a value that is not one byte of 0 to 100 is refused (`pct=-`) and kept raw.
  - `PHONEBATT state t_us=<us> what=<start|subscribed|absent|no-cccd|error|gave-up|link-lost|service-changed> detail=<…>`.
- GATT stays one procedure at a time on the phone link: the setup starts only while the CTS client, the ANCS setup and the pod discovery are idle (1 s retry timer), and those three wait for `phone_battery_busy()`. The setup ends by handing the link back (`cts_on_ancs_idle()`, `ancs_on_phone_idle()`, `pod_on_phone_idle()`), as the pod discovery does. A failed step retries from discovery after 2, 5, 10, 20 and 30 s, then gives up until the next connection.
- Service Changed and disconnects reset the client; callbacks from an earlier link are ignored (generation counter).
- Nothing is drawn. Nothing is logged while the link is down; the link's own lines (`CTS link=0`, the health line's `phone=down`) mark the gap.

For the analysis, the other context is already in the log: navigation state per RE app frame (`POD nav … applied=idle|active|rerouting|arrived|unavailable`), alert events (`ALERTS`), the phone link state and disconnects (health line every 10 s), and RPM and speed (`OBD` lines).

## Validation

| Check | Result |
|---|---|
| Host test `firmware/test/phone_battery_test.cpp` (C++17, `-Wall -Wextra -Werror -pedantic`), in `espressif/idf:v5.5.6` | PASS, 2026-12-12 |
| Header compiled as C11 (`-Wall -Wextra -Werror -pedantic`) | PASS, 2026-12-12 |
| `firmware/build.sh live-alerts` | PASS, 2026-12-12: app 3,122,768 B against 3,120,400 B for `live-alerts` from main `208ac4f` (+2,368 B); 0x59b0 (22,960 B) left in the 3 MB app partition; no new compiler warnings |
| Build tooling tests (`test_build_manifest`, `test_release_package`, `test_archive_build`, `test_third_party_notices`) | PASS (43 tests), 2026-12-12 |
| On the board with the iPhone | **Not run.** |

## Not verified

- The setup and notifications on the board: whether iOS accepts the CCCD write, how often it notifies, and that the setup does not delay the CTS read, ANCS setup or pod discovery noticeably.
- Behaviour across phone Bluetooth toggles, reconnects and Service Changed.
- Board check to do once the board is free: flash `live-alerts` from this branch to `ota_2` (app only, keep `nvs`), connect the phone, and look for `PHONEBATT state what=subscribed`, a `src=read` line per connection, and `src=notify` lines as the percentage changes; confirm `ALERTS state what=subscribed` and pod navigation still come up.
