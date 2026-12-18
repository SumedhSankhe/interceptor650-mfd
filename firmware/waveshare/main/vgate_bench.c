// Vgate bench image (MFD_VGATE_BENCH): the board as BLE central and GATT client of the delivered Vgate
// iCar Pro BLE 4.0 adapter, which advertises service 0x18F0 (docs/verification/obd/vgate-bench.md).
//
// Read-only by construction. The only bytes ever written to the adapter come from the fixed allowlist
// below: ATI and AT@1 once per connection, then ATRV once per second. No reset, protocol setting,
// calibration or OBD request exists in this image. ATRV is answered by the adapter itself (its own input
// voltage measurement); no ECU is involved.
//
// The board scans until the adapter appears, whichever powers up first, and scans again after any loss.
// A connect attempt still pending after VGATE_CONNECT_STUCK_US is cancelled (the coexistence bench saw
// NimBLE end attempts without an event). Three consecutive ATRV timeouts drop the link (liveness).
// Each valid ATRV value is published for the dashboard, which feeds it to the application as an
// adapter-sourced voltage reading.
//
// MFD_OBD_BENCH reuses only the link layer here (scan, connect, stuck-connect watchdog, discovery, the
// host-task write hand-off and drops). The fixed command loop below is not compiled; obd_bench.cpp drives
// the link with the portable acquisition state machine (firmware/include/mfd/obd_acquisition.hpp), whose
// commands all come from the allowlist table in obd.hpp.
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "vgate_bench.h"
#include "link_log.h"
#ifdef MFD_LINK_SPEED
#include "link_speed.h"
#endif
#ifdef MFD_HEALTH_LOG
#include "board_health.h"
#endif
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE)
#include "cts_bench.h" // the phone-side advertiser on the same host (#126)
#endif

#define TAG "vgate"
#define LOG(fmt, ...) ESP_LOGI(TAG, "VGATE " fmt, ##__VA_ARGS__)
// The same link events in the unified format of link_log.h (LINK src=obd ...). The VGATE lines stay as they were.
#define LINK_EV(ev, ...) link_event(LINK_OBD, ev, __VA_ARGS__)
#define LINK_EV0(ev) link_event_bare(LINK_OBD, ev)
#define VGATE_SERVICE 0x18F0
#define VGATE_RX 0x2AF0 // adapter to client: notify
#define VGATE_TX 0x2AF1 // client to adapter: write
#define VGATE_SCAN_MS 10000
#define VGATE_CONNECT_MS 5000
#define VGATE_CONNECT_STUCK_US 8000000LL // > VGATE_CONNECT_MS
#define VGATE_DISCOVER_US 10000000LL
#define VGATE_REPLY_TIMEOUT_US 2000000LL
#define VGATE_POLL_US 1000000LL
#define VGATE_LIVENESS_TIMEOUTS 3
#define VGATE_STATUS_US 5000000LL
#define REPLY_MAX 256 // the MTU allows up to 244-byte notifications

enum state { S_IDLE, S_SCAN, S_CONNECTING, S_DISCOVER, S_READY };
static const char *const SNAME[] = {"idle", "scan", "connecting", "discover", "ready"};

#ifndef MFD_OBD_BENCH // the fixed command loop only
// The allowlist. Index 0 and 1 run once per connection; index 2 repeats.
static const char *const COMMANDS[] = {"ATI", "AT@1", "ATRV"};
enum { CMD_ATI, CMD_AT1, CMD_ATRV, CMD_NONE };

#endif

static const ble_uuid16_t svc_uuid = BLE_UUID16_INIT(VGATE_SERVICE), rx_uuid = BLE_UUID16_INIT(VGATE_RX),
                          tx_uuid = BLE_UUID16_INIT(VGATE_TX), cccd_uuid = BLE_UUID16_INIT(BLE_GATT_DSC_CLT_CFG_UUID16);

static uint8_t own_addr_type;
static volatile bool synced;
static volatile enum state st = S_IDLE;
static volatile uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t h_rx, h_tx, h_cccd, svc_start, svc_end;
static volatile int64_t retry_us, discover_us; // written before `st` changes
static volatile uint32_t ready_gen; // increments at every ready link

// Reply assembly: written by the host task, consumed by the supervisor under the spinlock.
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static char rx_buf[REPLY_MAX];
static size_t rx_used;
static bool rx_overflow, reply_ready;
static char reply[REPLY_MAX];
static int64_t reply_us;

// Published voltage (read by the dashboard under the same spinlock).
static double pub_volts;
static int64_t pub_us;
static uint32_t pub_seq;

// Counters for the status line.
static uint32_t n_scans, n_connects, n_drops, n_conn_fail, n_stuck, n_disc_fail, n_write_err;
#ifndef MFD_OBD_BENCH // the fixed command loop only
static uint32_t n_sent, n_ok, n_timeout, n_mismatch, n_bad, n_liveness;
static int last_ms = -1, max_ms = -1;
#endif

