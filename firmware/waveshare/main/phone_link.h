// Phone link host: what the board does for the iPhone's BLE link whatever handles the traffic on top of it. The
// connection lifecycle log (LINK src=phone, link_note_* counters), the advertised name, and the one-GATT-procedure-
// at-a-time rule between the CTS, ANCS, battery and (when built) pod clients live here. cts_bench.c owns the GAP side
// and calls in; pod_listen.c (MFD_POD_LISTEN) is an optional handler on top and is reached only from phone_link.c.
//
// Built with the live-style phone link (MFD_PHONE_LINK: any of MFD_POD_LISTEN, MFD_PHONE_ALERTS, MFD_PHONE_BATTERY,
// MFD_LINK_SPEED). Every call runs in the NimBLE host task, except where noted.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The name the board advertises on the phone link. The Royal Enfield app looks for it by name, and the iPhone's stored
// bond is for this identity. One constant so a later rename is a single change (owner decision pending).
#define PHONE_LINK_NAME "RE_DISP"

#define PHONE_LINK_REASON_HOST_RESET (-1) // no BLE disconnect reason: the host was reset

// A phone connection was made: link_note_connect and "LINK src=phone ev=connected", then the pod handler if built.
void phone_link_on_connect(uint16_t conn_handle);
// The phone link ended (BLE disconnect reason in BLE_HS_HCI_ERR form, or PHONE_LINK_REASON_HOST_RESET): link_note_disconnect
// and "LINK src=phone ev=disconnect reason=..." when a link was up, then the pod handler if built. Safe when no link is up.
void phone_link_on_disconnect(int reason);

// GATT serialisation. A client calls phone_link_busy() before it starts a GATT procedure of its own and returns when a
// handler on this layer (the pod's service discovery) has one in flight; the handler calls the other clients' idle hooks
// when it ends. phone_link_on_idle() is called by a client that has just gone idle, so a waiting handler can start.
// Without a handler both are no-ops (false / nothing).
bool phone_link_busy(void);
void phone_link_on_idle(void);

#ifdef __cplusplus
}
#endif
