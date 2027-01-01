# RE app stuck on "connecting" when opened late

Development board, owner's iPhone with the Royal Enfield app, Vgate simulator connected, 2026-12-31. `v0.3.0` and `v0.3.1` have the fault.

**Cause.** About 12 s after the phone connects, the board asks for a 300 ms link when the app is not navigating ([link speed](link-speed.md)). When the
app is opened, the phone indicates Service Changed and the board looks up the phone's services again. It did the clock (CTS) and alerts
(ANCS) first and the app's own characteristic last, so its reply to the app's `30 00` came late.

| Build | Link | `30 00` to reply | App |
|---|---|---|---|
| `v0.3.1` | 300 ms | 13.2 s | stuck |
| `v0.3.1` | 300 ms | 15.9 s | stuck |
| `v0.3.1`, board restarted with the app open | fast, just connected | 1.7 s | connected |
| first version of the fix | fast, just connected | 1.3 s | connected |
| first version | 45 ms | 0.27 s | connected |
| first version | 45 ms | 0.04 s | not confirmed; the phone removed the app's service 2 s later |
| first version | 300 ms | 2.1 s | stuck |
| second version | 300 ms | 0.08 s | connected |
| second version | 300 ms | 0.08 s | connected |
| this fix | fast, just connected | 1.1 s | not confirmed |
| this fix | 300 ms | 0.04 s | connected |
| this fix | 300 ms | 0.03 s | not confirmed |

This fix is the second version plus one change: the clock setup also waits while the alerts setup is running. In the second version the two
overlapped and the alerts setup logged an error (`dsd-st-10`) before it subscribed. 
Apps: second version ELF `d7fa6ba6b…`; this fix 2,626,800 B, SHA-256 `5c9753c4…2b577`, ELF `2c6f2578b…`.

**Inferred:** the app stops waiting somewhere between 1.7 and 2.1 s. The times are from the board's log; whether the app connected is the owner's observation.

**Fix** (`phone_gatt.h`, `pod_listen.c`, and the other clients' waits):
- The board looks for the app's characteristic 0.1 s after each Service Changed. In the second version it was known 1.2 and 1.5 s before the app's first frame.
- The search stops at the first match, which saves two round trips.
- ANCS, CTS and the phone battery wait 8.5, 9.5 and 10.5 s after the last indication. The phone sent two indications up to 8.1 s apart.
- A reply that is waiting keeps the other clients off the link for up to 30 s.
- A search that was running when an indication arrived is repeated.
- A search that NimBLE ends with `BLE_HS_EBADDATA` after it found the service counts as complete (seen on 2026-12-14).

**Cost:** phone alerts come back later after the app is opened or closed: 18.0 s after the last indication in the one case measured (second
version, 300 ms link), against 13.8 s in the one case measured before the fix.

**Crash during the test (2027-01-01).** The board reset 42 s after the confirmed opening on this fix (210 s uptime): `INT_WDT` on CPU 0, in
`i2c_isr_handler_default` (`i2c.c:580`), interrupting the Bluetooth controller's `r_rwbtdm_isr_wrapper_hack`; decoded with the exact ELF. This is the
pattern of #165, seen in many builds before this change; its cause is open. The phone had closed the app 14 s before. Whether this change affects how
often it happens is not known. The phone link came back 5 s after the restart.

**Not verified:** directions after a late opening on this build (no route was running); the engine-off link (about 1 s interval); a ride; first
pairing of the app. There is no host test: the code runs inside NimBLE callbacks.
