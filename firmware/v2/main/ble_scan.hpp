#pragma once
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
