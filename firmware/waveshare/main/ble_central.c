// Central-role qualification: one provisioned advertiser, authenticated before any exchange.
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "ble_bench.h"

#define SCAN_MS 5000
#define CONNECT_MS 5000
#define PAIR_MS 30000
#define RECOVERY_ATTEMPTS 5

static ble_addr_t peer;
static bool peer_known, expected_down, was_secured;
static int8_t peer_rssi;
static unsigned ignored_reports;
static int64_t scan_begin_us;
static uint16_t service_start, service_end, value_handle[UUID_COUNT], cccd_handle[UUID_COUNT];
static uint8_t properties[UUID_COUNT];
static unsigned found_characteristics;

static struct {
    uint32_t id;
    int status;
    uint16_t length;
    bool multipart;
    uint8_t data[FRAME_MAX + 1];
} op;

static uint32_t echo_seq;
static uint16_t echo_size;
static bool echo_good;
static int64_t echo_us, first_chunk_us, prompt_us, keepalive_us;
static struct elm_assembler reply;
static int reply_state;
static unsigned watch_ms, auto_attempts;

static int64_t now(void) { return esp_timer_get_time(); }

static bool wait_for(EventBits_t wanted, unsigned ms) {
    return xEventGroupWaitBits(ble_events, wanted | EV_LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(ms)) &
           wanted;
}

static void forget_service(void) {
    service_start = service_end = 0;
    found_characteristics = 0;
    memset(value_handle, 0, sizeof(value_handle));
    memset(cccd_handle, 0, sizeof(cccd_handle));
    memset(properties, 0, sizeof(properties));
}

// ---- GATT procedures. A late callback from an abandoned procedure is ignored by id. ----

static void op_begin(bool multipart) {
    ++op.id;
    op.status = BLE_HS_ETIMEOUT;
    op.length = 0;
    op.multipart = multipart;
    xEventGroupClearBits(ble_events, EV_OP);
}

static void op_done(void *arg, int status) {
    if ((uintptr_t)arg != op.id)
        return;
    op.status = status;
    xEventGroupSetBits(ble_events, EV_OP);
}

// An unanswered ATT request leaves the bearer unusable, so the link is dropped.
static bool op_finish(int rc) {
    if (rc) {
        op.status = rc;
        return false;
    }
    if (!wait_for(EV_OP, OP_TIMEOUT_MS)) {
        ++op.id;
        if (ble_conn != BLE_HS_CONN_HANDLE_NONE) {
            ESP_LOGI(BLEQ, "operation_timeout=1");
            ble_gap_terminate(ble_conn, BLE_ERR_REM_USER_CONN_TERM);
            wait_for(0, 2000);
        }
        return false;
    }
    return op.status == 0;
}

static int on_attribute(uint16_t conn, const struct ble_gatt_error *error,
                        struct ble_gatt_attr *attr, void *arg) {
    if ((uintptr_t)arg != op.id)
        return 0;
    if (error->status == 0 && attr && attr->om) {
        const uint16_t part = OS_MBUF_PKTLEN(attr->om);
        if (op.length + part > sizeof(op.data)) {
            op_done(arg, BLE_HS_EMSGSIZE);
            return BLE_HS_EMSGSIZE;
        }
        os_mbuf_copydata(attr->om, 0, part, op.data + op.length);
        op.length += part;
        if (op.multipart)
            return 0;
    }
    op_done(arg, error->status == BLE_HS_EDONE ? 0 : error->status);
    return 0;
}

static int on_mtu(uint16_t conn, const struct ble_gatt_error *error, uint16_t mtu, void *arg) {
    op_done(arg, error->status);
    return 0;
}

static int on_service(uint16_t conn, const struct ble_gatt_error *error,
                      const struct ble_gatt_svc *service, void *arg) {
    if ((uintptr_t)arg != op.id)
        return 0;
    if (error->status == 0 && service) {
        service_start = service->start_handle;
        service_end = service->end_handle;
        return 0;
    }
    op_done(arg, error->status == BLE_HS_EDONE ? 0 : error->status);
    return 0;
}

