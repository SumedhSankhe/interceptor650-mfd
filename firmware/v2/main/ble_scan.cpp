#include "ble_scan.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include <new>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
extern "C" {
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
}

#include "mfd/obd_acquisition.hpp"

// v2 OBD transport: the BLE side of v1's portable acquisition state machine (mfd/obd_acquisition.hpp). It finds the
// adapter by its 0x18F0 service, connects, subscribes to 0x2AF0, and hands bytes to the state machine; the state machine
// decides every write. Read-only by construction: every command comes from v1's allowlist table.
static const char *TAG = "v2ble";

namespace {
using namespace mfd::obd;

constexpr std::uint16_t adapter_service = 0x18F0, rx_notify = 0x2AF0, tx_write = 0x2AF1;
uint8_t own_addr_type = 0;
uint16_t conn = BLE_HS_CONN_HANDLE_NONE, svc_start = 0, svc_end = 0, rx_val = 0, tx_val = 0, rx_cccd = 0;
unsigned adv_count = 0, notified = 0, notified_bytes = 0, writes = 0, connects = 0, disconnects = 0;
bool adapter_seen = false, subscribed = false;
volatile bool connect_wanted = false;  // set when the state machine asks for a Connect

SemaphoreHandle_t amux = nullptr;  // guards everything below; never held across a BLE call
// The state machine and the parameter store are large; they live in PSRAM (internal RAM is short once Wi-Fi, Bluetooth
// and the display are up). v1's owner-chosen fast profile (#127): medium group every second.
Acquisition *acq_ptr = nullptr;
ParameterStore *params_ptr = nullptr;
inline Acquisition &A() { return *acq_ptr; }
inline ParameterStore &P() { return *params_ptr; }
std::uint64_t link_counter = 0, current_link = 0;
std::optional<double> volts;
std::uint64_t volts_ms = 0;

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

struct Lock {
    Lock() { xSemaphoreTake(amux, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(amux); }
};

void start_scan();

int on_cccd_written(uint16_t, const ble_gatt_error *error, ble_gatt_attr *, void *) {
    subscribed = error->status == 0;
    ESP_LOGI(TAG, "notifications %s (status %d)", subscribed ? "on" : "failed", error->status);
    if (subscribed) {
        Lock l;
        current_link = ++link_counter;
        P().begin_link(current_link);
        A().link_up(current_link, now_ms());
    }
    return 0;
}

int on_dsc(uint16_t conn_h, const ble_gatt_error *error, uint16_t, const ble_gatt_dsc *dsc, void *) {
    if (error->status == 0) {
        // A configuration descriptor belongs to the closest preceding characteristic value (as v1 does).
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
    if (error->status == 0) {
        svc_start = svc->start_handle;
        svc_end = svc->end_handle;
        return 0;
    }
    if (error->status == BLE_HS_EDONE && svc_end) ble_gattc_disc_all_chrs(conn_h, svc_start, svc_end, on_chr, nullptr);
    return 0;
}

int on_mtu(uint16_t conn_h, const ble_gatt_error *, uint16_t, void *) {
    ble_uuid16_t svc_uuid = BLE_UUID16_INIT(adapter_service);
    ble_gattc_disc_svc_by_uuid(conn_h, &svc_uuid.u, on_svc, nullptr);
    return 0;
}

int gap_event(ble_gap_event *event, void *) {
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        ++adv_count;
        if (!connect_wanted || conn != BLE_HS_CONN_HANDLE_NONE) break;
        ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, event->disc.data, event->disc.length_data) != 0) break;
        bool match = false;
        for (int i = 0; i < f.num_uuids16; ++i)
            if (ble_uuid_u16(&f.uuids16[i].u) == adapter_service) match = true;
        if (match) {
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
            connect_wanted = false;
            if (ble_gattc_exchange_mtu(conn, on_mtu, nullptr) != 0) on_mtu(conn, nullptr, 23, nullptr);
        } else {
            ESP_LOGW(TAG, "connect failed status %d", event->connect.status);
            {
                Lock l;
                A().connect_failed(now_ms());
            }
            connect_wanted = false;
            start_scan();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT: {
        conn = BLE_HS_CONN_HANDLE_NONE;
        subscribed = false;
        ++disconnects;
        ESP_LOGW(TAG, "adapter disconnected reason %d", event->disconnect.reason);
        {
            Lock l;
            if (current_link) A().link_down(current_link, now_ms());
            current_link = 0;
        }
        start_scan();
        break;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
        std::uint8_t buf[256];
        std::uint16_t len = 0;
        ++notified;
        if (ble_hs_mbuf_to_flat(event->notify_rx.om, buf, sizeof buf, &len) == 0) {
            notified_bytes += len;
            Lock l;
            if (current_link) A().notify(current_link, View(reinterpret_cast<const char *>(buf), len), now_ms());
        }
        break;
    }
    default:
        break;
    }
    return 0;
}

void start_scan() {
    ble_gap_disc_params p{};
    p.itvl = 0x50;    // 50 ms
    p.window = 0x30;  // as v1
    p.filter_duplicates = 1;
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

// Drives the state machine: tick, then carry out what it asks. BLE calls are made with the lock released.
void obd_task(void *) {
    unsigned last_adv = 0, last_notified = 0, last_writes = 0, tick = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(50));
        Action todo[4];
        int n = 0;
        {
            Lock l;
            const std::uint64_t now = now_ms();
            A().tick(now);
            while (n < 4) {
                const Action a = A().next_action(now);
                if (a.kind == ActionKind::None) break;
                todo[n++] = a;
            }
            while (const auto e = A().take_parameter()) P().apply(*e, now);
            while (const auto t = A().take_event())
                if (t->metric == mfd::Metric::Voltage && t->reading.value && t->reading.quality == mfd::Quality::Valid) {
                    volts = *t->reading.value;
                    volts_ms = now;
                }
        }
        for (int i = 0; i < n; ++i) {
            const Action &a = todo[i];
            if (a.kind == ActionKind::Connect) {
                connect_wanted = true;
            } else if (a.kind == ActionKind::Drop) {
                if (conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
            } else if (a.kind == ActionKind::Write) {
                const bool sent = conn != BLE_HS_CONN_HANDLE_NONE && tx_val &&
                                  ble_gattc_write_flat(conn, tx_val, a.wire.data(), static_cast<std::uint16_t>(a.wire.size()),
                                                       nullptr, nullptr) == 0;
                if (sent) {
                    ++writes;
                } else {
                    Lock l;
                    A().write_failed(a.link, now_ms());
                }
            }
        }
        if (++tick % 100 == 0) {  // every 5 s
            Lock l;
            ESP_LOGI(TAG, "state=%.*s link=%d connects=%u drops=%u writes/5s=%u notifies/5s=%u adverts/5s=%u timeouts=%u",
                     static_cast<int>(name(A().state()).size()), name(A().state()).data(), conn != BLE_HS_CONN_HANDLE_NONE,
                     connects, disconnects, writes - last_writes, notified - last_notified, adv_count - last_adv,
                     static_cast<unsigned>(A().stats().timeouts));
            last_adv = adv_count;
            last_notified = notified;
            last_writes = writes;
        }
    }
}

std::optional<float> field_value(unsigned pid, std::uint64_t now) {
    const ParameterEntry *e = P().find(pid);
    if (!e || P().quality(*e, now) != mfd::Quality::Valid || e->field_count == 0 || !e->fields[0].known) return std::nullopt;
    return static_cast<float>(e->fields[0].value);
}
}  // namespace

