#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/util/util.h"
#include "ble_bench.h"

#define AUTH_DEADLINE_US 30000000LL
#define LEASE_US 2400000000LL

EventGroupHandle_t ble_events;
uint16_t ble_conn = BLE_HS_CONN_HANDLE_NONE;
uint8_t ble_own_addr_type;
ble_uuid128_t ble_uuids[UUID_COUNT];
struct seq_track ble_rx[26];
uint32_t ble_tx_seq[26];

static bool running;
static bool passkey_set;
static uint32_t passkey;
static int64_t link_us, lease_deadline;
void ble_store_config_init(void);

void ble_sample(const char *state) {
    multi_heap_info_t in, ex;
    heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&ex, MALLOC_CAP_SPIRAM);
    ESP_LOGI(BLEQ, "state=%s us=%lld free=%u min=%u largest=%u psram=%u psmin=%u pslargest=%u",
             state, (long long)esp_timer_get_time(), (unsigned)in.total_free_bytes,
             (unsigned)in.minimum_free_bytes, (unsigned)in.largest_free_block,
             (unsigned)ex.total_free_bytes, (unsigned)ex.minimum_free_bytes,
             (unsigned)ex.largest_free_block);
}

bool ble_link_authenticated(void) {
    struct ble_gap_conn_desc desc;
    return ble_conn != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(ble_conn, &desc) == 0 &&
           desc.sec_state.encrypted && desc.sec_state.authenticated;
}

void ble_received(const uint8_t *data, size_t size, char *kind, uint32_t *seq, bool *valid) {
    *kind = 0;
    *seq = 0;
    *valid = frame_check(data, size, kind, seq);
    const bool letter = size && isalpha(data[0]);
    seq_track_add(&ble_rx[letter ? toupper(data[0]) - 'A' : 25], *valid, *seq, size,
                  esp_timer_get_time());
}

void ble_batch(char op, char kind, unsigned size, unsigned attempts, unsigned ok, unsigned corrupt,
               unsigned timeouts, int64_t elapsed_us, int64_t rtt_min, int64_t rtt_max) {
    ESP_LOGI(BLEQ,
             "batch=%c kind=%c bytes=%u attempts=%u ok=%u corrupt=%u timeouts=%u elapsed_us=%lld "
             "rtt_min_us=%lld rtt_max_us=%lld",
             op, kind, size, attempts, ok, corrupt, timeouts, (long long)elapsed_us,
             (long long)(ok ? rtt_min : 0), (long long)rtt_max);
}

static void log_link(const char *what) {
    struct ble_gap_conn_desc desc;
    if (ble_conn == BLE_HS_CONN_HANDLE_NONE || ble_gap_conn_find(ble_conn, &desc))
        return;
    ESP_LOGI(BLEQ, "%s=1 itvl_us=%u latency=%u timeout_ms=%u enc=%u auth=%u bonded=%u keysize=%u",
             what, (unsigned)desc.conn_itvl * 1250, (unsigned)desc.conn_latency,
             (unsigned)desc.supervision_timeout * 10, (unsigned)desc.sec_state.encrypted,
             (unsigned)desc.sec_state.authenticated, (unsigned)desc.sec_state.bonded,
             (unsigned)desc.sec_state.key_size);
}

int ble_gap_handler(struct ble_gap_event *event, void *arg) {
    struct ble_gap_conn_desc desc;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            ble_conn = event->connect.conn_handle;
            link_us = esp_timer_get_time();
            xEventGroupClearBits(ble_events, EV_LOST | EV_ENC | EV_ENC_FAIL);
            xEventGroupSetBits(ble_events, EV_LINK);
            log_link("link");
        } else {
            ESP_LOGI(BLEQ, "connect_failed=1 status=%d", event->connect.status);
            xEventGroupSetBits(ble_events, EV_LOST);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ble_conn = BLE_HS_CONN_HANDLE_NONE;
        xEventGroupClearBits(ble_events, EV_LINK | EV_ENC);
        xEventGroupSetBits(ble_events, EV_LOST);
        ESP_LOGI(BLEQ, "link=0 reason=%d us=%lld", event->disconnect.reason,
                 (long long)esp_timer_get_time());
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        // Only authenticated encryption unlocks the diagnostic exchange.
        if (event->enc_change.status == 0 && ble_link_authenticated()) {
            xEventGroupSetBits(ble_events, EV_ENC);
            log_link("secured");
        } else {
            // A peer that no longer holds the key must pair again; the stale key is discarded.
            const bool stale = event->enc_change.status == BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING);
            if (stale && ble_gap_conn_find(event->enc_change.conn_handle, &desc) == 0)
                ble_store_util_delete_peer(&desc.peer_id_addr);
            ESP_LOGI(BLEQ, "secured=0 status=%d stale_key=%d", event->enc_change.status, stale);
            xEventGroupSetBits(ble_events, EV_ENC_FAIL);
            // Failed or unauthenticated security never keeps the link.
            ble_gap_terminate(event->enc_change.conn_handle, BLE_ERR_AUTH_FAIL);
        }
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP && passkey_set) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = passkey};
            passkey_set = false;
            passkey = 0;
            ble_sm_inject_io(event->passkey.conn_handle, &io);
        } else {
            ESP_LOGI(BLEQ, "pairing_refused=1 action=%d", event->passkey.params.action);
            ble_gap_terminate(event->passkey.conn_handle, BLE_ERR_AUTH_FAIL);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        // A peer that lost its key must prove the fresh passkey again.
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0)
            ble_store_util_delete_peer(&desc.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(BLEQ, "mtu=%u", event->mtu.value);
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        ESP_LOGI(BLEQ, "update_status=%d", event->conn_update.status);
        log_link("updated");
        break;
    case BLE_GAP_EVENT_DATA_LEN_CHG:
        ESP_LOGI(BLEQ, "tx_octets=%u rx_octets=%u", event->data_len_chg.max_tx_octets,
                 event->data_len_chg.max_rx_octets);
        break;
    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        ESP_LOGI(BLEQ, "phy_status=%d txphy=%u rxphy=%u", event->phy_updated.status,
                 event->phy_updated.tx_phy, event->phy_updated.rx_phy);
        break;
    default:
        break;
    }
    role_gap_event(event);
    return 0;
}

