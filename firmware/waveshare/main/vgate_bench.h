#pragma once
// Vgate bench image (MFD_VGATE_BENCH): see vgate_bench.c.
#include <stdbool.h>
#include <stddef.h>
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

// MFD_OBD_BENCH: the link layer alone, supervised by obd_bench.cpp on its own task (see vgate_bench.c).
// vgate_link_start starts the NimBLE host; the supervising task calls vgate_link_attach once, then polls.
void vgate_link_start(void);
void vgate_link_attach(void);
void vgate_link_poll(bool allow_scan);           // scan (if allowed), stuck-connect watchdog, discovery timeout
uint32_t vgate_link_ready(void);                 // ready-link generation, 0 when no link is ready
void vgate_link_drop(const char *why);
bool vgate_link_take_reply(char *out, size_t out_size, int64_t *at_us); // one reply up to and including '>'
int vgate_link_write(const char *wire, size_t len, uint32_t gen);      // 0 on success (NimBLE rc otherwise)
void vgate_link_counters(uint32_t out[7]);       // scans, connects, drops, conn_fail, stuck, disc_fail, write_err
void vgate_link_mem_line(const char *phase);
bool vgate_link_connected(void);                 // the adapter link holds a connection (host task)
bool vgate_link_ever_connected(void);            // a connection was made at any time since power-on

#ifdef __cplusplus
}
#endif
