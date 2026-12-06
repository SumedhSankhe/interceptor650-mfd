// Bench-only phone time source over the Bluetooth SIG Current Time Service.
// Built with -DMFD_CTS_BENCH=ON. Not part of the portable runtime or the ordinary image.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

struct cts_link {
    bool encrypted;
    bool authenticated;
    bool bonded;
    uint8_t key_size;
};

// One Current Time value and the Local Time Information used to convert it.
struct cts_capture {
    uint8_t current[16];
    uint16_t current_size;   // as received; only the first 16 bytes are kept
    uint8_t local[4];
    uint16_t local_size;     // as received
    bool local_present;      // false when the characteristic is absent or unreadable
    bool local_cached;       // true when a notification reuses the last read offsets
    bool local_confirmed;    // offsets read before and after Current Time were identical
    int64_t received_us;     // esp_timer when the Current Time value arrived
    struct cts_link link;    // security of the link at that moment
    const char *source;      // "read" or "notify"
};

// BLE side (cts_bench.c).
void cts_bench_start(void);
esp_err_t cts_request_read(void);

// Clock side (cts_clock.cpp).
void cts_evaluate(const struct cts_capture *capture);
uint32_t cts_capture_count(void);
esp_err_t cts_commit_rtc(void);
esp_err_t cts_print_rtc(void);
void cts_auto_start(void);
void cts_set_auto(bool enabled);
bool cts_auto_enabled(void);

// Combined images only (the adapter link on this host, #126): called by vgate_bench.c on the NimBLE host task when
// an adapter connect starts, when it ends (linked or not) and when the adapter link drops.
void cts_adapter_connect_begin(void);
void cts_adapter_connect_end(void);
void cts_adapter_link_down(void);

#ifdef __cplusplus
}
#endif
