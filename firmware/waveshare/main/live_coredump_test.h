// Test-only crash triggers and core-dump readers for the USB console (MFD_LIVE_COREDUMP_TEST, variant live-coredump-test;
// docs/log-download.md). Never part of `live`: only compiled with -DMFD_LIVE_COREDUMP_TEST=ON. Nothing here talks to the bike.
#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
// Console commands "crash wdt|wdt1|abort" and "dump info|erase" (line is the command word, argument the rest).
esp_err_t coredump_test_command(const char *line, const char *argument);
// One "CDT test-build coredump_test=1" line, printed at console start.
void coredump_test_boot_line(void);
#ifdef __cplusplus
}
#endif
