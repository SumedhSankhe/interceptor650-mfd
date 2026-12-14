# Report 4: phone side (TripperDash++, iOS Wi-Fi + BLE)

Returned as text by the research agent (its file write was refused); saved verbatim in substance. Labels: [pub] public source, [repo] repository, [unk] unknown.

## 1. TripperDash++
- Third-party iOS app by Martin Kolaci (kolaCZek). iOS 18.6+, free, App Store and TestFlight. [pub] https://github.com/kolaCZek/TripperDashPlusPlus, https://tripperdash.kolaczek.cz
- Licence PolyForm Noncommercial 1.0.0. Not affiliated with Royal Enfield. [pub]
- Dash side: SSID `RE_XXXX_XXXXXX`, 192.168.1.1, AP passphrase is the app's fixed public `12345678`, documented in https://github.com/kolaCZek/better-dash. [pub]
- Handshake: RSA public key from dash, encrypted session key back, carrying the SSID; the SSID is the only check described. No serial or identity check described. [pub]
- Video: OSM raster tiles rendered on the phone, 4 fps, 526x300, H.264 baseline about 512 kbps, keyframe every second. Tiles and routing use cellular; dash Wi-Fi carries video and records only. [pub]
- Sends call card and Apple Music info; messages not mentioned. [pub]
- Autozoom not publicly described (README mentions joystick zoom); v2 README's autozoom statement is repo-only.
- Dash simulator exists (`tools/fake_dash`, Docker; README: not a protocol authority) and an in-app Demo Mode. [pub]
- Background: keeps running while locked via background location; auto-reconnect after calls/drops; Connect button since 1.2.0; Low Power Mode makes the map stutter. [pub, releases page]
- Battery: developer says lower than the official app but noticeable on long rides; no independent reports. [unk]
- App Store version 1.2.0 (12 Dec). v2's record does not name the app version tested; record it. [repo]

## 2. iOS on a no-internet AP
- Apple DTS: on a manually joined network with no internet, iOS usually keeps the default route on cellular. [pub] https://developer.apple.com/forums/thread/666276
- Real risk: iOS leaving the accessory AP for a known network (home Wi-Fi). DTS recommends `joinOnce`. [pub] https://developer.apple.com/forums/thread/848895
- Which join method the app uses: [unk]; the app relies on iOS auto-join and prompts.
- Do not fake internet reachability on the board: iOS would then route over Wi-Fi and starve cellular maps.
- No recorded observations of: no-internet label, cellular use while joined, rejoin on the next ride, locked phone, call interrupting the link. [unk]

## 3. One iPhone on BLE and Wi-Fi to the same board
- ESP-IDF 5.5.6 coexistence table marks SoftAP + BLE combinations as unstable ("C1"); station + BLE is the supported mode. [repo docs/research/ble-wifi-coexistence.md]
- v2 proved SoftAP + video + one BLE central (Vgate simulator) for about 35 minutes; never with the iPhone BLE link; `MAX_CONNECTIONS=1`, no NVS bonds. [repo firmware/v2/README.md, sdkconfig.defaults]
- Merged image needs two BLE links + SoftAP + decode + NVS bonds with internal RAM floor already about 9 KB in v2: the main integration risk, not iOS.
- Workarounds: stand-in test AP + Vgate + iPhone bond for 30+ minutes; pin Wi-Fi to one core; keep BLE traffic light.
- v1's stored bond reconnects in about 1 s; dropping the RE app removes the "Already connected" bond conflict. [repo]
- iPhone radio coexistence and phone power: [unk], to be measured.

## 4. Risks
- App updates have already changed stream timing, look-ahead encoding and packet filtering. Log the app version, regenerate the decoder warm-up SPS/PPS per version, keep the host test and fake dash.
- No identity requirement known; v2 logs the SSID match and accepts any valid decrypt.
- No PEM or key in the v2 checkout; RSA-1024 key generated at boot in RAM; AES key not logged.
- Only literal credential: AP passphrase `12345678` (v2 main.cpp:43), the app's public constant. Keep separate from the maintenance AP password. AP is joinable by anyone in range.

## 5. Rider experience
- Bring AP and K1G listener up first; app retries through boot delay. Show "open the app and tap Connect".
- States: no station, connecting, no route, live map, video stalled (freeze or text fallback marked stale), link lost with age. v2 already ages link (5 s) and nav (3 s).
- Reconnect after phone sleep or a call untested; test by toggling Wi-Fi mid-route.
- Calls: ANCS (v1) vs K1G call card; owner's full-Navigation note conflicts with v2's never-read-calls scope: owner decision.