// Adapter addresses of the latest adapter link (over the air and identity), recorded on the host task
// at connect and kept for the rest of the boot. The combined image refuses to store any bond record
// for them (vgate_is_adapter).
static ble_addr_t adapter_ota, adapter_id;
static volatile bool adapter_known;

// Writes and supervisor-initiated drops run on the NimBLE host task, which also clears `conn`, so a
// connection handle reused by the other link can never receive an adapter command (two-link image).
static TaskHandle_t supervisor_task;
static struct ble_npl_event tx_event, drop_event, connect_end_event;
// The staged write (tx_*) is handed over under `lock`: the host task claims it or the supervisor
// cancels it, never both, so a late event can neither write a cancelled command nor a half-staged line.
static uint8_t tx_line[8];
static size_t tx_len;
static uint16_t tx_conn = BLE_HS_CONN_HANDLE_NONE;
static uint32_t tx_gen;
static bool tx_pending;
static volatile uint16_t drop_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile int tx_rc;
static const char *volatile drop_why;

static int gap_event(struct ble_gap_event *event, void *arg);

bool vgate_link_connected(void) { return conn != BLE_HS_CONN_HANDLE_NONE; }
// A connection to the adapter has been made at any time since power-on (set by the host task, never cleared). Read by the
// maintenance entry gate (#116): "never linked" is this flag, not missing telemetry.
static volatile bool adapter_ever_linked;
bool vgate_link_ever_connected(void) { return adapter_ever_linked; }

#ifdef MFD_HEALTH_LOG
// Board health line (board_health.cpp, issue #151). Any task. Reads the cached link state only. The RSSI is the local
// controller's figure (HCI Read RSSI), not a request to the adapter.
bool vgate_link_health(struct board_link_health *out) {
    const uint16_t handle = conn;
    out->up = handle != BLE_HS_CONN_HANDLE_NONE;
    out->disconnects = __atomic_load_n(&n_drops, __ATOMIC_RELAXED);
    int8_t rssi = 0;
    out->rssi_valid = out->up && ble_gap_conn_rssi(handle, &rssi) == 0;
    out->rssi_dbm = out->rssi_valid ? rssi : 0;
    return true;
}
#endif

// The phone-side advertiser is held off while a connect is pending beside a linked phone (#126; cts_bench.c,
// mfd/ble_adv_gate.h). These run on the host task; images without the phone link have no advertiser beside this link.
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE)
static void adv_connect_begin(void) { cts_adapter_connect_begin(); }
static void adv_connect_end(void) { cts_adapter_connect_end(); }
static void adv_link_down(void) { cts_adapter_link_down(); }
#else
static void adv_connect_begin(void) {}
static void adv_connect_end(void) {}
static void adv_link_down(void) {}
#endif

// Host task: the supervisor's stuck-connect watchdog released an attempt that ended without an event.
static void on_connect_end_event(struct ble_npl_event *ev) {
    if (st != S_CONNECTING)
        adv_connect_end();
}

static void mem_line(const char *phase) {
    multi_heap_info_t in = {0}, dma = {0};
    heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&dma, MALLOC_CAP_DMA);
    LOG("mem phase=%s int_free=%u int_min=%u int_largest=%u dma_free=%u dma_min=%u dma_largest=%u", phase,
        (unsigned)in.total_free_bytes, (unsigned)in.minimum_free_bytes, (unsigned)in.largest_free_block,
        (unsigned)dma.total_free_bytes, (unsigned)dma.minimum_free_bytes, (unsigned)dma.largest_free_block);
}

bool vgate_is_adapter(const ble_addr_t *addr); // used by cts_bench.c in the combined image
bool vgate_is_adapter(const ble_addr_t *addr) {
    return adapter_known && (ble_addr_cmp(addr, &adapter_ota) == 0 || ble_addr_cmp(addr, &adapter_id) == 0);
}

bool vgate_voltage(double *volts, int64_t *acquired_us, uint32_t *seq) {
    portENTER_CRITICAL(&lock);
    *volts = pub_volts;
    *acquired_us = pub_us;
    *seq = pub_seq;
    portEXIT_CRITICAL(&lock);
    return *seq != 0;
}

static void link_lost(const char *why) {
    retry_us = esp_timer_get_time() + 1000000;
    conn = BLE_HS_CONN_HANDLE_NONE;
    st = S_IDLE;
    link_note_down(LINK_OBD);
    LOG("link state=idle why=%s", why);
}

// Ends the link; if the host holds no such connection (a race with the stuck-connect release), resets
// the state directly so the board rescans instead of waiting for a disconnect event that never comes.
static void drop(uint16_t c, const char *why) {
    const int rc = c == BLE_HS_CONN_HANDLE_NONE ? BLE_HS_ENOTCONN : ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        LOG("link event=terminate_fail why=%s rc=%d", why, rc);
        if (c == conn) // never clear a newer link
            link_lost(why);
    }
}

