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

enum { ANCS_ALERT_MESSAGE = 1, ANCS_ALERT_REMOVED = 2 };

typedef struct {
    uint8_t type;                         // ANCS_ALERT_MESSAGE or ANCS_ALERT_REMOVED
    uint8_t app;                          // enum mfd_alert_app (messages)
    uint32_t uid;                         // the ANCS notification UID
    char sender[MFD_ALERT_SENDER_MAX];    // cleaned printable ASCII, NUL terminated (messages); never logged
} ancs_alert_event;

// Take the oldest finished event. Any task. False when there is none.
bool ancs_alerts_pop(ancs_alert_event *out);

#ifdef __cplusplus
}
#endif
