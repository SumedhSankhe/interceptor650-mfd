// Phone alerts from the iPhone's Apple Notification Center Service (docs/research/phone-alerts.md). Built only with
// -DMFD_PHONE_ALERTS=ON (the `live-alerts` bench variant). The ANCS client entry points the phone link calls
// (ancs_init, ancs_on_connect, ...) are declared in ancs_capture.h, shared with the bench capture, which this replaces
// in the image; this header is the face's side: finished alerts, taken from the host task by the LVGL task.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mfd/phone_alert_text.h"

#ifdef __cplusplus
extern "C" {
#endif

// MESSAGE and CALL carry an app, a uid and the cleaned name (the caller, for a call: empty when the phone sent no title).
// REMOVED: the notification `uid` of the message or call on show was removed. LINK_LOST: the phone link went away while a
// call was on show (a call can no longer be tracked), so the face clears it.
enum { ANCS_ALERT_MESSAGE = 1, ANCS_ALERT_REMOVED = 2, ANCS_ALERT_CALL = 3, ANCS_ALERT_LINK_LOST = 4 };

typedef struct {
    uint8_t type;                         // ANCS_ALERT_*
    uint8_t app;                          // enum mfd_alert_app (messages and calls)
    uint32_t uid;                         // the ANCS notification UID
    char sender[MFD_ALERT_SENDER_MAX];    // cleaned printable ASCII, NUL terminated (messages and calls); never logged
} ancs_alert_event;

// Take the oldest finished event. Any task. False when there is none.
bool ancs_alerts_pop(ancs_alert_event *out);

// The missed-call count for the badge beside the clock (Stage 3): calls that rang and were missed while the board was
// connected, less those the phone has removed. Any task. RAM only; it is zero after power-on.
unsigned ancs_alerts_missed_count(void);

#ifdef __cplusplus
}
#endif