static void fail_discovery(uint16_t c, const char *stage, int rc) {
    ++n_disc_fail;
    LOG("link event=discover_fail stage=%s status=%d", stage, rc);
    LINK_EV("discover_fail", "stage=%s status=%d", stage, rc);
    drop(c, "discover_fail");
}

static int on_cccd(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (error->status != 0) {
        fail_discovery(c, "cccd_write", error->status);
        return 0;
    }
    portENTER_CRITICAL(&lock);
    rx_used = 0;
    rx_overflow = reply_ready = false;
    portEXIT_CRITICAL(&lock);
    if (st != S_DISCOVER || c != conn) { // the link was released meanwhile
        LOG("link event=late_ready state=%s", SNAME[st]);
        return 0;
    }
    ++ready_gen;
    st = S_READY;
    LOG("link state=ready conn=%u", c);
    link_note_ready(LINK_OBD);
    LINK_EV("ready", "conn=%u", c);
#ifdef MFD_LINK_SPEED
    link_speed_note_key_on();  // wake the phone link now, not at the next 5 s OBD status (mfd/link_speed.hpp)
#endif
    mem_line("ready");
    return 0;
}

static int on_dsc(uint16_t c, const struct ble_gatt_error *error, uint16_t chr_val, const struct ble_gatt_dsc *dsc,
                  void *arg) {
    if (error->status == 0) {
        // The first CCCD after the notify characteristic's value handle belongs to it.
        if (ble_uuid_cmp(&dsc->uuid.u, &cccd_uuid.u) == 0 && dsc->handle > h_rx && (!h_cccd || dsc->handle < h_cccd))
            h_cccd = dsc->handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !h_cccd) {
        fail_discovery(c, "dsc", error->status);
        return 0;
    }
    static const uint8_t notify_on[2] = {1, 0};
    int rc = ble_gattc_write_flat(c, h_cccd, notify_on, sizeof notify_on, on_cccd, NULL);
    if (rc)
        fail_discovery(c, "cccd_start", rc);
    return 0;
}

static int on_chr(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg) {
    if (error->status == 0) {
        if (ble_uuid_cmp(&chr->uuid.u, &rx_uuid.u) == 0 && (chr->properties & BLE_GATT_CHR_PROP_NOTIFY))
            h_rx = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, &tx_uuid.u) == 0 && (chr->properties & BLE_GATT_CHR_PROP_WRITE))
            h_tx = chr->val_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !h_rx || !h_tx) {
        fail_discovery(c, "chr", error->status);
        return 0;
    }
    int rc = ble_gattc_disc_all_dscs(c, h_rx, svc_end, on_dsc, NULL);
    if (rc)
        fail_discovery(c, "dsc_start", rc);
    return 0;
}

static int on_svc(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg) {
    if (error->status == 0) {
        svc_start = svc->start_handle;
        svc_end = svc->end_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !svc_start) {
        fail_discovery(c, "svc", error->status);
        return 0;
    }
    int rc = ble_gattc_disc_all_chrs(c, svc_start, svc_end, on_chr, NULL);
    if (rc)
        fail_discovery(c, "chr_start", rc);
    return 0;
}

static int on_mtu(uint16_t c, const struct ble_gatt_error *error, uint16_t mtu, void *arg) {
    LOG("link event=mtu status=%d mtu=%u", error->status, mtu); // not fatal: replies are chunked anyway
    svc_start = svc_end = 0;
    int rc = ble_gattc_disc_svc_by_uuid(c, &svc_uuid.u, on_svc, NULL);
    if (rc)
        fail_discovery(c, "svc_start", rc);
    return 0;
}

static bool adapter_match(const struct ble_hs_adv_fields *f) {
    for (unsigned i = 0; i < f->num_uuids16; ++i)
        if (ble_uuid_u16(&f->uuids16[i].u) == VGATE_SERVICE)
            return true;
    return false;
}

static void scan(void) {
    const struct ble_gap_disc_params p = {.itvl = 0x50, .window = 0x30, .filter_duplicates = 1, .passive = 0};
    st = S_SCAN; // before starting: the host task may report a device before ble_gap_disc returns
    int rc = ble_gap_disc(own_addr_type, VGATE_SCAN_MS, &p, gap_event, NULL);
    if (rc == 0) {
        ++n_scans;
        return;
    }
    // The host refuses to scan while it still holds a connect: cancel it, then retry.
    const int active = ble_gap_conn_active();
    const int cancel_rc = active ? ble_gap_conn_cancel() : 0;
    retry_us = esp_timer_get_time() + 1000000;
    st = S_IDLE;
    LOG("link event=scan_fail rc=%d conn_active=%d cancel_rc=%d", rc, active, cancel_rc);
    LINK_EV("scan_fail", "rc=%d conn_active=%d", rc, active);
}

