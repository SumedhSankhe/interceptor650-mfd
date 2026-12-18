// Combined-radio diagnostic image (concurrent BLE central, BLE peripheral and Wi-Fi station).
// Bench and emulator diagnostic only; not part of the portable runtime or the interactive image.
// See docs/verification/radio/virtual-coex.md and docs/verification/radio/coex-physical.md (physical bench).
//
// One NimBLE host carries two links, and Wi-Fi runs as a station:
//  - OBD link:   GAP central and GATT client toward a peer advertising the name "VOBD-SIM" or the
//                adapter service UUID (the physical bench's Windows stand-in, tools/ble/coex_adapter.py). The peer
//                notifies synthetic 'B' frames and answers synthetic metric requests (ble_frames.h).
//                These are not ELM327 commands, OBD-II PIDs or ECU values.
//  - Phone link: GAP peripheral and GATT server ("MFD-COEX"). The phone peer writes synthetic 'N'
//                frames; the board notifies synthetic 'S' frames.
//  - Wi-Fi:      station toward an access point (in esp-emu, the emulator's built-in AP). A TCP
//                peer at the gateway echoes synthetic 'W' frames.
// Runtime settings come from NVS namespace "coex" (see coex_load), so one image covers every
// radio combination, connection order and fault schedule. Nothing is written to the ECU; nothing
// here is an actuator or safety function. Bonds are not used.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "lwip/sockets.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "ble_frames.h"

#define TAG "coex"
#define MODE_WIFI 1
#define MODE_CENTRAL 2
#define MODE_PERIPHERAL 4
#define FRAME_BYTES 20     // fits one notification at the default ATT MTU of 23
#define WIFI_FRAME_BYTES 48
#define REPLY_TIMEOUT_US 3000000LL
#define WIFI_TIMEOUT_S 3
#define WIFI_PORT 7777
#define OBD_CONNECT_STUCK_US 8000000LL // > the 5 s connect timeout passed to ble_gap_connect
#define EXHAUST_ATTEMPTS 3000
#define EXHAUST_US 3000000LL
#define WIFI_BURST 32
#define STATUS_MS 5000
#define LOG(fmt, ...) ESP_LOGI(TAG, "COEX " fmt, ##__VA_ARGS__)

// 128-bit UUIDs, little-endian. Service ...01, characteristics ...02-04 per link; diagnostic only.
#define UUID(n, svc) BLE_UUID128_INIT(n, 0x00, svc, 0xc0, 0x5e, 0xc0, 0x5e, 0xc0, 0x5e, 0xc0, 0x5e, 0xc0, 0x6d, 0x66, 0x64, 0x00)
static const ble_uuid128_t obd_svc = UUID(0x01, 0x0b), obd_data = UUID(0x02, 0x0b), obd_resp = UUID(0x03, 0x0b),
                           obd_cmd = UUID(0x04, 0x0b);
static const ble_uuid128_t ph_svc = UUID(0x01, 0x0f), ph_rx = UUID(0x02, 0x0f), ph_tx = UUID(0x03, 0x0f);

static struct {
    uint8_t mode, init_wifi_first;
    uint16_t d_wifi, d_obd, d_ph;           // start delays, s
    uint16_t f_wcyc, f_rst, f_exh, f_wburst; // fault schedule, s (0: off)
    uint32_t boots;
    char ssid[33], pass[65];
} cfg = {.mode = MODE_WIFI | MODE_CENTRAL | MODE_PERIPHERAL, .ssid = "myssid", .pass = "mypassword"};

enum link_state { L_OFF, L_IDLE, L_SCAN, L_CONNECTING, L_DISCOVER, L_READY };
static const char *const LSTATE[] = {"off", "idle", "scan", "connecting", "discover", "ready"};
enum wifi_state { W_OFF, W_STARTED, W_ASSOC, W_IP, W_HELD };
static const char *const WSTATE[] = {"off", "started", "assoc", "ip", "held"};

static int64_t t0_us;
static uint8_t own_addr_type;
static volatile bool ble_synced;
static volatile uint32_t alloc_fail, alloc_fail_caps, alloc_fail_max;

// OBD central link.
static volatile enum link_state obd = L_OFF;
static uint16_t obd_conn = BLE_HS_CONN_HANDLE_NONE, obd_end, h_data, h_resp, h_cmd, h_cccd[2];
static unsigned obd_cccd_done, obd_backoff_s = 1;
static int64_t obd_retry_us, obd_discover_us;
static uint32_t obd_scan_fail_run; // consecutive ble_gap_disc failures
static struct seq_track obd_rx;
static struct elm_assembler reply;
static volatile uint32_t req_seq, req_metric;
static volatile int64_t req_us; // 0: no request outstanding
static volatile uint32_t m_sent, m_ok, m_bad, m_timeout, m_stale, m_aborted, m_write_enomem, m_write_err;
static volatile uint32_t obd_connects, obd_drops, obd_conn_fail, obd_conn_stuck;

// Phone peripheral link.
static volatile enum link_state ph = L_OFF;
static uint16_t ph_conn = BLE_HS_CONN_HANDLE_NONE, h_ph_rx, h_ph_tx;
static volatile bool ph_subscribed, exh_active;
static int64_t ph_retry_us;
static struct seq_track ph_rx_track;
static volatile uint32_t ph_tx_seq, ph_tx_ok, ph_tx_enomem, ph_tx_nombuf, ph_tx_err, ph_connects, ph_drops;
static volatile uint32_t exh_runs, exh_enomem, exh_nombuf, exh_ok;

