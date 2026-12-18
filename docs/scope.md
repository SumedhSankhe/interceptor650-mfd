# Product scope

The project is a modular auxiliary motorcycle instrument for the 2023 US-spec Interceptor 650, not merely a telemetry display. It preserves the original instrument cluster and reuses the original Tripper housing where practical.

This scope was first written for Phase 0 on 2026-11-26. The requirement IDs and priorities below are from that baseline and are unchanged. What has changed since is how some of them are met, each by a recorded decision; those changes are noted where they apply. Acceptance criteria are in [requirements](requirements.md), decisions in the [ADR log](adr/README.md), and what has actually been verified in the [verification plan](verification/README.md) and the [project checkpoint](PROJECT_STATE.md).

## Functional requirements

| ID | Requirement | Priority |
|---|---|---|
| TEL-001 | Display engine oil temperature when a verified source is available | P0 |
| TEL-002 | Display intake air temperature when a verified source is available | P0 |
| TEL-003 | Display charging voltage, identifying the measurement source | P0 |
| TEL-004 | Acquire engine RPM from a verified source for internal recording and state | P1 |
| ENG-001 | Derive running, stopped or unknown from fresh RPM | P1 |
| NAV-001 | Display next turn maneuver | P1 |
| NAV-002 | Display distance to next maneuver | P1 |
| NAV-003 | Receive phone navigation over BLE. Amended 2026-12-03 (ADR-018): the source is the official Royal Enfield app, with the board paired as a Tripper pod; originally an iOS companion app | P1 |
| NAV-004 | Recover from phone disconnection; mark stale directions | P1 |
| UI-001 | Select telemetry or navigation mode | P1 |
| UI-002 | Hybrid view with navigation and selected telemetry | P1 |
| LOG-001 | Persist ride telemetry if storage is supported | P1 |
| LOG-003 | Keep one recoverable recording session per ignition-powered boot | P1 |
| LOG-004 | Persist display and unit preferences safely | P1 |
| UI-003 | Show a rider clock. Added with ADR-014; amended by ADR-018 so that the Royal Enfield app's local time is shown while no trusted time exists | P2 |
| LOG-002 | Optionally associate GPS position with telemetry | P2 |
| NAV-005 | Import predefined GPX routes | P2 |
| NAV-006 | Explore minimal route rendering | P2 |
| APP-001 | Post-ride analytics | P2 |
| NAV-007 | Explore phone-independent navigation | P3 |

P0: initial core; P1: major subsequent capability; P2: enhancement; P3: exploratory. Priorities are proposed, not delivery promises.

## Scope added by later decisions

These were decided after the Phase 0 baseline. They have no requirement ID in the table above.

| Addition | Decision |
|---|---|
| Acquire every Mode 01 value the ECU advertises, not only the four priority metrics | ADR-017 (owner, 2026-12-02) |
| Read stored, pending and permanent trouble codes, read-only, and show them in a Codes mode that exists only while codes are present. No clear action | ADR-017; [gen2 design record](research/mfd-hmi-gen2.md) |
| A Speed and RPM display mode | [Gen3 design record](research/mfd-hmi-gen3.md) (owner, 2026-12-03) |
| Day and night palettes switched by the rider clock | [Gen2 design record](research/mfd-hmi-gen2.md) (owner, 2026-12-02) |
| Battery voltage from the adapter's reading with a labelled +1.0 V correction, because the ECU does not report module voltage | ADR-016 (owner, 2026-12-02) |
| Full Navigation mode content from the app's frames: route distance remaining, proximity cue, the next maneuver hint, phone-state warnings and a cruise view for far turns | [Gen3 design record](research/mfd-hmi-gen3.md) |