static void on_rx(const uint8_t *data, uint16_t len) {
    portENTER_CRITICAL(&lock);
    for (uint16_t i = 0; i < len; ++i) {
        if (rx_used < sizeof rx_buf - 1)
            rx_buf[rx_used++] = (char)data[i];
        else
            rx_overflow = true;
        if (data[i] == '>') {
            if (!reply_ready) {
                memcpy(reply, rx_buf, rx_used);
                reply[rx_used] = 0;
                reply_us = esp_timer_get_time();
                reply_ready = !rx_overflow; // an overflowed reply is dropped and times out
            }
            rx_used = 0;
            rx_overflow = false;
        }
    }
    portEXIT_CRITICAL(&lock);
}

static int gap_event(struct ble_gap_event *event, void *arg) {
    struct ble_gap_conn_desc desc;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        if (st != S_SCAN)
            return 0;
        if (event->disc.event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND &&
            event->disc.event_type != BLE_HCI_ADV_RPT_EVTYPE_DIR_IND)
            return 0;
        struct ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, event->disc.data, event->disc.length_data) != 0 || !adapter_match(&f))
            return 0;
        ble_gap_disc_cancel();
        st = S_CONNECTING;
        adv_connect_begin(); // before the connect: the controller refuses it beside the phone-side advertiser
        int rc = ble_gap_connect(own_addr_type, &event->disc.addr, VGATE_CONNECT_MS, NULL, gap_event, NULL);
        LOG("link state=connecting rssi=%d rc=%d", event->disc.rssi, rc);
        LINK_EV("connecting", "rssi_dbm=%d rc=%d", event->disc.rssi, rc);
        if (rc) {
            ++n_conn_fail, link_lost("connect_rc");
            adv_connect_end();
        }
        return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (st == S_SCAN) {
            retry_us = 0; // keep scanning
            st = S_IDLE;
        }
        return 0;
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            if (st == S_CONNECTING) {
                ++n_conn_fail, link_lost("connect_status");
                adv_connect_end();
            }
            LOG("link event=connect_fail status=%d", event->connect.status);
            LINK_EV("connect_fail", "status=%d", event->connect.status);
            return 0;
        }
        if (st != S_CONNECTING) { // completed after the watchdog released the attempt: never orphan it
            LOG("link event=late_connect state=%s action=terminate", SNAME[st]);
            ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
            return 0;
        }
        discover_us = esp_timer_get_time();
        h_rx = h_tx = h_cccd = 0;
        conn = event->connect.conn_handle;
        adapter_ever_linked = true;
        st = S_DISCOVER;
        ++n_connects;
        link_note_connect(LINK_OBD, 0); // linking until the notify subscription is written (ready)
        LINK_EV0("connected");
        if (ble_gap_conn_find(conn, &desc) == 0) {
            adapter_ota = desc.peer_ota_addr;
            adapter_id = desc.peer_id_addr;
            adapter_known = true;
            LOG("link state=discover conn=%u itvl=%u", conn, desc.conn_itvl);
        }
        adv_connect_end(); // the link is up: the advertiser comes back only if a connection slot is left
        if (ble_gattc_exchange_mtu(conn, on_mtu, NULL) != 0)
            fail_discovery(conn, "mtu_start", -1);
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        if (event->disconnect.conn.conn_handle == conn) {
            ++n_drops;
            LOG("link event=disconnect reason=0x%x", event->disconnect.reason);
            link_note_disconnect(LINK_OBD, event->disconnect.reason);
            LINK_EV("disconnect", "reason=0x%x", (unsigned)event->disconnect.reason);
            link_lost("disconnect");
            adv_link_down();
        }
        return 0;
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE)
    // The adapter link never pairs: it needs no security, and the host's bonding settings exist for the
    // phone link only. NimBLE as central pairs on its own if the adapter sends a Security Request; the
    // bond store refuses the adapter's records (cts_bench.c), and an encrypted adapter link is dropped.
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        LOG("link event=security_refused action=%d", event->passkey.params.action);
        drop(event->passkey.conn_handle, "security_refused");
        return 0;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (event->enc_change.status == 0) {
            if (ble_gap_conn_find(event->enc_change.conn_handle, &desc) == 0)
                LOG("link event=enc_change status=0 delete_rc=%d action=terminate",
                    ble_store_util_delete_peer(&desc.peer_id_addr));
            drop(event->enc_change.conn_handle, "security_refused");
        } else {
            LOG("link event=enc_change status=%d action=keep", event->enc_change.status); // still unencrypted
        }
        return 0;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        LOG("link event=repeat_pairing action=ignore");
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_IDENTITY_RESOLVED:
        // Posted before NimBLE stores the keys: the store must refuse the distributed identity too.
        adapter_id = event->identity_resolved.peer_id_addr;
        LOG("link event=identity_resolved");
        return 0;
