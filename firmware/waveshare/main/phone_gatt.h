#pragma once
// Shared rules for the GATT client procedures on the phone link (CTS, ANCS, the Tripper pod characteristic and the
// battery service).
//
// Bench, 2026-12-14 (v0.2.0 on the board, owner's iPhone): when the Royal Enfield app is reopened the iPhone indicates
// Service Changed twice, about 7 s apart, and rebuilds its database in between. A service search by UUID made in that
// window came back with a continuation whose group ended at or below one already returned. NimBLE treats that as
// "services out of order" and ends the procedure with BLE_HS_EBADDATA, so every search failed, the pod reply was
// never sent and the app stayed on "connecting" until Bluetooth was turned off and on.
//
// Bench, 2026-12-31 (owner's iPhone): the app went on when the reply came within 1.7 s
// of its `30 00` and stayed on "connecting" at 2.1, 13 and 16 s. It asked 2.4 s or more after the last indication.
//
// Two rules follow:
//   - search for the pod characteristic at once (MFD_SC_POD_MS), so that it is known when the app asks; the other clients wait
//     until the indications stop (MFD_SC_SETTLE_MS and more after the last one);
//   - a search that ends with BLE_HS_EBADDATA after it already returned the service is complete: the service found
//     is used, and its characteristic discovery decides whether it is the right one.
#include <stdbool.h>
#include "host/ble_hs.h"

#define MFD_SC_POD_MS 100u      // the pod search, after each Service Changed indication
#define MFD_SC_SETTLE_MS 2500u  // after the last indication; the base of the other clients' waits
// The others start more than 8.1 s after an indication: that is how far apart the two indications were on 2026-12-31, and the
// app asked 2.4 s after the second. At the Slow link (300 ms) a setup begun between them held the link for up to 10 s.
#define MFD_SC_ANCS_AFTER_MS 6000u    // ANCS, after the pod
#define MFD_SC_CTS_AFTER_MS 7000u     // CTS, after the pod and ANCS
#define MFD_SC_BATTERY_AFTER_MS 8000u // the battery service last

// True when a by-UUID service search has ended and the service it found (if any) can be used.
static inline bool mfd_svc_search_complete(int status, bool found) {
    return status == BLE_HS_EDONE || (status == BLE_HS_EBADDATA && found);
}
