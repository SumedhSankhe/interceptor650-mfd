# ANCS stand-in (bench simulator of the iPhone's ANCS server)

A Windows PC plays the notification provider so the board's ANCS client (discover ANCS by UUID after encryption, subscribe Data Source then Notification Source, Get Notification Attributes / Get App Attributes on the Control Point) can be exercised deterministically without a phone. It tests the board, not Google Maps. All content is synthetic with fictional street names.

## Files

- `standin_protocol.py`: pure stdlib engine. Encodes Notification Source events, parses Control Point commands, builds and fragments Data Source responses (payload default 20 bytes, configurable), applies max-length truncation, returns ANCS errors 0xA0 to 0xA3, records every command with a timestamp, and records violations. `ASSUMPTIONS` lists every behavior the ANCS spec leaves open.
- `standin_scenarios.py`: scenarios (navigation session, unrelated apps, 100-notification PreExisting burst, redacted previews, removal mid-fetch, Service Changed, disconnect, exact-multiple-of-payload responses) and a radio-free `ReferenceClient` (two-stage fetch, allowlist; `naive=True` requests text for every app) with an in-memory `Loopback`.
- `standin.py`: WinRT driver. Imports `winrt` and `bleak` lazily.
- `test_standin.py`: unit tests.

## Violations reported

- `text_requested_for_non_allowlisted_app`: any attribute other than AppIdentifier requested for a notification whose true app is not allowlisted (default `com.google.Maps`). The stand-in knows the real app, so a first request that bundles Title with AppIdentifier is caught too.
- `perform_notification_action`: any Control Point command 2. It is never executed and is answered 0xA3.
- Warning: Data Source subscribed after Notification Source.

`standin.py` exits with status 2 when a violation was recorded.

## What it cannot prove

- Anything about Google Maps: whether it posts notifications, their category, text, update behavior or app identifier.
- The iOS permission prompt, the "Share System Notifications" toggle, Show Previews or Focus behavior. Redaction is simulated as zero-length attributes, which is itself an inference.
- iOS reconnection, bonding with an iPhone, iPhone timing, MTU and connection parameters, Service Changed semantics.
- Exact iOS edge behavior where the spec is silent (unknown UID error code, truncation at UTF-8 boundaries, empty attribute lists): see `ASSUMPTIONS`.

## Feasibility verdict: UNCERTAIN, leaning feasible

The board is the GAP peripheral; Windows must be GAP central and also serve GATT on that same link.

Evidence in this repo (docs/verification/radio/ble-concurrent.md, tools/ble/windows_peer.py `TimeServer`, tools/ble/dual.py):
- The board was GAP peripheral toward a Windows central (bleak client) and, over that same link, a GATT client reading a Windows `GattServiceProvider` service that required encryption and authentication. 183 of 183 reads in the endurance run succeeded. This is the closest precedent and supports the topology and authenticated reads.
- Windows as GATT server with the board as central, with CCCD subscription and notifications, passed in the single-role and coex benches (a different link direction).

Not evidenced, so unverified:
- Windows delivering notifications from a local server to a board over a link Windows initiated (the precedent used reads only).
- Windows accepting the official ANCS UUID in `GattServiceProvider.CreateAsync`. I could not verify whether it is reserved or blocked (from memory of Microsoft documentation, which I could not check). `--uuid-set test` swaps the first UUID group to `7E57000n`; the firmware would need a matching test-UUID compile option (not part of this tool).
- Service Changed: Windows has no API for it; the stand-in recreates the service, best effort.
- Windows cannot set an advertised name, and it serializes GATT requests across stand-ins; earlier benches saw address rotation and re-pairing (record above).

Run a probe first (`--scenario none`): the log shows whether the board discovered the service, enabled the CCCDs and wrote the Control Point.

## Running

Unit tests (no radio, stdlib only):

    python -m unittest discover -s tools/ancs -p "test_standin*.py"

Radio (Python 3.13; bleak 3.1.0 brings the WinRT 4.2.1 projections; pyserial and esptool are not needed here; see docs/verification/radio/ble.md):

    python tools/ancs/standin.py PRIVATE/standin.log --name BOARD_NAME --scenario navigation_session
    set ANCS_STANDIN_PASSKEY=123456   (only if the board uses passkey pairing; never logged)

Options: `--address`, `--payload N` (MTU minus 3), `--uuid-set official|test`, `--plain`, `--allow APP_ID`, `--linger`. The log file must not exist. Keep logs outside the repository. Pairing is temporary and removed on exit. The radio driver has not been run.
