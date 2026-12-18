# Interceptor 650 MFD

An experimental multifunction display (MFD) for the Royal Enfield Interceptor 650, developed on a 2023 US-market motorcycle. A round ESP32-S3 AMOLED board sits in the original Tripper navigation housing, next to the factory analogue instruments. It shows engine telemetry read from the ECU and turn-by-turn directions from the official Royal Enfield app.

[Project site](https://sumedhsankhe.github.io/interceptor650-mfd/) · [Firmware pre-releases](https://github.com/SumedhSankhe/interceptor650-mfd/releases) · [Current status](docs/PROJECT_STATE.md)

<p align="center">
  <img src="docs/media/startup-animation.gif" width="320" alt="The startup animation: the motorcycle is revealed on the round display above the I650-MFD wordmark">
</p>

*The startup animation, rendered from the asset the firmware plays at power-on ([record](docs/verification/display/startup-animation.md)). It is not a recording of the panel.*

![Telemetry pages of the third-generation display, night palette](docs/research/mfd-hmi-gen3/night-telemetry.png)

*Design renders with illustrative values, from the [display design record](docs/research/mfd-hmi-gen3.md). They are not photographs of the panel, and the firmware's typography differs.*

## Motivation

The factory instruments say little about engine temperature or the electrical system, and the stock Tripper shows navigation only. This project puts oil temperature, intake air temperature, battery voltage and other ECU values in the same place, keeps the navigation, and logs rides for later analysis.

## What it does

| Capability | Description |
|---|---|
| Engine telemetry | Oil temperature, intake air temperature, RPM, speed, battery voltage and every other Mode 01 value the ECU advertises, read over a Bluetooth OBD-II adapter |
| Trouble codes | Stored, pending and permanent codes, read only. The firmware has no clear-codes request |
| Navigation | The board pairs with the official Royal Enfield app as a Tripper pod. The phone routes; the board shows the next turn, its distance and the route distance remaining |
| Rider clock | Hours and minutes from the app, which also switch the day and night palettes |
| Display modes | Telemetry (three pages), Speed and RPM, Navigation, Hybrid (navigation over oil and battery tiles) and Codes |
| Ride logging | A development log on microSD, downloaded over USB. Storage for the sealed unit is undecided |
| Ride analytics | Exploratory: post-ride analysis of logged data |

Telemetry works without a phone, and navigation works without the ECU link. A value that is missing, stale or unsupported is shown as such and is never replaced with an invented one.

The unit is a prototype and is not road-qualified. Which parts have been checked on the bench, on the stationary motorcycle or on a ride is recorded in the [project checkpoint](docs/PROJECT_STATE.md) and the [verification records](docs/verification/README.md).

## System overview

```mermaid
flowchart LR
    ECU["Motorcycle ECU"] -->|"OBD-II over CAN, read-only"| ADAPTER["Vgate iCar Pro BLE adapter"]
    ADAPTER -->|"Bluetooth LE"| MFD["ESP32-S3 MFD"]
    PHONE["Phone with the Royal Enfield app"] -->|"Bluetooth LE, Tripper pod protocol"| MFD
    FEED["Ignition-switched 12 V"] --> PROT["Protection and 5 V step-down"] --> MFD
    MFD --> PANEL["Round 466 × 466 AMOLED with touch"]
    MFD --> LOG["Ride log"]
```

- **Board.** Waveshare ESP32-S3 1.43-inch touch AMOLED, with 16 MiB flash and 8 MiB PSRAM. The firmware uses ESP-IDF, LVGL and the NimBLE Bluetooth host.
- **ECU link.** A Vgate iCar Pro BLE adapter on the motorcycle's diagnostic connector, through a six-pin to OBD-II cable. The board is the Bluetooth central and sends only requests from a tested allowlist: no ECU writes, no actuator commands and no code clearing.
- **Phone link.** The board answers the official app the way the Tripper pod does, and decodes its navigation frames with a community-documented icon and unit table ([ADR-018](docs/adr/README.md)). Both Bluetooth links run on one host at the same time.
- **Power.** USB on the bench. On the motorcycle, a protected step-down converter feeds 5 V to the board's header ([harness design](hardware/power-harness.md)). Never connect 12 V to the board directly.
- **Software.** Telemetry acquisition, navigation decoding, application state, rendering and logging are separate. The domain logic is portable C++17 in [`firmware/include/mfd`](firmware/include/mfd), with host tests and no dependency on the board, so it also drives a desktop simulator.

## Repository layout

| Path | Contents |
|---|---|
| [`firmware/include/mfd`](firmware/include/mfd), [`firmware/test`](firmware/test) | Portable C++17 logic (OBD parsing and acquisition, navigation, display logic, clock, recording) and its host tests |
| [`firmware/waveshare`](firmware/waveshare) | The ESP-IDF project for the board: display, Bluetooth links, LVGL faces, bench images |
| [`firmware/docker`](firmware/docker), `firmware/build.sh` | The pinned build container and the single build entry point |
| [`firmware/virtual`](firmware/virtual) | Emulator studies (QEMU, esp-emu) |
| [`simulator`](simulator) | Desktop simulator and browser tests, driven by the portable logic |
| [`site`](site) | Source of the project site |
| [`tools`](tools) | Bench and bike tooling: serial capture, log summaries, OBD replay, an adapter simulator, font and icon generators |
| [`hardware`](hardware) | Bill of materials, enclosure notes and the power harness design |
| [`docs`](docs) | Requirements, architecture, decisions, research, verification records and evidence |

## Getting started

```sh
git clone https://github.com/SumedhSankhe/interceptor650-mfd.git
cd interceptor650-mfd
```

- **Look first.** The [project site](https://sumedhsankhe.github.io/interceptor650-mfd/) has ride replays and an interactive simulator demonstration.
- **Develop without hardware.** Build the host tests and run the simulator with a C++17 compiler and Python 3: [simulator instructions](simulator/README.md).
- **Build the firmware.** With Docker running, `firmware/build.sh live` builds the image the board runs on the motorcycle, in a pinned container, and writes a build manifest. See [firmware builds](firmware/docker/README.md) for the variants and the [board target notes](firmware/waveshare/README.md) for flashing, pairing and log capture.
- **Flash a prebuilt image.** Each [pre-release](https://github.com/SumedhSankhe/interceptor650-mfd/releases) carries the `live` image, checksums and the flash commands in its notes.
- **Contribute.** Read [AGENTS.md](AGENTS.md) for the working conventions.

Flashing this firmware makes the board answer the Royal Enfield app as a Tripper pod. A phone paired with it has to pair the original pod again before using that pod.

## Documentation

| Document | Purpose |
|---|---|
| [Project checkpoint](docs/PROJECT_STATE.md) | Current state, open items and recent results |
| [Roadmap](docs/roadmap.md) | Milestones, epics and dependencies |
| [Product scope](docs/scope.md) | Features and priorities |
| [Requirements](docs/requirements.md) | Functional and nonfunctional requirements |
| [System architecture](docs/architecture.md) | Electrical, software and data boundaries |
| [Application runtime](docs/runtime.md) | State ownership, scheduling and recording |
| [Architecture decisions](docs/adr/README.md) | Design rationale and trade-offs |
| [Display design, third generation](docs/research/mfd-hmi-gen3.md) | Modes, layouts and the decisions behind them |
| [BLE navigation protocol](docs/protocol/navigation-ble.md) | The navigation frame the display logic consumes |
| [Tripper pod record](docs/verification/phone/tripper-pod.md) | The Royal Enfield app link: pairing, frames and ride results |
| [Navigation research](docs/research/navigation.md) | Provider feasibility and licensing |
| [Firmware notes](firmware/README.md) | Portable modules and OBD acquisition |
| [Firmware builds](firmware/docker/README.md) | Build container, variants, manifests and third-party notices |
| [Releases](docs/releases.md) | How firmware releases are built, checked and published |
| [Hardware BOM](hardware/README.md) | Parts, specifications and electrical constraints |
| [Power harness](hardware/power-harness.md) | Design for powering the board from the motorcycle |
| [Verification plan](docs/verification/README.md) | Test and qualification criteria, with links to each record |
| [Diagnostic log](docs/diagnostics.md) | Measurements on the original Tripper and the motorcycle |

Task progress is tracked in [GitHub Issues](https://github.com/SumedhSankhe/interceptor650-mfd/issues).

## Safety and licensing

This is an independent experimental prototype. It is not affiliated with or endorsed by Royal Enfield, and it does not replace any safety-critical instrument. Diagnostic communication is read-only: no ECU writes and no actuator commands. Keep the factory instruments, and qualify power protection, mounting, sealing and usability before any road use.

Licensed under the [Apache License 2.0](LICENSE), with the attribution and third-party exceptions in [NOTICE](NOTICE). The Liberation-derived firmware fonts and the site fonts stay under the SIL Open Font License 1.1. If you use or build on this project, a mention and a link back are appreciated; [CITATION.cff](CITATION.cff) gives the citation.
