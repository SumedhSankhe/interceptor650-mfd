# Interceptor 650 MFD

An experimental modular multifunction display (MFD) for the Royal Enfield Interceptor 650, targeting the 2023 US-market motorcycle. Built around a compact circular ESP32-S3 AMOLED display, it is intended to complement the factory analogue instruments and, where practical, reuse the original Tripper enclosure.

## Motivation

The factory instruments provide limited visibility into engine thermal behavior and electrical system health. This project aims to expose useful motorcycle telemetry in a compact auxiliary instrument, support phone-assisted navigation and capture ride data for analysis.

## Intended functionality

| Capability | Purpose |
|---|---|
| Engine telemetry | Oil temperature, intake air temperature, RPM and electrical voltage where supported by the diagnostic interface |
| Navigation | Phone-assisted turn-by-turn instructions, with Google Maps integration preferred where feasible |
| Hybrid display | Combine relevant telemetry and navigation guidance |
| Ride recording | Local telemetry history, recoverable sessions and explicit data quality |
| Ride analytics | Exploratory GPS-tagged data, GPX and post-ride analysis |

Telemetry is designed to operate without a phone. Navigation is independent of ECU connectivity. Missing, stale or unsupported measurements are explicitly identified rather than replaced with invented values.

## System overview

```mermaid
flowchart LR
    ECU["Motorcycle ECU"] -->|"Read-only diagnostics"| IFACE["Diagnostic interface"]
    IFACE -->|"BLE (candidate transport)"| MFD["ESP32-S3 MFD"]
    PHONE["Optional iPhone"] -->|"BLE maneuver state"| MFD
    POWER["Ignition-switched supply"] --> PROT["Protected regulator"] --> MFD
    MFD --> DISPLAY["Round AMOLED"]
    MFD --> LOG["Local storage"]
```

The software separates telemetry acquisition, navigation, state reduction, rendering and storage. Portable C++17 domain logic and a desktop simulator support development independently of the physical display. The target hardware is the Waveshare ESP32-S3 1.43-inch AMOLED module; exact interfaces and installation requirements are subject to hardware qualification.

## Getting started

Clone the repository:

```sh
git clone https://github.com/SumedhSankhe/interceptor650-mfd.git
cd interceptor650-mfd
```

- For desktop development and mock telemetry, follow the [host simulator build and run instructions](simulator/README.md).
- For embedded development, consult the [firmware notes](firmware/README.md) and [hardware documentation](hardware/README.md).
- For contribution and review conventions, read [AGENTS.md](AGENTS.md).

## Documentation

| Document | Purpose |
|---|---|
| [Product scope](docs/scope.md) | Features and priorities |
| [Requirements](docs/requirements.md) | Functional and nonfunctional requirements |
| [System architecture](docs/architecture.md) | Electrical, software and data boundaries |
| [Application runtime](docs/runtime.md) | State ownership, scheduling and recording |
| [Navigation research](docs/research/navigation.md) | Provider feasibility and licensing |
| [BLE navigation protocol](docs/protocol/navigation-ble.md) | Phone-to-display data contract |
| [Architecture decisions](docs/adr/README.md) | Design rationale and trade-offs |
| [Hardware BOM](hardware/README.md) | Parts, specifications and electrical constraints |
| [Verification plan](docs/verification.md) | Test and qualification criteria |
| [Diagnostic log](docs/diagnostics.md) | Experimental measurements and evidence |
| [Roadmap](docs/roadmap.md) | Milestones and dependencies |
| [Releases](docs/releases.md) | How firmware releases are built, checked and published |

For development status and active work, see the [project checkpoint](docs/PROJECT_STATE.md) and [GitHub Issues](https://github.com/SumedhSankhe/interceptor650-mfd/issues).

## Safety and licensing

This independent experimental prototype is not an OEM product or a replacement for safety-critical instruments. Diagnostic communication is read-only; no ECU writes or actuator commands. Retain factory instruments and qualify power protection, mounting, environmental sealing and usability before road use.

Licensed under the [Apache License 2.0](LICENSE), with the attribution and third-party exceptions in [NOTICE](NOTICE). The Liberation-derived firmware fonts and the site fonts stay under the SIL Open Font License 1.1. If you use or build on this project, a mention and a link back are appreciated; [CITATION.cff](CITATION.cff) gives the citation.
