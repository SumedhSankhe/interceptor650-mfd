# Phone pairing started at the board (#123)

Status 2026-12-18: built into `live` behind `MFD_PAIR_GESTURE`, host-tested, and bench-tested on the dev board with the owner's iPhone. Not on the bike.

## Why

A second, identical board goes on the bike; the first stays the development board (owner, 2026-12-18). Until now a phone could pair only through the USB console (`key NNNNNN`, then `pair`), which a sealed board cannot use.

## Owner decisions (2026-12-18)

- **Gesture.** A 5 s touch-and-hold in the centre of the Radar screen (the sideways page of Speed and RPM). The maintenance long press stays on Speed and RPM.
- **Gate.** First: the adapter linked, speed a fresh zero and the engine running. **Changed the same day after the bench sessions (owner):** no data must not block pairing, so the hold is refused only when a fresh speed reading from a linked adapter is above zero; no adapter, no speed or no RPM is accepted. The board is powered only with the engine running.
- **Panel.** The board's name and a 6-digit passkey for up to 60 s. The passkey is never printed or stored.
- **One phone.** A pairing that completes in the window forgets every other phone. A window that fails or runs out changes nothing.
- **Names.** "I650" on the bike, "I650 Dev" on the bench, kept in NVS (console `name <text>`, default `I650`). The advertised Bluetooth name stays `RE_DISP` while the RE app is kept (owner: undecided whether to drop it); the RE app needs that name (second bench session below).
- **Vgate.** Unchanged: the board links to the first device advertising the adapter service.

## Design

- `firmware/include/mfd/phone_pair.h`: the gate, the sampling rule, the name rule, the passkey text and the window states. Pure C, host-tested (`firmware/test/phone_pair_test.cpp`).
- `mock_dashboard.cpp`: the Radar hold, sampled every 250 ms; the panel on LVGL's top layer (`gen3_l32` name, `gen3_l64` digits, `gen3_l22` status). The maintenance long press ignores holds that start on Radar.
- `cts_bench.c`: the 60 s window on the NimBLE host task. A linked phone that is not already encrypted with a stored key is asked to pair (`ble_gap_security_initiate`), 1.5 s after a connect or at once when the window opens. A completed pairing deletes every other bond. The adapter never bonds, so only phones are deleted.
- `link_speed`: while the window is open the phone link asks for Fast (`Inputs::pairing`), then returns to the state the engine and navigation call for.

## Bench, 2026-12-18 (dev board, owner's iPhone, PC Vgate simulator)

Setup: `tools/obd/vgate_sim.py --fixed 0D=0,0C=1100` (new option: speed 0, RPM 1100, SYNTHETIC). `live` from branch `pair-gesture` (uncommitted tree) flashed app-only to `ota_1`, `otadata` pointed at `ota_1`. `ota_2` (the ANCS dump image) was not written: its first 1 MiB hashed the same before and after (`79364e22…`). The board name was set to `I650 Dev` over USB.

| Step (UTC) | Result |
|---|---|
| First build (app SHA-256 `f84649bb…`), two holds, 20:56:47 and 20:57:01 | Refused `data-lost`. Speed was polled about every 3.15 s against a 3 s staleness limit, so a sample during each hold saw it stale. |
| Fix: a sample spoils the hold only for a lost link or a fresh wrong reading; the end still needs both fresh. Second build (app SHA-256 `4528fb38…`) | |
| Test 1, phone already paired, 21:01:20 | `gate=allowed`, window open, state `already`. Owner: panel showed the name and the code. |
| nRF Connect linked after the owner forgot the board on the iPhone, 21:02:53 | The adapter link slowed (about 450 ms per request instead of 150 ms) and only the priority group was polled until about 21:03:38; speed went stale. Holds at 21:03:04 and 21:03:19 refused `speed-unknown`, correctly. |
| Test 2, fresh pairing, hold 21:04:03.97 | `gate=allowed`, `initiate rc=0`, `repeat-pairing=1` (the phone's old key replaced), passkey used at 21:04:05.17, `secured=1 enc=1 auth=1 bonded=1 keysize=16` at 21:04:39.57, `others-removed=0 bonds=1`. Alerts subscribed 21:04:44, phone time read 21:04:45. |
| `otadata` restored, boot from `ota_2`, 21:05 | `name` not supported (the older image), phone reconnected encrypted and bonded with the new key, `bonds=1`. |

The 34 s from passkey to secured was the phone link at Slow (300 ms interval): passkey entry is 20 confirm-and-random rounds after the code is typed. The owner asked for a smoother finish; the Fast request during the window is the answer. Built and host-tested, **not yet tried on the board**.

## Second bench session, 2026-12-18

- **Fast-link build re-pair** (app SHA-256 `1eb1aef7…`): hold accepted with no phone linked, phone connected through nRF Connect 25 s later, asked to pair 1.6 s after the connect, passkey used 21:15:12.7, secured 21:15:20.9 (8.2 s including typing). The link was already at the phone's own 30 ms, so the Fast request itself was not exercised.
- **Bench link quirk.** The Windows simulator link swung between about 120 ms and 720 ms per request on both images; at 720 ms only the priority group was polled and speed went missing. Restarting the simulator restored it.
- **RE app and the advertised name** (variant `live-advname`, advertising the stored board name; app SHA-256 `c4162cef…`). Advertising `I650 Dev`: iOS Settings showed `I650 Dev`, the RE app reconnected to the already-known pod (time, identifier reply), and a fresh system pairing worked. With the pod removed from the app, its add-Tripper scan listed nothing while the board advertised `I650 Dev` (checked again after the board resumed advertising at 21:23:09). Same board and build with the name set to `RE_DISP` and restarted: the app found it within seconds, asked for its PIN (21:23:46) and paired (`pin-ok` 21:24:01). **The RE app finds the pod by name**, so both boards advertise `RE_DISP` while the RE app is used; `I650` and `I650 Dev` stay on the pairing panel only. A name that only starts with `RE_` is untested.
- **Background photo** (owner, 2026-12-18): the owner's own picture, crop A (rider centred) at 60 % brightness, stored at 233 x 233, 256 colours, about 54 KB of flash (first built at 466 x 466, 213 KiB; owner chose half size the same day to leave room for more images) (`tools/icons/pair_background.py`, `tools/icons/backgrounds/pair_ride.jpg`). Half-size build: drawn with LVGL's 2x zoom it did not show (LVGL does not transform indexed images), so the firmware expands it once into a 466 x 466 true-colour copy in PSRAM (bilinear). On the board at 21:47:47 the photo showed (owner) and PSRAM free fell from 5,201,940 B to 4,743,764 B. `live` app 2,617,872 B, 17 % of the slot free.

## Known limits and open points

- iOS Settings does not list the board, so a first link still needs an app: nRF Connect (tested) or the RE app (not tried).
- A phone connecting can starve the adapter's medium group (speed included) for tens of seconds on the bench. Whether the real Vgate behaves the same is not known; it would also affect the Speed screen. The maintenance long press samples the same way and is unchanged.
- Not verified: the Fast request during pairing (the link was already fast in the re-pair), the RE app as the opener of the system pairing, the background photo on the panel, the bike board, pairing in sunlight or with gloves.