static void on_sync(void) {
    // A fresh static random address for each radio start; the factory address is not used.
    ble_addr_t address;
    if (ble_hs_id_gen_rnd(0, &address) == 0 && ble_hs_id_set_rnd(address.val) == 0) {
        ble_own_addr_type = BLE_OWN_ADDR_RANDOM;
        xEventGroupSetBits(ble_events, EV_SYNC);
    }
}

static void on_reset(int reason) { ESP_LOGI(BLEQ, "host_reset=%d", reason); }

static void host_task(void *param) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static esp_err_t radio_off(void) {
    if (running) {
        role_stop();
        if (ble_conn != BLE_HS_CONN_HANDLE_NONE) {
            xEventGroupClearBits(ble_events, EV_LOST);
            if (ble_gap_terminate(ble_conn, BLE_ERR_REM_USER_CONN_TERM) == 0)
                xEventGroupWaitBits(ble_events, EV_LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(2000));
        }
        ble_sample("before_off");
        int64_t begin = esp_timer_get_time();
        if (nimble_port_stop() != 0)
            return ESP_FAIL;
        esp_err_t err = nimble_port_deinit();
        if (err != ESP_OK)
            return err;
        running = false;
        ESP_LOGI(BLEQ, "off_us=%lld", (long long)(esp_timer_get_time() - begin));
    }
    ble_conn = BLE_HS_CONN_HANDLE_NONE;
    passkey_set = false;
    passkey = 0;
    xEventGroupClearBits(ble_events, 0xffffff);
    ble_sample("off");
    return ESP_OK;
}

static bool parse_uuid(const char *hex) {
    uint8_t value[16];
    if (!hex || strlen(hex) != 32)
        return false;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned byte;
        if (!isxdigit((unsigned char)hex[2 * i]) || !isxdigit((unsigned char)hex[2 * i + 1]) ||
            sscanf(hex + 2 * i, "%2x", &byte) != 1)
            return false;
        value[15 - i] = byte; // NimBLE stores UUIDs little-endian.
    }
    if (value[12] || value[13])
        return false; // The low 16 bits of the first group select the characteristic.
    for (unsigned n = 0; n < UUID_COUNT; ++n) {
        ble_uuids[n].u.type = BLE_UUID_TYPE_128;
        memcpy(ble_uuids[n].value, value, 16);
        ble_uuids[n].value[12] = n;
    }
    return true;
}

static esp_err_t radio_on(const char *uuid) {
    if (running || !parse_uuid(uuid))
        return ESP_ERR_INVALID_ARG;
    ble_sample("before_init");
    int64_t begin = esp_timer_get_time();
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGI(BLEQ, "allocation_failed=1 init_error=%d", err);
        return err;
    }
    running = true;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    memset(ble_rx, 0, sizeof(ble_rx));
    memset(ble_tx_seq, 0, sizeof(ble_tx_seq));
    err = role_register();
    if (err != ESP_OK) {
        nimble_port_deinit();
        running = false;
        return err;
    }
    ble_store_config_init(); // RAM only: the build rejects CONFIG_BT_NIMBLE_NVS_PERSIST.
    nimble_port_freertos_init(host_task);
    if (!(xEventGroupWaitBits(ble_events, EV_SYNC, pdFALSE, pdFALSE, pdMS_TO_TICKS(5000)) &
          EV_SYNC)) {
        radio_off();
        return ESP_ERR_TIMEOUT;
    }
    lease_deadline = esp_timer_get_time() + LEASE_US;
    ESP_LOGI(BLEQ, "init_us=%lld", (long long)(esp_timer_get_time() - begin));
    ble_sample("initialized");
    return ESP_OK;
}

