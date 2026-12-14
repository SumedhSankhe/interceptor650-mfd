// Bench-only Tripper pod stand-in, listen-only. Built only with -DMFD_POD_LISTEN=ON (the `pod` variant:
// `ancs` plus this flag). Not part of the ordinary image.
//
// The pod handler sits on the phone link host (phone_link.h), which owns the LINK lines, the advertised name and the
// GATT serialisation between the phone clients; pod_listen.c keeps only the pod GATT service, its frames and the
// handler. The board advertises as PHONE_LINK_NAME (`RE_DISP`) with the pod service UUID and hosts the pod's GATT service (one
// write-without-response characteristic). It logs every frame the official app writes and replies, as a GATT
// client writing to the phone's mirror characteristic, only where the real pod was observed or is believed to reply.
//
// Threading: every pod_on_* call and the GATT access callback run in the NimBLE host task. Logging and the
// display overlay run in a separate task; pod_command() runs in the console task and only reads or posts.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "host/ble_uuid.h"

#ifdef __cplusplus
extern "C" {
#endif

void pod_init(void);                                   // after ble_svc_gatt_init, before the host task starts
const ble_uuid128_t *pod_service_uuid(void);           // for the advertisement
void pod_on_adv(const char *detail);                   // advertising (re)started
void pod_on_connect(uint16_t conn_handle);             // called by phone_link_on_connect()
void pod_on_disconnect(void);                          // the phone link ended, or the host was reset; the LINK lines are phone_link.c's
void pod_on_service_changed(void);
void pod_on_phone_idle(void);                          // CTS and ANCS clients have no procedure in flight (via phone_link_on_idle)
bool pod_busy(void);                                   // phone-service discovery in flight (via phone_link_busy)
void pod_note(const char *what, const char *detail);   // state line from cts_bench (host task)
esp_err_t pod_command(const char *argument);           // "status" | "id <9 chars>" | "pin"
bool pod_local_time(unsigned *hour, unsigned *minute);   // local time from the RE app, advanced; any task

// Navigation into the application (pod_nav.cpp; host task). pod_nav_frame returns the applied v1 state
// (0 idle .. 4 unavailable), or one of these.
#define POD_NAV_NOT_APPLIED (-1) // not a navigation frame, or no link
#define POD_NAV_REJECTED (-2)    // the application refused the v1 frame
void pod_nav_link(bool up);
int pod_nav_frame(const uint8_t *frame, size_t size);

#ifdef __cplusplus
}
#endif
