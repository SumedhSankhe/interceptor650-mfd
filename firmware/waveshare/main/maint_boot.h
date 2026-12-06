// Wi-Fi maintenance mode, boot side (issue #116). See docs/verification-wifi-maintenance.md.
//
// maint_boot_early() is the first call of app_main in the live image. It reads the persisted flags (NVS namespace
// "mfd_maint", never the Wi-Fi or BLE namespaces), decides between the normal boot and a maintenance boot with
// mfd/maintenance.h, and keeps the books for the automatic fallback: every normal boot adds one to a counter that
// is cleared once the application has run for MFD_MAINT_HEALTHY_MS. A maintenance boot never starts NimBLE.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "mfd/maintenance.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    mfd_boot_mode mode;
    bool pending_verify; // the running image is an installed update that has not confirmed itself
} maint_boot_info;

maint_boot_info maint_boot_early(void);

// Console command and gated long press: store the one-shot flag and restart into maintenance. Does not return on
// success.
esp_err_t maint_request_restart(void);

// Persistent access point password (8 to 63 printable characters) chosen over USB; an empty string clears it.
esp_err_t maint_set_password(const char *password);

// The stored password, false when none is set. Cancels the update-confirmation deadline (maint_server.c calls it once
// the access point and the page answer).
bool maint_get_password(char *out, size_t size);
void maint_boot_cancel_deadline(void);
bool maint_take_reselect(void); // the slot was reselected by `live` after the scanner: leave maintenance once confirmed

// Starts the maintenance server (maint_server.c): the access point, the page, the card and the update. Returns after
// starting its tasks; the caller keeps the display alive.
void maint_server_start(maint_boot_info info);
// The status screen text (maint_screen.c reads it every second).
void maint_status_text(char *out, size_t size);

#ifdef __cplusplus
}
#endif
