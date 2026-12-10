#pragma once
#include <cstdint>
#include <optional>
// v2 coexistence probe: a BLE central that finds the OBD adapter by its service (0x18F0, as v1 does), connects,
// subscribes to the adapter's notify characteristic (0x2AF0) and writes one request a second to 0x2AF1, while the Wi-Fi
// access point streams video. It does not parse replies; it only counts traffic so the radio sharing can be measured.
// No device addresses are logged.
void ble_scan_start();

// Link state for the OBD screen's status line. Replies are counted, not parsed, in this step.
struct BleLinkStats {
    bool linked = false;
    unsigned notifications = 0;
};
BleLinkStats ble_scan_stats();
// For the ride log's board line: the adapter link as v1's board_health reports it (up, disconnects since boot, RSSI while up).
bool ble_obd_health(unsigned *disconnect_count, bool *up, bool *rssi_valid, int *rssi_dbm);

// Latest OBD values from v1's acquisition state machine, for the OBD screen. A value that is missing, stale or
// unsupported is empty, never a number.
struct ObdSnapshot {
    std::optional<float> rpm, speed_kmh, oil_c, intake_c, volts, load_pct, throttle_pct, map_kpa, advance_deg, stft1_pct, stft2_pct;
    std::optional<std::uint64_t> ride_ms;  // from the first moment the engine was seen running since boot (v1's RideTimer)
    bool linked = false;
    char state[16] = "";  // the state machine's state: idle, waiting, connecting, init, discovery, polling, ...
};
ObdSnapshot ble_obd_snapshot();
