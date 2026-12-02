#pragma once
// Vgate bench image (MFD_VGATE_BENCH): see vgate_bench.c.
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void vgate_bench_start(void);
// Latest valid ATRV value in volts, its esp_timer acquisition time and a sequence number that increments
// with every new value. Returns false until the first value arrives.
bool vgate_voltage(double *volts, int64_t *acquired_us, uint32_t *seq);

#ifdef __cplusplus
}
#endif
