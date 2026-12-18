// Phone link speed (owner decision 2026-12-12): asks the iPhone for slower connection parameters when the engine is off or
// the RE app is not navigating. Built only with -DMFD_LINK_SPEED=ON. The decision logic is portable and host-tested
// (include/mfd/link_speed.hpp); this file is the NimBLE side. Calls into the module come from the NimBLE host task, except
// the two note functions, which any task may call.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "host/ble_hs.h"

#ifdef __cplusplus
extern "C" {
#endif

void link_speed_init(void);                      // after nimble_port_init; the host event queue must exist
void link_speed_on_connect(uint16_t conn_handle);
void link_speed_on_disconnect(void);             // the phone link is gone, or the host was reset
void link_speed_on_update(uint16_t conn_handle, int status);  // BLE_GAP_EVENT_CONN_UPDATE for the phone link
void link_speed_on_update_req(const struct ble_gap_upd_params *peer);  // the phone asked for new parameters (log only)
void link_speed_note_engine(bool running, bool ecu);  // OBD supervisor, every 5 s: RPM > 0 and fresh; the ECU answers (key on)
void link_speed_note_key_on(void);               // vgate_bench.c: the adapter link is ready (adapter powered: key on)
void link_speed_note_pairing(bool open);         // cts_bench.c: the board's pairing window opened or closed (#123): Fast
void link_speed_note_guidance(void);             // pod_nav.cpp: a guidance frame (not a phone warning) arrived

#ifdef __cplusplus
}
#endif