// Wi-Fi station.
static volatile enum wifi_state wifi = W_OFF;
static volatile uint32_t w_ok, w_bad, w_timeout, w_closed, w_connects, w_drops, w_ip, w_seq, w_reason;
static volatile bool wifi_hold;
static esp_netif_t *sta_netif;
static uint32_t gw_addr;

static int gap_event(struct ble_gap_event *event, void *arg);
static void obd_scan(void);

static uint32_t uptime_s(void) { return (uint32_t)((esp_timer_get_time() - t0_us) / 1000000); }

static void mem_line(const char *phase) {
    multi_heap_info_t in = {0}, ps = {0};
    heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&ps, MALLOC_CAP_SPIRAM);
    LOG("mem phase=%s t_s=%" PRIu32 " int_free=%u int_min=%u int_largest=%u dma_free=%u dma_largest=%u "
        "psram_free=%u psram_min=%u psram_largest=%u alloc_fail=%" PRIu32,
        phase, uptime_s(), (unsigned)in.total_free_bytes, (unsigned)in.minimum_free_bytes,
        (unsigned)in.largest_free_block, (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA), (unsigned)ps.total_free_bytes,
        (unsigned)ps.minimum_free_bytes, (unsigned)ps.largest_free_block, alloc_fail);
}

static void on_alloc_fail(size_t size, uint32_t caps, const char *function) {
    // Runs in the failing allocator's context: count, and print without allocating.
    ++alloc_fail;
    alloc_fail_caps |= caps;
    if (size > alloc_fail_max)
        alloc_fail_max = size;
    if (alloc_fail <= 20)
        esp_rom_printf("COEX alloc_fail n=%u size=%u caps=0x%x fn=%s\n", (unsigned)alloc_fail, (unsigned)size,
                       (unsigned)caps, function ? function : "?");
}

static void coex_load(void) {
    nvs_handle_t h;
    if (nvs_open("coex", NVS_READWRITE, &h) != ESP_OK) {
        LOG("config source=defaults");
        return;
    }
    nvs_get_u8(h, "mode", &cfg.mode);
    nvs_get_u8(h, "wifi_first", &cfg.init_wifi_first);
    nvs_get_u16(h, "d_wifi", &cfg.d_wifi);
    nvs_get_u16(h, "d_obd", &cfg.d_obd);
    nvs_get_u16(h, "d_ph", &cfg.d_ph);
    nvs_get_u16(h, "f_wcyc", &cfg.f_wcyc);
    nvs_get_u16(h, "f_rst", &cfg.f_rst);
    nvs_get_u16(h, "f_exh", &cfg.f_exh);
    nvs_get_u16(h, "f_wburst", &cfg.f_wburst);
    size_t n = sizeof cfg.ssid;
    nvs_get_str(h, "ssid", cfg.ssid, &n);
    n = sizeof cfg.pass;
    nvs_get_str(h, "pass", cfg.pass, &n);
    nvs_get_u32(h, "boots", &cfg.boots);
    ++cfg.boots;
    nvs_set_u32(h, "boots", cfg.boots);
    nvs_commit(h);
    nvs_close(h);
    LOG("config source=nvs");
}

// ---- OBD link: central and GATT client ----

static void obd_lost(const char *why) {
    obd = L_IDLE;
    obd_conn = BLE_HS_CONN_HANDLE_NONE;
    if (req_us)
        ++m_aborted;
    req_us = 0;
    obd_retry_us = esp_timer_get_time() + (int64_t)obd_backoff_s * 1000000;
    LOG("link name=obd state=idle why=%s retry_s=%u", why, obd_backoff_s);
    if (obd_backoff_s < 8)
        obd_backoff_s *= 2;
}

