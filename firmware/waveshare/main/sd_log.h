// Ride log on the microSD card (development). See sd_log.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void sd_log_start(void);   // first thing in app_main: tees the console into a PSRAM ring, starts the card writer
bool sd_log_active(void);  // the card is mounted for logging and a file is open
int sd_log_ready(unsigned *index); // 1 (and the log number nnnnn of LOGnnnnn.TXT) when the file is open, 0 mount pending, -1 off
void sd_log_flush(uint32_t timeout_ms); // drain the ring to the card and sync, waiting up to timeout_ms (before a restart)
void sd_log_status(void);  // prints "SD log=..."
#ifdef MFD_HEALTH_LOG
// Board health lines (issue #151). Any task; never blocks on the card. Resets the slowest-write figure.
struct sd_log_health {
    int state;                  // 0 not known yet (mount pending), 1 logging, 2 logging off
    uint32_t write_errors;      // short fwrite, failed fflush or fsync, since boot
    bool slowest_write_valid;   // a write was timed since the previous call
    uint32_t slowest_write_ms;  // slowest fwrite chunk or fflush+fsync since the previous call
    bool free_valid;
    uint32_t free_kb;           // card free space, refreshed by the writer task about every 60 s
};
void sd_log_health(struct sd_log_health *out);
#endif
bool sd_log_command(const char *argument);  // "ls" | "get <name>" | "cdls" | "cdget <name>": true when handled (tools/bike/fetch.py)

#ifdef __cplusplus
}
#endif
