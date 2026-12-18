# Release v0.1.0 of `live`: verification record (#57)

Dated 2026-12-04 Pacific (2026-12-05 UTC). Checklist: [releases](../../releases.md#release-checklist).

## Release

| Item | Value |
|---|---|
| Tag | `v0.1.0`, annotated, on `53df18978c08043100ba4ef9acd530c09446a70d` (#120, docs only; firmware tree identical to `0047284`) |
| Release commit CI | Embedded firmware and Host tests run by hand (`workflow_dispatch`) on `main` at that commit: passed. Docs-only commits are skipped by the Embedded workflow's path filters |
| `firmware/build.sh --version`, clean checkout, before tagging | `v0.0.0-g53df18978c08` (no tag yet; `v0.1.0` once tagged) |
| Dry run | [passed](https://github.com/SumedhSankhe/interceptor650-mfd/actions/runs/47458896256): notes marked DRY RUN, manifest `dirty: false`, `SHA256SUMS` OK, no device-address text |
| Release workflow on the tag | [passed](https://github.com/SumedhSankhe/interceptor650-mfd/actions/runs/47459404734); draft pre-release "live v0.1.0 (pre-release)" |
| App `interceptor650_mfd.bin` SHA-256 | `f1abc1a4b4f0a663918842d0cd28f86e9d213ad7e6693e616f530c4316216e55` (2,325,728 B) |

## Draft check

- Pre-release and draft; the notes name the tag, the commit and ESP-IDF v5.5.6.
- Manifest: `dirty: false`, `version: v0.1.0`, commit as above.
- The draft's zip, unzipped: `sha256sum -c SHA256SUMS` reported OK for every file.
- Privacy: no device-address text in the notes; file names and attachments carry no identifiers or personal data.

## Board checks (stationary)

Files from the draft's zip, not a local build. App only at `0x10000` with esptool 5.7.0, `--flash-mode keep --flash-freq keep --flash-size keep`; hash verified; NVS untouched. The previous app was read back first (3 MiB, SHA-256 `076e1b6dfea8143e1c636196ce3e9ab8855273c2da5686e24c7ca206e684cbeb`).

| Check | Result |
|---|---|
| Boot log version | `App version: v0.1.0` |
| Startup | Animation complete (`frames=150/150`), ribbon ran, `first_dashboard_ms=6969` |
| Vgate link | `tools/obd/vgate_sim.py`, one instance, `--seed 42` (the real Vgate was on the bike). `OBD status`: `link=1`, `ecu=1`, `timeouts=0`, `ble_drops=0`, `conn_fail=0`; RPM, oil, intake, voltage and throttle values valid |
| SD ride log | Card mounted; `tools/bike/fetch.py --latest` downloaded one log (449 KB, checksum verified, snapshot of a log still being written) over USB; kept private |
| RE app | Connected and set the time without pairing again (owner-reported) |
| Faults | No error, abort or backtrace line in the capture |
| Internal heap | Lowest free internal minimum seen in the capture 57,344 B, largest block 31,744 B (simulator, SD logger on) |

Limits: one run; simulator data, not the ECU; the ribbon was not judged by eye; the day palette, Navigation with live guidance and the ±0.2 V reference check remain unverified ([PROJECT_STATE](../../PROJECT_STATE.md#first-release-v010-of-live-prepared-2026-12-04)). The first simulator launch failed on a missing Python module; the second ran for the checks above. Winrt packages were installed in a throwaway virtual environment.
