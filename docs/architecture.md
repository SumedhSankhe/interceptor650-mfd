# System architecture

Proposed modular design. [Requirements](requirements.md), [decision log](adr/README.md), [verification](verification/README.md).

## Physical and electrical boundaries

```mermaid
flowchart TB
    BIKE["Ignition-switched feed (verify)"] --> FUSE["Fuse / reverse and transient protection"]
    FUSE --> DC["Board-compatible regulated supply"]
    DC --> MCU["ESP32-S3 / display"]
    ECU["ECU"] --> IFACE["Verified read-only diagnostic interface"]
    IFACE -->|"Candidate BLE / verified transport"| MCU
    PHONE["Optional phone"] <-->|"Authorized BLE"| MCU
    MCU --> SD["Optional SD / RTC (verify revision)"]
```

The protection topology, regulator, harness pinout and fuse rating are TBD after measurement. The original Tripper bench test is a separate path using its original harness and a current-limited source. The new board starts with USB; do not connect directly to 12 V. No changes to the ECU or stock instruments.

## Logical component boundaries

```mermaid
flowchart TB
    MOCK["Mock telemetry provider"] --> T["Telemetry service"]
    LIVE["Read-only ECU provider"] --> T
    PH["iOS routing / location provider"] --> GATT["BLE ingress and validation"]
    GATT --> N["Navigation service"]
    T --> S["Application state reducer"]
    N --> S
    S --> SNAP["Latest application snapshot"]
    SNAP --> UI["Single-owner renderer"]
    S --> Q["Bounded queue of owned recording work"]
    Q --> STORE["Local session writer"]
    STORE -->|Status and recovery| S
    SETTINGS["Preferences worker"] --> S
    CLOCK["Monotonic / optional wall clock"] --> S
```

| Component | Responsibility | Boundary |
|---|---|---|
| Board HAL | Display, input, storage, RTC, monotonic clock and power state | Exact pin configuration after bring-up |
| Telemetry provider | Poll candidate ECU metrics, or emit fixture samples | Transport replaceable; no UI calls |
| Telemetry service | Validation, source identity, freshness, last valid samples | No arbitrary diagnostic forwarding |
| Navigation ingress | Authorized GATT connection, decode, sequence and bounds checks | Independent of ECU |
| Navigation service | Maneuver state, freshness, reroute/arrival/disconnect | No route calculation on MCU |
| State reducer | Immutable snapshots and display mode | No blocking I/O |
| Renderer | LVGL task owns objects; consumes latest snapshot | No network or storage I/O |
| Logger | Bounded queue, schema version, timestamp quality, session files | Drops counted; storage failure cannot stall display |
| Phone companion | Route request, progression, reroute, location and BLE | Provider abstraction; no ECU dependency |

Candidate implementation: C++ domain library with injected clock and transport interfaces. Use an ESP-IDF or Arduino vendor-supported framework selected after board bring-up; PlatformIO is a candidate build front end, not an approved configuration. Use queues/latest-value mailboxes; no shared mutable LVGL objects across tasks. Schedule transport I/O with bounded timeouts and backoff; do not block rendering on reconnect. Avoid hard-coded CPU affinity until measured.

## Data contracts

Telemetry sample: metric identifier, numeric value in canonical SI or volts, source identifier, monotonic acquisition time, quality (valid, unsupported, stale, error, simulated). Preserve last valid value internally but show stale/missing explicitly. Wall clock optional and independently qualified. Navigation state is defined in [BLE proposal](protocol/navigation-ble.md). Phone and ECU connectivity are separate. The host simulator feeds synthetic v1 packets into the portable navigation model and renders its snapshot alongside independent mock telemetry. The transport must bind packet callbacks to the current authorized link and count semantic rejections using the decoder result.

## Failure behavior

| Failure | Required behavior |
|---|---|
| ECU missing/unsupported | Mark affected measurements unavailable; navigation remains functional |
| Phone disconnected/route invalid | Remove current turn arrow/distance; telemetry remains functional |
| Malformed payload | Reject without state mutation; count error; never refresh age |
| Storage unavailable/full | Report logging disabled/degraded; continue rendering |
| No clock synchronization | Use relative monotonic time; don't fabricate UTC |
| Restart/brownout | Start with unavailable data, no previous session shown as live |
| Render/task overload | Bounded queues; expose diagnostics; prioritize recent valid snapshots |

## Power and storage

Prefer functions integrated into the verified Waveshare ESP32-S3 AMOLED module. An ignition-switched interface supplies the device. External circuits provide necessary compatibility and automotive protection. The approved design excludes a main backup battery, supercapacitor, external shutdown controller and custom shutdown circuitry. Optional RTC backup is deferred. Measure power and thermal behavior during boot, radio use and brightness extremes.

The portable single-owner runtime publishes snapshots and schedules owned
recording work. Its fixed FIFO drops new samples at capacity, while an
ordered sync marker still reaches the recorder. The recorder belongs to
a storage worker. The deterministic host schedules these boundaries without
threads. Acquisition and rendering have no storage calls. A supply cutoff
may occur without an observed engine stop. See the [runtime contract](runtime.md).

Recovery inspects valid prefixes of interrupted logs without reopening them
for append. A new boot allocates a different session ID while retained files
are present. The v1 recording contains no location or proprietary provider
content. Future GPS logging remains opt-in and limited to permitted data.
See the [ride recording format and lifecycle](protocol/ride-recording.md)
and [storage test plan](verification/README.md).

## Phase 2A stationary prototype (ADR-012)

```mermaid
flowchart TB
    ECU[Motorcycle ECU] --> DOL[Verified six-pin diagnostic socket]
    DOL --> CABLE[Verified RE to OBD-II passive cable]
    CABLE --> BLE[Bike-powered BLE OBD interface]
    BLE -->|BLE central client| MCU[Waveshare ESP32-S3]
    USB[Independent USB supply / power bank] --> MCU
    MOCK[Mock provider] --> MCU
```

This is a proposed test configuration, not a qualified installed system. The owner ordered the candidate cable and Vgate iCar Pro BLE 4.0; verify delivery, electrical pinout, diagnostic protocol, GATT and ELM-compatible behavior before use. Initial phone read-only validation precedes firmware transport (#2/#15). ESP32-S3 must not use Bluetooth Classic. A BLE central provider has bounded transactions, allowlisted read-only requests, PID discovery, independent link lifecycle and no renderer/storage blocking. Candidate PIDs are not guarantees; distinguish ECU voltage, adapter supply and battery measurement. USB power allows stationary testing without repair #14; permanent protected supply and power-cycle lifecycle remain ADR-008/009. Phone coexistence remains an explicit V06 gate.