static void obd_discover_fail(uint16_t conn, const char *stage, int rc) {
    LOG("link name=obd event=discover_fail stage=%s status=%d", stage, rc);
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

static int on_cccd(uint16_t conn, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (error->status != 0) {
        LOG("link name=obd event=subscribe_fail status=%d", error->status);
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        return 0;
    }
    if (++obd_cccd_done == 2) {
        obd = L_READY;
        obd_backoff_s = 1;
        LOG("link name=obd state=ready conn=%u", conn);
        mem_line("obd_ready");
    }
    return 0;
}

static int on_dsc(uint16_t conn, const struct ble_gatt_error *error, uint16_t chr_val, const struct ble_gatt_dsc *dsc,
                  void *arg) {
    static const ble_uuid16_t cccd = BLE_UUID16_INIT(BLE_GATT_DSC_CLT_CFG_UUID16);
    if (error->status == 0) {
        // NimBLE reports every descriptor in the range against the start handle, so assign each
        // CCCD to the characteristic whose value handle most closely precedes it.
        if (ble_uuid_cmp(&dsc->uuid.u, &cccd.u) == 0) {
            uint16_t owner = 0;
            const uint16_t values[3] = {h_data, h_resp, h_cmd};
            for (int i = 0; i < 3; ++i)
                if (values[i] < dsc->handle && values[i] > owner)
                    owner = values[i];
            if (owner == h_data)
                h_cccd[0] = dsc->handle;
            else if (owner == h_resp)
                h_cccd[1] = dsc->handle;
        }
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !h_cccd[0] || !h_cccd[1]) {
        LOG("link name=obd event=discover_fail stage=dsc status=%d", error->status);
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        return 0;
    }
    static const uint8_t on[2] = {1, 0};
    obd_cccd_done = 0;
    for (int i = 0; i < 2; ++i) {
        int rc = ble_gattc_write_flat(conn, h_cccd[i], on, sizeof on, on_cccd, NULL);
        if (rc) {
            obd_discover_fail(conn, "cccd_write", rc);
            break;
        }
    }
    return 0;
}

static int on_chr(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg) {
    if (error->status == 0) {
        if (ble_uuid_cmp(&chr->uuid.u, &obd_data.u) == 0)
            h_data = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, &obd_resp.u) == 0)
            h_resp = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, &obd_cmd.u) == 0)
            h_cmd = chr->val_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !h_data || !h_resp || !h_cmd) {
        LOG("link name=obd event=discover_fail stage=chr status=%d", error->status);
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        return 0;
    }
    const uint16_t first = h_data < h_resp ? h_data : h_resp;
    int rc = ble_gattc_disc_all_dscs(conn, first, obd_end, on_dsc, NULL);
    if (rc)
        obd_discover_fail(conn, "dsc_start", rc);
    return 0;
}

static int on_svc(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg) {
    static uint16_t start;
    if (error->status == 0) {
        start = svc->start_handle;
        obd_end = svc->end_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !start) {
        LOG("link name=obd event=discover_fail stage=svc status=%d", error->status);
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        return 0;
    }
    h_data = h_resp = h_cmd = h_cccd[0] = h_cccd[1] = 0;
    int rc = ble_gattc_disc_all_chrs(conn, start, obd_end, on_chr, NULL);
    start = 0;
    if (rc)
        obd_discover_fail(conn, "chr_start", rc);
    return 0;
}

static int on_mtu(uint16_t conn, const struct ble_gatt_error *error, uint16_t mtu, void *arg) {
    // An MTU exchange failure is logged but not fatal: the 20-byte frames fit the default MTU.
    LOG("link name=obd event=mtu status=%d mtu=%u", error->status, mtu);
    int rc = ble_gattc_disc_svc_by_uuid(conn, &obd_svc.u, on_svc, NULL);
    if (rc)
        obd_discover_fail(conn, "svc_start", rc);
    return 0;
}

static void obd_scan(void) {
    if (!ble_synced || obd == L_SCAN || obd == L_CONNECTING || obd_conn != BLE_HS_CONN_HANDLE_NONE)
        return;
    const struct ble_gap_disc_params p = {.itvl = 0x50, .window = 0x30, .filter_duplicates = 1, .passive = 0};
    obd = L_SCAN; // before starting: the host task may report a device before ble_gap_disc returns
    int rc = ble_gap_disc(own_addr_type, 4000, &p, gap_event, NULL);
    if (rc == 0) {
        obd_scan_fail_run = 0;
        LOG("link name=obd state=scan");
    } else {
        obd = L_IDLE;
        ++obd_scan_fail_run;
        // The host refuses to scan while it still holds a connect (see the stuck-connect watchdog in
        // coex_task); cancel it again, with backoff. No automatic restart: the bench keeps the evidence.
        const int conn_active = ble_gap_conn_active();
        const int cancel_rc = conn_active ? ble_gap_conn_cancel() : 0;
        obd_retry_us = esp_timer_get_time() + (obd_scan_fail_run < 5 ? 1000000LL : 5000000LL);
        LOG("link name=obd event=scan_fail rc=%d conn_active=%d disc_active=%d cancel_rc=%d n=%" PRIu32, rc, conn_active,
            ble_gap_disc_active(), cancel_rc, obd_scan_fail_run);
        if (obd_scan_fail_run == 10)
            LOG("link name=obd event=host_wedged scan_fail_n=%" PRIu32, obd_scan_fail_run);
    }
}

static void obd_rx_reply(const uint8_t *data, uint16_t len) {
    if (!req_us) {
        ++m_stale; // no request outstanding: a late reply to a timed-out request
        return;
    }
    const int done = elm_feed(&reply, data, len);
    if (done == 0)
        return;
    char expect[ELM_TEXT_MAX + 1];
    const size_t n = metric_response(expect, req_seq, req_metric);
    if (done == 1 && reply.used == n && memcmp(reply.text, expect, n) == 0) {
        ++m_ok;
    } else {
        uint32_t seq = 0;
        // A complete reply naming an earlier sequence is stale: discard it and keep waiting for the
        // current one, which then arrives or times out. Anything else ends the request as malformed.
        const bool stale = done == 1 && reply.used > 9 && reply.text[0] == 'R' &&
                           sscanf(reply.text + 1, "%8" SCNx32, &seq) == 1 && seq != req_seq;
        if (m_bad + m_stale < 10)
            LOG("link name=obd event=reply_%s seq=%" PRIu32 " got_len=%u", stale ? "stale" : "malformed", req_seq,
                (unsigned)reply.used);
        if (stale) {
            ++m_stale;
            reply.used = 0;
            return;
        }
        ++m_bad;
    }
    req_us = 0;
}

