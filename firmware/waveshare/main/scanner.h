// The #130 identifier scanner image (MFD_SCANNER): see scanner.cpp.
#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
// Console command "scan <argument>": status | full on | full off | reset.
esp_err_t scanner_command(const char *argument);
#ifdef __cplusplus
}
#endif