static int on_characteristic(uint16_t conn, const struct ble_gatt_error *error,
                             const struct ble_gatt_chr *chr, void *arg) {
    if ((uintptr_t)arg != op.id)
        return 0;
    if (error->status == 0 && chr) {
        for (unsigned n = 1; n < UUID_COUNT; ++n)
            if (ble_uuid_cmp(&chr->uuid.u, &ble_uuids[n].u) == 0) {
                value_handle[n] = chr->val_handle;
                properties[n] = chr->properties;
                ++found_characteristics;
            }
        return 0;
    }
    op_done(arg, error->status == BLE_HS_EDONE ? 0 : error->status);
    return 0;
}

static int on_descriptor(uint16_t conn, const struct ble_gatt_error *error, uint16_t chr_handle,
                         const struct ble_gatt_dsc *dsc, void *arg) {
    static const ble_uuid16_t cccd = BLE_UUID16_INIT(BLE_GATT_DSC_CLT_CFG_UUID16);
    if ((uintptr_t)arg != op.id)
        return 0;
    if (error->status == 0 && dsc) {
        if (ble_uuid_cmp(&dsc->uuid.u, &cccd.u) == 0) {
            // The configuration descriptor belongs to the closest preceding value.
            unsigned owner = 0;
            for (unsigned n = 1; n < UUID_COUNT; ++n)
                if (value_handle[n] && value_handle[n] < dsc->handle &&
                    (!owner || value_handle[n] > value_handle[owner]))
                    owner = n;
            if (owner)
                cccd_handle[owner] = dsc->handle;
        }
        return 0;
    }
    op_done(arg, error->status == BLE_HS_EDONE ? 0 : error->status);
    return 0;
}

static bool read_value(unsigned which, unsigned expected) {
    const bool blob = expected + 1 >= ble_att_mtu(ble_conn);
    op_begin(blob);
    void *id = (void *)(uintptr_t)op.id;
    return op_finish(blob ? ble_gattc_read_long(ble_conn, value_handle[which], 0, on_attribute, id)
                          : ble_gattc_read(ble_conn, value_handle[which], on_attribute, id));
}

static bool write_value(uint16_t handle, const uint8_t *data, unsigned size) {
    op_begin(false);
    void *id = (void *)(uintptr_t)op.id;
    if (size + 3 <= ble_att_mtu(ble_conn))
        return op_finish(ble_gattc_write_flat(ble_conn, handle, data, size, on_attribute, id));
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, size);
    return om && op_finish(ble_gattc_write_long(ble_conn, handle, 0, om, on_attribute, id));
}

static bool write_unacknowledged(const uint8_t *data, unsigned size) {
    int rc = BLE_HS_ENOMEM;
    for (unsigned tries = 0; tries < 400 && rc == BLE_HS_ENOMEM; ++tries) {
        rc = ble_gattc_write_no_rsp_flat(ble_conn, value_handle[UUID_RX], data, size);
        if (rc == BLE_HS_ENOMEM)
            vTaskDelay(1);
    }
    return rc == 0;
}

// ---- Link establishment: every step is bounded and names the provisioned peer only. ----

