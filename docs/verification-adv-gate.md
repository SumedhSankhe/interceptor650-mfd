# Adapter connect beside a linked phone: advertising gate (#126)

Status: cause found and fix bench-tested on the board with the Vgate simulator, 2026-12-06 UTC (2026-12-05 Pacific). Not yet run with the real Vgate and a real phone together. Tracks [#126](https://github.com/SumedhSankhe/interceptor650-mfd/issues/126).

## The failure

With the phone linked first, every Vgate connect attempt fails at once with NimBLE `rc=519` and OBD never comes up until the phone leaves. Adapter first, then phone, works. Seen with `vgate_sim.py` (owner session, [parallel-links record](verification-parallel-links.md#owner-session-look-phone-and-re-app-2026-12-05-utc)) and on the motorcycle with the real Vgate (`LOG00234`, 27 attempts in 33 s; [record](verification-parallel-links.md#real-vgate-boot-and-connect-order-on-the-pr-128-build-2026-12-05-utc-owner-at-the-bike-stationary)).

Board SD log `LOG00272` (private, `live` image `elf=b5d7a756`, 2026-12-06 UTC) shows it again, 81 attempts: the phone linked at 0.833 s, the pod advertiser restarted at the slow interval 2 ms later (`CTS advertising=1 rc=0 interval_us=152500`), and the first adapter attempt at 0.868 s returned `rc=519`, then about once a second until the phone ended its link at 132.5 s.

## Cause (measured, 2026-12-06 UTC)

`rc=519` is `BLE_HS_ERR_HCI_BASE` (0x200) + HCI status 0x07, *Memory Capacity Exceeded*, returned by the controller to LE Create Connection. In `live` the pod stand-in keeps advertising while the phone is linked (`cts_bench.c`, `MFD_POD_LISTEN`). The ESP32-S3 controller then holds the phone connection and a connectable advertiser, and refuses the initiator that the adapter connect needs.

Evidence, all on this board (Waveshare ESP32-S3-Touch-AMOLED-1.43, COM3) with `tools/obd/vgate_sim.py` as the adapter and `tools/ble/phone_link.py` (this PC as a central) as the phone, driven by `tools/ble/order_bench.py`:

| Run | Image | Phone-first boots | Adapter connects refused (`rc=519`) | Accepted (`rc=0`) |
|---|---|---|---|---|
| `current5` | board's image `b5d7a756` | 1 | 29 | 0 |
| `noadv` (console `noadv` once the phone linked) | `b5d7a756` | 2 | 0 | 3 |
| `base` | `main` `e34ea84`, app SHA-256 `4a92c93c…5b8` | 3 | 23, 0, 22 | 1, 3, 1 |
| `fix` (first gate version) | `1cc98d2c…7a2` | 3 | 0, 0, 0 | 4, 4, 3 |

- Stopping the advertiser alone made the controller accept the connect: the advertiser is the activity in the way.
- The mirror case was also caught (`base` boot 2): the adapter connect was already pending when the phone linked, and the pod advertiser's restart was refused with the same code (`CTS advertising=0 rc=519`).
- Without a phone link the advertiser and the adapter connect run together: every adapter-first boot in this and earlier records linked.
- With both links up the host has no connection slot left (`CONFIG_BT_NIMBLE_MAX_CONNECTIONS=2`), so advertising fails with `rc=6` (`POD state what=adv detail=start-failed`, the "possibly related" note in #126).

Not established: the controller's internal accounting. The sdkconfig budget (`CONFIG_BT_CTRL_BLE_MAX_ACT=4`: "two connections, one advertiser and one scanner or initiator") counts three activities here, yet the controller refuses. Raising `BT_CTRL_BLE_MAX_ACT` was not tried; it would cost internal RAM and leave the controller able to accept a third central the host cannot hold.

**Bench limit.** The PC has one Bluetooth radio. Once the gate let the controller accept the connect, the connect could not complete while the PC also held the phone link: Windows does not take a second link from the same board, so those attempts ended in the stuck-connect watchdog (`connect_stuck`). Adapter-ready with the phone still linked therefore needs a separate phone or the real adapter (below).

## Fix

`firmware/include/mfd/ble_adv_gate.h` (portable C, host tests in `firmware/test/ble_adv_gate_test.cpp`) decides; `cts_bench.c` applies it to the pod advertiser; `vgate_bench.c` reports the adapter connect's start, end and the link's loss on the host task.

- An adapter connect starting while the phone is linked first stops the advertiser (`CTS advertising=0 held=adapter-connect`), and restarts it (`CTS advertising-resume after=adapter-connect`) when the connect ends, unless the adapter then linked.
- With phone and adapter both linked an advertising start is not attempted (`CTS advertising=0 held=links-full`); it is remembered and resumes when the adapter link drops (`after=adapter-down`), so the pod advertises again beside the phone as designed.
- A phone that links during a pending adapter connect gets the same hold instead of the failed restart.
- Without a phone link nothing changes.
- A 20 s safety bound releases any hold whose end was lost (`CTS advertising-hold-timeout`); the stuck-connect watchdog releases at most after 16 s. A host reset clears the gate.

## Results with the fix (2026-12-06 UTC)

Image: `live` from this branch on `main` `e34ea84`, app SHA-256 `564d6029…0462` (2,343,248 B; `main` is 2,342,240 B), written app-only at 0x10000, NVS kept. Times are host seconds after the console `restart` unless marked board time.

**PC as the phone, phone first** (`fix2`, 3 boots, phone link ended by the bench after 25 s):

| Boot | Phone linked | Adapter attempts refused (`rc=519`) / accepted | Holds / resumes | Adapter ready |
|---|---|---|---|---|
| 1 | 2.83 s | 0 / 4 | 3 / 2 | 34.81 s, 2.1 s after the phone left |
| 2 | 9.81 s | 0 / 4 | 3 / 3 | none in 40 s (phone left at 39.3 s) |
| 3 | 1.89 s | 0 / 4 | 5 / 3 | 33.60 s, 2.0 s after the phone left |

Every attempt beside the PC's phone link was accepted and then ended in the watchdog (the one-radio limit above); each hold was followed by a resume, `hold_timeout=0`, `adv_fail=0`. When the phone left, fast advertising came back at once beside the pending connect, and the next attempt linked. Against `base` on the same bench: 23 and 22 refusals and no attempt accepted until the phone left.

**The owner's iPhone, RE app** (it linked to the board on its own during the `afirst` and following runs; link parameters 30 ms / 720 ms, not the PC's 60 ms / 9.6 s):

| Run | Order seen | Gate | Adapter | OBD |
|---|---|---|---|---|
| `afirst-1` | phone at 0.84 s (board time), then adapter connect | advertiser held at 1.44 s; not resumed (`links-full`) | ready 0.63 s after the hold, phone still linked | polling to the end of the 40 s capture, valid RPM, 270 requests, no drop |
| `afirst-2` | adapter connect pending when the phone linked at 0.88 s | the advertiser's restart held (`held=adapter-connect`) instead of refused | ready, phone still linked | 266 requests, no drop |
| `nophone-1`, `nophone-2`, `iphone-1` | phone first | held, connect accepted | ready with the phone linked, every time | not valid: bench artefact below |

The pod side kept working with both links up: time (`what=time`), the phone's service and characteristics were found within about 1.7 s of the link in both `afirst` boots.

**Bench artefact found and fixed in the bench.** In the last three runs the board linked to a stale copy of the simulator's service: `order_bench.py` then started a new `vgate_sim.py` per boot, Windows kept the killed process's GATT service registered, the board's writes to it failed (`write_fail status=270`, ATT 0x0E) and the acquisition dropped the link. The simulator received nothing. The bench now keeps one simulator for the whole run and switches its advertising (`--advertise-on-stdin`, lines `adv` / `stop`). With that (`fix3`, 3 boots, no phone in range) every boot linked 1.1–2.3 s after the adapter advertised, `write_fail=0`, no drop, no hold: the no-phone path is unchanged.

**Final image** (comments only changed since `564d6029…`): app SHA-256 `e63f5c73e4740ce1c62cf66a4d81dae6b6c887b25843986581b8a375c0bfb6c3`, `elf=29cb1e5c`, now on the board. PC as the phone, 2 phone-first boots: 0 refusals, 8 accepted, every hold resumed, adapter ready 2.7 s after the phone left (boot 1; in boot 2 the phone left at 39.6 s, after the capture's end for linking). Adapter only, 5 boots: ready at 3.5 s in one boot and at 12–13 s in the others, where the first connect stalled into the watchdog. The gate takes no part there (no phone, `adv_held=0`), and `main` (`4a92c93c…`) gave the same on the same bench (3.5 s, 13.3 s, 13.6 s; one stall each in boots 2 and 3). This reading is not verified: the board restarts while Windows still holds the previous boot's adapter link, so the stall belongs to the bench, not the image.

**Not yet tested:** the real Vgate with a real phone linked first (the motorcycle case of `LOG00234`), a ride, and more than two real-phone boots with a healthy simulator.

## Commands

```powershell
firmware/build.sh live
python -m esptool --chip esp32s3 -p COM3 -b 460800 --after hard_reset write_flash 0x10000 firmware/waveshare/builds/live/interceptor650_mfd.bin
python tools/ble/order_bench.py COM3 <private dir> --boots 3 --seconds 40 --phone-hold 25 --prefix fix
python tools/ble/order_bench.py COM3 <private dir> --boots 2 --seconds 40 --order adapter-first --prefix afirst
python tools/ble/order_bench.py COM3 <private dir> --boots 3 --seconds 60 --real-phone --prefix phone
```

`order_bench.py` and `phone_link.py` need `winrt-Windows.Devices.Bluetooth`, `.Advertisement` and `.GenericAttributeProfile` 4.x and pyserial 3.5. Raw logs are private (`~/mfd-private/issue126/`).