static void obd_request(void) {
    if (obd != L_READY)
        return;
    const int64_t now = esp_timer_get_time();
    if (req_us && now - req_us < REPLY_TIMEOUT_US)
        return;
    if (req_us) {
        ++m_timeout;
        if (m_timeout <= 10)
            LOG("link name=obd event=reply_timeout seq=%" PRIu32, req_seq);
    }
    req_us = 0; // the host task treats any reply chunk as stale until the new request is armed
    char text[16];
    req_seq += 1;
    req_metric = 1 + req_seq % METRIC_LAST;
    const size_t n = metric_request(text, req_seq, req_metric);
    reply.used = 0;
    req_us = now;
    ++m_sent;
    int rc = ble_gattc_write_no_rsp_flat(obd_conn, h_cmd, text, n);
    if (rc == BLE_HS_ENOMEM)
        ++m_write_enomem, req_us = 0;
    else if (rc)
        ++m_write_err, req_us = 0;
}

// ---- Phone link: peripheral and GATT server ----

static int ph_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR || attr != h_ph_rx)
        return BLE_ATT_ERR_UNLIKELY;
    if (conn != ph_conn)
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR; // per-connection access check (ADR-015)
    uint8_t buf[FRAME_MAX];
    uint16_t len = 0;
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof buf, &len) != 0) {
        seq_track_add(&ph_rx_track, false, 0, len, esp_timer_get_time());
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    char kind;
    uint32_t seq = 0;
    const bool good = frame_check(buf, len, &kind, &seq) && kind == 'N';
    seq_track_add(&ph_rx_track, good, seq, len, esp_timer_get_time());
    return 0;
}

static const struct ble_gatt_svc_def ph_svcs[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = &ph_svc.u,
     .characteristics =
         (struct ble_gatt_chr_def[]){
             {.uuid = &ph_rx.u, .access_cb = ph_access, .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
              .val_handle = &h_ph_rx},
             {.uuid = &ph_tx.u, .access_cb = ph_access, .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &h_ph_tx},
             {0}}},
    {0}};

static void ph_advertise(void) {
    if (!ble_synced || ph_conn != BLE_HS_CONN_HANDLE_NONE || ble_gap_adv_active())
        return;
    struct ble_hs_adv_fields f = {0};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.name = (uint8_t *)"MFD-COEX";
    f.name_len = 8;
    f.name_is_complete = 1;
    f.uuids128 = (ble_uuid128_t *)&ph_svc;
    f.num_uuids128 = 1;
    f.uuids128_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&f);
    const struct ble_gap_adv_params p = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                         .itvl_min = 0x40, .itvl_max = 0x60};
    // Set the state before starting ("scan" here means discoverable): the host task may report the
    // phone's connection before ble_gap_adv_start returns, and its L_READY must not be overwritten.
    ph = L_SCAN;
    if (rc == 0)
        rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &p, gap_event, NULL);
    if (rc == BLE_HS_EALREADY)
        rc = 0;
    if (rc) {
        if (ph == L_SCAN)
            ph = L_IDLE;
        ph_retry_us = esp_timer_get_time() + 1000000;
    }
    LOG("link name=phone state=%s rc=%d", rc == 0 ? "advertising" : "idle", rc);
}

static int ph_notify(char kind, uint32_t seq, volatile uint32_t *nombuf, volatile uint32_t *enomem) {
    uint8_t buf[FRAME_BYTES];
    frame_build(buf, kind, seq, sizeof buf);
    struct os_mbuf *om = ble_hs_mbuf_from_flat(buf, sizeof buf);
    if (!om) {
        ++*nombuf;
        return BLE_HS_ENOMEM;
    }
    int rc = ble_gatts_notify_custom(ph_conn, h_ph_tx, om); // consumes om
    if (rc == BLE_HS_ENOMEM)
        ++*enomem;
    return rc;
}

// Bounded, unpaced flood on the phone link while the OBD worker keeps polling (shared-buffer
// exhaustion, as in the concurrent BLE record). At most EXHAUST_ATTEMPTS notifications within
// EXHAUST_US; after a refused send it waits one tick, so the pool stays exhausted for the window.
static void exhaust_task(void *arg) {
    ++exh_runs;
    const uint32_t before_enomem = m_write_enomem, before_timeout = m_timeout;
    uint32_t sent = 0, enomem0 = exh_enomem, nombuf0 = exh_nombuf;
    const int64_t end = esp_timer_get_time() + EXHAUST_US;
    int i = 0;
    for (; i < EXHAUST_ATTEMPTS && ph_subscribed && esp_timer_get_time() < end; ++i) {
        if (ph_notify('X', exh_runs * 10000u + (uint32_t)i, &exh_nombuf, &exh_enomem) == 0)
            ++sent, ++exh_ok;
        else
            vTaskDelay(1);
    }
    vTaskDelay(pdMS_TO_TICKS(2000));
    LOG("fault name=exhaust run=%" PRIu32 " attempts=%d sent=%" PRIu32 " enomem=%" PRIu32 " nombuf=%" PRIu32
        " obd_write_enomem_delta=%" PRIu32 " obd_timeout_delta=%" PRIu32 " obd=%s phone=%s",
        exh_runs, i, sent, exh_enomem - enomem0, exh_nombuf - nombuf0, m_write_enomem - before_enomem,
        m_timeout - before_timeout, LSTATE[obd], LSTATE[ph]);
    mem_line("after_exhaust");
    exh_active = false;
    vTaskDelete(NULL);
}