Drafted but not committed: a Wi-Fi maintenance mode for ride-log download and firmware update (#116).

## Non-functional requirements

- NFR-001: Telemetry works without a phone; navigation is optional and must not block telemetry.
- NFR-002: Read-only diagnostic communication; no ECU configuration or actuator writes.
- NFR-003: Explicit stale/disconnected/unsupported state, never show mock data as live.
- NFR-004: Legible glanceable UI; no complex interaction required while riding. Test sunlight, lens reflections and gloves; select controls only after hardware verification.
- NFR-005: Validated ignition-switched power, transient protection, mechanical retention, weather resistance and acceptable parked current.
- NFR-006: Verify behavior under simultaneous BLE navigation and ECU transport activity; define latency and data-age budgets after measurement.
- NFR-007: Keep location logging opt-in and local by default; no credentials or private ride tracks in the public repository.

## Architecture direction

A phone computes routes and tracks progress; the ESP32 renders a compact normalized maneuver state. The navigation provider, telemetry provider, application state, renderer and logger have independent boundaries, and phone navigation stays independent of the ECU connection. Standalone GNSS and route calculation are exploratory and may require extra hardware.

Two directions that were open in Phase 0 are now decided:

- **ECU transport.** Bluetooth LE to a Vgate iCar Pro OBD-II adapter on the diagnostic connector, with the board as the central (ADR-012, ADR-013, ADR-015). Wired and Wi-Fi transports are not pursued; a custom wired CAN link would need its own electrical qualification.
- **Navigation source.** The official Royal Enfield app, which already drives the Tripper pod. The board stands in for the pod and translates the app's frames into the provider-independent navigation frame (ADR-018). This replaced the earlier preference for native Google Maps (ADR-011), which sends no turn-by-turn guidance over ANCS on the tested iPhone.

See the [system architecture](architecture.md) and the [BLE navigation protocol](protocol/navigation-ble.md).

## Research gates and their outcomes

| Phase 0 gate | Outcome |
|---|---|
| Compare Apple MapKit and the Google Navigation SDK for iOS: maneuver feed, licensing, external display terms | Overtaken by ADR-018: no SDK or custom companion app is needed for guidance. The desk research is kept in [navigation research](research/navigation.md) |
| Native Google Maps guidance without a companion app | Tested and found infeasible over ANCS ([ANCS record](verification/phone/ancs.md)) |
| Assess [SteedPilot](https://github.com/deanthecoder/SteedPilot), [Motor_Display](https://github.com/annguyenkhanh/Motor_Display), [NavDisplay](https://github.com/nandushajahan/NavDisplay) and [RoyalEnfieldObd](https://github.com/moca-owner-dev/RoyalEnfieldObd) as references | None is a dependency of the project. No assessment of these four is recorded. The Tripper pod icon and unit table comes from community documentation cited in the [pod record](verification/phone/tripper-pod.md) |
| Prototype a versioned BLE schema for maneuver state, with pairing, reconnection and stale-state handling | Done: the v1 navigation frame and its decoder, host-tested, now fed by the pod translator |
| Circular display desktop simulation and mock provider tests | Done: the [host simulator](../simulator/README.md) |
| Confirm exact board capabilities and vehicle ECU compatibility | Board capabilities are in the [capability matrix](verification/README.md#current-waveshare-capability-matrix); the printed PCB revision is still unconfirmed. ECU compatibility is confirmed by read-only discovery on the motorcycle ([Vgate record](verification/obd/vgate-bench.md)) |
| Radio coexistence of the navigation and ECU links | Both Bluetooth links run on one host ([record](verification/obd/vgate-cts-bench.md)). Concurrent Wi-Fi is not part of the riding image |

## Delivery sequence

The Phase 0 to Phase 4 sequence this document first proposed is replaced by the milestones M0 to M6 in the [roadmap](roadmap.md#delivery-milestones-planning-identifiers-not-native-github-milestones): engineering foundation, hardware demonstrator, live telemetry, functional MFD, installed prototype, road-qualified MFD and extended capabilities. Implementation remains gated on actual hardware and provider verification.

## Out of scope

- Full offline routing.
- Replacing any safety-critical instrument.
- ECU tuning, ECU writes, actuator commands and clearing trouble codes.
- Automatic control of motorcycle systems.
- Navigation by CarPlay or Android Auto projection (#19, closed as not planned).

## Related documents

[Requirements and acceptance criteria](requirements.md), [architecture](architecture.md), [navigation research](research/navigation.md), [BLE navigation protocol](protocol/navigation-ble.md), [decision records](adr/README.md), [verification plan](verification/README.md) and [roadmap](roadmap.md). The original P0 telemetry priorities remain unchanged.
