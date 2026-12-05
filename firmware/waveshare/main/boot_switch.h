// Switch between the `live` image and the scanner image (#130, docs/research/did-scanner.md): select the other app
// slot as the next boot and restart. Console commands "scanner" (in live) and "live" (in the scanner).
#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
// target: "live" (the factory slot) or "scanner" (ota_0). Refuses a slot that holds no valid app image, and does
// nothing if that slot is already running. Restarts on success.
esp_err_t boot_switch(const char *target);
#ifdef __cplusplus
}
#endif
