// Phone battery logging: the iPhone's Battery Level over the phone link, one log line per reading. See phone_battery.c.
// Built only with -DMFD_PHONE_BATTERY=ON. Every call runs in the NimBLE host task (from cts_bench.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "host/ble_hs.h"

#ifdef __cplusplus
extern "C" {
#endif

void phone_battery_init(void);                     // after nimble_port_init; the host event queue must exist
void phone_battery_on_connect(uint16_t conn_handle);
void phone_battery_on_disconnect(void);            // the phone link is gone, or the host was reset
void phone_battery_on_secured(void);               // the link is encrypted and authenticated
void phone_battery_on_service_changed(void);       // the phone's GATT database changed: discover again
bool phone_battery_on_notify(const struct ble_gap_event *event);  // true when the notification was the battery's
bool phone_battery_busy(void);                     // a battery GATT procedure is in flight

#ifdef __cplusplus
}
#endif