static esp_err_t status(void) {
    struct ble_gap_conn_desc desc = {0};
    int8_t rssi = 0;
    uint8_t tx_phy = 0, rx_phy = 0;
    const bool link =
        ble_conn != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(ble_conn, &desc) == 0;
    if (link) {
        ble_gap_conn_rssi(ble_conn, &rssi);
        ble_gap_read_le_phy(ble_conn, &tx_phy, &rx_phy);
    }
    ESP_LOGI(BLEQ,
             "status=1 link=%u enc=%u auth=%u bonded=%u keysize=%u mtu=%u itvl_us=%u latency=%u "
             "timeout_ms=%u rssi=%d txphy=%u rxphy=%u",
             (unsigned)link, (unsigned)desc.sec_state.encrypted,
             (unsigned)desc.sec_state.authenticated, (unsigned)desc.sec_state.bonded,
             (unsigned)desc.sec_state.key_size, link ? (unsigned)ble_att_mtu(ble_conn) : 0,
             (unsigned)desc.conn_itvl * 1250, (unsigned)desc.conn_latency,
             (unsigned)desc.supervision_timeout * 10, rssi, tx_phy, rx_phy);
    return ESP_OK;
}

static esp_err_t statistics(void) {
    for (unsigned i = 0; i < 26; ++i) {
        const struct seq_track *t = &ble_rx[i];
        if (t->count || t->corrupt || t->duplicate || t->reordered)
            ESP_LOGI(BLEQ,
                     "rx=%c count=%u bytes=%llu missing=%u duplicate=%u reordered=%u corrupt=%u "
                     "span_us=%lld min_gap_us=%lld max_gap_us=%lld last=%u",
                     (char)(65 + i), (unsigned)t->count, (unsigned long long)t->bytes,
                     (unsigned)t->missing, (unsigned)t->duplicate, (unsigned)t->reordered,
                     (unsigned)t->corrupt, (long long)(t->last_us - t->first_us),
                     (long long)t->min_gap_us, (long long)t->max_gap_us, (unsigned)t->last);
    }
    return ESP_OK;
}

static esp_err_t command(char *line) {
    char *cmd = strtok(line, " ");
    char *args = strtok(NULL, "");
    if (!cmd)
        return ESP_ERR_INVALID_ARG;
    if (!strcmp(cmd, "ping"))
        return ESP_OK;
    if (!strcmp(cmd, "on"))
        return radio_on(args);
    if (!strcmp(cmd, "off"))
        return radio_off();
    if (!running)
        return ESP_ERR_INVALID_STATE;
    if (!strcmp(cmd, "key")) {
        // One-shot passkey provisioned over USB; never logged or stored.
        if (!args || strlen(args) != 6 || strspn(args, "0123456789") != 6)
            return ESP_ERR_INVALID_ARG;
        passkey = strtoul(args, NULL, 10);
        passkey_set = true;
        return ESP_OK;
    }
    if (!strcmp(cmd, "status"))
        return status();
    if (!strcmp(cmd, "stat"))
        return statistics();
    if (!strcmp(cmd, "clear")) {
        memset(ble_rx, 0, sizeof(ble_rx));
        return ESP_OK;
    }
    if (!strcmp(cmd, "params")) {
        unsigned min, max, latency, timeout;
        if (ble_conn == BLE_HS_CONN_HANDLE_NONE || !args ||
            sscanf(args, "%u %u %u %u", &min, &max, &latency, &timeout) != 4)
            return ESP_ERR_INVALID_ARG;
        struct ble_gap_upd_params params = {.itvl_min = min,
                                            .itvl_max = max,
                                            .latency = latency,
                                            .supervision_timeout = timeout};
        return ble_gap_update_params(ble_conn, &params) ? ESP_FAIL : ESP_OK;
    }
    return role_command(cmd, args);
}

static void worker(void *ctx) {
    char line[160];
    size_t used = 0;
    bool discard = false;
    for (;;) {
        if (running) {
            const int64_t now = esp_timer_get_time();
            if (now > lease_deadline)
                radio_off();
            else if (ble_conn != BLE_HS_CONN_HANDLE_NONE && now - link_us > AUTH_DEADLINE_US &&
                     !ble_link_authenticated()) {
                // Unknown or unauthenticated peers do not keep the link.
                ESP_LOGI(BLEQ, "auth_timeout=1");
                ble_gap_terminate(ble_conn, BLE_ERR_AUTH_FAIL);
                link_us = now;
            } else
                role_poll();
        }
        int ch = fgetc(stdin);
        if (ch == EOF) {
            clearerr(stdin);
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            if (used && !discard) {
                line[used] = 0;
                esp_err_t err = command(line);
                ESP_LOGI(BLEQ, "done=%d", err);
            }
            explicit_bzero(line, sizeof(line));
            used = 0;
            discard = false;
        } else if (isprint(ch) && used < sizeof(line) - 1)
            line[used++] = ch;
        else
            discard = true;
    }
}

void ble_bench_start(void) {
    esp_log_level_set("NimBLE", ESP_LOG_ERROR);
    esp_log_level_set("phy_init", ESP_LOG_ERROR);
    esp_log_level_set("BLE_INIT", ESP_LOG_ERROR);
    ble_events = xEventGroupCreate();
    if (!ble_events || xTaskCreate(worker, "ble_qualification", 8192, NULL, 3, NULL) != pdPASS)
        ESP_LOGE(BLEQ, "worker allocation failed");
}
