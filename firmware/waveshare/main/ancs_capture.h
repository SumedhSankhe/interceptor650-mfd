// Bench-only ANCS (Apple Notification Center Service) capture for the phone link. Built only with
// -DMFD_ANCS_CAPTURE=ON (the `ancs` variant: `live` plus this flag). Not part of the ordinary image.
//
// Validation plan: docs/research/native-google-maps-ios/validation-plan.md, stages B, C and D.
// Read-only toward the phone: the only writes are Client Characteristic Configuration descriptors and
// Get Notification Attributes commands. No Perform Notification Action is ever sent. Text attributes are
// requested only for allowlisted AppIdentifiers. Capture is off at every boot.
//
// Threading: every ancs_on_* call runs in the NimBLE host task (called from cts_bench.c's GAP handler).
// ancs_command() runs in the console task and only posts work to the host task.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

struct ble_gap_event;

void ancs_init(void);                                     // after nimble_port_init; host event queue must exist
void ancs_on_connect(uint16_t conn_handle);               // the phone connected
void ancs_on_disconnect(void);                            // the phone link is gone (or the host reset)
void ancs_on_secured(void);                               // encryption and authentication succeeded
bool ancs_setup_busy(void);                               // ANCS discovery or subscription in flight
void ancs_on_phone_idle(void);                            // the CTS client has no GATT procedure in flight
void ancs_on_service_changed(void);                       // the phone indicated Service Changed
bool ancs_on_notify(const struct ble_gap_event *event);   // true when the notification was ANCS traffic
esp_err_t ancs_command(const char *argument);             // "on" | "off" | "status" | "allow <id>" | "clear"
bool ancs_available(void);                                // enabled, discovered and both CCCDs written

#ifdef __cplusplus
}
#endif