#endif
    case BLE_GAP_EVENT_NOTIFY_RX: {
        uint8_t buf[REPLY_MAX];
        uint16_t len = 0;
        if (event->notify_rx.conn_handle == conn && event->notify_rx.attr_handle == h_rx &&
            ble_hs_mbuf_to_flat(event->notify_rx.om, buf, sizeof buf, &len) == 0)
            on_rx(buf, len);
        return 0;
    }
    default:
        return 0;
    }
}

static int on_write(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (error->status != 0) {
        ++n_write_err;
        LOG("link event=write_fail status=%d", error->status);
    }
    return 0;
}

// Host task: writes the staged allowlist line only if the link it was staged for is still the ready
// adapter link (same handle, same ready generation, and we are its central).
static void on_tx_event(struct ble_npl_event *ev) {
    uint8_t line[sizeof tx_line];
    size_t len;
    uint16_t c;
    uint32_t gen;
    portENTER_CRITICAL(&lock);
    const bool claimed = tx_pending;
    tx_pending = false;
    memcpy(line, tx_line, sizeof line);
    len = tx_len;
    c = tx_conn;
    gen = tx_gen;
    portEXIT_CRITICAL(&lock);
    if (!claimed)
        return; // cancelled by the supervisor's timeout: write nothing
    struct ble_gap_conn_desc desc;
    int rc = BLE_HS_ENOTCONN;
    if (st == S_READY && c == conn && gen == ready_gen && ble_gap_conn_find(c, &desc) == 0 &&
        desc.role == BLE_GAP_ROLE_MASTER)
        rc = ble_gattc_write_flat(c, h_tx, line, len, on_write, NULL);
    tx_rc = rc;
    xTaskNotifyGive(supervisor_task);
}

// Host task: drops the link the supervisor asked about, unless it has already changed.
static void on_drop_event(struct ble_npl_event *ev) {
    if (drop_conn != BLE_HS_CONN_HANDLE_NONE && drop_conn == conn)
        drop(conn, drop_why);
}

static void request_drop(const char *why) {
    LINK_EV("drop", "why=%s", why); // the board ends the link; the disconnect event follows
    drop_why = why;
    drop_conn = conn;
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &drop_event);
}

#ifndef MFD_OBD_BENCH // the fixed command loop only
// Supervisor task: stages one allowlist command and waits for the host task's write result.
static int send_command(const char *c, uint32_t gen) {
    const size_t n = strlen(c); // at most 4: every allowlist command fits tx_line with its CR
    ulTaskNotifyTake(pdTRUE, 0); // discard any stale completion
    portENTER_CRITICAL(&lock);
    memcpy(tx_line, c, n);
    tx_line[n] = '\r';
    tx_len = n + 1;
    tx_conn = conn;
    tx_gen = gen;
    tx_pending = true;
    portEXIT_CRITICAL(&lock);
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &tx_event); // no-op if an earlier event is still queued
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500)))
        return tx_rc;
    portENTER_CRITICAL(&lock);
    const bool cancelled = tx_pending; // not yet claimed by the host task
    tx_pending = false;
    portEXIT_CRITICAL(&lock);
    if (cancelled)
        return BLE_HS_ETIMEOUT;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY); // claimed: the host task finishes the write and reports
    return tx_rc;
}

#endif

static void init_events(void) {
    ble_npl_event_init(&tx_event, on_tx_event, NULL);
    ble_npl_event_init(&drop_event, on_drop_event, NULL);
    ble_npl_event_init(&connect_end_event, on_connect_end_event, NULL);
}

#ifndef MFD_OBD_BENCH // the fixed command loop only
// Parses an ELM reply to `cmd`: the echo line, then the answer line, then the prompt. Returns the answer
// in `out`, or false if the echo does not match (a late reply to an earlier command).
static bool answer(const char *text, const char *cmd, char *out, size_t out_size) {
    const char *p = text;
    while (*p == '\r' || *p == '\n' || *p == ' ')
        ++p;
    const size_t n = strlen(cmd);
    if (strncmp(p, cmd, n) != 0 || p[n] != '\r')
        return false;
    p += n + 1;
    while (*p == '\r' || *p == '\n')
        ++p;
    size_t i = 0;
    while (p[i] && p[i] != '\r' && p[i] != '\n' && p[i] != '>' && i + 1 < out_size) {
        out[i] = p[i];
        ++i;
    }
    out[i] = 0;
    return true;
}

// "11.0V" style: one or two digits, a point, one or two digits, then V.
static bool parse_volts(const char *s, double *v) {
    size_t i = 0, a = 0, b = 0;
    while (s[i] >= '0' && s[i] <= '9')
        ++i, ++a;
    if (a < 1 || a > 2 || s[i] != '.')
        return false;
    ++i;
    while (s[i] >= '0' && s[i] <= '9')
        ++i, ++b;
    if (b < 1 || b > 2 || s[i] != 'V' || s[i + 1] != 0)
        return false;
    *v = strtod(s, NULL);
    return *v >= 0.0 && *v < 40.0;
}