// ---- GAP events for both links ----

// The adapter stand-in is recognised by its name (the virtual peer) or by the adapter service UUID in
// its advertisement or scan response (a Windows GATT server, which cannot set its advertised name).
static bool obd_match(const struct ble_hs_adv_fields *f) {
    if (f->name_len == 8 && memcmp(f->name, "VOBD-SIM", 8) == 0)
        return true;
    for (unsigned i = 0; i < f->num_uuids128; ++i)
        if (ble_uuid_cmp(&f->uuids128[i].u, &obd_svc.u) == 0)
            return true;
    return false;
}

static int gap_event(struct ble_gap_event *event, void *arg) {
    struct ble_gap_conn_desc desc;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        if (obd != L_SCAN)
            return 0; // a report queued after the match, or after a cancelled scan
        if (event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_NONCONN_IND ||
            event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_IND)
            return 0; // not connectable: connecting would only time out
        struct ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, event->disc.data, event->disc.length_data) == 0 && obd_match(&f)) {
            ble_gap_disc_cancel();
            obd = L_CONNECTING;
            int rc = ble_gap_connect(own_addr_type, &event->disc.addr, 5000, NULL, gap_event, NULL);
            LOG("link name=obd state=connecting rc=%d", rc);
            if (rc)
                ++obd_conn_fail, obd_lost("connect_rc");
        }
        return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (obd == L_SCAN) {
            obd = L_IDLE;
            obd_retry_us = esp_timer_get_time() + 500000;
        }
        return 0;
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            // A failed connect is reported for the central attempt; advertising stops on its own error.
            // EAPP (our cancel) and ETIMEOUT (the host's own timeout) are central results; one that arrives
            // after the watchdog released the link must not demote the phone state.
            const bool central = event->connect.status == BLE_HS_EAPP || event->connect.status == BLE_HS_ETIMEOUT;
            if (obd == L_CONNECTING)
                ++obd_conn_fail, obd_lost("connect_status");
            else if (!central && ph != L_READY)
                ph = L_IDLE; // never demote a connected phone link (as ADV_COMPLETE)
            LOG("link event=connect_fail status=%d", event->connect.status);
            return 0;
        }
        if (ble_gap_conn_find(event->connect.conn_handle, &desc) != 0)
            return 0;
        if (desc.role == BLE_GAP_ROLE_MASTER) {
            if (obd != L_CONNECTING) { // completed after the watchdog released the attempt: never orphan it
                LOG("link name=obd event=late_connect state=%s action=terminate", LSTATE[obd]);
                ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
                return 0;
            }
            obd_conn = event->connect.conn_handle;
            obd = L_DISCOVER;
            obd_discover_us = esp_timer_get_time();
            ++obd_connects;
            LOG("link name=obd state=discover conn=%u itvl=%u", obd_conn, desc.conn_itvl);
            memset(&obd_rx, 0, sizeof obd_rx);
            ble_gattc_exchange_mtu(obd_conn, on_mtu, NULL);
        } else {
            ph_conn = event->connect.conn_handle;
            ph = L_READY;
            ph_subscribed = false;
            ++ph_connects;
            memset(&ph_rx_track, 0, sizeof ph_rx_track);
            LOG("link name=phone state=ready conn=%u itvl=%u", ph_conn, desc.conn_itvl);
            mem_line("phone_ready");
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        if (event->disconnect.conn.conn_handle == obd_conn) {
            ++obd_drops;
            LOG("link name=obd event=disconnect reason=0x%x", event->disconnect.reason);
            obd_lost("disconnect");
        } else if (event->disconnect.conn.conn_handle == ph_conn) {
            ++ph_drops;
            ph_conn = BLE_HS_CONN_HANDLE_NONE;
            ph_subscribed = false;
            ph = L_IDLE;
            LOG("link name=phone event=disconnect reason=0x%x", event->disconnect.reason);
            // coex_task restarts advertising; calling it here as well would race that task.
        }
        return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (ph != L_READY)
            ph = L_IDLE;
        return 0;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.conn_handle == ph_conn && event->subscribe.attr_handle == h_ph_tx) {
            ph_subscribed = event->subscribe.cur_notify;
            LOG("link name=phone event=subscribe notify=%d", ph_subscribed);
        }
        return 0;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        uint8_t buf[FRAME_MAX];
        uint16_t len = 0;
        if (event->notify_rx.conn_handle != obd_conn || ble_hs_mbuf_to_flat(event->notify_rx.om, buf, sizeof buf, &len))
            return 0;
        if (event->notify_rx.attr_handle == h_data) {
            char kind;
            uint32_t seq = 0;
            const bool good = frame_check(buf, len, &kind, &seq) && kind == 'B';
            seq_track_add(&obd_rx, good, seq, len, esp_timer_get_time());
        } else if (event->notify_rx.attr_handle == h_resp) {
            obd_rx_reply(buf, len);
        }
        return 0;
    }
    case BLE_GAP_EVENT_MTU:
        return 0;
    default:
        return 0;
    }
}

