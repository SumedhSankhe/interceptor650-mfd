// Bench-only Tripper pod stand-in, listen-only. Built only with -DMFD_POD_LISTEN=ON (the `pod` variant:
// `ancs` plus this flag). Not part of the ordinary image.
//
// The board advertises as `RE_DISP` with the pod service UUID and hosts the pod's GATT service (one
// write-without-response characteristic). It logs every frame the official app writes and replies, as a GATT
// client writing to the phone's mirror characteristic, only where the real pod was observed or is believed to reply.
//
// Threading: every pod_on_* call and the GATT access callback run in the NimBLE host task. Logging and the
// display overlay run in a separate task; pod_command() runs in the console task and only reads or posts.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "host/ble_uuid.h"

#ifdef __cplusplus
extern "C" {
#endif

#define POD_NAME "RE_DISP"

void pod_init(void);                                   // after ble_svc_gatt_init, before the host task starts
const ble_uuid128_t *pod_service_uuid(void);           // for the advertisement
void pod_on_adv(const char *detail);                   // advertising (re)started
void pod_on_connect(uint16_t conn_handle);
void pod_on_disconnect(void);
void pod_on_service_changed(void);
void pod_on_phone_idle(void);                          // CTS and ANCS clients have no procedure in flight
bool pod_busy(void);                                   // phone-service discovery in flight
void pod_note(const char *what, const char *detail);   // state line from cts_bench (host task)
esp_err_t pod_command(const char *argument);           // "status" | "id <9 chars>" | "pin"
bool pod_local_time(unsigned *hour, unsigned *minute);   // local time from the RE app, advanced; any task

#ifdef __cplusplus
}
#endif