static void status_line(void) {
    static char elf[65]; // full ELF SHA-256, so every capture identifies the image even without the boot lines
    if (!elf[0])
        esp_app_get_elf_sha256(elf, sizeof elf);
    double v;
    int64_t at;
    uint32_t seq;
    const bool have = vgate_voltage(&v, &at, &seq);
    LOG("status t_s=%" PRId64 " state=%s scans=%" PRIu32 " connects=%" PRIu32 " drops=%" PRIu32 " conn_fail=%" PRIu32
        " stuck=%" PRIu32 " disc_fail=%" PRIu32 " sent=%" PRIu32 " ok=%" PRIu32 " timeout=%" PRIu32 " mismatch=%" PRIu32
        " bad=%" PRIu32 " liveness=%" PRIu32 " write_err=%" PRIu32 " volts=%.2f age_ms=%" PRId64 " v_seq=%" PRIu32
        " last_ms=%d max_ms=%d stack_hwm=%u elf=%s",
        esp_timer_get_time() / 1000000, SNAME[st], n_scans, n_connects, n_drops, n_conn_fail, n_stuck, n_disc_fail,
        n_sent, n_ok, n_timeout, n_mismatch, n_bad, n_liveness, n_write_err, have ? v : -1.0,
        have ? (esp_timer_get_time() - at) / 1000 : -1, seq, last_ms, max_ms,
        (unsigned)uxTaskGetStackHighWaterMark(NULL), elf);
    mem_line("periodic");
}

#endif

// Supervisor task: scanning (when allowed), the stuck-connect watchdog and the discovery timeout.
static void link_housekeeping(int64_t now, bool allow_scan) {
    static int64_t connecting_since;
    static bool stuck_cancelled;
    if (allow_scan && synced && st == S_IDLE && now >= retry_us)
        scan();
    // Stuck-connect watchdog, measured from when this task first sees the attempt.
    if (st != S_CONNECTING) {
        connecting_since = 0;
        stuck_cancelled = false;
    } else if (!connecting_since) {
        connecting_since = now;
    } else if (now - connecting_since > VGATE_CONNECT_STUCK_US) {
        connecting_since = now;
        if (!stuck_cancelled) {
            stuck_cancelled = true;
            ++n_stuck;
            const int rc = ble_gap_conn_cancel();
            const int active = ble_gap_conn_active();
            LOG("link event=connect_stuck action=cancel rc=%d conn_active=%d", rc, active);
            LINK_EV("connect_stuck", "action=cancel rc=%d", rc);
            if (rc != 0 && !active && st == S_CONNECTING) {
                ++n_conn_fail, link_lost("connect_stuck");
                ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &connect_end_event);
            }
        } else if (st == S_CONNECTING) {
            ++n_conn_fail, link_lost("connect_stuck_no_event");
            LOG("link event=connect_stuck action=release conn_active=%d", ble_gap_conn_active());
            LINK_EV("connect_stuck", "action=release");
            ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &connect_end_event);
        }
    }
    if (st == S_DISCOVER && now - discover_us > VGATE_DISCOVER_US) {
        discover_us = now;
        LOG("link event=discover_timeout");
        LINK_EV0("discover_timeout");
        request_drop("discover_timeout");
    }
}