void ble_scan_start() {
    amux = xSemaphoreCreateMutex();
    void *ma = heap_caps_malloc(sizeof(Acquisition), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    void *mp = heap_caps_malloc(sizeof(ParameterStore), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ma || !mp) {
        ESP_LOGE(TAG, "OBD state memory not allocated");
        return;
    }
    acq_ptr = new (ma) Acquisition(fast_profile());
    params_ptr = new (mp) ParameterStore();
    ESP_LOGI(TAG, "OBD state %u + %u bytes in PSRAM", static_cast<unsigned>(sizeof(Acquisition)), static_cast<unsigned>(sizeof(ParameterStore)));
    const int rc = nimble_port_init();
    if (rc != 0) {
        ESP_LOGE(TAG, "nimble init failed rc=%d", rc);
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    nimble_port_freertos_init(host_task);
    {
        Lock l;
        A().start(now_ms());
    }
    xTaskCreate(obd_task, "obd", 4096, nullptr, 3, nullptr);
}

BleLinkStats ble_scan_stats() { return BleLinkStats{conn != BLE_HS_CONN_HANDLE_NONE && subscribed, notified}; }

ObdSnapshot ble_obd_snapshot() {
    ObdSnapshot s;
    if (!amux || !acq_ptr) return s;
    Lock l;
    const std::uint64_t now = now_ms();
    s.rpm = field_value(0x0C, now);
    s.speed_kmh = field_value(0x0D, now);
    s.oil_c = field_value(0x5C, now);
    s.intake_c = field_value(0x0F, now);
    s.load_pct = field_value(0x04, now);
    s.throttle_pct = field_value(0x11, now);
    s.map_kpa = field_value(0x0B, now);
    s.advance_deg = field_value(0x0E, now);
    s.stft1_pct = field_value(0x06, now);
    s.stft2_pct = field_value(0x08, now);
    static std::optional<std::uint64_t> ride_start;
    if (!ride_start && s.rpm && *s.rpm > 0) ride_start = now;
    if (ride_start) s.ride_ms = now - *ride_start;
    if (volts && now - volts_ms < 3000) s.volts = static_cast<float>(*volts);
    s.linked = conn != BLE_HS_CONN_HANDLE_NONE && subscribed;
    const auto st = name(A().state());
    std::snprintf(s.state, sizeof s.state, "%.*s", static_cast<int>(st.size()), st.data());
    return s;
}