static void ble_on_sync(void) {
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &own_addr_type);
    ble_synced = true;
    LOG("ble event=sync own_addr_type=%u", own_addr_type);
    mem_line("ble_sync");
}

static void ble_on_reset(int reason) {
    ble_synced = false;
    LOG("ble event=host_reset reason=%d", reason);
}

static void ble_host_task(void *arg) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void ble_init(void) {
    esp_err_t err = nimble_port_init();
    LOG("init name=nimble_port_init err=%s", esp_err_to_name(err));
    if (err != ESP_OK)
        return;
    ble_hs_cfg.sync_cb = ble_on_sync;
    ble_hs_cfg.reset_cb = ble_on_reset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set("MFD-COEX");
    int rc = ble_gatts_count_cfg(ph_svcs);
    if (rc == 0)
        rc = ble_gatts_add_svcs(ph_svcs);
    LOG("init name=gatt_server rc=%d", rc);
    nimble_port_freertos_init(ble_host_task);
    mem_line("after_nimble_init");
}

// ---- Wi-Fi station ----

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        wifi = W_STARTED;
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        wifi = W_ASSOC;
        ++w_connects;
        LOG("link name=wifi state=assoc");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *e = data;
        w_reason = e->reason;
        if (wifi == W_ASSOC || wifi == W_IP)
            ++w_drops;
        wifi = wifi_hold ? W_HELD : W_STARTED;
        LOG("link name=wifi event=disconnect reason=%u hold=%d", e->reason, wifi_hold);
        if (!wifi_hold)
            esp_wifi_connect(); // the driver paces retries; each attempt is logged
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        gw_addr = e->ip_info.gw.addr;
        wifi = W_IP;
        ++w_ip;
        LOG("link name=wifi state=ip ip=" IPSTR " gw=" IPSTR, IP2STR(&e->ip_info.ip), IP2STR(&e->ip_info.gw));
        mem_line("wifi_ip");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        LOG("link name=wifi event=lost_ip");
    }
}

static void wifi_init(void) {
    esp_netif_init();
    esp_event_loop_create_default();
    sta_netif = esp_netif_create_default_wifi_sta();
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_wifi_init(&wcfg);
    LOG("init name=esp_wifi_init err=%s", esp_err_to_name(err));
    if (err != ESP_OK)
        return;
    wifi_config_t sta = {0};
    strlcpy((char *)sta.sta.ssid, cfg.ssid, sizeof sta.sta.ssid);
    strlcpy((char *)sta.sta.password, cfg.pass, sizeof sta.sta.password);
    sta.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    mem_line("after_wifi_init");
}

static void wifi_start(void) {
    esp_err_t err = esp_wifi_start();
    wifi_ps_type_t ps = WIFI_PS_NONE;
    esp_wifi_get_ps(&ps);
    LOG("init name=esp_wifi_start err=%s ps=%d", esp_err_to_name(err), (int)ps);
}

// One synthetic frame out, its echo back; any mismatch, timeout or close resynchronises the stream.
static int wifi_exchange(int fd, uint32_t seq) {
    uint8_t out[WIFI_FRAME_BYTES], back[WIFI_FRAME_BYTES];
    frame_build(out, 'W', seq, sizeof out);
    if (send(fd, out, sizeof out, 0) != (int)sizeof out)
        return -2;
    int got = 0;
    while (got < (int)sizeof back) {
        int n = recv(fd, back + got, sizeof back - got, 0);
        if (n == 0)
            return -2;
        if (n < 0)
            return (errno == EAGAIN || errno == EWOULDBLOCK) ? -1 : -2;
        got += n;
    }
    return memcmp(out, back, sizeof out) == 0 ? 0 : -3;
}

static void wifi_task(void *arg) {
    int fd = -1;
    bool burst_done = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (wifi != W_IP) {
            if (fd >= 0)
                close(fd), fd = -1;
            continue;
        }
        if (fd < 0) {
            struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(WIFI_PORT), .sin_addr.s_addr = gw_addr};
            fd = socket(AF_INET, SOCK_STREAM, 0);
            const struct timeval tv = {.tv_sec = WIFI_TIMEOUT_S};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
            if (fd < 0 || connect(fd, (struct sockaddr *)&to, sizeof to) != 0) {
                LOG("link name=wifi event=tcp_connect_fail errno=%d", errno);
                if (fd >= 0)
                    close(fd), fd = -1;
                continue;
            }
            LOG("link name=wifi event=tcp_connected");
        }
        const bool burst = cfg.f_wburst && !burst_done && uptime_s() >= cfg.f_wburst;
        burst_done |= burst;
        const int count = burst ? WIFI_BURST : 1;
        for (int i = 0; i < count && fd >= 0; ++i) {
            const int r = wifi_exchange(fd, ++w_seq);
            if (r == 0) {
                ++w_ok;
                continue;
            }
            if (r == -1)
                ++w_timeout;
            else if (r == -2)
                ++w_closed;
            else
                ++w_bad;
            LOG("link name=wifi event=exchange_fail seq=%" PRIu32 " result=%s errno=%d", w_seq,
                r == -1 ? "timeout" : r == -2 ? "closed" : "corrupt", errno);
            close(fd), fd = -1;
        }
        if (burst)
            LOG("fault name=wifi_burst frames=%d ok_total=%" PRIu32, count, w_ok);
    }
}

