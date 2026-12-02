#pragma once
// Vgate bench image (MFD_VGATE_BENCH): see vgate_bench.c.
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void vgate_bench_start(void);
// Combined image (MFD_VGATE_CTS_BENCH): another module owns the NimBLE host. It calls
// vgate_client_start once after starting the host, and vgate_client_sync/vgate_client_reset from its
// host sync and reset callbacks (the address type is the host's chosen own address).
void vgate_client_start(void);
void vgate_client_sync(uint8_t addr_type);
void vgate_client_reset(int reason);
// vgate_is_adapter(const ble_addr_t *) is declared where NimBLE headers are included (cts_bench.c).
// Latest valid ATRV value in volts, its esp_timer acquisition time and a sequence number that increments
// with every new value. Returns false until the first value arrives.
bool vgate_voltage(double *volts, int64_t *acquired_us, uint32_t *seq);

#ifdef __cplusplus
}
#endif
