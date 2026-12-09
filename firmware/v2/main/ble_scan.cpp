#include "ble_scan.hpp"

#include <cstdint>
#include <initializer_list>
#include <cstdio>
#include <cstring>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
extern "C" {
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
}

static const char *TAG = "v2ble";

namespace {
constexpr std::uint16_t adapter_service = 0x18F0, rx_notify = 0x2AF0, tx_write = 0x2AF1;
uint8_t own_addr_type = 0;
uint16_t conn = BLE_HS_CONN_HANDLE_NONE, svc_start = 0, svc_end = 0, rx_val = 0, tx_val = 0, rx_cccd = 0;
unsigned adv_count = 0, notified = 0, notified_bytes = 0, writes = 0, connects = 0, disconnects = 0;
bool adapter_seen = false, subscribed = false;
unsigned ev_counts[40] = {};

void start_scan();

int on_cccd_written(uint16_t, const ble_gatt_error *error, ble_gatt_attr *, void *) {
    subscribed = error->status == 0;
    ESP_LOGI(TAG, "notifications %s (status %d)", subscribed ? "on" : "failed", error->status);
    return 0;
}

int on_dsc(uint16_t conn_h, const ble_gatt_error *error, uint16_t, const ble_gatt_dsc *dsc, void *) {
    ESP_LOGI(TAG, "descriptor status=%d", error->status);
    if (error->status == 0) {
        // As v1 does: a configuration descriptor belongs to the closest preceding characteristic value.
        if (ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) {
            uint16_t owner = 0;
            for (uint16_t v : {rx_val, tx_val})
                if (v && v < dsc->handle && v > owner) owner = v;
            if (owner == rx_val) rx_cccd = dsc->handle;
        }
        return 0;
    }
    if (error->status == BLE_HS_EDONE && rx_cccd) {
        const uint8_t on[2] = {0x01, 0x00};
        ble_gattc_write_flat(conn_h, rx_cccd, on, sizeof on, on_cccd_written, nullptr);
    } else if (error->status == BLE_HS_EDONE) {
        ESP_LOGW(TAG, "notify configuration descriptor not found");
    }
    return 0;
}

int on_chr(uint16_t conn_h, const ble_gatt_error *error, const ble_gatt_chr *chr, void *) {
    ESP_LOGI(TAG, "characteristic status=%d", error->status);
    if (error->status == 0) {
        const uint16_t u = ble_uuid_u16(&chr->uuid.u);
        if (u == rx_notify) rx_val = chr->val_handle;
        if (u == tx_write) tx_val = chr->val_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE && rx_val && tx_val) {
        ble_gattc_disc_all_dscs(conn_h, svc_start, svc_end, on_dsc, nullptr);
    } else if (error->status == BLE_HS_EDONE) {
        ESP_LOGW(TAG, "adapter characteristics not found");
    }
    return 0;
}

int on_svc(uint16_t conn_h, const ble_gatt_error *error, const ble_gatt_svc *svc, void *) {
    ESP_LOGI(TAG, "service discovery status=%d", error->status);
    if (error->status == 0) {
        svc_start = svc->start_handle;
        svc_end = svc->end_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE && svc_end) ble_gattc_disc_all_chrs(conn_h, svc_start, svc_end, on_chr, nullptr);
    return 0;
}

int on_mtu(uint16_t conn_h, const ble_gatt_error *error, uint16_t mtu, void *) {
    ESP_LOGI(TAG, "mtu status=%d mtu=%u", error->status, mtu);
    ble_uuid16_t svc_uuid = BLE_UUID16_INIT(adapter_service);
    const int drc = ble_gattc_disc_svc_by_uuid(conn_h, &svc_uuid.u, on_svc, nullptr);
    ESP_LOGI(TAG, "service discovery started rc=%d", drc);
    return 0;
}

int gap_event(ble_gap_event *event, void *) {
    if (event->type < 40) ++ev_counts[event->type];
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        ++adv_count;
        ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, event->disc.data, event->disc.length_data) != 0) break;
        bool match = false;
        for (int i = 0; i < f.num_uuids16; ++i)
            if (ble_uuid_u16(&f.uuids16[i].u) == adapter_service) match = true;
        if (match && conn == BLE_HS_CONN_HANDLE_NONE) {
            adapter_seen = true;
            ble_gap_disc_cancel();
            ble_gap_connect(own_addr_type, &event->disc.addr, 20000, nullptr, gap_event, nullptr);
        }
        break;
    }
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            conn = event->connect.conn_handle;
            ++connects;
            svc_start = svc_end = rx_val = tx_val = rx_cccd = 0;
            subscribed = false;
            ESP_LOGI(TAG, "adapter connected");
            if (ble_gattc_exchange_mtu(conn, on_mtu, nullptr) != 0) {
                ble_gatt_error none{};
                on_mtu(conn, &none, 23, nullptr);
            }
        } else {
            ESP_LOGW(TAG, "connect failed status %d", event->connect.status);
            start_scan();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        conn = BLE_HS_CONN_HANDLE_NONE;
        subscribed = false;
        ++disconnects;
        ESP_LOGW(TAG, "adapter disconnected reason %d", event->disconnect.reason);
        start_scan();
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        ++notified;
        notified_bytes += OS_MBUF_PKTLEN(event->notify_rx.om);
        break;
    default:
        break;
    }
    return 0;
}