// ---- Supervisor: start order, faults, pacing and status ----

static void task_snapshot(void) {
    const UBaseType_t n = uxTaskGetNumberOfTasks();
    TaskStatus_t *st = heap_caps_malloc(n * sizeof *st, MALLOC_CAP_SPIRAM);
    if (!st)
        return;
    const UBaseType_t got = uxTaskGetSystemState(st, n, NULL);
    for (UBaseType_t i = 0; i < got; ++i)
        LOG("task name=%s prio=%u stack_hwm=%u", st[i].pcTaskName, (unsigned)st[i].uxCurrentPriority,
            (unsigned)st[i].usStackHighWaterMark);
    heap_caps_free(st);
}

static void status_line(void) {
    LOG("status t_s=%" PRIu32 " wifi=%s w_ok=%" PRIu32 " w_bad=%" PRIu32 " w_timeout=%" PRIu32 " w_closed=%" PRIu32
        " w_assoc=%" PRIu32 " w_drops=%" PRIu32 " w_reason=%" PRIu32 " obd=%s obd_rx=%" PRIu32 " obd_missing=%" PRIu32
        " obd_dup=%" PRIu32 " obd_reorder=%" PRIu32 " obd_corrupt=%" PRIu32 " m_sent=%" PRIu32 " m_ok=%" PRIu32 " m_bad=%" PRIu32
        " m_timeout=%" PRIu32 " m_stale=%" PRIu32 " m_aborted=%" PRIu32 " m_enomem=%" PRIu32 " m_err=%" PRIu32 " obd_conn=%" PRIu32
        " obd_drops=%" PRIu32 " obd_conn_fail=%" PRIu32 " obd_stuck=%" PRIu32 " phone=%s sub=%d ph_rx=%" PRIu32 " ph_missing=%" PRIu32
        " ph_corrupt=%" PRIu32 " ph_tx_ok=%" PRIu32 " ph_tx_enomem=%" PRIu32 " ph_tx_nombuf=%" PRIu32
        " ph_tx_err=%" PRIu32 " ph_conn=%" PRIu32 " ph_drops=%" PRIu32 " exh_enomem=%" PRIu32 " exh_nombuf=%" PRIu32
        " alloc_fail=%" PRIu32 " alloc_fail_max=%" PRIu32,
        uptime_s(), WSTATE[wifi], w_ok, w_bad, w_timeout, w_closed, w_connects, w_drops, w_reason, LSTATE[obd],
        obd_rx.count, obd_rx.missing, obd_rx.duplicate, obd_rx.reordered, obd_rx.corrupt, m_sent, m_ok, m_bad,
        m_timeout, m_stale, m_aborted, m_write_enomem, m_write_err, obd_connects, obd_drops, obd_conn_fail, obd_conn_stuck, LSTATE[ph], ph_subscribed,
        ph_rx_track.count, ph_rx_track.missing, ph_rx_track.corrupt, ph_tx_ok, ph_tx_enomem, ph_tx_nombuf, ph_tx_err,
        ph_connects, ph_drops, exh_enomem, exh_nombuf, alloc_fail, alloc_fail_max);
}

