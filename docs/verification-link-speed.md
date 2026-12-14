# Phone link speed, three states (2026-12-12)

Owner decision from the 2026-12-12 night ride (items 4 and 5 of the build list). Branch `claude/night-ride-build-8c726a`, pull request against `main`; not merged, not flashed. Ride evidence: [verification-ride-2026-12-12.md](verification-ride-2026-12-12.md) (in open PR #195, not yet on `main`).

## Measured on the ride

- The board-to-iPhone link stayed at interval 30 ms, latency 0, supervision timeout 720 ms for the whole 69.6 min (`CTS ... itvl_us=30000 latency=0 timeout_ms=720`). The board never asked for anything else: the iPhone is the central and chooses the parameters.
- iOS reported the Royal Enfield app at 20 % of the day's battery and about 11 h of extra background time. Cause not established; the link timing is one candidate, not a measured cause.

## Decision (owner)

Three states, chosen from the engine and the RE app. Decision logic: `firmware/include/mfd/link_speed.hpp` (portable, host-tested by `firmware/test/link_speed_test.cpp`). NimBLE side: `firmware/waveshare/main/link_speed.cpp`, option `MFD_LINK_SPEED`, on in `live` from the owner's decision of 2026-12-13 and in `live-alerts` (previously off in `live`, like phone battery logging).

| State | Entered when | Request | Why these numbers |
|---|---|---|---|
| Fast | engine running AND guidance frames arriving | interval 30 to 45 ms, latency 0, timeout 6 s | the ride's fast setting. Apple needs max >= min + 15 ms, so 30 ms cannot be pinned; iOS picks inside the range. |
| Slow | engine running, no navigation | 285 to 300 ms, latency 0, timeout 6 s | an alert is a notification plus the board's two-step fetch, about 3 intervals worst case: 0.9 s at 300 ms ("within about 1 s") |
| Slowest | engine not running, after a 45 s hold | 990 to 1005 ms, latency 0, timeout 6 s | owner, 2026-12-12 night: about 1 s instead of the slowest allowed (1995 ms), because waking from it took 21 s. Latency 0 because on the bench the wake took about 21 s from both 1995 ms / latency 2 and 1005 ms / latency 4, and four of five wakes from latency 4 collided; latency saves the phone nothing (it only lets the board skip events) |

Definitions (decisions, not measurements):
- **Engine running**: the application's engine state is Running: ECU linked and RPM > 0 and fresh. RPM 0, OBD not linked, or RPM stale all count as not running. The OBD supervisor notes it every 5 s; a note older than 20 s counts as not running.
- **Hold**: 45 s (the owner's range was 30 to 60 s). The engine counts as running for the first 45 s of every phone link, so the board does not slow down before it knows.
- **Navigating**: a guidance frame (not a phone-warning frame) arrived within the last 15 s. The app resends every 1.3 s while a route is active, so 15 s bridges a dropout without flipping Fast and Slow.
- **First request**: not before the link has been up 10 s (pairing, discovery and ANCS setup run first); no request sooner than 10 s after the previous accepted one; one request outstanding; no answer in 8 s counts as refused; after every candidate of a state is refused, that state is retried after 30 s.

Apple *Accessory Design Guidelines* R32 Update 1, section 57.6, as the owner summarised it (the PDF is private and not in the repository): latency <= 30; supervision timeout 6 to 18 s; interval min >= 15 ms and max <= 2 s, both multiples of 15 ms; max >= min + 15 ms (or both 15 ms); max x (latency + 1) <= 6 s; timeout > max x (latency + 1) x 3. `apple_valid()` encodes these and the test runs every table entry through it. iOS may reject a request and ignores the Peripheral Preferred Connection Parameters characteristic, so the board sends connection parameter update requests (`ble_gap_update_params`).

## Waking from Slowest (bench 2026-12-12 night, then changed)

Measured with the owner's iPhone on `083b224`: from Slowest at 1995 ms, latency 2, a request for Slow took 21.0 s to apply (about ten connection events). The 8 s request timeout had already called it refused, so the change was logged as the phone's own (`speed_phone`), Slow was backed off for 30 s and asked for again, and one retry collided (HCI 0x2A, status 554). Changes:

- **Slowest is about 1 s** (990 to 1005 ms), owner's choice. **Latency 0:** a first build with latency 4 woke in 21.4 s as before, and four of five wake requests from it ended in a collision (status 554, HCI 0x2A). The wake time follows interval x (latency + 1), about 3.5 of those, so latency 0 at 1 s should wake in about 4 s.
- **A collision is retried after 2 s,** not counted as a refusal (after 5 in a row it counts as one).
- **The request timeout scales with the link:** 8 s plus 14 intervals of the link as it is now (22 s from Slowest, 8.4 s from Fast).
- **Late and phone-started updates are credited:** an update whose values match a state's candidate counts as that state, so the board does not ask again for what the link already has (`speed_phone ... credited=<state>`).
- **Key on starts the wake:** the ECU starting to answer counts as the engine starting, so the request goes out before the first RPM; with no RPM, the 45 s hold returns the link to Slowest.

### Bench results of the fix (2026-12-12 night, agent, owner's iPhone, PC Vgate simulator as key on)

All builds `live-alerts` from branch `claude/link-speed-wake`, flashed app-only to `ota_2`, digest verified, `otadata` unchanged. Serial logs private.

| Build | What changed | Wake to Slow (request to applied) |
|---|---|---|
| `083b224` (main) | as merged | 21.0 s, counted as refused, then retries and one collision |
| `15938ae` | Slowest 990-1005 ms, latency 4 | 21.4 s; four of five requests collided (554) |
| `9917b2b` | latency 0, collision retried after 2 s | every link-layer request collided, nine in a row, no wake |
| `58a2a91` | retry over L2CAP | collision, then L2CAP accepted in 1.3 s, applied 9.6 s after it was sent; 19.5 s from key on |
| `41b7c7c` | any request for a shorter interval goes over L2CAP; key on noted when the adapter link is ready | **9.0 s**, first request |

Requests to a slower setting mostly went through over the link layer in 0.4 to 3.6 s; one (300 to 1005 ms on `41b7c7c`) collided and the L2CAP retry applied in 3.9 s. In the last run the request went out 4.9 s after key on only because Slowest had been accepted 5.1 s earlier (the 10 s dwell); on a bike parked longer than that it goes out at key on. After a restart the iPhone once rejoined at the old 1005 ms, which is why the rule is "shorter than now" rather than "from Slowest". No panic or reset in any run. Not verified: a ride; how iOS handles L2CAP requests over hours; the engine-on wake while the RE app is navigating (Fast).

## Item 5: supervision timeout

The 720 ms timeout is outside Apple's 6 to 18 s. Every state above requests 6 s or 18 s, so the timeout is in range in all three. Cost: the controller notices a vanished phone after 6 s instead of 0.72 s. The face does not depend on that: navigation goes stale 3 s after the last frame.

## Log lines (every request and its result)

```
LINK src=phone ev=speed_req  to=<fast|slow|slowest> attempt=<n> itvl_ms=<min>-<max> latency=<n> timeout_ms=<n> rc=<n>
LINK src=phone ev=speed_res  to=<state> ok=<0|1> status=<n> itvl_ms=<n> latency=<n> timeout_ms=<n>
LINK src=phone ev=speed_phone status=<n> itvl_ms=<n> latency=<n> timeout_ms=<n>      (an update the phone started)
LINK src=phone ev=speed_peer_req itvl_ms=<min>-<max> latency=<n> timeout_ms=<n>      (the phone asked; accepted)
```
A request counts as accepted only when the link then sits inside it (interval in range, requested latency and timeout): an iPhone may answer "success" and keep its own values, which is logged `ok=0`. The existing `CTS updated=1 itvl_us=... timeout_ms=...` line also prints after every update.

## Verification

| Check | Result |
|---|---|
| `firmware/test/link_speed_test.cpp` (Apple rules, table entries, NimBLE unit conversion, the three states and their timing, the hold, a stop at a light, refusals and the fallback, a "success" with other values, no answer, send error, reconnect) | PASS, 2026-12-12, g++ 13 in the build image, `-std=c++17 -Wall -Wextra -Werror -pedantic` |
| `firmware/build.sh live-alerts` | PASS, builds with `MFD_LINK_SPEED`; sizes in [verification-night-ride-build-2026-12-12.md](verification-night-ride-build-2026-12-12.md) |
| On the board, with an iPhone | PASS in part, 2026-12-12 night: Slow and Slowest granted by the owner's iPhone; waking from Slowest took about 21 s and was not credited as the board's own answer (retry, one HCI 0x2A collision); Fast not tried with the iPhone ([board check](verification-night-ride-build-2026-12-12.md#board-check-2026-12-12-night-agent-owners-iphone-nearby)) |

## Not verified (everything on the board and on a ride)

- Whether the iPhone accepts each request, and with which values. This is the main risk: Fast asks for a range, Slow and Slowest ask for values iOS has not been seen to grant. The first ride should be read from the `speed_req` and `speed_res` lines.
- Whether Slowest at about 1 s leaves the link stable in a pocket, and how long the RE app and ANCS take to recover when the engine starts again (up to one 1995 ms interval before the board's request is sent, then the iPhone's decision).
- That alerts really arrive within about 1 s at 285 to 300 ms, and that the RE app's frames (every 1.3 s) survive a 300 ms interval.
- That the change lowers the RE app's share of the phone's battery: nothing here measures it.
- Behaviour with Wi-Fi maintenance and the ANCS reconnect paths; a phone that connects while the board is in Slowest.
- `live` does not carry it (option off).