#ifndef MFD_OBD_BENCH
static void supervisor(void *arg) {
    int cmd = CMD_NONE;        // outstanding command
    int next = CMD_ATI;        // next command on this connection
    int64_t sent_us = 0, next_poll_us = 0, next_status = esp_timer_get_time() + VGATE_STATUS_US;
    unsigned timeouts_in_row = 0;
    uint32_t cmd_gen = 0; // ready_gen of the link the sequence belongs to; 0 = none
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        const int64_t now = esp_timer_get_time();
        // A new or lost ready link restarts the command sequence (ready_gen increments per ready link).
        const uint32_t gen = st == S_READY ? ready_gen : 0;
        if (gen != cmd_gen) {
            cmd = CMD_NONE;
            next = CMD_ATI;
            timeouts_in_row = 0;
            next_poll_us = 0;
            cmd_gen = gen;
        }
        link_housekeeping(now, true);
        if (st == S_READY) {
            bool done;
            char text[REPLY_MAX];
            int64_t got_us;
            portENTER_CRITICAL(&lock);
            done = reply_ready;
            if (done) {
                memcpy(text, reply, sizeof text);
                got_us = reply_us;
                reply_ready = false;
            }
            portEXIT_CRITICAL(&lock);
            if (done && cmd != CMD_NONE) {
                char ans[64];
                const int ms = (int)((got_us - sent_us) / 1000);
                if (!answer(text, COMMANDS[cmd], ans, sizeof ans)) {
                    ++n_mismatch;
                    LOG("rx event=mismatch cmd=%s", COMMANDS[cmd]);
                } else {
                    timeouts_in_row = 0;
                    last_ms = ms;
                    if (ms > max_ms)
                        max_ms = ms;
                    double v;
                    if (cmd != CMD_ATRV) {
                        ++n_ok;
                        LOG("rx cmd=%s reply=\"%s\" ms=%d", COMMANDS[cmd], ans, ms);
                    } else if (parse_volts(ans, &v)) {
                        ++n_ok;
                        portENTER_CRITICAL(&lock);
                        pub_volts = v;
                        pub_us = got_us;
                        ++pub_seq;
                        portEXIT_CRITICAL(&lock);
                        LOG("rx cmd=ATRV volts=%.2f ms=%d us=%" PRId64, v, ms, got_us);
                    } else {
                        ++n_bad;
                        LOG("rx event=bad cmd=ATRV reply=\"%s\"", ans);
                    }
                    cmd = CMD_NONE;
                }
            } else if (done) {
                ++n_mismatch; // unsolicited prompt
            }
            if (cmd != CMD_NONE && now - sent_us > VGATE_REPLY_TIMEOUT_US) {
                ++n_timeout;
                LOG("rx event=timeout cmd=%s in_row=%u", COMMANDS[cmd], timeouts_in_row + 1);
                cmd = CMD_NONE;
                if (++timeouts_in_row >= VGATE_LIVENESS_TIMEOUTS) {
                    ++n_liveness;
                    LOG("link event=liveness timeouts=%u action=terminate", timeouts_in_row);
                    timeouts_in_row = 0;
                    request_drop("liveness");
                }
            }
            if (st == S_READY && cmd == CMD_NONE && now >= next_poll_us) {
                const char *c = COMMANDS[next];
                portENTER_CRITICAL(&lock);
                rx_used = 0;
                rx_overflow = reply_ready = false;
                portEXIT_CRITICAL(&lock);
                int rc = send_command(c, cmd_gen);
                if (rc) {
                    ++n_write_err;
                    LOG("tx event=write_rc rc=%d cmd=%s", rc, c);
                    next_poll_us = now + VGATE_POLL_US; // paced for every command
                } else {
                    ++n_sent;
                    cmd = next;
                    sent_us = esp_timer_get_time(); // after the hand-off: reply time excludes it
                    if (next == CMD_ATRV)
                        next_poll_us = now + VGATE_POLL_US;
                    else
                        ++next, next_poll_us = 0;
                }
            }
        }
        if (now >= next_status) {
            next_status += VGATE_STATUS_US;
            status_line();
        }
    }
}
#endif // !MFD_OBD_BENCH

#ifdef MFD_OBD_BENCH
// Link-layer API for obd_bench.cpp (vgate_bench.h). All of it runs on the caller's supervisor task.
void vgate_link_attach(void) { supervisor_task = xTaskGetCurrentTaskHandle(); }
void vgate_link_poll(bool allow_scan) { link_housekeeping(esp_timer_get_time(), allow_scan); }
uint32_t vgate_link_ready(void) { return st == S_READY ? ready_gen : 0; }
void vgate_link_drop(const char *why) {
    if (st == S_READY || st == S_DISCOVER)
        request_drop(why);
}
bool vgate_link_take_reply(char *out, size_t out_size, int64_t *at_us) {
    bool done;
    portENTER_CRITICAL(&lock);
    done = reply_ready;
    if (done) {
        size_t n = strlen(reply);
        if (n >= out_size)
            n = out_size - 1;
        memcpy(out, reply, n);
        out[n] = 0;
        *at_us = reply_us;
        reply_ready = false;
    }
    portEXIT_CRITICAL(&lock);
    return done;
}
// Writes exactly `len` bytes (an allowlist entry with its CR, from obd.hpp) on ready link `gen`.
int vgate_link_write(const char *wire, size_t len, uint32_t gen) {
    if (len == 0 || len > sizeof tx_line)
        return BLE_HS_EINVAL;
    ulTaskNotifyTake(pdTRUE, 0); // discard any stale completion
    portENTER_CRITICAL(&lock);
    rx_used = 0; // a new request: drop any partial unsolicited bytes and any unread prompt
    rx_overflow = reply_ready = false;
    memcpy(tx_line, wire, len);
    tx_len = len;
    tx_conn = conn;
    tx_gen = gen;
    tx_pending = true;
    portEXIT_CRITICAL(&lock);
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &tx_event); // no-op if an earlier event is still queued
    if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500)))
        return tx_rc;
    portENTER_CRITICAL(&lock);
    const bool cancelled = tx_pending; // not yet claimed by the host task
    tx_pending = false;
    portEXIT_CRITICAL(&lock);
    if (cancelled)
        return BLE_HS_ETIMEOUT;
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY); // claimed: the host task finishes the write and reports
    return tx_rc;
}
void vgate_link_counters(uint32_t out[7]) {
    const uint32_t v[7] = {n_scans, n_connects, n_drops, n_conn_fail, n_stuck, n_disc_fail, n_write_err};
    memcpy(out, v, sizeof v);
}
void vgate_link_mem_line(const char *phase) { mem_line(phase); }
#endif

