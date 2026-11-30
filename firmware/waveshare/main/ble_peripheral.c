// Peripheral-role qualification: a session-scoped diagnostic GATT service for one authorized client.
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

static uint16_t rx_handle, tx_handle, info_handle, nosub_handle;
static struct ble_gatt_chr_def characteristics[5];
static struct ble_gatt_svc_def services[2];
static bool advertise, subscribed;
static unsigned info_size = 20;
static uint32_t info_generation;
static int64_t lost_us;

static void start_advertising(bool autonomous) {
    struct ble_hs_adv_fields fields = {0}, response = {0};
    const char *name = ble_svc_gap_device_name();
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &ble_uuids[UUID_SERVICE];
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    response.name = (const uint8_t *)name;
    response.name_len = strlen(name);
    response.name_is_complete = 1;
    struct ble_gap_adv_params params = {.conn_mode = BLE_GAP_CONN_MODE_UND,
                                        .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                        .itvl_min = 160,
                                        .itvl_max = 160};
    int rc = ble_gap_adv_set_fields(&fields);
    if (!rc)
        rc = ble_gap_adv_rsp_set_fields(&response);
    if (!rc)
        rc = ble_gap_adv_start(ble_own_addr_type, NULL, BLE_HS_FOREVER, &params, ble_gap_handler,
                               NULL);
    ESP_LOGI(BLEQ, "advertising=%d autonomous=%d restart_us=%lld", rc == 0, autonomous,
             (long long)(autonomous ? esp_timer_get_time() - lost_us : 0));
}

static int access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    static uint8_t buffer[FRAME_MAX];
    // NimBLE has already enforced the encrypted, authenticated permission flags.
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        const unsigned size = attr == info_handle ? info_size : FRAME_MIN;
        frame_build(buffer, attr == info_handle ? 'R' : 'X', info_generation, size);
        return os_mbuf_append(ctxt->om, buffer, size) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR || attr != rx_handle)
        return BLE_ATT_ERR_UNLIKELY;
    uint16_t size = 0;
    if (OS_MBUF_PKTLEN(ctxt->om) > sizeof(buffer) ||
        ble_hs_mbuf_to_flat(ctxt->om, buffer, sizeof(buffer), &size))
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    char kind;
    uint32_t seq;
    bool valid;
    ble_received(buffer, size, &kind, &seq, &valid);
    if (valid && kind == 'C' && subscribed && size <= ble_att_mtu(conn) - 3) {
        frame_build(buffer, 'c', seq, size);
        struct os_mbuf *om = ble_hs_mbuf_from_flat(buffer, size);
        if (om)
            ble_gatts_notify_custom(conn, tx_handle, om);
    }
    return 0;
}

esp_err_t role_register(void) {
    const ble_gatt_chr_flags secure_read = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC |
                                           BLE_GATT_CHR_F_READ_AUTHEN;
    memset(characteristics, 0, sizeof(characteristics));
    memset(services, 0, sizeof(services));
    characteristics[0] = (struct ble_gatt_chr_def){
        .uuid = &ble_uuids[UUID_RX].u,
        .access_cb = access,
        .val_handle = &rx_handle,
        .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC |
                 BLE_GATT_CHR_F_WRITE_AUTHEN};
    characteristics[1] = (struct ble_gatt_chr_def){.uuid = &ble_uuids[UUID_TX].u,
                                                   .access_cb = access,
                                                   .val_handle = &tx_handle,
                                                   .flags = BLE_GATT_CHR_F_NOTIFY};
    characteristics[2] = (struct ble_gatt_chr_def){.uuid = &ble_uuids[UUID_INFO].u,
                                                   .access_cb = access,
                                                   .val_handle = &info_handle,
                                                   .flags = secure_read};
    characteristics[3] = (struct ble_gatt_chr_def){.uuid = &ble_uuids[UUID_NOSUB].u,
                                                   .access_cb = access,
                                                   .val_handle = &nosub_handle,
                                                   .flags = secure_read};
    services[0] = (struct ble_gatt_svc_def){.type = BLE_GATT_SVC_TYPE_PRIMARY,
                                            .uuid = &ble_uuids[UUID_SERVICE].u,
                                            .characteristics = characteristics};
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(services) || ble_gatts_add_svcs(services) ||
        ble_svc_gap_device_name_set("MFD-BLE-BENCH"))
        return ESP_FAIL;
    advertise = subscribed = false;
    return ESP_OK;
}

