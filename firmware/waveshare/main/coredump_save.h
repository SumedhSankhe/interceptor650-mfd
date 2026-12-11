// Saves the previous boot's core dump to the SD card (logging only). See coredump_save.cpp and
// include/mfd/coredump_save.hpp.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Once per boot, from board_health_start(): starts a short-lived task that, if the `coredump` flash partition holds a
// dump, logs one COREDUMP line, copies the dump to /sdcard/COREDUMP and then erases it from flash. The task deletes
// itself. Does nothing in an image without the core dump to flash (sdkconfig.coredump.defaults) and in the
// live-coredump-test variant (its `dump info` command reads the dump).
void coredump_save_start(void);

#ifdef __cplusplus
}
#endif