void vgate_client_sync(uint8_t addr_type) {
    own_addr_type = addr_type;
    synced = true;
    LOG("ble event=sync own_addr_type=%u", own_addr_type);
}

void vgate_client_reset(int reason) {
    synced = false;
    st = S_IDLE;
    conn = BLE_HS_CONN_HANDLE_NONE;
    LOG("ble event=host_reset reason=%d", reason);
}

#ifndef MFD_OBD_BENCH // the fixed command loop only
static void config_line(void) {
    LOG("config service=0x%04X rx=0x%04X tx=0x%04X poll_ms=%d reply_timeout_ms=%d liveness=%d commands=ATI,AT@1,ATRV",
        VGATE_SERVICE, VGATE_RX, VGATE_TX, (int)(VGATE_POLL_US / 1000), (int)(VGATE_REPLY_TIMEOUT_US / 1000),
        VGATE_LIVENESS_TIMEOUTS);
}

#endif

#ifdef MFD_VGATE_CTS_BENCH
// Combined image: cts_bench.c owns the NimBLE host and calls vgate_client_sync/reset from its own
// sync and reset callbacks; this module only runs the adapter link.
static void IRAM_ATTR alloc_failed(size_t size, uint32_t caps, const char *function_name) {
    esp_rom_printf(DRAM_STR("VGATE alloc_fail size=%u caps=0x%08" PRIx32 " fn=%s\n"), (unsigned)size, caps,
                   function_name ? function_name : DRAM_STR("?"));
}

void vgate_client_start(void) {
    config_line();
    heap_caps_register_failed_alloc_callback(alloc_failed);
    esp_log_level_set("NimBLE", ESP_LOG_WARN); // NimBLE warnings for both links, as in the Vgate bench
    init_events();
    xTaskCreate(supervisor, "vgate", 6144, NULL, 3, &supervisor_task); // float formatting and long LOG lines
}
#elif defined(MFD_OBD_PHONE)
// Combined OBD and phone-time image: cts_bench.c owns the NimBLE host and calls vgate_client_sync/reset and this
// function from its own callbacks. The adapter link is supervised by obd_bench.cpp (vgate_link_*).
static void IRAM_ATTR alloc_failed(size_t size, uint32_t caps, const char *function_name) {
    esp_rom_printf(DRAM_STR("VGATE alloc_fail size=%u caps=0x%08" PRIx32 " fn=%s\n"), (unsigned)size, caps,
                   function_name ? function_name : DRAM_STR("?"));
}

void obd_bench_supervisor_start(void); // obd_bench.cpp

void vgate_client_start(void) {
    heap_caps_register_failed_alloc_callback(alloc_failed);
    esp_log_level_set("NimBLE", ESP_LOG_WARN);
    init_events();
    obd_bench_supervisor_start();
}
#else
#ifndef MFD_OBD_BENCH // the fixed command loop only
static void on_sync(void) {
    uint8_t addr_type;
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &addr_type);
    vgate_client_sync(addr_type);
}

#endif

static void host_task(void *arg) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

#ifdef MFD_OBD_BENCH
static void on_obd_sync(void) {
    uint8_t addr_type;
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &addr_type);
    vgate_client_sync(addr_type);
}
// Starts the NimBLE host and the link layer only; the caller's task supervises (vgate_link_*).
void vgate_link_start(void) {
    mem_line("before_nimble_init");
    esp_err_t err = nimble_port_init();
    LOG("init name=nimble_port_init err=%s", esp_err_to_name(err));
    if (err != ESP_OK)
        return;
    ble_hs_cfg.sync_cb = on_obd_sync;
    ble_hs_cfg.reset_cb = vgate_client_reset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("MFD-OBD");
    nimble_port_freertos_init(host_task);
    mem_line("after_nimble_init");
    init_events();
}
#else
void vgate_bench_start(void) {
    config_line();
    mem_line("before_nimble_init");
    esp_err_t err = nimble_port_init();
    LOG("init name=nimble_port_init err=%s", esp_err_to_name(err));
    if (err != ESP_OK)
        return;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = vgate_client_reset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("MFD-VGATE");
    nimble_port_freertos_init(host_task);
    mem_line("after_nimble_init");
    init_events();
    xTaskCreate(supervisor, "vgate", 6144, NULL, 3, &supervisor_task); // float formatting and long LOG lines
}
#endif // MFD_OBD_BENCH
#endif
