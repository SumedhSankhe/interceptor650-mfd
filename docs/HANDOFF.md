# Agent handoff and working agreement

## Epic-aware execution

Use the [epic and milestone mapping](roadmap.md#epic-organization-2026-12-01) when planning work. Every new actionable issue should identify one primary epic (#50–#59), milestone, dependencies, acceptance criteria and execution constraints. Cross-cutting PRs may reference multiple epics. Preserve the owner's approvals, existing issue scope and verification criteria; do not create speculative child issues for every unchecked epic deliverable. Prioritize #51/#15 for live telemetry (#2 closed 2026-12-02); #48 closed with PR #61. Native GitHub hierarchy and milestone operations remain separate administrative work.

GitHub is the shared, durable engineering record. ChatGPT Project chats and Codex threads are useful working context but are not the authority for implementation status. Do not depend on model memory or assume access to the other agent's conversation.

## Independent BLE bench

Both BLE roles passed independently against a Windows peer; see the [BLE qualification report](verification/radio/ble.md) for the bench procedure, measurements and the PASS/FAIL/UNTESTED table. Reproduce with `tools/ble/central.py` and `tools/ble/peripheral.py` and the two diagnostic images described in the [target README](../firmware/waveshare/README.md). The diagnostic is not a provider: #15 still needs the delivered adapter's GATT layout, pairing model and timing after #2, and #7 needs an iPhone. Do not infer BLE with Wi-Fi from these results; concurrent central and peripheral operation is covered by #32 below. Radio images keep 58-row draw buffers; since 2026-12-01 they allocate one ([draw-buffer record](verification/display/draw-buffers.md#owner-decision)).

## Firmware build handoff (#48)

Build images with `firmware/build.sh <variant>` (`--list`, `all`) from the repository root in Git Bash. See [firmware builds and manifests](../firmware/docker/README.md) and the [record](verification/build/reproducible-builds.md).

- **Where outputs go.** Outputs and `mfd-build-manifest.json` land in `firmware/waveshare/builds/<variant>/`.
- **Citing a build in a record.** Cite the manifest's commit, dirty flag, app and ELF SHA-256, and `app_desc.sha256_excluding_build_time`. Cite the full base digest, not `v5.5.6`. Historical records stay as written.
- **Base image (owner, 2026-12-02).** `live` is the image the board runs: Vgate OBD acquisition, phone time with persistent bonds, the gen2 face, and the startup animation (#75) before the dashboard. After any bench session, restore the board to `live` (app at 0x10000) and keep its `nvs`, which holds the phone bond; restoring an older `nvs` loses the pairing. The phone pairs once through nRF Connect with a one-time `key` set over USB, then needs one tap in Settings > My Devices after each board power-on. Capture the USB serial log on whatever powers the board, with `tools/cts/bench.py` (no reset); macOS and Windows steps are in "Live image and capturing its log" in the [target README](../firmware/waveshare/README.md).
- **Concurrency.** Never run two builds on one checkout at once, because they share `managed_components`.
- **What `live` contains (owner, 2026-12-13, PR open).** `live` now also carries phone alerts, display rotation 60 degrees, phone battery logging and three-state link speed, with the same options as `live-alerts`, which is now a duplicate (retire or alias: owner decision). Open ADR-021 gate items are listed in the ADR and in PROJECT_STATE.
- **Image cleanup (2026-12-13, PR open).** The image no longer carries stock LVGL fonts or themes (the default font is set in the root `CMakeLists.txt`), only the widgets the firmware creates, and the platform components compile with `-Os`. A new screen that needs a widget, a stock font or a theme has to turn it on in `sdkconfig.defaults` first. A new font size goes into `gen3_text.hpp` (and, to compress it, `COMPRESSED` in `tools/fonts/gen3_fonts.py`). `MFD_LEGACY_FACES` no longer builds. The `scanner` local-only variant builds again (own sdkconfig layer for the bar widget, own `gen3_l40` font); it stays off the board and is built only when the owner wants to scan all the codes. Sizes, checks and what was not tested: [verification/display/image-cleanup.md](verification/display/image-cleanup.md).
- **Which variants to build.** `all` (and CI) builds only images that run on the bike, which today is `live` (owner, 2026-12-02). `dashboard`, `endurance`, `endurance-58`, `obd` and `qemu-endurance` are local only: build them by name, and nothing checks that they compile. The ten finished benches are retired (owner, 2026-12-02): name one explicitly to rebuild a record's image, and expect that it may need fixing first. For a change, build the variants it touches, not `all`.
- **CI on `main`.** Host and embedded workflows accept `workflow_dispatch`. No run happened on `main` for `9bca70b` (#63) or `c9d69ec` (#65), but push runs resumed afterwards and both workflows passed at `a7bd478` (#79).
- **Study and emulator radio images.** These still use `firmware/virtual/idf.sh`, now pinned by digest, and still need `WAVESHARE_VENDOR_HOST`.

Owner decisions:
- decided 2026-12-02: keep the compile timestamps; `CONFIG_APP_REPRODUCIBLE_BUILD` stays off, so compare rebuilds by `app_desc.sha256_excluding_build_time`;
- decided 2026-12-03 (#57): the app version comes from `vX.Y.Z` release tags, computed by `build.sh` on the host (`firmware/build.sh --version`); releases are full releases since 2027-01-01 (pre-releases before), the first tag is `v0.1.0` ([build README](../firmware/docker/README.md#app-version));
- whether to publish the build image or vendor the Waveshare tree (Apache-2.0); today it is fetched at build time and nothing is published.

## Releases (#57)

To cut a release of `live`, follow the checklist in [releases](releases.md).

- **How it starts.** The owner pushes a `vX.Y.Z` tag on a commit in `main`. The [Release workflow](../.github/workflows/release.yml) then builds `live` and creates a **draft release**; nothing is published automatically.
- **Who does what.** Tagging and publishing are owner actions (AGENTS.md). An agent can check the commit and `firmware/build.sh --version` beforehand, and verify the draft's files against `SHA256SUMS` afterwards.
- **Current state (2026-12-04; main has moved on, see the [2026-12-05 checkpoint](PROJECT_STATE.md#checkpoint-2026-12-05)).** `v0.1.0` is tagged on `53df18978c08`; its draft pre-release was checked and its files flashed and checked on the board ([record](verification/build/release-v0-1-0.md)). Publishing is the owner's action and is not done by agents. Contents and unverified items: [PROJECT_STATE](PROJECT_STATE.md#first-release-v010-of-live-prepared-2026-12-04).

## Bench pause and log handling (owner, 2026-12-07)

- **No more testing** until the unit is ready to be mounted on the bike in its enclosure. Don't start bench sessions, soaks or new board images until then. State: [PROJECT_STATE](PROJECT_STATE.md#bench-pause-and-2026-12-07-merges).
- **Getting logs off the card.** Procedure: [log-download.md](log-download.md). Downloads are not checked (no size or CRC check, no retry; owner, 2026-12-08). **Get a ride log over Wi-Fi maintenance, only the named stem** (owner, 2026-12-12: logs are cleared between sessions, so a plain USB fetch re-downloads every stem first); see [one named log](log-download.md#wi-fi-one-named-log). The USB fetch can also come down short by a 1,536-byte line while the board is logging (#161).
- **If you fetch over USB anyway:**
  - fetch only a file that is no longer being written;
  - run exactly one fetch process, and check that nothing else holds the port first;
  - don't reset the board to clear a hang without asking the owner.
- **USB fetch, 2026-12-08.** A failed transfer had a stray `MAINT healthy=1` line in place of one `SDB` line. A retry of the same file passed the CRC check; the check has since been dropped from `fetch.py`. See the [ride record](verification/rides/ride-2026-12-08.md#usb-fetch-161-measured).
- **One boot, one stem (ADR-019).** `LOGnnnnn.TXT` and any `LOGnnnnn.IMU` share the `boot_id` on the reset line. Time IMU samples at the measured rate (about 110.8 sets/s), not the header's `odr_hz=125` (owner, 2026-12-07: 110 is fine).

## Night-ride build handoff (2026-12-12)

State and the unverified list: [PROJECT_STATE](PROJECT_STATE.md#night-ride-build-2026-12-12-pr-open). The owner reviews the renders in `docs/research/mfd-hmi-gen3/night-ride-2026-12-12/` before any board work, approves the `0103` wording and the roundabout fallback, and flashes `live-alerts` into `ota_2` (never `ota_1`; factory holds release-tagged images only). After a ride with it, read the `LINK src=phone ev=speed_req` and `speed_res` lines to see what the iPhone granted ([record](verification/phone/link-speed.md)). Do not merge without the owner.

## v1 + v2 integration handoff (2026-12-13)

Decision and gate: [ADR-024](adr/README.md#adr-024--one-image-tripperdash-navigation-over-wi-fi-as-a-fifth-screen); state: [PROJECT_STATE](PROJECT_STATE.md#one-image-with-tripperdash-navigation-2026-12-13-decided). Tracking issue #210; research PR #208.

- **Plan.** Small PRs on `main`, each reviewed and merged by the owner; nothing stacked on `v2/wifi-nav`. Order: this docs PR; host-side portable K1G navigation provider with a mock provider and tests; build PR for `esp_h264`, its notices entry and `live-nav`; full capability on `ota_1`; measurements; then the `live` switch PR. Do not merge any implementation PR without the owner's approval.
- **Approach.** Variant `live-nav` (option `MFD_MAPNAV`) on `main`, with the pod path off in that variant only. `live` is untouched until the owner switches it.
- **Board work.** `live-nav` builds go to `ota_1` (owner, 2026-12-13: the stand-alone v2 build there is retired); `live` dev and bench builds stay in `ota_2`; factory holds release-tagged images only. Never erase `nvs` (it holds the phone bond). Restore the board to `live` after any bench session, as before.
- **Before sealing.** App slot sizes may change (the partition table comment must follow). After sealing only OTA slots can be written. The first full build on the board and the Wi-Fi rollback proof come first.
- **Licence.** TripperDash++ is read for protocol facts only; no app code is copied. `espressif/esp_h264` gets a notices entry when added.
- **Measured so far.** Only the iPhone BLE reconnect without the RE app, on `live` (bench, 2026-12-13, [record](research/v1-v2-integration/7-b1-reconnect-2026-12-13.md)); the rest of the ADR-024 gate is not done. Do not push tags or publish releases; those are owner actions.

## Fill-up counter handoff (2027-01-01)

State and what is untested: [PROJECT_STATE](PROJECT_STATE.md#fill-up-trip-counter-2027-01-01-pr-open). A history view reads the records through the interface in [research/fill-up-counter.md](research/fill-up-counter.md#history-format-and-interface-mfdfillup_historyhpp). First checks on the board (to `ota_2`, never `ota_1`): hold, both wheels and buttons with a real finger; free NVS space; the averages in a record against a ride log; pull power mid-count and compare; `stack_hwm` of the `obd` task; then a ride against the bike's trip meter. Do not merge without the owner.

## IMU radar handoff (2026-12-13)

State, decisions and the untested list: [PROJECT_STATE](PROJECT_STATE.md#imu-radar-2026-12-13-pr-open); record: [verification/board/imu-radar.md](verification/board/imu-radar.md). Do not merge without the owner. Before any board work with it: flash to `ota_2` only (never `ota_1`); the first checks on the bike are the axis check (lean to each side, then a brake), then `tilt cal` with the bike upright and still, then the `imu` task's `stack_hwm_bytes` in the 60 s status line. The calibration reads one still second of the radar's own samples and stores it in NVS (`radar/tilt`); `tilt clear` removes it. A calibration taken on the side stand sets that lean as zero.

## Wi-Fi maintenance handoff (#116)

Merged as #149 (`c28155c`). The board now runs `live` from `5eba8c4` (#158), which includes it. State, decisions and the untested list: [PROJECT_STATE.md](PROJECT_STATE.md#wi-fi-maintenance-mode-116-merged-2026-12-06-pacific); full record: [verification/radio/wifi-maintenance.md](verification/radio/wifi-maintenance.md).

- **Enter on the bench:** no adapter in range, wait 60 s after power-on, hold the centre of Speed and RPM for 8 s. Or type `maint` on the USB console. Join `MFD-MAINT` with the password on the amber screen and open `http://192.168.4.1`. It restarts into normal operation after 180 s without page activity.
- **Enter with an adapter linked:** speed 0, throttle at or below 16.5 %, hold 3 s. To rehearse this at the desk, `tools/obd/vgate_sim.py` draws random values, so pin PIDs `010D`, `010C` and `0111` from a wrapper outside the repository (the 2026-12-06 bench test did this; see the record).
- **A USB flash resets the boot choice to `factory`.** The first page upload after it goes to `ota_1`.
- **Before sealing the housing** (the owner's condition for sealing is that flash, download and clear work over Wi-Fi): store the access point password over USB (`maint pass <8 to 63 characters>` on the USB console in normal operation); run the 16.5 % limit once against the real ECU; decide the phone tar question.
- Do not change the entry limits or timings without the owner: each is a recorded owner decision.

## Vgate adapter handoff (#2, #15)

The delivered Vgate iCar Pro BLE 4.0 and its OBD-II to 6-position cable were identified off-bike on 2026-12-02 UTC; see the [Vgate bench record](verification/obd/vgate-bench.md). The cable is mapped by continuity. On a bench supply the adapter advertises `IOS-Vlink` and carries ELM327 traffic over `0x18F0`: write to `0x2AF1`, notify on `0x2AF0`, `>` prompt. It answered `ATI`, `AT@1` and `ATRV` in under 50 ms. Reproduce with `tools/ble/vgate_probe.py` (read-only; logs stay private).

On 2026-12-02 UTC the board connected to it with `MFD_VGATE_BENCH`. It reconnects on its own in either power order and shows the adapter's `ATRV` voltage on the dashboard tile, which goes stale 3 s after the last value. Results are in the same record.

Next, owner decisions first:
- **Voltage correction (decided 2026-12-02, [ADR-016](adr/README.md)).** Show `ATRV + 1.0 V`, labelled as corrected adapter voltage; keep the raw value for logs and recordings; no `ATCV`. Remaining: one on-bike meter reading at the battery during an idle `pids` run. The earlier note follows. The adapter reads about 1 V below the supply, so a 14.5 V charging voltage showed as 13.4 V. Whether that is a scale or an offset error needs several recorded setpoints with a meter at the OBD socket. Choose one: a correction measured on the bench (several recorded setpoints), or adapter calibration (`ATCV`, which writes an adapter setting). The ECU's own reading is no longer an option: the motorcycle does not support `0142` (2026-12-02 UTC). A separate battery measurement is the remaining alternative.
- **Untested:** pairing, sleep, and reconnect timing after adapter power returns.
- **On-bike discovery (2026-12-02 UTC, [results](verification/obd/vgate-bench.md#on-bike-pid-discovery-results-2026-12-02-utc)).** From a Mac at the motorcycle, `vgate_probe.py pids` reached the ECU on ISO 15765-4 CAN 11/500 with one responder, `7E8`. RPM `010C`, oil temperature `015C` and intake air temperature `010F` are supported; `0142` and `0105` are not. Replies took 59–254 ms. The socket pinout works in use but was not metered; the owner accepted #2 without socket metering, so do not reinstate it as a prerequisite.
- **Provider (merged 2026-12-02).** The acquisition state machine (`obd_acquisition.hpp`, PR #68), the `obd` bench image (PR #69), all advertised Mode 01 PIDs and read-only trouble codes (PR #71, ADR-017) and the `live` base image (PR #78) are on main.
- **Next (see [PROJECT_STATE](PROJECT_STATE.md#next-work-m2-live-telemetry-2026-12-02)).** A logged stationary run of `live` on the motorcycle, with the ±0.2 V battery check and the reference comparisons of #6. Logged runs now exist (the 2026-12-03 ride and two stationary Vgate runs on 2026-12-05), but they are link evidence only; no reference instrument was used ([PROJECT_STATE](PROJECT_STATE.md#checkpoint-2026-12-05)).
- **Replay.** `python3 tools/obd/replay.py <private pids log>` replays a capture through the portable parser and runtime (PR #63) and diffs it against the Python summary; see "OBD replay" in the [firmware README](../firmware/README.md). Keep logs outside Git.
- **Parser gaps (review of `9bca70b`, 2026-12-02): closed by PR #68**, except the last item, which is still to record on the Vgate. The list is kept as the record of what the review found:
  - One failed reply (`NO DATA`, timeout, conflict) immediately replaces a valid value with `Error` (`obd.hpp` `event()`).
  - `Telemetry::get()` only ages readings that carry a value, so `Error` and `Unsupported` readings never become stale. Define how long a valid value survives a failed reply and when error states expire.
  - ECU `0142` and adapter `ATRV` share one voltage slot, and a valid ECU reading would overwrite the adapter's. The replay skips only an *unsupported* `0142`, and only in `simulator/obd_replay.cpp`. `disconnect_ecu()` drops an ECU-sourced voltage while the adapter may still be linked.
  - The support, conflict-selection and status logic lives in `simulator/obd_replay.cpp`. Move it into a tested firmware header.
  - A PID whose bitmap range was never read is treated as supported (`support(pid) != false`), so a reply publishes `Error`, not Missing.
  - Bitmaps only gain bits. Reset them, and the header mode, on every reconnect.
  - Negative replies are not checked against the requested service: `7F 09 xx` counts against `010C`.
  - C++ trims fewer control characters than Python's `strip()`.
  - Missing tests: conflicting responders, multi-line replies, C++/Python allowlist equality, ageing of error states. The `tools/ble` tests run only in `embedded.yml`.
  - To record on the Vgate: whether the adapter stores the protocol its automatic search finds as a new default. This is an adapter setting, not an ECU write.

## Vgate and iPhone time handoff (#15, #28, #32)

On 2026-12-02 UTC, `MFD_VGATE_CTS_BENCH` ran the Vgate link and the iPhone time link together on one host. See the [record](verification/obd/vgate-cts-bench.md), with parsed figures in `docs/evidence/2026-12-02-vgate-cts/`.
- **Build and design:** the build is in the [target README](../firmware/waveshare/README.md). `cts_bench.c` owns the host. Adapter writes run on the host task through a claim-or-cancel hand-off, and the bond store refuses adapter records.
- **Bench procedure:**
  - back up `nvs` and the app first;
  - flash the app only;
  - pair once from nRF Connect with a one-time `key`;
  - restore both at the end.
- **Logging:** use a no-reset capture for runs. The owner treats a USB-triggered reset as unrepresentative; use a real USB power cycle for boot cases.

Next, owner decisions first:
- **Phone reconnect after power-on.** iOS 26.6.1 needs one tap in Settings > My Devices after every board power-on. Automatic reconnection probably needs a companion app (#7; expectation, not tested).
- **Phone link with no time service.** After the Control Center Bluetooth button, iOS kept the link but withdrew CTS. The board gave up after 5 discovery attempts and did not advertise. A later image could retry discovery periodically while linked.
- **Voltage.** The adapter reads about 1 V low. Images built before PR #68 show it raw; from PR #68 the telemetry path applies the labelled +1.0 V correction of [ADR-016](adr/README.md) to the display, and recordings keep raw `ATRV`. A 5.3 V brownout reading reached the tile once at adapter power loss. The voltage decision should include rejecting or flagging readings around a link loss.
- **Untested:** adapter sleep (the adapter may have slept unconnected before the first boot), phone range loss (F2, not run by owner decision), and concurrent Wi-Fi.

## Native Google Maps over ANCS handoff (#7)

See the [ANCS record](verification/phone/ancs.md). Build `firmware/build.sh ancs`; capture is off at boot, so send `ancs on` (and `ancs allow <bundle-id>` for a test app) after each power-on. Capture with no reset; keep raw logs private and commit only `tools/ancs/sanitize.py` output, reviewed by eye.
- **Board state (2026-12-03).** The Tripper pod stand-in is part of `live` (ADR-018), so the ordinary restore-to-`live` rule applies again. The board last ran the PR #87 `pod` image (app SHA-256 `1c4de6d3…`), with the RE app paired to it; flash the unified `live` next.
- **Result.** ANCS works, but native Google Maps on iOS 26.6.1 sends no turn-by-turn over it; do not re-propose ANCS-from-Google-Maps for guidance without new evidence.
- **Phone alerts, Stage 0 (2026-12-11).** Bundle IDs, sender field, call categories and the reboot flags for WhatsApp, iMessage and the phone app were captured on the bench; Teams, groups, answer/decline and WhatsApp calls were not. See the [2026-12-11 section](verification/phone/ancs.md#phone-alerts-stage-0-bench-capture-2026-12-11).
- **Still open:** Stage B reboot/idle reconnection, Don't Allow behaviour, synthetic bursts; an Android (OnePlus 6) capture via `adb dumpsys notification --noredact` filtered on the phone to `com.google.android.apps.maps`; the companion-app provider decision.

## Tripper pod stand-in handoff (#7)

See the [pod record](verification/phone/tripper-pod.md) and ADR-018. Since 2026-12-03 `firmware/build.sh live` makes the board a Tripper pod for the official Royal Enfield app (the `pod` variant is retired); the app pairs with a PIN shown on the board, reconnects without a PIN, sends navigation frames and sets the board's clock.
- **Setup:** the iPhone must not hold a system-level Bluetooth bond with the board (forget it in Settings > Bluetooth), or the app reports "Already connected".
- **Face (2026-12-03).** The app's navigation frames feed the gen2 Navigation and Hybrid modes through `firmware/include/mfd/pod_navigation.hpp`; staleness (3 s after the last frame) and disconnect were verified on the board, stationary.
- **Icons (owner, 2026-12-03).** The decoder uses the community-documented icon and unit table (`community_interpretation`: wazetripper's icon codes, OpenTripper's left-hand roundabout exits, Cruizer's mile and foot units) as the working default. This supersedes the 2026-12-02 rule of no hypothesis meanings in code. Icons the v1 frame cannot express map to the nearest arrow (sharp → left/right, ramps and forks → slight or keep, depart and merge → straight); `1C` gives "Rerouting", a destination icon at 0 m gives "Arrived"; an icon or unit not in the table gives "unavailable", never a guessed arrow.
- **Stationary check (2026-12-03).** The depart step showed a straight arrow, `0 m` and "Straight ahead" on the board, matching the app; the app's "then" next maneuver is not shown, because v1 has no field for it.
- **Ride logging without a laptop (2026-12-03).** `live` also writes its console to the microSD card (development only; see "SD card ride log" in the firmware README). After a ride: plug the board into the Mac or PC, run `python3 tools/bike/fetch.py`, then `summarize.py` on the downloaded file ([procedure](log-download.md)).
- **First ride (2026-12-03):** logged; see the [ride record](verification/phone/tripper-pod.md#first-ride-with-the-unified-image-2026-12-03). Reconnect race fixed (PR #93). The navigation fields are decoded from real turns.
- **Next, in priority order (owner, 2026-12-03):**
  1. A second ride with the board mounted where the Tripper sits (not in a bag), logging to the SD card. A fitted card does not fit the closed Tripper housing (2026-12-03), so this ride needs the housing open or the board mounted outside it, unless #56 settles another storage route first. Check the per-connection report: every connection should have an ID reply; note any `stale-callback` lines.
  2. ~~Treat distance `0xFFF6` (after reroutes) as "no distance".~~ Done 2026-12-05: every count from `0xFF00` up is "none" (`0xFFE0` in feet seen on a walk; [record](verification/phone/tripper-pod.md#walk-with-imperial-units-2026-12-05)). Still open from that walk: a destination frame that starts a new route shows "Arrived" for about 1 s.
  3. The full Navigation mode: next turn, remaining distance, proximity cue, call alert, phone warnings. Hybrid stays compact. Build from the ride's decoded fields.
  4. Later: IMU logging for testing; the battery-voltage correction (deprioritised).
- **Power and housing (#5, 2026-12-03, owner bench check).** The board runs in the Tripper housing from 12 V through the step-down module into J1 VBUS/GND. No readings yet. The harness plug is now right-angle, because vertical pins do not fit. Keep USB-C unplugged whenever header power is connected. The next harness steps are the first-power checklist readings in [power-harness.md](../hardware/power-harness.md#9-feed-ready-check-and-first-power-checklist), starting with step 1.
- **Logging a ride:** card in the board; power from a power bank or the harness. Afterwards, plug into the Mac or PC and run `python3 tools/bike/fetch.py`, then `summarize.py` on the file. Laptop logging with `session.sh` still works for stationary sessions; the lid-closed riding procedure is in closed PR #91.

## Concurrent BLE handoff (#32)

The [concurrent BLE record](verification/radio/ble-concurrent.md) has the pre-registered criteria, the PASS/FAIL/UNTESTED table and the bench procedure. Reproduce with the `MFD_BLE_BENCH=dual` image in the [target README](../firmware/waveshare/README.md) and `tools/ble/dual.py`, one fresh boot per section, then `dual_summary.py` and `dual_export.py`.

The bench depends on two workarounds that a product must not copy, because one Windows PC plays both peers: a separate advertising address and no identity-key exchange. When the Vgate adapter (#15) and an iPhone (#7) are available, repeat the pairing, recovery-after-disappearance, flood-coupling and held-time-read cases with them.

Carry these rules into any provider work (ADR-015, proposed):
- per-connection access checks;
- a bond-store policy that never evicts a connected peer;
- pacing, or `BLE_HS_ENOMEM` handling, on both links.

Open observations: a 15 s NimBLE stop seen twice, and one wrong-handler event during an adapter connection attempt (possibly related to the missing connect events in the coexistence sessions). Concurrent BLE and Wi-Fi is in physical qualification; see the handoff below.

## Concurrent BLE and Wi-Fi handoff (physical)

Session 1 (2026-12-01) ran stages 1 and 2 and session 2 (2026-12-02 UTC) stages 3 and 4; see the [physical record](verification/radio/coex-physical.md). Stage 3 was FAIL as written on C8 drift and PASS by owner decision; Stage 4 FAILED at S4R-04. The current frozen bench image is ELF `5aac9362…` (commit `07d06bc`, with the stuck-connect watchdog). Next, with the owner at the bench:

- **Adapter liveness (blocks Stage 4).** The board keeps a silent adapter link marked ready. The owner decides whether to drop and reconnect after a run of metric timeouts. Then rerun the disappearance case as a real radio loss (PC Bluetooth off, or a separate stand-in device), because stopping `coex_adapter.py` leaves Windows holding the link. Then run the flood case (S4R-05; decision 7 judges adapter `BLE_HS_ENOMEM` as the known #32 FAIL).
- **Stuck connect.** A central connect attempt sometimes gets no `BLE_GAP_EVENT_CONNECT` (4 of 9 boots; the host then holds no pending connect). The watchdog bounds it at about 12 s; the cause is open.
- **C8 drift method.** The per-minute minimum dips by about 11 kB in some minutes (inferred: a short allocation that some samples catch). Settle the method before the 60 min run, and timestamp run edges on one clock so C5's edge reconciliation can be shown.
- **Bench.** `tools/wifi/coex_echo.py` on the hotspot address (TCP 7777) plus a scoped `firewall.ps1 -TcpPorts 7777 -UdpPorts 0` rule (UAC at the PC). The iPhone (nRF Connect) subscribes to `…C00F0003` after every boot; it does not reconnect on its own.
- **Procedure.** Back up `nvs` and the app region first, write NVS with `--after no-reset` (so the captured boot is `boots=1`), and restore and verify both at the end. Any source change voids the freeze and needs a new image record.

## Concurrent BLE and Wi-Fi handoff (virtual)

The [virtual coexistence record](verification/radio/virtual-coex.md) has the results, the reproduction commands and the fidelity limits. Rerun with `firmware/virtual/coex_matrix.sh` against images built with `sdkconfig.coex.defaults`. BLE runs also need `../virtual/sdkconfig.virtual-ble.defaults`; never use those images for physical measurements.

The [physical plan](research/ble-wifi-physical-plan.md) holds the approved session 1 criteria and the owner's decisions (2026-12-01); the adapter's real GATT layout (#2, #15) is still open.

Two items carry over:

- **Budget the BLE controller.** Virtual BLE heap figures omit the controller. On the board, NimBLE initialisation with the controller cost 38,124 B in this image ([physical record](verification/radio/coex-physical.md)).
- **Pacing.** Pace both links; shared-buffer starvation (#32) reproduced virtually.

## Draw-buffer qualification handoff (#34)

The [draw-buffer record](verification/display/draw-buffers.md) holds the revised, pre-registered criteria, the configuration comparison and the PASS/FAIL/UNTESTED table. The image matrix is in `tools/draw_buffers/matrix.py`; judge captures with `tools/draw_buffers/judge.py`. Open items:

- Decided 2026-12-01: 58-row radio images use one buffer (`MFD_DOUBLE_DRAW_BUFFER=ON` restores two). Still open: whether the ordinary image moves to one 116-row buffer, which failed the lifetime low-water threshold.
- Run the Wi-Fi station bench with the single buffer when the owner can approve the prompts; the Wi-Fi diagnostic keeps two buffers until then.
- Run the CTS image with one buffer at its next bench session; it was built, not run, with it.
- If BLE and Wi-Fi together need contiguous memory, try an allocation order that keeps the freed buffer contiguous.

Two rules carry forward:

- Never send DMA straight from PSRAM in an image that writes flash.
- Size any bounce or staging buffer from LVGL's real draw-buffer geometry, not from rows × rows.

## Independent Wi-Fi bench

The Waveshare completed 655 verified periodic exchanges over 655.004 s with 656 full-panel refreshes. Windows also completed two secured ESP AP connections and 120 verified exchanges. The ordinary dashboard was restored and flash-verified. The [Wi-Fi qualification report](verification/radio/wifi.md) records the physical station and access-point checks, allocation limits, dashboard timing and recovery procedure. Reproduce the USB bench with the dedicated diagnostic configuration in [PR #22](https://github.com/SumedhSankhe/interceptor650-mfd/pull/22). Keep independent Wi-Fi results separate from BLE and motorcycle integration.

## Display design language handoff (#3)

The [design language record](research/mfd-hmi-gen2.md) (2026-12-02) holds the owner's chosen direction, the layout and colour tokens, and which items are owner decisions, proposals or provisional. Since PRs #73 and #78 it is implemented: the gen2 face is the only face in flashed images, vertical swipes change mode, and horizontal swipes and taps do nothing. The three bench faces are source only (`-DMFD_LEGACY_FACES=ON`).

Still open after the first port:
- **Owner decisions.** Decided 2026-12-02: night and paper-ground day both ship, switched by the clock at 07:00 and 17:00. The first port uses the remaining proposals as drawn (mode order, the metrics on telemetry pages 2 and 3, green in-range oil); they stay proposals until seen on the panel. Label wording is placeholder, kept in `gen2_text.hpp`; the owner will redo all labels.
- **Limits.** Do not ship the oil colour edges (60 and 120 °C in the drawings) as limits. The battery limits need the voltage correction (#15) first.
- **Trouble codes.** The Codes mode is built (PRs #71, #78) on synthetic vectors. Read-only retrieval is not yet confirmed with a log on the motorcycle; the first real reply settles the count-byte layout. Never add a clear action.
- **Measure.** Refresh time, heap and font glyph coverage for the new layout on the board, and readability on the mounted panel.

**Gen3, 2026-12-03.** The [gen3 design record](research/mfd-hmi-gen3.md) is implemented in `live` (#99, #102, #106). Codes was the last screen drawn by gen2; gen3 draws it since 2026-12-13 and the gen2 face is removed. Fonts come from `tools/fonts/gen3_fonts.py` (sources and hashes in `firmware/waveshare/main/font-notices.txt`), and icons from `tools/icons/gen3_icons.py`. Next, on a ride, check:
- turns, roundabouts and phone drops;
- the RPM arc and charge needle moving;
- the oil and battery colours on live values;
- internal heap headroom (bench low 55,400 B).

Still to settle, the items the record marks as placeholder or hypothesis:
- the 30 s paging pause and the 20 s navigation grace;
- the RPM warning zone and the charge-meter ends;
- the Speed and RPM read rate, measured on the bike;
- the navigation byte meanings, and units 3 and 4 from the app;
- whether the board's speed and temperature units follow the app (navigation distances already do);
- the fuel-trim bank-to-cylinder mapping;
- the app's incoming-call frame, so calls can take the bottom line;
- the 5 s phone-warning display and the trouble-code count pill, not drawn on gen3 screens.

The earlier "do not ship the oil edges" rule now applies only to warnings: the 60 and 120 °C edges drive tile colour by owner decision.

## Roles

- Owner: product priorities, physical tests and measurements, engineering approvals.
- Codex: implementation on feature branches, local builds/tests, screenshots, documentation and pull requests. Do not merge implementation PRs or close hardware-dependent issues without explicit owner approval.
- ChatGPT: architecture, sprint specifications, independent PR review, source and genuine screenshot inspection, hosted CI verification and squash merges of owner-approved PRs. Cannot assume access to the owner's local terminal or hardware.

## Start each session

1. Read root AGENTS.md, [PROJECT_STATE.md](PROJECT_STATE.md), this handoff, relevant requirements/ADRs and verification records.
2. Inspect live main, branch/worktree status, open PRs and issues. Preserve uncommitted user work. Reconcile any mismatch with the dated checkpoint.
3. State the next authorized action and current blockers. There is no feature freeze (owner, 2026-12-16).
4. Make the smallest justified changes. Maintain portable domain logic and existing interfaces; document hardware dependencies instead of guessing.
5. Run relevant tests and document exact commands/results, limitations and authentic evidence. Never imply physical validation from host tests.
6. For implementation, open a PR and await review/approval. After the merge or a material change, refresh PROJECT_STATE.md and the relevant authoritative docs. Do not duplicate entire chat transcripts.

## Windows simulator troubleshooting

The owner successfully accessed the simulator from an independent Windows PowerShell process after an earlier server appeared to listen on loopback port 8765 but TCP connections timed out. The original server used a repository-local Python executable while the independent terminal used the Microsoft Store Python alias. Same-process Python loopback worked. Starting a fresh server from the independent terminal on an alternate port resolved access. Exact root cause (including sandbox isolation) was not established. Do not change firewall policy or application code solely on this evidence.

From a clean, up-to-date checkout, rebuild the native fixture using the current [simulator README](../simulator/README.md) and [verification commands](verification/phases/phase-1d.md). Run in independent PowerShell:

```powershell
& "$env:LOCALAPPDATA\Microsoft\WindowsApps\python.exe" .\simulator\server.py --port 8888
```

Open http://127.0.0.1:8888 and keep the terminal running. If the alias is unavailable, use a verified local Python installation. The server is loopback-only. Browser tests use their own managed server; successful tests do not prove a separately launched server remains accessible. Do not include local usernames/paths, credentials, VINs or unrelated personal data in this public repository.

The integrated simulator has a deterministic 18-step timeline (steps 0–17), unified snapshot/diagnostics, telemetry/navigation/hybrid display and fault injection. Use it for interface review before porting to LVGL; a desktop viewport is not proof of physical-size readability.

## Phase 2A USB bench handoff

The physical LVGL adapter and three-face comparison are in PR #21. Start with
the [physical verification report](verification/display/physical-mfd.md) for measurements,
photos reviewed, and the on-board fault checks. The [target README](../firmware/waveshare/README.md)
covers the deterministic endurance build and return to the interactive image.
Since PR #78 flashed images carry only the gen2 face; Cool minimalist, Warm
minimalist and Instrument-inspired remain as source behind `-DMFD_LEGACY_FACES=ON`.

The diagnostic prerequisites (#2) are complete and the BLE central provider (#15)
is on main in the `live` image; its logged stationary run is next. USB power
suffices for stationary testing (#6). The vehicle socket feed
(#14, open; positive continuity test still to do), mounting, sealing and
road-readiness qualification remain separate.
The board layout matches the standard 1.43-inch model. The printed revision and
unexercised peripherals remain open under #3.


## RTC and rider clock handoff (#23)

PR #25 merged into main on 2026-11-30. Physical RTC results from 2026-11-30 are in the [RTC record](verification/board/rtc.md): without a
J2 cell the time does not survive any USB interruption, and the RTC ran about 45–54 ppm slow
over one bench hour. Next, the owner decides on backup hardware (do not fit or buy any without
approval; options in [hardware](../hardware/README.md), tracked in #27), clock placement and font,
and zone/format persistence. Phone time sync over BLE Current Time Service is tracked in #28. A longer drift run at known
temperature and offset-register calibration are optional follow-ups.

## Phone time handoff (#28)

PR #29 merged into main with PR #25 on 2026-11-30. iPhone results from 2026-11-30 (iOS 26.6.1) are in the [phone time record](verification/phone/cts.md).
Settings does not list the board, so pairing needs one connection from a generic scanner app;
afterwards iOS serves trusted time with no app. Run the bench only with the owner present and
record only the iOS version, not device names or addresses. The persistent-bond variant
(`-DMFD_CTS_PERSIST=ON`) keeps the pairing across restarts and power loss, but iOS 26.6.1 still
needed one tap in Settings > My Devices to reconnect. Open owner decisions: production bonds and
NVS or flash encryption for the stored keys, whether the phone's offset replaces the configured zone rule, and how to handle
manual phone time, which CTS cannot distinguish from automatic time.

## Resume prompt

"Resume the Interceptor 650 MFD project. Read AGENTS.md, docs/PROJECT_STATE.md and docs/HANDOFF.md. Reconcile with current main, open pull requests, issues, architecture decisions and verification evidence. Summarize the current state and next authorized engineering action. Do not assume hardware-dependent validation is complete."

This handoff captures technical state and working conventions, not private chat history or the contents of local Codex memory.
