# Roadmap and issue traceability

## Epic organization (2026-12-01)

The existing issues are grouped into epic trackers; issue IDs, acceptance criteria and closure states are preserved. Parent/child links currently use reciprocal issue references and checklists, not native GitHub sub-issue relationships. Each work item has one primary epic; cross-cutting PRs may reference additional epics.

| Epic | Tracker | Existing issues | Delivery focus |
|---|---|---|---|
| A — Display platform and HMI | #50 | #3, #4, #34 | M1, M5 |
| B — Motorcycle telemetry | #51 | #2, #15 | M2 (critical path) |
| C — Connectivity and communications | #52 | #32 | M1, M3 |
| D — Rider clock and timekeeping | #53 | #23, #27, #28 | M3 |
| E — Navigation and hybrid display | #54 | #7; #210 (one image with TripperDash++ navigation, ADR-024) | M3 |
| F — Electrical and mechanical integration | #55 | #1, #5, #14 | M4, M5 |
| G — Ride recording and analytics | #56 | Host evidence: PRs #12, #13 | M6 |
| H — Developer platform and infrastructure | #57 | #33, #48 | M0, ongoing |
| I — System integration and validation | #58 | #6 | M2–M5 |
| J — Post-PoC exploration | #59 | #19 | M6 or later |

### Delivery milestones (planning identifiers, not native GitHub milestones)

- M0 — Engineering foundation: architecture, portable runtime, simulator and CI.
- M1 — Hardware demonstrator: physical dashboard, touch and applicable communication qualification.
- M2 — Live telemetry PoC: verified read-only ECU data on stationary display; explicit stale/unsupported status.
- M3 — Functional MFD PoC: real phone-assisted navigation, live telemetry, rider clock and hybrid operation.
- M4 — Installed prototype: protected switched power, qualified mounting and sealing.
- M5 — Road-qualified MFD: applicable environmental, usability, reliability and ride validation gates.
- M6 — Extended capabilities: embedded recording, analytics and separately prioritized enhancements.

These planning milestones supplement, rather than replace, the phase gates below. The current critical path is #15, then stationary validation under #6 and #58; #2 closed on 2026-12-02 with owner acceptance of the delivered Vgate and cable. PR #49 is real-peer dual-BLE bench evidence, not live ECU or navigation verification; it is merged into main; the production provider and ECU/navigation verification remain pending. Optional Wi-Fi, projection and post-PoC research must not gate live telemetry unnecessarily.

### Backlog conventions

New actionable issues should identify a primary epic and delivery milestone, link dependencies, define acceptance criteria, distinguish research/implementation/verification, and identify hardware/owner requirements when applicable. PRs should reference their work item and epic. Use `epic`, `P0`, `P1`, `research`, `implementation`, `verification`, `hardware-required`, `owner-required`, `agent-independent` and `post-poc` as applicable. Preserve existing labels. Keep future work as epic checklist items until actionable; checklists do not override acceptance criteria or authorize scope changes. Do not mark hardware tests passed or close issues solely because code merged. Native sub-issue links, GitHub milestones and Projects views can be added later without changing issue IDs.

Phase gates are sequential for deployment; research and host simulation can overlap. See [requirements](requirements.md) and [verification plan](verification/README.md).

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
- [ ] Mechanic traces feed, verifies repair and load behavior (#14, open; the positive continuity test is still to be done).
- [ ] Confirm Waveshare board revision; run vendor USB example.
- [x] Build the host mock telemetry dashboard, stale-data state and integrated application runtime.
- [x] ECU label cross-referenced and diagnostic connector physically identified with very high confidence.
- [x] Candidate cable and BLE interface ordered, delivered and identified (2026-12-02, #2).
- [x] Verify protocol and read-only PID support (#2, #64: CAN 11/500, `010C`, `015C`, `010F` supported, `0142` unsupported). Socket metering waived by the owner, not performed.
- [x] Integrate BLE provider after board and diagnostic qualification (#15; PRs #68, #69, #71, #78, 2026-12-02). Its logged stationary qualification on the motorcycle is still open (#15, #6).
- [ ] Test-fit display; design protected power and mounting.
- [x] Investigate native Google Maps on iOS via ANCS first (owner preference): no turn-by-turn over ANCS on iOS 26.6.1 ([record](verification/phone/ancs.md)).
- [x] Implement navigation after research and design review: the board as a Tripper pod for the official Royal Enfield app, in `live` (ADR-018, PRs #85–#87 and this change); on-bike stationary session and a ride still to verify.
- [ ] Validate logging, ignition-off behavior and quiescent current.
- [ ] Restore environmental sealing; validate vibration, temperature and sunlight readability.
- [ ] Road-test and compare repeatable thermal baselines.

## Decision gates

Preserve the original PCB until its bench test is complete. Candidate diagnostic hardware ordered at procurement risk; do not connect until pinout/electrical compatibility is established. USB display bring-up and stationary telemetry do not depend on the OEM feed repair; all installation/road gates remain unchanged. No permanent enclosure modification until physical fit is measured. No road use until mechanical and electrical reliability are established. No paid SDK adoption or provider content redistribution without clearance.

The original motivation is measuring engine thermal behavior after exhaust/intake changes and monitoring charging voltage. The regulator/rectifier failure has not been causally linked to those modifications. Evaluate thermal evidence before deciding on fueling changes. No issue is closed by documentation alone.
