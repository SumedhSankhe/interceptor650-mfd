# Roadmap and issue traceability

Phase gates are sequential for deployment; research and host simulation can overlap. See [requirements](requirements.md) and [verification plan](verification.md).

| Phase | Deliverable | Existing issue | Exit gate |
|---|---|---|---|
| 0 | Review engineering baseline and navigation feasibility | #7 | Review PR; provider and hardware experiments remain open |
| 1 | Original Tripper functional diagnosis (closed #1) | #1 | V01 partial; protected characterization deferred |
| 1 | Vendor board USB bring-up | #3 | V03 |
| 1 | Host mock telemetry dashboard | #4 | V02 host evidence recorded |
| 1D | Integrated portable runtime, recovery and ride replay | #4/#6/#7 | V02/V05/V09 host evidence recorded |
| 2A | Identify ECU, validate diagnostic cable and read-only data | #2 | V04 |
| 2A | Port mock dashboard to verified physical display | #3/#4 | V03 and physical V02 |
| 2B | BLE OBD provider and USB-powered stationary telemetry | #15/#6 | V04 |
| 2 (parallel) | Trace and repair OEM Tripper supply | #14 | Verified switched supply and protected load test |
| 2 | Protected power, enclosure mounting and sealing | #5 | V08/V10 |
| 2 | Live telemetry and stationary validation | #6 | Applicable V04/V08/V10 before road testing |
| 3 | iOS navigation and hybrid UI | #7 | Provider permission and V05–V08; create implementation issues after spike |
| 4 | Persistent logging, GPS opt-in and analytics | #6 plus future issues | V09; applicable road-readiness gates |

## Completed observations
- [x] Disassemble original Tripper and preserve enclosure, bezel and electronics.
- [x] Record passive PCB measurements and harness continuity.

## Open work
- [x] Observe standalone Tripper boot, clock and RE-app turn-by-turn navigation (2026-11-28; see diagnostics).
- [x] Close #1 on owner-approved functional evidence; protected electrical characterization deferred unless required for later OEM reuse (V01 not fully passed).
- [x] Unloaded vehicle-side measurements: yellow socket has no positive feed; ground reference present (2026-11-28).
- [ ] Mechanic traces feed, verifies repair and load behavior (#14).
- [ ] Confirm Waveshare board revision; run vendor USB example.
- [x] Build the host mock telemetry dashboard, stale-data state and integrated application runtime.
- [x] ECU label cross-referenced and diagnostic connector physically identified with very high confidence.
- [x] Candidate cable and BLE interface ordered (owner reported; delivery not verified).
- [ ] Verify pinout, protocol and read-only PID support before connection/use as applicable (#2).
- [ ] Integrate BLE provider after board and diagnostic qualification (#15).
- [ ] Test-fit display; design protected power and mounting.
- [ ] Investigate native Google Maps on iOS via ANCS first (owner preference); verify provider permissions, locked-phone operation and BLE/Wi-Fi coexistence.
- [ ] Implement navigation after research and design review.
- [ ] Validate logging, ignition-off behavior and quiescent current.
- [ ] Restore environmental sealing; validate vibration, temperature and sunlight readability.
- [ ] Road-test and compare repeatable thermal baselines.

## Decision gates

Preserve the original PCB until its bench test is complete. Candidate diagnostic hardware ordered at procurement risk; do not connect until pinout/electrical compatibility is established. USB display bring-up and stationary telemetry do not depend on the OEM feed repair; all installation/road gates remain unchanged. No permanent enclosure modification until physical fit is measured. No road use until mechanical and electrical reliability are established. No paid SDK adoption or provider content redistribution without clearance.

The original motivation is measuring engine thermal behavior after exhaust/intake changes and monitoring charging voltage. The regulator/rectifier failure has not been causally linked to those modifications. Evaluate thermal evidence before deciding on fueling changes. No issue is closed by documentation alone.