static void coex_task(void *arg) {
    bool wifi_started = false, obd_started = false, ph_started = false, restarted = false;
    unsigned exhaust_count = 0;
    int64_t next_status = esp_timer_get_time() + STATUS_MS * 1000LL, next_tasks = esp_timer_get_time() + 30000000LL;
    int64_t next_notify = 0, hold_until = 0, connecting_since = 0;
    bool stuck_cancelled = false;
    uint32_t last_cycle = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));
        const int64_t now = esp_timer_get_time();
        const uint32_t t = uptime_s();
        if ((cfg.mode & MODE_WIFI) && !wifi_started && t >= cfg.d_wifi) {
            wifi_started = true;
            wifi_start();
        }
        if ((cfg.mode & MODE_CENTRAL) && ble_synced && !obd_started && t >= cfg.d_obd) {
            obd_started = true;
            obd = L_IDLE;
            obd_retry_us = 0;
        }
        if ((cfg.mode & MODE_PERIPHERAL) && ble_synced && !ph_started && t >= cfg.d_ph) {
            ph_started = true;
            ph = L_IDLE;
        }
        if (obd_started && obd == L_IDLE && now >= obd_retry_us)
            obd_scan();
        if (ph_started && ph == L_IDLE && ph_conn == BLE_HS_CONN_HANDLE_NONE && now >= ph_retry_us)
            ph_advertise();
        if (obd == L_DISCOVER && now - obd_discover_us > 10000000LL) {
            obd_discover_us = now; // terminate once; the disconnect event resets the state
            LOG("link name=obd event=discover_timeout");
            ble_gap_terminate(obd_conn, BLE_ERR_REM_USER_CONN_TERM);
        }
        // A failed connect is reported only through BLE_GAP_EVENT_CONNECT. Physical session 2 saw one
        // attempt with no such event for 180 s (the 5 s connect timeout never reported). Measured here, from
        // when this task first sees L_CONNECTING: cancel once after OBD_CONNECT_STUCK_US; release to the
        // retry path if the host holds no attempt, or if the cancel's event does not follow in the same time.
        if (obd != L_CONNECTING) {
            connecting_since = 0;
            stuck_cancelled = false;
        } else if (!connecting_since) {
            connecting_since = now;
        } else if (now - connecting_since > OBD_CONNECT_STUCK_US) {
            connecting_since = now;
            if (!stuck_cancelled) {
                stuck_cancelled = true;
                ++obd_conn_stuck;
                const int rc = ble_gap_conn_cancel();
                const int active = ble_gap_conn_active();
                LOG("link name=obd event=connect_stuck action=cancel rc=%d conn_active=%d", rc, active);
                if (rc != 0 && !active && obd == L_CONNECTING)
                    ++obd_conn_fail, obd_lost("connect_stuck");
            } else if (obd == L_CONNECTING) {
                ++obd_conn_fail, obd_lost("connect_stuck_no_event"); // straight after the check; log after
                LOG("link name=obd event=connect_stuck action=release conn_active=%d", ble_gap_conn_active());
            }
        }
        obd_request(); // at most one outstanding request; a new one only after the reply or the timeout
        if (ph == L_READY && ph_subscribed && now >= next_notify) {
            next_notify = now + 500000; // 2 Hz status frames toward the phone
            int rc = ph_notify('S', ++ph_tx_seq, &ph_tx_nombuf, &ph_tx_enomem);
            if (rc == 0)
                ++ph_tx_ok;
            else if (rc != BLE_HS_ENOMEM)
                ++ph_tx_err;
        }
        // Faults.
        if (cfg.f_wcyc && wifi_started && t >= cfg.f_wcyc && t / cfg.f_wcyc != last_cycle && !wifi_hold) {
            last_cycle = t / cfg.f_wcyc;
            wifi_hold = true;
            hold_until = now + 5000000;
            LOG("fault name=wifi_cycle action=disconnect hold_s=5");
            esp_wifi_disconnect();
        }
        if (wifi_hold && now >= hold_until) {
            wifi_hold = false;
            wifi = W_STARTED;
            LOG("fault name=wifi_cycle action=reconnect");
            esp_wifi_connect();
        }
        if (cfg.f_exh && t >= cfg.f_exh * (exhaust_count + 1) && exhaust_count < 3) {
            ++exhaust_count;
            if (exh_active) {
                LOG("fault name=exhaust skipped=previous_run_active");
            } else if (ph_subscribed) {
                exh_active = true;
                if (xTaskCreate(exhaust_task, "coex_exh", 4096, NULL, 4, NULL) != pdPASS) {
                    exh_active = false; // otherwise every later flood would be skipped as still active
                    LOG("fault name=exhaust skipped=task_create_failed");
                }
            } else {
                LOG("fault name=exhaust skipped=phone_not_subscribed");
            }
        }
        if (cfg.f_rst && !restarted && cfg.boots == 1 && t >= cfg.f_rst) {
            restarted = true;
            status_line();
            mem_line("before_restart");
            LOG("fault name=restart action=esp_restart");
            vTaskDelay(pdMS_TO_TICKS(200));
            esp_restart();
        }
        if (now >= next_status) {
            next_status += STATUS_MS * 1000LL;
            status_line();
            mem_line("periodic");
        }
        if (now >= next_tasks) {
            next_tasks += 60000000LL;
            task_snapshot();
        }
    }
}

void coex_bench_start(void) {
    t0_us = esp_timer_get_time();
    heap_caps_register_failed_alloc_callback(on_alloc_fail);
    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        LOG("init name=nvs_flash_init err=%s action=erase", esp_err_to_name(nvs));
        nvs_flash_erase();
        nvs = nvs_flash_init();
    }
    LOG("init name=nvs_flash_init err=%s", esp_err_to_name(nvs));
    coex_load();
    LOG("config mode=%u wifi=%d central=%d peripheral=%d wifi_first=%u d_wifi=%u d_obd=%u d_ph=%u f_wcyc=%u f_rst=%u "
        "f_exh=%u f_wburst=%u boots=%" PRIu32 " reset_reason=%d",
        cfg.mode, !!(cfg.mode & MODE_WIFI), !!(cfg.mode & MODE_CENTRAL), !!(cfg.mode & MODE_PERIPHERAL),
        cfg.init_wifi_first, cfg.d_wifi, cfg.d_obd, cfg.d_ph, cfg.f_wcyc, cfg.f_rst, cfg.f_exh, cfg.f_wburst, cfg.boots,
        (int)esp_reset_reason());
    mem_line("before_radio_init");
    const bool ble = cfg.mode & (MODE_CENTRAL | MODE_PERIPHERAL);
    if ((cfg.mode & MODE_WIFI) && cfg.init_wifi_first)
        wifi_init();
    if (ble)
        ble_init();
    if ((cfg.mode & MODE_WIFI) && !cfg.init_wifi_first)
        wifi_init();
    mem_line("after_radio_init");
    if (cfg.mode & MODE_WIFI)
        xTaskCreate(wifi_task, "coex_wifi", 4096, NULL, 3, NULL);
    xTaskCreate(coex_task, "coex", 4096, NULL, 3, NULL);
}