void start_scan() {
    ble_gap_disc_params p{};
    p.itvl = 0x50;    // 50 ms
    p.window = 0x50;  // continuous
    p.filter_duplicates = 0;
    p.passive = 0;
    const int rc = ble_gap_disc(own_addr_type, BLE_HS_FOREVER, &p, gap_event, nullptr);
    if (rc != 0 && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "scan start rc=%d", rc);
}

void on_sync() {
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &own_addr_type);
    start_scan();
    ESP_LOGI(TAG, "scanning for the adapter");
}

void host_task(void *) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// Once a second: one request to the adapter (a read of engine speed, mode 01 PID 0C), and a counter line every 5 s.
void poll_task(void *) {
    unsigned last_adv = 0, last_notified = 0, last_writes = 0, tick = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (subscribed && conn != BLE_HS_CONN_HANDLE_NONE && tx_val) {
            static const uint8_t request[] = {'0', '1', '0', 'C', '\r'};
            if (ble_gattc_write_flat(conn, tx_val, request, sizeof request, nullptr, nullptr) == 0) ++writes;
        }
        if (++tick % 5 == 0) {
            ESP_LOGI(TAG, "adverts/5s=%u adapter_seen=%d link=%d connects=%u drops=%u writes/5s=%u notifies/5s=%u bytes=%u",
                     adv_count - last_adv, adapter_seen ? 1 : 0, conn != BLE_HS_CONN_HANDLE_NONE ? 1 : 0, connects,
                     disconnects, writes - last_writes, notified - last_notified, notified_bytes);
            char evs[160] = "";
            for (int t = 0; t < 40; ++t)
                if (ev_counts[t] && t != BLE_GAP_EVENT_DISC) std::snprintf(evs + std::strlen(evs), sizeof evs - std::strlen(evs), " e%d=%u", t, ev_counts[t]);
            ESP_LOGI(TAG, "gap events:%s", evs);
            last_adv = adv_count;
            last_notified = notified;
            last_writes = writes;
        }
    }
}
}  // namespace

void ble_scan_start() {
    const int rc = nimble_port_init();
    if (rc != 0) {
        ESP_LOGE(TAG, "nimble init failed rc=%d", rc);
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
    xTaskCreate(poll_task, "blepoll", 3072, nullptr, 1, nullptr);
}

BleLinkStats ble_scan_stats() { return BleLinkStats{conn != BLE_HS_CONN_HANDLE_NONE && subscribed, notified}; }