static esp_err_t scan(void) {
    struct ble_gap_disc_params params = {
        .itvl = 0x50, .window = 0x30, .passive = 0, .filter_duplicates = 1};
    if (ble_conn != BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    peer_known = false;
    ignored_reports = 0;
    xEventGroupClearBits(ble_events, EV_FOUND | EV_SCAN_DONE | EV_LOST);
    scan_begin_us = now();
    if (ble_gap_disc(ble_own_addr_type, SCAN_MS, &params, ble_gap_handler, NULL))
        return ESP_FAIL;
    xEventGroupWaitBits(ble_events, EV_FOUND | EV_SCAN_DONE, pdFALSE, pdFALSE,
                        pdMS_TO_TICKS(SCAN_MS + 1000));
    if (ble_gap_disc_active())
        ble_gap_disc_cancel();
    ESP_LOGI(BLEQ, "discovered=%d rssi=%d scan_us=%lld ignored=%u", peer_known,
             peer_known ? peer_rssi : 0, (long long)(now() - scan_begin_us), ignored_reports);
    return peer_known ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static esp_err_t connect(void) {
    // 30-50 ms interval, no latency, 4 s supervision.
    struct ble_gap_conn_params params = {.scan_itvl = 0x10,
                                         .scan_window = 0x10,
                                         .itvl_min = 24,
                                         .itvl_max = 40,
                                         .latency = 0,
                                         .supervision_timeout = 400,
                                         .min_ce_len = 0,
                                         .max_ce_len = 0};
    if (!peer_known || ble_conn != BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    forget_service();
    expected_down = was_secured = false;
    xEventGroupClearBits(ble_events, EV_LINK | EV_LOST | EV_ENC | EV_ENC_FAIL);
    const int64_t begin = now();
    if (ble_gap_connect(ble_own_addr_type, &peer, CONNECT_MS, &params, ble_gap_handler, NULL))
        return ESP_FAIL;
    if (!wait_for(EV_LINK, CONNECT_MS + 1000)) {
        if (ble_gap_conn_active())
            ble_gap_conn_cancel();
        ESP_LOGI(BLEQ, "connected=0 conn_us=%lld", (long long)(now() - begin));
        return ESP_ERR_TIMEOUT;
    }
    const int64_t linked = now();
    op_begin(false);
    const bool exchanged = op_finish(
        ble_gattc_exchange_mtu(ble_conn, on_mtu, (void *)(uintptr_t)op.id));
    ESP_LOGI(BLEQ, "connected=1 conn_us=%lld mtu_us=%lld mtu=%u", (long long)(linked - begin),
             (long long)(now() - linked),
             exchanged && ble_conn != BLE_HS_CONN_HANDLE_NONE ? ble_att_mtu(ble_conn) : 0);
    return exchanged ? ESP_OK : ESP_FAIL;
}

static esp_err_t discover(const ble_uuid128_t *service) {
    if (ble_conn == BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    forget_service();
    const int64_t begin = now();
    op_begin(false);
    bool good = op_finish(ble_gattc_disc_svc_by_uuid(ble_conn, &service->u, on_service,
                                                     (void *)(uintptr_t)op.id)) &&
                service_start;
    if (good) {
        op_begin(false);
        good = op_finish(ble_gattc_disc_all_chrs(ble_conn, service_start, service_end,
                                                 on_characteristic, (void *)(uintptr_t)op.id));
    }
    if (good && service_end > service_start) {
        op_begin(false);
        good = op_finish(ble_gattc_disc_all_dscs(ble_conn, service_start, service_end,
                                                 on_descriptor, (void *)(uintptr_t)op.id));
    }
    ESP_LOGI(BLEQ,
             "service=%d characteristics=%u rx_props=%u tx_props=%u info_props=%u elm_props=%u "
             "tx_cccd=%d elm_cccd=%d nosub_cccd=%d disc_us=%lld",
             service_start != 0, found_characteristics, properties[UUID_RX], properties[UUID_TX],
             properties[UUID_INFO], properties[UUID_ELM_TX], cccd_handle[UUID_TX] != 0,
             cccd_handle[UUID_ELM_TX] != 0, cccd_handle[UUID_NOSUB] != 0,
             (long long)(now() - begin));
    if (!service_start)
        return ESP_ERR_NOT_FOUND;
    return good ? ESP_OK : ESP_FAIL;
}

static esp_err_t secure(bool initiate) {
    if (ble_conn == BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    const int64_t begin = now();
    xEventGroupClearBits(ble_events, EV_ENC | EV_ENC_FAIL);
    if (initiate) {
        if (ble_gap_security_initiate(ble_conn))
            return ESP_FAIL;
    } else if (!value_handle[UUID_HELLO] || !read_value(UUID_HELLO, FRAME_MIN)) {
        // The plain hello read asks the authorized peer to begin pairing.
        return ESP_FAIL;
    }
    const bool secured = (xEventGroupWaitBits(ble_events, EV_ENC | EV_ENC_FAIL | EV_LOST, pdFALSE,
                                              pdFALSE, pdMS_TO_TICKS(PAIR_MS)) & EV_ENC) &&
                         ble_link_authenticated();
    ESP_LOGI(BLEQ, "paired=%d initiated=%d pair_us=%lld", secured, initiate,
             (long long)(now() - begin));
    if (!secured) {
        // Never continue on an unauthenticated link.
        if (ble_conn != BLE_HS_CONN_HANDLE_NONE) {
            expected_down = true;
            ble_gap_terminate(ble_conn, BLE_ERR_AUTH_FAIL);
            wait_for(0, 2000);
        }
        return ESP_ERR_INVALID_STATE;
    }
    was_secured = true;
    return ESP_OK;
}

static esp_err_t subscribe(unsigned which, bool enable) {
    const uint8_t value[2] = {enable ? 1 : 0, 0};
    if (!ble_link_authenticated())
        return ESP_ERR_INVALID_STATE;
    if (!cccd_handle[which]) {
        ESP_LOGI(BLEQ, "subscribe_failed=1 descriptor=0");
        return ESP_ERR_NOT_FOUND;
    }
    const int64_t begin = now();
    const bool good = write_value(cccd_handle[which], value, sizeof(value));
    ESP_LOGI(BLEQ, "subscribed=%d status=%d sub_us=%lld", good && enable, op.status,
             (long long)(now() - begin));
    if (good && enable)
        keepalive_us = now();
    return good ? ESP_OK : ESP_FAIL;
}

static esp_err_t leave(void) {
    if (ble_conn == BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    expected_down = true;
    xEventGroupClearBits(ble_events, EV_LOST);
    if (ble_gap_terminate(ble_conn, BLE_ERR_REM_USER_CONN_TERM))
        return ESP_FAIL;
    return wait_for(0, 3000), ble_conn == BLE_HS_CONN_HANDLE_NONE ? ESP_OK : ESP_ERR_TIMEOUT;
}

// ---- Representative workloads ----

static esp_err_t exchange(char mode, char kind, unsigned size, unsigned count, unsigned period_ms) {
    static uint8_t frame[FRAME_MAX];
    static char text[ELM_TEXT_MAX + 1];
    if (!ble_link_authenticated())
        return ESP_ERR_INVALID_STATE;
    const unsigned mtu = ble_att_mtu(ble_conn);
    const bool text_mode = mode == 'e';
    if (kind < 'A' || kind > 'Z' || !count || count > 200000 || !strchr("wncre", mode) ||
        (text_mode ? !size || size > ELM_MAX_DATA : size < FRAME_MIN || size > FRAME_MAX) ||
        ((mode == 'n' || mode == 'c') && size + 3 > mtu) ||
        !value_handle[text_mode ? UUID_ELM_RX : mode == 'r' ? UUID_INFO : UUID_RX])
        return ESP_ERR_INVALID_ARG;
    unsigned ok = 0, attempts = 0, corrupt = 0, timeouts = 0;
    int64_t fastest = INT64_MAX, slowest = 0;
    const int64_t begin = now();
    TickType_t wake = xTaskGetTickCount();
    while (attempts < count && now() - begin < TX_LIMIT_US && ble_conn != BLE_HS_CONN_HANDLE_NONE) {
        const uint32_t seq = ++ble_tx_seq[kind - 'A'];
        bool good = false, intact = true;
        int64_t first_byte = 0;
        ++attempts;
        const int64_t start = now();
        int64_t end;
        if (mode == 'w') {
            frame_build(frame, kind, seq, size);
            good = write_value(value_handle[UUID_RX], frame, size);
        } else if (mode == 'n') {
            frame_build(frame, kind, seq, size);
            good = write_unacknowledged(frame, size);
        } else if (mode == 'c') {
            frame_build(frame, 'C', seq, size);
            echo_seq = seq;
            echo_size = size;
            echo_good = false;
            xEventGroupClearBits(ble_events, EV_ECHO);
            if (write_unacknowledged(frame, size) && wait_for(EV_ECHO, 2000)) {
                good = intact = echo_good;
            }
        } else if (mode == 'r') {
            char got_kind;
            uint32_t got_seq;
            if (read_value(UUID_INFO, size)) {
                good = intact = op.length == size &&
                                frame_check(op.data, op.length, &got_kind, &got_seq) &&
                                got_kind == 'R';
            }
        } else {
            const size_t length = elm_request(text, seq, size);
            reply.used = 0;
            reply_state = 0;
            first_chunk_us = 0;
            xEventGroupClearBits(ble_events, EV_PROMPT);
            if (write_value(value_handle[UUID_ELM_RX], (const uint8_t *)text, length) &&
                wait_for(EV_PROMPT, 2000)) {
                const size_t expected = elm_response(text, seq, size);
                good = intact = reply_state == 1 && reply.used == expected &&
                                !memcmp(reply.text, text, expected);
                first_byte = first_chunk_us - start;
            }
        }
        end = mode == 'c' && good ? echo_us : mode == 'e' && good ? prompt_us : now();
        const int64_t elapsed = end - start;
        if (good) {
            ++ok;
            if (elapsed < fastest)
                fastest = elapsed;
            if (elapsed > slowest)
                slowest = elapsed;
        } else if (!intact)
            ++corrupt;
        else
            ++timeouts;
        if (period_ms >= 20 || count <= 16)
            ESP_LOGI(BLEQ, "op=%c kind=%c seq=%u size=%u ok=%d rtt_us=%lld first_us=%lld", mode,
                     kind, (unsigned)seq, size, good, (long long)elapsed, (long long)first_byte);
        if (period_ms)
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(period_ms));
        else if (mode == 'n' && attempts % 32 == 0)
            vTaskDelay(1);
    }
    ble_batch(mode, kind, size, attempts, ok, corrupt, timeouts, now() - begin, fastest, slowest);
    return ok == count ? ESP_OK : ESP_FAIL;
}

void role_gap_event(struct ble_gap_event *event) {
    static uint8_t data[FRAME_MAX];
    struct ble_hs_adv_fields fields;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC:
        // Reports that do not carry the provisioned service identifier are counted and ignored.
        if (!peer_known &&
            ble_hs_adv_parse_fields(&fields, event->disc.data, event->disc.length_data) == 0) {
            for (unsigned i = 0; i < fields.num_uuids128; ++i)
                if (ble_uuid_cmp(&fields.uuids128[i].u, &ble_uuids[UUID_SERVICE].u) == 0 &&
                    (event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
                     event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP)) {
                    peer = event->disc.addr;
                    peer_rssi = event->disc.rssi;
                    peer_known = true;
                    xEventGroupSetBits(ble_events, EV_FOUND);
                }
        }
        if (!peer_known)
            ++ignored_reports;
        break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        xEventGroupSetBits(ble_events, EV_SCAN_DONE);
        break;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        const uint16_t size = OS_MBUF_PKTLEN(event->notify_rx.om);
        if (size > sizeof(data) || os_mbuf_copydata(event->notify_rx.om, 0, size, data))
            break;
        if (event->notify_rx.attr_handle == value_handle[UUID_TX]) {
            char kind;
            uint32_t seq;
            bool valid;
            ble_received(data, size, &kind, &seq, &valid);
            if (kind == 'K' && valid)
                keepalive_us = now();
            if (kind == 'c' && seq == echo_seq) {
                echo_good = valid && size == echo_size;
                echo_us = now();
                xEventGroupSetBits(ble_events, EV_ECHO);
            }
        } else if (event->notify_rx.attr_handle == value_handle[UUID_ELM_TX]) {
            if (!reply.used)
                first_chunk_us = now();
            reply_state = elm_feed(&reply, data, size);
            if (reply_state) {
                prompt_us = now();
                xEventGroupSetBits(ble_events, EV_PROMPT);
            }
        }
        break;
    }
    default:
        break;
    }
}

static esp_err_t link_up(void) {
    esp_err_t err = scan();
    if (err == ESP_OK)
        err = connect();
    if (err == ESP_OK)
        err = secure(true); // The retained key re-encrypts; a new peer must pair by passkey.
    if (err == ESP_OK)
        err = discover(&ble_uuids[UUID_SERVICE]);
    if (err == ESP_OK)
        err = subscribe(UUID_TX, true);
    if (err == ESP_OK && cccd_handle[UUID_ELM_TX])
        err = subscribe(UUID_ELM_TX, true);
    if (err != ESP_OK && ble_conn != BLE_HS_CONN_HANDLE_NONE) {
        expected_down = true;
        ble_gap_terminate(ble_conn, BLE_ERR_REM_USER_CONN_TERM);
        wait_for(0, 2000);
    }
    return err;
}

void role_poll(void) {
    if (ble_conn != BLE_HS_CONN_HANDLE_NONE) {
        // A silent peer is treated as lost even while the radio link is still supervised.
        if (watch_ms && was_secured && now() - keepalive_us > (int64_t)watch_ms * 1000) {
            ESP_LOGI(BLEQ, "peer_silent=1 silent_us=%lld", (long long)(now() - keepalive_us));
            xEventGroupClearBits(ble_events, EV_LOST);
            ble_gap_terminate(ble_conn, BLE_ERR_REM_USER_CONN_TERM);
            wait_for(0, 2000);
        }
        return;
    }
    if (!auto_attempts || !was_secured || expected_down)
        return;
    // Autonomous, bounded recovery after an unexpected loss.
    const int64_t begin = now();
    was_secured = false;
    unsigned attempt = 0;
    esp_err_t err = ESP_FAIL;
    while (attempt < auto_attempts && err != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(attempt ? 1000u << (attempt > 3 ? 3 : attempt - 1) : 200));
        ++attempt;
        err = link_up();
        ESP_LOGI(BLEQ, "recovery_attempt=%u result=%d", attempt, err);
    }
    ESP_LOGI(BLEQ, "recovered=%d attempts=%u recover_us=%lld", err == ESP_OK, attempt,
             (long long)(now() - begin));
}

esp_err_t role_register(void) {
    peer_known = was_secured = false;
    expected_down = true;
    watch_ms = auto_attempts = 0;
    forget_service();
    // Only the mandatory GAP and GATT services: the peer's own discovery must be answered.
    ble_svc_gap_init();
    ble_svc_gatt_init();
    return ble_svc_gap_device_name_set("MFD-BLE-BENCH") ? ESP_FAIL : ESP_OK;
}

void role_stop(void) {
    expected_down = true;
    auto_attempts = watch_ms = 0;
    if (ble_gap_disc_active())
        ble_gap_disc_cancel();
}

static bool parse_test_uuid(const char *hex, ble_uuid128_t *out) {
    if (!hex || strlen(hex) != 32)
        return false;
    out->u.type = BLE_UUID_TYPE_128;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned byte;
        if (sscanf(hex + 2 * i, "%2x", &byte) != 1)
            return false;
        out->value[15 - i] = byte;
    }
    return true;
}

esp_err_t role_command(const char *cmd, char *args) {
    if (!strcmp(cmd, "scan"))
        return scan();
    if (!strcmp(cmd, "connect"))
        return connect();
    if (!strcmp(cmd, "pair"))
        return secure(args && !strcmp(args, "init"));
    if (!strcmp(cmd, "discover")) {
        ble_uuid128_t other;
        if (args && !parse_test_uuid(args, &other))
            return ESP_ERR_INVALID_ARG;
        return discover(args ? &other : &ble_uuids[UUID_SERVICE]);
    }
    if (!strcmp(cmd, "sub") || !strcmp(cmd, "unsub")) {
        const unsigned which = !args || !strcmp(args, "tx")    ? UUID_TX
                               : !strcmp(args, "elm")          ? UUID_ELM_TX
                               : !strcmp(args, "nosub")        ? UUID_NOSUB
                                                               : 0;
        return which ? subscribe(which, cmd[0] == 's') : ESP_ERR_INVALID_ARG;
    }
    if (!strcmp(cmd, "leave"))
        return leave();
    if (!strcmp(cmd, "up"))
        return link_up();
    if (!strcmp(cmd, "watch") || !strcmp(cmd, "auto")) {
        unsigned value;
        if (!args || sscanf(args, "%u", &value) != 1 || value > 60000 ||
            (cmd[0] == 'a' && value > RECOVERY_ATTEMPTS))
            return ESP_ERR_INVALID_ARG;
        if (cmd[0] == 'w') {
            watch_ms = value;
            keepalive_us = now();
        } else
            auto_attempts = value;
        return ESP_OK;
    }
    if (!strcmp(cmd, "tx")) {
        char mode, kind;
        unsigned size, count, period;
        if (!args || sscanf(args, "%c %c %u %u %u", &mode, &kind, &size, &count, &period) != 5)
            return ESP_ERR_INVALID_ARG;
        return exchange(mode, kind, size, count, period);
    }
    return ESP_ERR_NOT_SUPPORTED;
}