void role_gap_event(struct ble_gap_event *event) {
    switch (event->type) {
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == tx_handle) {
            subscribed = event->subscribe.cur_notify;
            ESP_LOGI(BLEQ, "subscribed=%d", subscribed);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        subscribed = false;
        lost_us = esp_timer_get_time();
        // Autonomous recovery: resume advertising without a host command.
        if (advertise)
            start_advertising(true);
        break;
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0 && advertise)
            start_advertising(true);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (advertise)
            start_advertising(true);
        break;
    default:
        break;
    }
}

static esp_err_t notify(char kind, unsigned size, unsigned count, unsigned period_ms) {
    static uint8_t buffer[FRAME_MAX];
    if (ble_conn == BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    if (!subscribed || !ble_link_authenticated()) {
        // A missing or failed subscription is reported, never worked around.
        ESP_LOGI(BLEQ, "not_subscribed=1 secured=%d", ble_link_authenticated());
        return ESP_ERR_INVALID_STATE;
    }
    if (kind < 'A' || kind > 'Z' || size < FRAME_MIN || size > ble_att_mtu(ble_conn) - 3 ||
        !count || count > 200000)
        return ESP_ERR_INVALID_ARG;
    unsigned ok = 0, attempts = 0, stalled = 0;
    const int64_t begin = esp_timer_get_time();
    TickType_t wake = xTaskGetTickCount();
    while (attempts < count && esp_timer_get_time() - begin < TX_LIMIT_US &&
           ble_conn != BLE_HS_CONN_HANDLE_NONE && subscribed) {
        const uint32_t seq = ++ble_tx_seq[kind - 'A'];
        ++attempts;
        frame_build(buffer, kind, seq, size);
        int rc = BLE_HS_ENOMEM;
        // Bounded wait for transmit buffers; a stalled link ends the batch.
        for (unsigned tries = 0; tries < 400 && rc == BLE_HS_ENOMEM; ++tries) {
            struct os_mbuf *om = ble_hs_mbuf_from_flat(buffer, size);
            rc = om ? ble_gatts_notify_custom(ble_conn, tx_handle, om) : BLE_HS_ENOMEM;
            if (rc == BLE_HS_ENOMEM)
                vTaskDelay(1);
        }
        if (rc == 0)
            ++ok;
        else if (++stalled, rc != BLE_HS_ENOMEM)
            break;
        if (period_ms)
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(period_ms));
        else if (attempts % 32 == 0)
            vTaskDelay(1);
    }
    ble_batch('t', kind, size, attempts, ok, 0, stalled, esp_timer_get_time() - begin, 0, 0);
    return ok == count ? ESP_OK : ESP_FAIL;
}

esp_err_t role_command(const char *cmd, char *args) {
    if (!strcmp(cmd, "adv")) {
        advertise = true;
        if (ble_conn == BLE_HS_CONN_HANDLE_NONE && !ble_gap_adv_active())
            start_advertising(false);
        return ESP_OK;
    }
    if (!strcmp(cmd, "noadv")) {
        advertise = false;
        ble_gap_adv_stop();
        return ESP_OK;
    }
    if (!strcmp(cmd, "leave")) {
        if (ble_conn == BLE_HS_CONN_HANDLE_NONE)
            return ESP_ERR_INVALID_STATE;
        xEventGroupClearBits(ble_events, EV_LOST);
        if (ble_gap_terminate(ble_conn, BLE_ERR_REM_USER_CONN_TERM))
            return ESP_FAIL;
        return xEventGroupWaitBits(ble_events, EV_LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(3000)) &
                       EV_LOST
                   ? ESP_OK
                   : ESP_ERR_TIMEOUT;
    }
    if (!strcmp(cmd, "rsize")) {
        unsigned size;
        if (!args || sscanf(args, "%u", &size) != 1 || size < FRAME_MIN || size > FRAME_MAX)
            return ESP_ERR_INVALID_ARG;
        info_size = size;
        ++info_generation;
        ESP_LOGI(BLEQ, "info_size=%u generation=%u", size, (unsigned)info_generation);
        return ESP_OK;
    }
    if (!strcmp(cmd, "tx")) {
        char op, kind;
        unsigned size, count, period;
        if (!args || sscanf(args, "%c %c %u %u %u", &op, &kind, &size, &count, &period) != 5 ||
            op != 't')
            return ESP_ERR_INVALID_ARG;
        return notify(kind, size, count, period);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

void role_poll(void) {}

void role_stop(void) {
    advertise = false;
    ble_gap_adv_stop();
}
