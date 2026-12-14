// Phone link host (see phone_link.h).
#include "phone_link.h"
#include "host/ble_hs.h"
#include "link_log.h"
#ifdef MFD_POD_LISTEN
#include "pod_listen.h"
#endif

static uint16_t conn = BLE_HS_CONN_HANDLE_NONE; // host task only

void phone_link_on_connect(uint16_t conn_handle) {
    conn = conn_handle;
    link_note_connect(LINK_PHONE, 1);
    link_event_bare(LINK_PHONE, "connected");
#ifdef MFD_POD_LISTEN
    pod_on_connect(conn_handle);
#endif
}

void phone_link_on_disconnect(int reason) {
    const bool was = conn != BLE_HS_CONN_HANDLE_NONE;
    conn = BLE_HS_CONN_HANDLE_NONE;
    if (was) {
        link_note_disconnect(LINK_PHONE, reason);
        if (reason >= 0)
            link_event(LINK_PHONE, "disconnect", "reason=0x%x", (unsigned)reason);
        else
            link_event(LINK_PHONE, "disconnect", "reason=host_reset");
    }
#ifdef MFD_POD_LISTEN
    pod_on_disconnect();
#endif
}

bool phone_link_busy(void) {
#ifdef MFD_POD_LISTEN
    return pod_busy();
#else
    return false;
#endif
}

void phone_link_on_idle(void) {
#ifdef MFD_POD_LISTEN
    pod_on_phone_idle();
#endif
}
