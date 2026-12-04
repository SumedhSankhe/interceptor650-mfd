// Ride log on the microSD card (development). See sd_log.c.
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void sd_log_start(void);   // first thing in app_main: tees the console into a PSRAM ring, starts the card writer
bool sd_log_active(void);  // the card is mounted for logging and a file is open
void sd_log_status(void);  // prints "SD log=..."
bool sd_log_command(const char *argument);  // "ls" | "get <name>": true when handled (tools/bike/fetch.py)

#ifdef __cplusplus
}
#endif
