// Board health logging (issue #151, logging only): see board_health.cpp and mfd/health_log.hpp.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One link's state as the health line needs it. Filled by vgate_link_health (adapter, vgate_bench.c) and
// cts_phone_health (phone, cts_bench.c), from any task, reading cached host state; neither sends anything to the peer.
struct board_link_health {
    bool up;              // the host holds a connection
    uint32_t disconnects; // disconnect events of an established link since boot
    bool rssi_valid;      // up, and the controller's RSSI query succeeded
    int8_t rssi_dbm;
};

void board_health_boot(void);  // once per boot, after sd_log_start: the reset-reason line
void board_health_start(void); // the periodic sampling task (low priority)

#ifdef __cplusplus
}
#endif
