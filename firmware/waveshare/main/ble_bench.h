// Bench-only BLE qualification. Not part of the portable runtime or the interactive image.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "host/ble_hs.h"
#include "ble_frames.h"

#define BLEQ "bleq"
#define EV_SYNC BIT0
#define EV_LINK BIT1
#define EV_LOST BIT2
#define EV_ENC BIT3
#define EV_ENC_FAIL BIT4
#define EV_OP BIT5
#define EV_FOUND BIT6
#define EV_SCAN_DONE BIT7
#define EV_ECHO BIT8
#define EV_PROMPT BIT9
#define OP_TIMEOUT_MS 3000
#define TX_LIMIT_US 70000000LL

enum {
    UUID_SERVICE,
    UUID_RX,
    UUID_TX,
    UUID_INFO,
    UUID_HELLO,
    UUID_NOSUB,
    UUID_ELM_RX,
    UUID_ELM_TX,
    UUID_COUNT
};

void ble_bench_start(void);

extern EventGroupHandle_t ble_events;
extern uint16_t ble_conn;
extern uint8_t ble_own_addr_type;
extern ble_uuid128_t ble_uuids[UUID_COUNT];
extern struct seq_track ble_rx[26];
extern uint32_t ble_tx_seq[26];

int ble_gap_handler(struct ble_gap_event *event, void *arg);
bool ble_link_authenticated(void);
void ble_sample(const char *state);
void ble_received(const uint8_t *data, size_t size, char *kind, uint32_t *seq, bool *valid);
void ble_batch(char op, char kind, unsigned size, unsigned attempts, unsigned ok, unsigned corrupt,
               unsigned timeouts, int64_t elapsed_us, int64_t rtt_min, int64_t rtt_max);

// Implemented by exactly one role file.
esp_err_t role_register(void);
void role_gap_event(struct ble_gap_event *event);
esp_err_t role_command(const char *cmd, char *args);
void role_poll(void);
void role_stop(void);
