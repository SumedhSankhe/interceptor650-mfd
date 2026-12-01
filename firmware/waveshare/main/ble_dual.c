// Bench-only concurrent BLE qualification. Not part of the portable runtime or the interactive image.
//
// One NimBLE host carries two links at once:
//  - OBD link:   the board is GAP central and GATT client toward a simulated adapter (Windows GATT server).
//  - Phone link: the board is GAP peripheral and GATT server toward a simulated phone (Windows GATT client),
//                and also GATT client of the phone's time service over that same link (#28 findings).
// Each link has its own state, event group, receive trackers, worker task and command queue, so
// exchanges on the two links run concurrently. Payloads are synthetic. The single-role images in
// ble_bench.c / ble_central.c / ble_peripheral.c are unchanged; their procedures are reused here
// with per-link state.
#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "ble_frames.h"

#define TAG "bleq"
#define EV_LINK BIT0
#define EV_LOST BIT1
#define EV_ENC BIT2
#define EV_ENC_FAIL BIT3
#define EV_OP BIT4
#define EV_FOUND BIT5
#define EV_SCAN_DONE BIT6
#define EV_ECHO BIT7
#define EV_PROMPT BIT8
#define EV_SYNC BIT9
#define OP_TIMEOUT_MS 3000
#define TX_LIMIT_US 70000000LL
#define AUTH_DEADLINE_US 30000000LL
#define LEASE_US 900000000LL // Radio off after 15 min without a host command.
#define SCAN_MS 5000
#define CONNECT_MS 5000
#define PAIR_MS 30000
#define RECOVERY_ATTEMPTS 5
#define CMD_MAX 160
#define TOKENS 4 // OBD worker, phone worker, phone time-client worker, resource monitor.

enum {
    U_OBD_SERVICE, U_OBD_RX, U_OBD_TX, U_OBD_INFO, U_OBD_HELLO, U_OBD_NOSUB, U_OBD_ELM_RX, U_OBD_ELM_TX,
    U_PH_SERVICE, U_PH_RX, U_PH_TX, U_PH_INFO, U_PH_NOSUB,
    U_TIME_SERVICE, U_TIME_VALUE,
    U_COUNT
};
enum { OBD, PHONE, LINKS };
static const char *const NAME[LINKS] = {"obd", "phone"};
// Frame kinds the board may receive on each link. A kind of the other link is contamination.
static const char *const INBOUND[LINKS] = {"BKcS", "NDMPCTW"};

struct op {
    uint32_t id;
    int status;
    uint16_t length;
    bool multipart;
    uint8_t data[FRAME_MAX + 1];
};

struct link {
    uint16_t conn;
    EventGroupHandle_t ev;
    QueueHandle_t queue;
    TaskHandle_t task;
    struct op op;
    bool passkey_set;
    uint32_t passkey;
    int64_t link_us, keepalive_us, lost_us;
    bool was_secured, expected_down;
    unsigned watch_ms, auto_attempts;
    struct seq_track rx[26];
    uint32_t tx_seq[26];
    unsigned foreign, wrong_conn, unexpected_notify, wrong_link_access;
    int last_fail; // Host status of the most recent failed operation in the current batch (0: none).
    uint16_t svc_start, svc_end, value_handle[U_COUNT], cccd_handle[U_COUNT];
    uint8_t properties[U_COUNT];
    unsigned found;
};

static struct link links[LINKS];
static EventGroupHandle_t host_events;
static SemaphoreHandle_t tokens; // Held by workers and the monitor; radio on/off takes them all.
static bool running;
static uint8_t own_addr_type;
static ble_uuid128_t uuids[U_COUNT];
static int64_t lease_deadline;
static unsigned monitor_ms = 1000;

// OBD (central) state.
static ble_addr_t peer;
static bool peer_known;
static int8_t peer_rssi;
static unsigned ignored_reports;
static uint32_t echo_seq;
static uint16_t echo_size;
static bool echo_good;
static int64_t echo_us, first_chunk_us, prompt_us;
static struct elm_assembler reply;
static int reply_state;
static uint32_t reply_seq; // Sequence of the outstanding adapter request; older replies are stale.

// Phone (peripheral) state.
static uint16_t ph_rx_handle, ph_tx_handle, ph_info_handle, ph_nosub_handle;
static struct ble_gatt_chr_def ph_chrs[5];
static struct ble_gatt_svc_def ph_svcs[2];
static bool advertise, ph_subscribed;
static unsigned info_size = 20;
static uint32_t info_generation;
static int64_t last_time_unix_ms, last_time_board_us;

// Touch polling from the LVGL input driver (panel.c).
static volatile uint32_t touch_polls, touch_pressed;
static volatile int64_t touch_max_us;

void ble_store_config_init(void);
static int gap_event(struct ble_gap_event *event, void *arg);

static int64_t now(void) { return esp_timer_get_time(); }

void dual_touch_sample(int64_t elapsed_us, bool pressed) {
    ++touch_polls;
    touch_pressed += pressed;
    if (elapsed_us > touch_max_us)
        touch_max_us = elapsed_us;
}

static unsigned index_of(const struct link *l) { return (unsigned)(l - links); }

static bool authenticated(const struct link *l) {
    struct ble_gap_conn_desc desc;
    return l->conn != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(l->conn, &desc) == 0 &&
           desc.sec_state.encrypted && desc.sec_state.authenticated;
}

static bool wait_for(struct link *l, EventBits_t wanted, unsigned ms) {
    return xEventGroupWaitBits(l->ev, wanted | EV_LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(ms)) & wanted;
}

static void sample(const char *state) {
    multi_heap_info_t in, dma, ex;
    heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    heap_caps_get_info(&ex, MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG,
             "state=%s us=%lld free=%u min=%u largest=%u dfree=%u dmin=%u dlargest=%u psram=%u "
             "psmin=%u pslargest=%u",
             state, (long long)now(), (unsigned)in.total_free_bytes, (unsigned)in.minimum_free_bytes,
             (unsigned)in.largest_free_block, (unsigned)dma.total_free_bytes,
             (unsigned)dma.minimum_free_bytes, (unsigned)dma.largest_free_block,
             (unsigned)ex.total_free_bytes, (unsigned)ex.minimum_free_bytes,
             (unsigned)ex.largest_free_block);
}

// Track a received frame on its link; kinds belonging to the other link count as contamination.
static void received(struct link *l, const uint8_t *data, size_t size, char *kind, uint32_t *seq,
                     bool *valid) {
    *kind = 0;
    *seq = 0;
    *valid = frame_check(data, size, kind, seq);
    const bool letter = size && isalpha(data[0]);
    seq_track_add(&l->rx[letter ? toupper(data[0]) - 'A' : 25], *valid, *seq, size, now());
    if (*valid && !strchr(INBOUND[index_of(l)], *kind)) {
        ++l->foreign;
        ESP_LOGI(TAG, "foreign=1 ln=%s kind=%c", NAME[index_of(l)], *kind);
    }
}

static void batch_line(struct link *l, char op, char kind, unsigned size, unsigned attempts, unsigned ok,
                       unsigned corrupt, unsigned timeouts, int64_t elapsed_us, int64_t rtt_min,
                       int64_t rtt_max) {
    ESP_LOGI(TAG,
             "batch=%c ln=%s kind=%c bytes=%u attempts=%u ok=%u corrupt=%u timeouts=%u elapsed_us=%lld "
             "rtt_min_us=%lld rtt_max_us=%lld last_status=%d",
             op, NAME[index_of(l)], kind, size, attempts, ok, corrupt, timeouts, (long long)elapsed_us,
             (long long)(ok ? rtt_min : 0), (long long)rtt_max, l->last_fail);
    l->last_fail = 0;
}

static void log_link(struct link *l, const char *what) {
    struct ble_gap_conn_desc desc;
    if (l->conn == BLE_HS_CONN_HANDLE_NONE || ble_gap_conn_find(l->conn, &desc))
        return;
    ESP_LOGI(TAG,
             "%s=1 ln=%s role=%u itvl_us=%u latency=%u timeout_ms=%u enc=%u auth=%u bonded=%u keysize=%u",
             what, NAME[index_of(l)], (unsigned)desc.role, (unsigned)desc.conn_itvl * 1250,
             (unsigned)desc.conn_latency, (unsigned)desc.supervision_timeout * 10,
             (unsigned)desc.sec_state.encrypted, (unsigned)desc.sec_state.authenticated,
             (unsigned)desc.sec_state.bonded, (unsigned)desc.sec_state.key_size);
}

static void forget_service(struct link *l) {
    l->svc_start = l->svc_end = 0;
    l->found = 0;
    memset(l->value_handle, 0, sizeof(l->value_handle));
    memset(l->cccd_handle, 0, sizeof(l->cccd_handle));
    memset(l->properties, 0, sizeof(l->properties));
}

// ---- GATT client procedures, usable on either link. The callback argument carries the link
// index and the procedure id, so a late callback from an abandoned procedure is ignored. ----

static void *op_arg(struct link *l) { return (void *)(uintptr_t)(index_of(l) << 28 | (l->op.id & 0x0fffffff)); }

static struct link *op_link(void *arg) {
    struct link *l = &links[(uintptr_t)arg >> 28 & 1];
    return ((uintptr_t)arg & 0x0fffffff) == (l->op.id & 0x0fffffff) ? l : NULL;
}

static void op_begin(struct link *l, bool multipart) {
    ++l->op.id;
    l->op.status = BLE_HS_ETIMEOUT;
    l->op.length = 0;
    l->op.multipart = multipart;
    xEventGroupClearBits(l->ev, EV_OP);
}

static void op_done(struct link *l, int status) {
    l->op.status = status;
    xEventGroupSetBits(l->ev, EV_OP);
}

// An unanswered ATT request leaves the bearer unusable, so that link (only) is dropped.
static bool op_finish(struct link *l, int rc) {
    if (rc) {
        l->op.status = rc;
        return false;
    }
    if (!wait_for(l, EV_OP, OP_TIMEOUT_MS)) {
        ++l->op.id;
        if (l->conn != BLE_HS_CONN_HANDLE_NONE) {
            ESP_LOGI(TAG, "operation_timeout=1 ln=%s", NAME[index_of(l)]);
            ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM);
            wait_for(l, 0, 2000);
        }
        return false;
    }
    return l->op.status == 0;
}

static int on_attribute(uint16_t conn, const struct ble_gatt_error *error, struct ble_gatt_attr *attr,
                        void *arg) {
    struct link *l = op_link(arg);
    if (!l)
        return 0;
    if (conn != l->conn)
        ++l->wrong_conn;
    if (error->status == 0 && attr && attr->om) {
        const uint16_t part = OS_MBUF_PKTLEN(attr->om);
        if (l->op.length + part > sizeof(l->op.data)) {
            op_done(l, BLE_HS_EMSGSIZE);
            return BLE_HS_EMSGSIZE;
        }
        os_mbuf_copydata(attr->om, 0, part, l->op.data + l->op.length);
        l->op.length += part;
        if (l->op.multipart)
            return 0;
    }
    op_done(l, error->status == BLE_HS_EDONE ? 0 : error->status);
    return 0;
}

static int on_mtu(uint16_t conn, const struct ble_gatt_error *error, uint16_t mtu, void *arg) {
    struct link *l = op_link(arg);
    if (l)
        op_done(l, error->status);
    return 0;
}

static int on_service(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_svc *service,
                      void *arg) {
    struct link *l = op_link(arg);
    if (!l)
        return 0;
    if (error->status == 0 && service) {
        l->svc_start = service->start_handle;
        l->svc_end = service->end_handle;
        return 0;
    }
    op_done(l, error->status == BLE_HS_EDONE ? 0 : error->status);
    return 0;
}

static int on_characteristic(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr,
                             void *arg) {
    struct link *l = op_link(arg);
    if (!l)
        return 0;
    if (error->status == 0 && chr) {
        for (unsigned n = 0; n < U_COUNT; ++n)
            if (ble_uuid_cmp(&chr->uuid.u, &uuids[n].u) == 0) {
                l->value_handle[n] = chr->val_handle;
                l->properties[n] = chr->properties;
                ++l->found;
            }
        return 0;
    }
    op_done(l, error->status == BLE_HS_EDONE ? 0 : error->status);
    return 0;
}

static int on_descriptor(uint16_t conn, const struct ble_gatt_error *error, uint16_t chr_handle,
                         const struct ble_gatt_dsc *dsc, void *arg) {
    static const ble_uuid16_t cccd = BLE_UUID16_INIT(BLE_GATT_DSC_CLT_CFG_UUID16);
    struct link *l = op_link(arg);
    if (!l)
        return 0;
    if (error->status == 0 && dsc) {
        if (ble_uuid_cmp(&dsc->uuid.u, &cccd.u) == 0) {
            unsigned owner = U_COUNT;
            for (unsigned n = 0; n < U_COUNT; ++n)
                if (l->value_handle[n] && l->value_handle[n] < dsc->handle &&
                    (owner == U_COUNT || l->value_handle[n] > l->value_handle[owner]))
                    owner = n;
            if (owner != U_COUNT)
                l->cccd_handle[owner] = dsc->handle;
        }
        return 0;
    }
    op_done(l, error->status == BLE_HS_EDONE ? 0 : error->status);
    return 0;
}

static bool read_value(struct link *l, unsigned which, unsigned expected) {
    const bool blob = expected + 1 >= ble_att_mtu(l->conn);
    op_begin(l, blob);
    return op_finish(l, blob ? ble_gattc_read_long(l->conn, l->value_handle[which], 0, on_attribute, op_arg(l))
                             : ble_gattc_read(l->conn, l->value_handle[which], on_attribute, op_arg(l)));
}

static bool write_value(struct link *l, uint16_t handle, const uint8_t *data, unsigned size) {
    op_begin(l, false);
    if (size + 3 <= ble_att_mtu(l->conn))
        return op_finish(l, ble_gattc_write_flat(l->conn, handle, data, size, on_attribute, op_arg(l)));
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, size);
    return om && op_finish(l, ble_gattc_write_long(l->conn, handle, 0, om, on_attribute, op_arg(l)));
}

static bool write_unacknowledged(struct link *l, const uint8_t *data, unsigned size) {
    int rc = BLE_HS_ENOMEM;
    for (unsigned tries = 0; tries < 400 && rc == BLE_HS_ENOMEM; ++tries) {
        rc = ble_gattc_write_no_rsp_flat(l->conn, l->value_handle[U_OBD_RX], data, size);
        if (rc == BLE_HS_ENOMEM)
            vTaskDelay(1);
    }
    l->op.status = rc;
    return rc == 0;
}

static esp_err_t discover(struct link *l, const ble_uuid128_t *service) {
    if (l->conn == BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    forget_service(l);
    const int64_t begin = now();
    op_begin(l, false);
    bool good = op_finish(l, ble_gattc_disc_svc_by_uuid(l->conn, &service->u, on_service, op_arg(l))) &&
                l->svc_start;
    if (good) {
        op_begin(l, false);
        good = op_finish(l, ble_gattc_disc_all_chrs(l->conn, l->svc_start, l->svc_end, on_characteristic,
                                                    op_arg(l)));
    }
    if (good && l->svc_end > l->svc_start) {
        op_begin(l, false);
        good = op_finish(l, ble_gattc_disc_all_dscs(l->conn, l->svc_start, l->svc_end, on_descriptor,
                                                    op_arg(l)));
    }
    ESP_LOGI(TAG,
             "service=%d ln=%s characteristics=%u rx_props=%u tx_props=%u elm_props=%u time_props=%u "
             "tx_cccd=%d elm_cccd=%d nosub_cccd=%d disc_us=%lld",
             l->svc_start != 0, NAME[index_of(l)], l->found, l->properties[U_OBD_RX],
             l->properties[U_OBD_TX], l->properties[U_OBD_ELM_TX], l->properties[U_TIME_VALUE],
             l->cccd_handle[U_OBD_TX] != 0, l->cccd_handle[U_OBD_ELM_TX] != 0,
             l->cccd_handle[U_OBD_NOSUB] != 0, (long long)(now() - begin));
    if (!l->svc_start)
        return ESP_ERR_NOT_FOUND;
    return good ? ESP_OK : ESP_FAIL;
}

// ---- OBD link: the board is central toward the simulated adapter. ----

static esp_err_t scan(void) {
    struct link *l = &links[OBD];
    struct ble_gap_disc_params params = {.itvl = 0x50, .window = 0x30, .passive = 0, .filter_duplicates = 1};
    if (l->conn != BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    peer_known = false;
    ignored_reports = 0;
    xEventGroupClearBits(l->ev, EV_FOUND | EV_SCAN_DONE | EV_LOST);
    const int64_t begin = now();
    const int rc = ble_gap_disc(own_addr_type, SCAN_MS, &params, gap_event, l);
    if (rc) {
        ESP_LOGI(TAG, "scan_refused=1 rc=%d", rc);
        return ESP_FAIL;
    }
    xEventGroupWaitBits(l->ev, EV_FOUND | EV_SCAN_DONE, pdFALSE, pdFALSE, pdMS_TO_TICKS(SCAN_MS + 1000));
    if (ble_gap_disc_active())
        ble_gap_disc_cancel();
    static ble_addr_t previous;
    static bool had_previous;
    const bool same = peer_known && had_previous && !ble_addr_cmp(&previous, &peer);
    if (peer_known) {
        previous = peer;
        had_previous = true;
    }
    ESP_LOGI(TAG, "discovered=%d ln=obd rssi=%d scan_us=%lld ignored=%u peer_type=%u same_address=%d", peer_known,
             peer_known ? peer_rssi : 0, (long long)(now() - begin), ignored_reports,
             peer_known ? peer.type : 0, same);
    return peer_known ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static esp_err_t connect(void) {
    struct link *l = &links[OBD];
    // 30-50 ms interval, no latency, 4 s supervision.
    struct ble_gap_conn_params params = {.scan_itvl = 0x10, .scan_window = 0x10, .itvl_min = 24,
                                         .itvl_max = 40, .latency = 0, .supervision_timeout = 400};
    if (!peer_known || l->conn != BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    forget_service(l);
    l->expected_down = l->was_secured = false;
    xEventGroupClearBits(l->ev, EV_LINK | EV_LOST | EV_ENC | EV_ENC_FAIL);
    const int64_t begin = now();
    const int rc = ble_gap_connect(own_addr_type, &peer, CONNECT_MS, &params, gap_event, l);
    if (rc) {
        ESP_LOGI(TAG, "connect_refused=1 rc=%d", rc);
        return ESP_FAIL;
    }
    if (!wait_for(l, EV_LINK, CONNECT_MS + 1000)) {
        if (ble_gap_conn_active())
            ble_gap_conn_cancel();
        ESP_LOGI(TAG, "connected=0 ln=obd conn_us=%lld", (long long)(now() - begin));
        return ESP_ERR_TIMEOUT;
    }
    const int64_t linked = now();
    op_begin(l, false);
    const bool exchanged = op_finish(l, ble_gattc_exchange_mtu(l->conn, on_mtu, op_arg(l)));
    ESP_LOGI(TAG, "connected=1 ln=obd conn_us=%lld mtu_us=%lld mtu=%u", (long long)(linked - begin),
             (long long)(now() - linked),
             exchanged && l->conn != BLE_HS_CONN_HANDLE_NONE ? ble_att_mtu(l->conn) : 0);
    return exchanged ? ESP_OK : ESP_FAIL;
}

static esp_err_t secure(struct link *l, bool initiate) {
    if (l->conn == BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    const int64_t begin = now();
    xEventGroupClearBits(l->ev, EV_ENC | EV_ENC_FAIL);
    if (initiate) {
        if (ble_gap_security_initiate(l->conn))
            return ESP_FAIL;
    } else {
        // The plain hello read asks the authorized adapter stand-in to begin pairing.
        const bool read = l->value_handle[U_OBD_HELLO] && read_value(l, U_OBD_HELLO, FRAME_MIN);
        ESP_LOGI(TAG, "pair_step=hello ln=%s ok=%d status=%d", NAME[index_of(l)], read, l->op.status);
        if (!read)
            return ESP_FAIL;
    }
    const bool secured = (xEventGroupWaitBits(l->ev, EV_ENC | EV_ENC_FAIL | EV_LOST, pdFALSE, pdFALSE,
                                              pdMS_TO_TICKS(PAIR_MS)) & EV_ENC) && authenticated(l);
    ESP_LOGI(TAG, "paired=%d ln=%s initiated=%d pair_us=%lld", secured, NAME[index_of(l)], initiate,
             (long long)(now() - begin));
    if (!secured) {
        if (l->conn != BLE_HS_CONN_HANDLE_NONE) {
            l->expected_down = true;
            ble_gap_terminate(l->conn, BLE_ERR_AUTH_FAIL);
            wait_for(l, 0, 2000);
        }
        return ESP_ERR_INVALID_STATE;
    }
    l->was_secured = true;
    return ESP_OK;
}

static esp_err_t subscribe(struct link *l, unsigned which, bool enable) {
    const uint8_t value[2] = {enable ? 1 : 0, 0};
    if (!authenticated(l))
        return ESP_ERR_INVALID_STATE;
    if (!l->cccd_handle[which]) {
        ESP_LOGI(TAG, "subscribe_failed=1 ln=%s descriptor=0", NAME[index_of(l)]);
        return ESP_ERR_NOT_FOUND;
    }
    const int64_t begin = now();
    const bool good = write_value(l, l->cccd_handle[which], value, sizeof(value));
    ESP_LOGI(TAG, "subscribed=%d ln=%s status=%d sub_us=%lld", good && enable, NAME[index_of(l)], l->op.status,
             (long long)(now() - begin));
    if (good && enable)
        l->keepalive_us = now();
    return good ? ESP_OK : ESP_FAIL;
}

static esp_err_t leave(struct link *l) {
    if (l->conn == BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    l->expected_down = true;
    xEventGroupClearBits(l->ev, EV_LOST);
    if (ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM))
        return ESP_FAIL;
    wait_for(l, 0, 3000);
    return l->conn == BLE_HS_CONN_HANDLE_NONE ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t obd_up(void) {
    struct link *l = &links[OBD];
    esp_err_t err = scan();
    if (err == ESP_OK)
        err = connect();
    if (err == ESP_OK)
        err = secure(l, true); // The retained key re-encrypts; a new adapter must pair by passkey.
    if (err == ESP_OK)
        err = discover(l, &uuids[U_OBD_SERVICE]);
    if (err == ESP_OK)
        err = subscribe(l, U_OBD_TX, true);
    if (err == ESP_OK && l->cccd_handle[U_OBD_ELM_TX])
        err = subscribe(l, U_OBD_ELM_TX, true);
    if (err != ESP_OK && l->conn != BLE_HS_CONN_HANDLE_NONE) {
        l->expected_down = true;
        ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM);
        wait_for(l, 0, 2000);
    }
    return err;
}

// Representative and stress workloads toward the adapter stand-in. Modes: w acknowledged write,
// n write without response, c echo, r read, e text request, m metric request (size = metric, 0 cycles 1-4).
static esp_err_t obd_exchange(char mode, char kind, unsigned size, unsigned count, unsigned period_ms) {
    static uint8_t frame[FRAME_MAX];
    static char text[ELM_TEXT_MAX + 1];
    struct link *l = &links[OBD];
    if (!authenticated(l))
        return ESP_ERR_INVALID_STATE;
    const unsigned mtu = ble_att_mtu(l->conn);
    const bool text_mode = mode == 'e' || mode == 'm';
    if (kind < 'A' || kind > 'Z' || !count || count > 200000 || !strchr("wncrem", mode) ||
        (mode == 'm' ? size > METRIC_LAST
         : mode == 'e' ? !size || size > ELM_MAX_DATA
                       : size < FRAME_MIN || size > FRAME_MAX) ||
        ((mode == 'n' || mode == 'c') && size + 3 > mtu) ||
        !l->value_handle[text_mode ? U_OBD_ELM_RX : mode == 'r' ? U_OBD_INFO : U_OBD_RX])
        return ESP_ERR_INVALID_ARG;
    unsigned ok = 0, attempts = 0, corrupt = 0, timeouts = 0;
    int64_t fastest = INT64_MAX, slowest = 0;
    const int64_t begin = now();
    TickType_t wake = xTaskGetTickCount();
    while (attempts < count && now() - begin < TX_LIMIT_US && l->conn != BLE_HS_CONN_HANDLE_NONE) {
        const uint32_t seq = ++l->tx_seq[kind - 'A'];
        const unsigned metric = mode == 'm' ? (size ? size : 1 + attempts % 4) : 0;
        bool good = false, intact = true;
        int64_t first_byte = 0;
        ++attempts;
        const int64_t start = now();
        if (mode == 'w') {
            frame_build(frame, kind, seq, size);
            good = write_value(l, l->value_handle[U_OBD_RX], frame, size);
        } else if (mode == 'n') {
            frame_build(frame, kind, seq, size);
            good = write_unacknowledged(l, frame, size);
        } else if (mode == 'c') {
            frame_build(frame, 'C', seq, size);
            echo_seq = seq;
            echo_size = size;
            echo_good = false;
            xEventGroupClearBits(l->ev, EV_ECHO);
            if (write_unacknowledged(l, frame, size) && wait_for(l, EV_ECHO, 2000))
                good = intact = echo_good;
        } else if (mode == 'r') {
            char got_kind;
            uint32_t got_seq;
            if (read_value(l, U_OBD_INFO, size))
                good = intact = l->op.length == size && frame_check(l->op.data, l->op.length, &got_kind, &got_seq) &&
                                got_kind == 'R';
        } else {
            const size_t length = mode == 'm' ? metric_request(text, seq, metric) : elm_request(text, seq, size);
            reply.used = 0;
            reply_state = 0;
            first_chunk_us = 0;
            reply_seq = seq;
            xEventGroupClearBits(l->ev, EV_PROMPT);
            if (write_value(l, l->value_handle[U_OBD_ELM_RX], (const uint8_t *)text, length) &&
                wait_for(l, EV_PROMPT, 2000)) {
                const size_t expected =
                    mode == 'm' ? metric_response(text, seq, metric) : elm_response(text, seq, size);
                good = intact = reply_state == 1 && reply.used == expected && !memcmp(reply.text, text, expected);
                first_byte = first_chunk_us - start;
            }
        }
        const int64_t end = mode == 'c' && good ? echo_us : text_mode && good ? prompt_us : now();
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
        if (!good)
            l->last_fail = l->op.status ? l->op.status : -1;
        if (period_ms >= 20 || count <= 16)
            ESP_LOGI(TAG, "op=%c ln=obd kind=%c seq=%u size=%u metric=%u ok=%d t_us=%lld rtt_us=%lld first_us=%lld status=%d",
                     mode, kind, (unsigned)seq, size, metric, good, (long long)start, (long long)elapsed,
                     (long long)first_byte, good ? 0 : l->op.status);
        if (period_ms)
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(period_ms));
        else if (mode == 'n' && attempts % 32 == 0)
            vTaskDelay(1);
    }
    batch_line(l, mode, kind, size, attempts, ok, corrupt, timeouts, now() - begin, fastest, slowest);
    return ok == count ? ESP_OK : ESP_FAIL;
}

static void obd_poll(void) {
    struct link *l = &links[OBD];
    if (l->conn != BLE_HS_CONN_HANDLE_NONE) {
        // A silent adapter is treated as lost even while the radio link is still supervised.
        if (l->watch_ms && l->was_secured && now() - l->keepalive_us > (int64_t)l->watch_ms * 1000) {
            ESP_LOGI(TAG, "peer_silent=1 ln=obd silent_us=%lld", (long long)(now() - l->keepalive_us));
            xEventGroupClearBits(l->ev, EV_LOST);
            ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM);
            wait_for(l, 0, 2000);
        }
        return;
    }
    if (!l->auto_attempts || !l->was_secured || l->expected_down)
        return;
    // Autonomous, bounded recovery after an unexpected loss; the phone link is not touched.
    const int64_t begin = now();
    l->was_secured = false;
    unsigned attempt = 0;
    esp_err_t err = ESP_FAIL;
    while (attempt < l->auto_attempts && err != ESP_OK && running) {
        vTaskDelay(pdMS_TO_TICKS(attempt ? 1000u << (attempt > 3 ? 3 : attempt - 1) : 200));
        ++attempt;
        err = obd_up();
        ESP_LOGI(TAG, "recovery_attempt=%u ln=obd result=%d", attempt, err);
    }
    ESP_LOGI(TAG, "recovered=%d ln=obd attempts=%u recover_us=%lld since_loss_us=%lld", err == ESP_OK, attempt,
             (long long)(now() - begin), (long long)(now() - l->lost_us));
}

static bool parse_test_uuid(const char *hex, ble_uuid128_t *out) {
    if (!hex || strlen(hex) != 32)
        return false;
    out->u.type = BLE_UUID_TYPE_128;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned byte;
        if (!isxdigit((unsigned char)hex[2 * i]) || !isxdigit((unsigned char)hex[2 * i + 1]) ||
            sscanf(hex + 2 * i, "%2x", &byte) != 1)
            return false;
        out->value[15 - i] = byte;
    }
    return true;
}

static esp_err_t watch_command(struct link *l, const char *cmd, const char *args) {
    unsigned value;
    if (!args || sscanf(args, "%u", &value) != 1 || value > 60000 ||
        (cmd[0] == 'a' && value > RECOVERY_ATTEMPTS))
        return ESP_ERR_INVALID_ARG;
    if (cmd[0] == 'w') {
        l->watch_ms = value;
        l->keepalive_us = now();
    } else
        l->auto_attempts = value;
    return ESP_OK;
}

static esp_err_t obd_command(const char *cmd, char *args) {
    struct link *l = &links[OBD];
    if (!strcmp(cmd, "scan"))
        return scan();
    if (!strcmp(cmd, "connect"))
        return connect();
    if (!strcmp(cmd, "pair"))
        return secure(l, args && !strcmp(args, "init"));
    if (!strcmp(cmd, "discover")) {
        ble_uuid128_t other;
        if (args && !parse_test_uuid(args, &other))
            return ESP_ERR_INVALID_ARG;
        return discover(l, args ? &other : &uuids[U_OBD_SERVICE]);
    }
    if (!strcmp(cmd, "sub") || !strcmp(cmd, "unsub")) {
        const unsigned which = !args || !strcmp(args, "tx") ? U_OBD_TX
                               : !strcmp(args, "elm")       ? U_OBD_ELM_TX
                               : !strcmp(args, "nosub")     ? U_OBD_NOSUB
                                                            : 0;
        return which ? subscribe(l, which, cmd[0] == 's') : ESP_ERR_INVALID_ARG;
    }
    if (!strcmp(cmd, "leave"))
        return leave(l);
    if (!strcmp(cmd, "up"))
        return obd_up();
    if (!strcmp(cmd, "watch") || !strcmp(cmd, "auto"))
        return watch_command(l, cmd, args);
    if (!strcmp(cmd, "tx")) {
        char mode, kind;
        unsigned size, count, period;
        if (!args || sscanf(args, "%c %c %u %u %u", &mode, &kind, &size, &count, &period) != 5)
            return ESP_ERR_INVALID_ARG;
        return obd_exchange(mode, kind, size, count, period);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

// ---- Phone link: the board is peripheral toward the simulated phone. ----

#if MYNEWT_VAL(BLE_EXT_ADV)
// The advertiser uses its own static random address (extended-advertising instance 0 sending legacy
// PDUs), distinct from the address the central role initiates with. NimBLE then reports and distributes
// that instance address for the phone link, so the two roles appear as two devices to their peers.
#define ADV_INSTANCE 0
static ble_addr_t adv_addr;
static bool adv_configured;

static bool adv_active(void) { return adv_configured && ble_gap_ext_adv_active(ADV_INSTANCE); }

static void adv_stop(void) {
    if (adv_active())
        ble_gap_ext_adv_stop(ADV_INSTANCE);
}

static int adv_configure(void) {
    struct ble_gap_ext_adv_params params = {0};
    params.connectable = 1;
    params.scannable = 1;
    params.legacy_pdu = 1;
    params.own_addr_type = BLE_OWN_ADDR_RANDOM;
    params.primary_phy = BLE_HCI_LE_PHY_1M;
    params.secondary_phy = BLE_HCI_LE_PHY_1M;
    params.itvl_min = 160;
    params.itvl_max = 160;
    params.sid = 0;
    int rc = ble_gap_ext_adv_configure(ADV_INSTANCE, &params, NULL, gap_event, &links[PHONE]);
    if (!rc)
        rc = ble_hs_id_gen_rnd(0, &adv_addr);
    if (!rc)
        rc = ble_gap_ext_adv_set_addr(ADV_INSTANCE, &adv_addr);
    adv_configured = rc == 0;
    ESP_LOGI(TAG, "adv_configured=%d rc=%d separate_address=1", rc == 0, rc);
    return rc;
}

static int adv_set(const struct ble_hs_adv_fields *fields, bool response) {
    struct os_mbuf *data = os_msys_get_pkthdr(BLE_HS_ADV_MAX_SZ, 0);
    if (!data)
        return BLE_HS_ENOMEM;
    int rc = ble_hs_adv_set_fields_mbuf(fields, data);
    if (rc) {
        os_mbuf_free_chain(data);
        return rc;
    }
    return response ? ble_gap_ext_adv_rsp_set_data(ADV_INSTANCE, data) : ble_gap_ext_adv_set_data(ADV_INSTANCE, data);
}
#else
static bool adv_active(void) { return ble_gap_adv_active(); }
static void adv_stop(void) { ble_gap_adv_stop(); }
#endif

static void start_advertising(bool autonomous) {
    struct ble_hs_adv_fields fields = {0}, response = {0};
    const char *name = ble_svc_gap_device_name();
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &uuids[U_PH_SERVICE];
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    response.name = (const uint8_t *)name;
    response.name_len = strlen(name);
    response.name_is_complete = 1;
#if MYNEWT_VAL(BLE_EXT_ADV)
    int rc = adv_configured ? 0 : adv_configure();
    if (!rc)
        rc = adv_set(&fields, false);
    if (!rc)
        rc = adv_set(&response, true);
    if (!rc)
        rc = ble_gap_ext_adv_start(ADV_INSTANCE, 0, 0);
#else
    struct ble_gap_adv_params params = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                        .itvl_min = 160, .itvl_max = 160};
    int rc = ble_gap_adv_set_fields(&fields);
    if (!rc)
        rc = ble_gap_adv_rsp_set_fields(&response);
    if (!rc)
        rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, &links[PHONE]);
#endif
    ESP_LOGI(TAG, "advertising=%d ln=phone autonomous=%d rc=%d restart_us=%lld", rc == 0, autonomous, rc,
             (long long)(autonomous ? now() - links[PHONE].lost_us : 0));
}

static int phone_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    static uint8_t buffer[FRAME_MAX];
    struct link *l = &links[PHONE];
    if (conn != l->conn) {
        // The phone service belongs to the phone link only; the adapter link must never reach it.
        ++l->wrong_link_access;
        ESP_LOGI(TAG, "wrong_link_access=1 ln=phone op=%d", ctxt->op);
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    }
    // NimBLE has already enforced the encrypted, authenticated permission flags.
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        const unsigned size = attr == ph_info_handle ? info_size : FRAME_MIN;
        frame_build(buffer, attr == ph_info_handle ? 'R' : 'X', info_generation, size);
        return os_mbuf_append(ctxt->om, buffer, size) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR || attr != ph_rx_handle)
        return BLE_ATT_ERR_UNLIKELY;
    uint16_t size = 0;
    if (OS_MBUF_PKTLEN(ctxt->om) > sizeof(buffer) || ble_hs_mbuf_to_flat(ctxt->om, buffer, sizeof(buffer), &size))
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    char kind;
    uint32_t seq;
    bool valid;
    received(l, buffer, size, &kind, &seq, &valid);
    if (valid && kind == 'P')
        l->keepalive_us = now();
    if (valid && kind == 'C' && ph_subscribed && size <= ble_att_mtu(conn) - 3) {
        frame_build(buffer, 'c', seq, size);
        struct os_mbuf *om = ble_hs_mbuf_from_flat(buffer, size);
        if (om)
            ble_gatts_notify_custom(conn, ph_tx_handle, om);
    }
    return 0;
}

static esp_err_t phone_register(void) {
    const ble_gatt_chr_flags secure_read = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN;
    memset(ph_chrs, 0, sizeof(ph_chrs));
    memset(ph_svcs, 0, sizeof(ph_svcs));
    ph_chrs[0] = (struct ble_gatt_chr_def){.uuid = &uuids[U_PH_RX].u, .access_cb = phone_access,
                                           .val_handle = &ph_rx_handle,
                                           .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP |
                                                    BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN};
    ph_chrs[1] = (struct ble_gatt_chr_def){.uuid = &uuids[U_PH_TX].u, .access_cb = phone_access,
                                           .val_handle = &ph_tx_handle, .flags = BLE_GATT_CHR_F_NOTIFY};
    ph_chrs[2] = (struct ble_gatt_chr_def){.uuid = &uuids[U_PH_INFO].u, .access_cb = phone_access,
                                           .val_handle = &ph_info_handle, .flags = secure_read};
    ph_chrs[3] = (struct ble_gatt_chr_def){.uuid = &uuids[U_PH_NOSUB].u, .access_cb = phone_access,
                                           .val_handle = &ph_nosub_handle, .flags = secure_read};
    ph_svcs[0] = (struct ble_gatt_svc_def){.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &uuids[U_PH_SERVICE].u,
                                           .characteristics = ph_chrs};
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(ph_svcs) || ble_gatts_add_svcs(ph_svcs) || ble_svc_gap_device_name_set("MFD-BLE-BENCH"))
        return ESP_FAIL;
    advertise = ph_subscribed = false;
    return ESP_OK;
}

static esp_err_t phone_notify(char kind, unsigned size, unsigned count, unsigned period_ms) {
    static uint8_t buffer[FRAME_MAX];
    struct link *l = &links[PHONE];
    if (l->conn == BLE_HS_CONN_HANDLE_NONE)
        return ESP_ERR_INVALID_STATE;
    if (!ph_subscribed || !authenticated(l)) {
        ESP_LOGI(TAG, "not_subscribed=1 ln=phone secured=%d", authenticated(l));
        return ESP_ERR_INVALID_STATE;
    }
    if (kind < 'A' || kind > 'Z' || size < FRAME_MIN || size > ble_att_mtu(l->conn) - 3 || !count || count > 200000)
        return ESP_ERR_INVALID_ARG;
    unsigned ok = 0, attempts = 0, stalled = 0;
    const int64_t begin = now();
    TickType_t wake = xTaskGetTickCount();
    while (attempts < count && now() - begin < TX_LIMIT_US && l->conn != BLE_HS_CONN_HANDLE_NONE && ph_subscribed) {
        const uint32_t seq = ++l->tx_seq[kind - 'A'];
        ++attempts;
        frame_build(buffer, kind, seq, size);
        int rc = BLE_HS_ENOMEM;
        const int64_t start = now();
        for (unsigned tries = 0; tries < 400 && rc == BLE_HS_ENOMEM; ++tries) {
            struct os_mbuf *om = ble_hs_mbuf_from_flat(buffer, size);
            rc = om ? ble_gatts_notify_custom(l->conn, ph_tx_handle, om) : BLE_HS_ENOMEM;
            if (rc == BLE_HS_ENOMEM)
                vTaskDelay(1);
        }
        if (rc == 0)
            ++ok;
        else if (l->last_fail = rc, ++stalled, rc != BLE_HS_ENOMEM)
            break;
        if (period_ms >= 20)
            ESP_LOGI(TAG, "op=t ln=phone kind=%c seq=%u size=%u ok=%d t_us=%lld rtt_us=%lld", kind,
                     (unsigned)seq, size, rc == 0, (long long)start, (long long)(now() - start));
        if (period_ms)
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(period_ms));
        else if (attempts % 32 == 0)
            vTaskDelay(1);
    }
    batch_line(l, 't', kind, size, attempts, ok, 0, stalled, now() - begin, 0, 0);
    return ok == count ? ESP_OK : ESP_FAIL;
}

// GATT client on the peripheral link: read the phone stand-in's Current Time layout (#28 pattern:
// read only after the link is authenticated, and the service may need discovery more than once).
static esp_err_t phone_time(unsigned count, unsigned period_ms) {
    struct link *l = &links[PHONE];
    if (!authenticated(l))
        return ESP_ERR_INVALID_STATE;
    if (!l->value_handle[U_TIME_VALUE])
        return ESP_ERR_NOT_FOUND;
    if (!count || count > 100000)
        return ESP_ERR_INVALID_ARG;
    unsigned ok = 0, attempts = 0, corrupt = 0, timeouts = 0;
    int64_t fastest = INT64_MAX, slowest = 0;
    const int64_t begin = now();
    TickType_t wake = xTaskGetTickCount();
    while (attempts < count && now() - begin < TX_LIMIT_US && l->conn != BLE_HS_CONN_HANDLE_NONE) {
        ++attempts;
        const int64_t start = now();
        int64_t unix_s = 0, drift_ms = 0;
        unsigned fraction = 0;
        bool good = false, intact = true;
        if (read_value(l, U_TIME_VALUE, CTIME_SIZE)) {
            good = intact = l->op.length == CTIME_SIZE && ctime_decode(l->op.data, l->op.length, &unix_s, &fraction);
            if (good) {
                const int64_t unix_ms = unix_s * 1000 + fraction * 1000 / 256;
                const int64_t board_us = (start + now()) / 2;
                if (last_time_unix_ms)
                    drift_ms = (unix_ms - last_time_unix_ms) - (board_us - last_time_board_us) / 1000;
                last_time_unix_ms = unix_ms;
                last_time_board_us = board_us;
            }
        }
        const int64_t elapsed = now() - start;
        if (good) {
            ++ok;
            fastest = elapsed < fastest ? elapsed : fastest;
            slowest = elapsed > slowest ? elapsed : slowest;
        } else if (!intact)
            ++corrupt;
        else
            ++timeouts;
        if (!good)
            l->last_fail = l->op.status ? l->op.status : -1;
        ESP_LOGI(TAG, "op=g ln=phone kind=T seq=%u size=%u ok=%d t_us=%lld rtt_us=%lld unix=%lld frac=%u drift_ms=%lld",
                 attempts, CTIME_SIZE, good, (long long)start, (long long)elapsed, (long long)unix_s, fraction,
                 (long long)drift_ms);
        if (period_ms)
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(period_ms));
    }
    batch_line(l, 'g', 'T', CTIME_SIZE, attempts, ok, corrupt, timeouts, now() - begin, fastest, slowest);
    return ok == count ? ESP_OK : ESP_FAIL;
}

static void phone_poll(void) {
    struct link *l = &links[PHONE];
    // A silent phone is dropped; advertising then resumes autonomously.
    if (l->conn != BLE_HS_CONN_HANDLE_NONE && l->watch_ms && authenticated(l) &&
        now() - l->keepalive_us > (int64_t)l->watch_ms * 1000) {
        ESP_LOGI(TAG, "peer_silent=1 ln=phone silent_us=%lld", (long long)(now() - l->keepalive_us));
        ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM);
        wait_for(l, 0, 2000);
    }
}

static esp_err_t phone_command(const char *cmd, char *args) {
    struct link *l = &links[PHONE];
    if (!strcmp(cmd, "adv")) {
        advertise = true;
        if (l->conn == BLE_HS_CONN_HANDLE_NONE && !adv_active())
            start_advertising(false);
        return ESP_OK;
    }
    if (!strcmp(cmd, "noadv")) {
        advertise = false;
        adv_stop();
        return ESP_OK;
    }
    if (!strcmp(cmd, "leave"))
        return leave(l);
    if (!strcmp(cmd, "rsize")) {
        unsigned size;
        if (!args || sscanf(args, "%u", &size) != 1 || size < FRAME_MIN || size > FRAME_MAX)
            return ESP_ERR_INVALID_ARG;
        info_size = size;
        ++info_generation;
        ESP_LOGI(TAG, "info_size=%u ln=phone generation=%u", size, (unsigned)info_generation);
        return ESP_OK;
    }
    if (!strcmp(cmd, "watch") || !strcmp(cmd, "auto"))
        return watch_command(l, cmd, args);
    if (!strcmp(cmd, "tx")) {
        char op, kind;
        unsigned size, count, period;
        if (!args || sscanf(args, "%c %c %u %u %u", &op, &kind, &size, &count, &period) != 5 || op != 't')
            return ESP_ERR_INVALID_ARG;
        return phone_notify(kind, size, count, period);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

// The phone link's GATT client: run only by the time worker, so its procedure state has one owner.
static esp_err_t phone_client_command(const char *cmd, char *args) {
    struct link *l = &links[PHONE];
    if (!strcmp(cmd, "discover")) {
        // Repeated discovery of the phone's time service over the peripheral link.
        ble_uuid128_t other;
        if (args && !parse_test_uuid(args, &other))
            return ESP_ERR_INVALID_ARG;
        if (!authenticated(l))
            return ESP_ERR_INVALID_STATE;
        return discover(l, args ? &other : &uuids[U_TIME_SERVICE]);
    }
    if (!strcmp(cmd, "time")) {
        unsigned count, period;
        if (!args || sscanf(args, "%u %u", &count, &period) != 2)
            return ESP_ERR_INVALID_ARG;
        return phone_time(count, period);
    }
    return ESP_ERR_NOT_SUPPORTED;
}

// ---- GAP events. The callback argument names the link that started the procedure; every
// connection-scoped event is cross-checked against that link's connection handle. ----

static uint16_t event_conn(const struct ble_gap_event *event) {
    switch (event->type) {
    case BLE_GAP_EVENT_DISCONNECT:
        return event->disconnect.conn.conn_handle;
    case BLE_GAP_EVENT_ENC_CHANGE:
        return event->enc_change.conn_handle;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        return event->passkey.conn_handle;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        return event->repeat_pairing.conn_handle;
    case BLE_GAP_EVENT_MTU:
        return event->mtu.conn_handle;
    case BLE_GAP_EVENT_CONN_UPDATE:
        return event->conn_update.conn_handle;
    case BLE_GAP_EVENT_DATA_LEN_CHG:
        return event->data_len_chg.conn_handle;
    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        return event->phy_updated.conn_handle;
    case BLE_GAP_EVENT_NOTIFY_RX:
        return event->notify_rx.conn_handle;
    case BLE_GAP_EVENT_SUBSCRIBE:
        return event->subscribe.conn_handle;
    case BLE_GAP_EVENT_NOTIFY_TX:
        return event->notify_tx.conn_handle;
    default:
        return BLE_HS_CONN_HANDLE_NONE;
    }
}

static void obd_notify(struct link *l, const struct ble_gap_event *event) {
    static uint8_t data[FRAME_MAX];
    const uint16_t size = OS_MBUF_PKTLEN(event->notify_rx.om);
    if (size > sizeof(data) || os_mbuf_copydata(event->notify_rx.om, 0, size, data))
        return;
    if (event->notify_rx.attr_handle == l->value_handle[U_OBD_TX]) {
        char kind;
        uint32_t seq;
        bool valid;
        received(l, data, size, &kind, &seq, &valid);
        if (kind == 'K' && valid)
            l->keepalive_us = now();
        if (kind == 'c' && seq == echo_seq) {
            echo_good = valid && size == echo_size;
            echo_us = now();
            xEventGroupSetBits(l->ev, EV_ECHO);
        }
    } else if (event->notify_rx.attr_handle == l->value_handle[U_OBD_ELM_TX]) {
        if (!reply.used)
            first_chunk_us = now();
        reply_state = elm_feed(&reply, data, size);
        unsigned replied = 0;
        if (reply_state == 1 && reply.used > 9 && reply.text[0] == 'R' &&
            sscanf(reply.text + 1, "%8x", &replied) == 1 && replied != reply_seq) {
            // A late reply to an abandoned request: discarded, never judged against the current one.
            ESP_LOGI(TAG, "stale_reply=1 ln=obd");
            reply.used = 0;
            reply_state = 0;
            first_chunk_us = 0;
        } else if (reply_state) {
            prompt_us = now();
            xEventGroupSetBits(l->ev, EV_PROMPT);
        }
    } else {
        ++l->unexpected_notify;
    }
}

static int gap_event(struct ble_gap_event *event, void *arg) {
    struct link *l = arg;
    struct ble_gap_conn_desc desc;
    if (!l)
        return 0;
    const unsigned index = index_of(l);
    const uint16_t conn = event_conn(event);
    if (event->type == BLE_GAP_EVENT_ENC_CHANGE || event->type == BLE_GAP_EVENT_PASSKEY_ACTION ||
        event->type == BLE_GAP_EVENT_REPEAT_PAIRING || event->type == BLE_GAP_EVENT_IDENTITY_RESOLVED)
        ESP_LOGI(TAG, "gap_event=%d ln=%s conn=%u link_conn=%u", event->type, NAME[index], conn, l->conn);
    if (conn != BLE_HS_CONN_HANDLE_NONE && event->type != BLE_GAP_EVENT_CONNECT && conn != l->conn) {
        // A connection event delivered to the wrong link's handler: never acted on.
        ++l->wrong_conn;
        ESP_LOGI(TAG, "wrong_conn=1 ln=%s event=%d", NAME[index], event->type);
        return 0;
    }
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        struct ble_hs_adv_fields fields;
        if (!peer_known && ble_hs_adv_parse_fields(&fields, event->disc.data, event->disc.length_data) == 0)
            for (unsigned i = 0; i < fields.num_uuids128; ++i)
                if (ble_uuid_cmp(&fields.uuids128[i].u, &uuids[U_OBD_SERVICE].u) == 0 &&
                    (event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
                     event->disc.event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP)) {
                    peer = event->disc.addr;
                    peer_rssi = event->disc.rssi;
                    peer_known = true;
                    xEventGroupSetBits(l->ev, EV_FOUND);
                }
        if (!peer_known)
            ++ignored_reports;
        break;
    }
#if MYNEWT_VAL(BLE_EXT_ADV)
    case BLE_GAP_EVENT_EXT_DISC: {
        // Extended scanning reports legacy advertising with the legacy flag and event type.
        const struct ble_gap_ext_disc_desc *d = &event->ext_disc;
        struct ble_hs_adv_fields fields;
        const bool legacy = d->props & BLE_HCI_ADV_LEGACY_MASK;
        const bool connectable = legacy ? d->legacy_event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
                                              d->legacy_event_type == BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP
                                        : (d->props & BLE_HCI_ADV_CONN_MASK) != 0;
        if (!peer_known && connectable && ble_hs_adv_parse_fields(&fields, d->data, d->length_data) == 0)
            for (unsigned i = 0; i < fields.num_uuids128; ++i)
                if (ble_uuid_cmp(&fields.uuids128[i].u, &uuids[U_OBD_SERVICE].u) == 0) {
                    peer = d->addr;
                    peer_rssi = d->rssi;
                    peer_known = true;
                    xEventGroupSetBits(l->ev, EV_FOUND);
                }
        if (!peer_known)
            ++ignored_reports;
        break;
    }
#endif
    case BLE_GAP_EVENT_DISC_COMPLETE:
        xEventGroupSetBits(l->ev, EV_SCAN_DONE);
        break;
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            const bool role_ok = ble_gap_conn_find(event->connect.conn_handle, &desc) == 0 &&
                                 desc.role == (index == OBD ? BLE_GAP_ROLE_MASTER : BLE_GAP_ROLE_SLAVE);
            if (!role_ok)
                ++l->wrong_conn;
            l->conn = event->connect.conn_handle;
            l->link_us = now();
            l->keepalive_us = now();
            xEventGroupClearBits(l->ev, EV_LOST | EV_ENC | EV_ENC_FAIL);
            xEventGroupSetBits(l->ev, EV_LINK);
            log_link(l, "link");
            if (index == PHONE)
                l->expected_down = false;
        } else {
            ESP_LOGI(TAG, "connect_failed=1 ln=%s status=%d", NAME[index], event->connect.status);
            xEventGroupSetBits(l->ev, EV_LOST);
            if (index == PHONE && advertise)
                start_advertising(true);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        l->conn = BLE_HS_CONN_HANDLE_NONE;
        l->lost_us = now();
        xEventGroupClearBits(l->ev, EV_LINK | EV_ENC);
        xEventGroupSetBits(l->ev, EV_LOST);
        ESP_LOGI(TAG, "link=0 ln=%s reason=%d us=%lld", NAME[index], event->disconnect.reason, (long long)now());
        if (index == PHONE) {
            ph_subscribed = false;
            forget_service(l);
            if (advertise)
                start_advertising(true); // Autonomous recovery: advertise again without a host command.
        }
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (event->enc_change.status == 0 && authenticated(l)) {
            xEventGroupSetBits(l->ev, EV_ENC);
            log_link(l, "secured");
            l->was_secured = true;
        } else {
            const bool stale = event->enc_change.status == BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING);
            if (stale && ble_gap_conn_find(conn, &desc) == 0)
                ble_store_util_delete_peer(&desc.peer_id_addr);
            ESP_LOGI(TAG, "secured=0 ln=%s status=%d stale_key=%d", NAME[index], event->enc_change.status, stale);
            xEventGroupSetBits(l->ev, EV_ENC_FAIL);
            ble_gap_terminate(conn, BLE_ERR_AUTH_FAIL);
        }
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP && l->passkey_set) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = l->passkey};
            l->passkey_set = false;
            l->passkey = 0;
            ble_sm_inject_io(conn, &io);
        } else {
            ESP_LOGI(TAG, "pairing_refused=1 ln=%s action=%d", NAME[index], event->passkey.params.action);
            ble_gap_terminate(conn, BLE_ERR_AUTH_FAIL);
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        if (ble_gap_conn_find(conn, &desc) == 0)
            ble_store_util_delete_peer(&desc.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "mtu=%u ln=%s", event->mtu.value, NAME[index]);
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        ESP_LOGI(TAG, "update_status=%d ln=%s", event->conn_update.status, NAME[index]);
        log_link(l, "updated");
        break;
    case BLE_GAP_EVENT_DATA_LEN_CHG:
        ESP_LOGI(TAG, "tx_octets=%u ln=%s rx_octets=%u", event->data_len_chg.max_tx_octets, NAME[index],
                 event->data_len_chg.max_rx_octets);
        break;
    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        ESP_LOGI(TAG, "phy_status=%d ln=%s txphy=%u rxphy=%u", event->phy_updated.status, NAME[index],
                 event->phy_updated.tx_phy, event->phy_updated.rx_phy);
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (index == PHONE && event->subscribe.attr_handle == ph_tx_handle) {
            ph_subscribed = event->subscribe.cur_notify;
            ESP_LOGI(TAG, "subscribed=%d ln=phone", ph_subscribed);
        }
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (index == OBD)
            obd_notify(l, event);
        else
            ++l->unexpected_notify;
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        // With extended advertising the instance also completes when a connection is made.
        if (index == PHONE && advertise && l->conn == BLE_HS_CONN_HANDLE_NONE && event->adv_complete.reason != 0)
            start_advertising(true);
        break;
    default:
        break;
    }
    return 0;
}

// ---- Radio lifecycle ----

static void on_sync(void) {
    // A fresh static random address for each radio start; the factory address is not used.
    ble_addr_t address;
    if (ble_hs_id_gen_rnd(0, &address) == 0 && ble_hs_id_set_rnd(address.val) == 0) {
        own_addr_type = BLE_OWN_ADDR_RANDOM;
        xEventGroupSetBits(host_events, EV_SYNC);
    }
}

static void on_reset(int reason) { ESP_LOGI(TAG, "host_reset=%d", reason); }

// NimBLE's round-robin policy (ble_store_util_status_rr) unpairs the oldest peer when the RAM bond
// store overflows, and unpairing a connected peer terminates its link. With two links a new bond on
// one link then dropped the other (observed 2026-11-30). Evict only bonds whose peer is not
// connected; with none, refuse the new bond instead of dropping an active link.
static int store_status(struct ble_store_status_event *event, void *arg) {
    if (event->event_code != BLE_STORE_EVENT_OVERFLOW)
        return 0;
    ble_addr_t peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count = 0;
    if (ble_store_util_bonded_peers(peers, &count, MYNEWT_VAL(BLE_STORE_MAX_BONDS)))
        return BLE_HS_EUNKNOWN;
    for (int i = 0; i < count; ++i) {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find_by_addr(&peers[i], &desc) == 0)
            continue; // A connected peer's bond is never evicted.
        const int rc = ble_store_util_delete_peer(&peers[i]);
        ESP_LOGI(TAG, "bond_evicted=1 rc=%d type=%d bonds=%d", rc, event->overflow.obj_type, count);
        return rc;
    }
    ESP_LOGI(TAG, "bond_store_full=1 type=%d bonds=%d", event->overflow.obj_type, count);
    return BLE_HS_ESTORE_CAP;
}

static void host_task(void *param) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static bool take_all(void) {
    unsigned held = 0;
    while (held < TOKENS && xSemaphoreTake(tokens, pdMS_TO_TICKS(3000)) == pdTRUE)
        ++held;
    if (held == TOKENS)
        return true;
    while (held--)
        xSemaphoreGive(tokens);
    return false;
}

static void give_all(void) {
    for (unsigned i = 0; i < TOKENS; ++i)
        xSemaphoreGive(tokens);
}

static void reset_links(void) {
    for (unsigned i = 0; i < LINKS; ++i) {
        struct link *l = &links[i];
        l->conn = BLE_HS_CONN_HANDLE_NONE;
        l->passkey_set = false;
        l->passkey = 0;
        l->was_secured = false;
        l->expected_down = true;
        l->watch_ms = l->auto_attempts = 0;
        memset(l->rx, 0, sizeof(l->rx));
        memset(l->tx_seq, 0, sizeof(l->tx_seq));
        l->foreign = l->wrong_conn = l->unexpected_notify = l->wrong_link_access = 0;
        forget_service(l);
        xEventGroupClearBits(l->ev, 0xffffff);
    }
    peer_known = false;
    advertise = ph_subscribed = false;
#if MYNEWT_VAL(BLE_EXT_ADV)
    adv_configured = false;
#endif
    last_time_unix_ms = last_time_board_us = 0;
}

static esp_err_t radio_off_locked(void) {
    if (running) {
        advertise = false;
        adv_stop();
        if (ble_gap_disc_active())
            ble_gap_disc_cancel();
        for (unsigned i = 0; i < LINKS; ++i) {
            struct link *l = &links[i];
            l->expected_down = true;
            l->auto_attempts = l->watch_ms = 0;
            if (l->conn != BLE_HS_CONN_HANDLE_NONE) {
                xEventGroupClearBits(l->ev, EV_LOST);
                if (ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM) == 0)
                    xEventGroupWaitBits(l->ev, EV_LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(2000));
            }
        }
        sample("before_off");
        const int64_t begin = now();
        const int stopped = nimble_port_stop();
        const int64_t stop_us = now() - begin;
        if (stopped != 0) {
            ESP_LOGI(TAG, "stop_failed=1 rc=%d stop_us=%lld", stopped, (long long)stop_us);
            return ESP_FAIL;
        }
        esp_err_t err = nimble_port_deinit();
        if (err != ESP_OK)
            return err;
        running = false;
        // The host task deletes itself after nimble_port_stop() returns; wait (bounded) so that no
        // stale task handle can be inspected once the tokens are released.
        for (unsigned i = 0; i < 50 && xTaskGetHandle("nimble_host"); ++i)
            vTaskDelay(pdMS_TO_TICKS(10));
        ESP_LOGI(TAG, "off_us=%lld stop_us=%lld", (long long)(now() - begin), (long long)stop_us);
    }
    reset_links();
    xEventGroupClearBits(host_events, 0xffffff);
    sample("off");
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
        return false; // The low 16 bits of the first group select the attribute.
    for (unsigned n = 0; n < U_COUNT; ++n) {
        uuids[n].u.type = BLE_UUID_TYPE_128;
        memcpy(uuids[n].value, value, 16);
        uuids[n].value[12] = n;
    }
    return true;
}

static esp_err_t radio_on_locked(const char *uuid) {
    if (running || !parse_uuid(uuid))
        return ESP_ERR_INVALID_ARG;
    sample("before_init");
    const int64_t begin = now();
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGI(TAG, "allocation_failed=1 init_error=%d", err);
        return err;
    }
    running = true;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = store_status;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    reset_links();
    err = phone_register();
    if (err != ESP_OK) {
        nimble_port_deinit();
        running = false;
        return err;
    }
    ble_store_config_init(); // RAM only: the build rejects CONFIG_BT_NIMBLE_NVS_PERSIST.
    nimble_port_freertos_init(host_task);
    if (!(xEventGroupWaitBits(host_events, EV_SYNC, pdFALSE, pdFALSE, pdMS_TO_TICKS(5000)) & EV_SYNC)) {
        radio_off_locked();
        return ESP_ERR_TIMEOUT;
    }
    lease_deadline = now() + LEASE_US;
    ESP_LOGI(TAG, "init_us=%lld", (long long)(now() - begin));
    sample("initialized");
    return ESP_OK;
}

static esp_err_t radio(bool on, const char *uuid) {
    if (!take_all())
        return ESP_ERR_INVALID_STATE; // A link worker is still busy.
    const esp_err_t err = on ? radio_on_locked(uuid) : radio_off_locked();
    give_all();
    return err;
}

// A new static random address, for the address-collision probe. The controller refuses it while
// advertising, scanning or initiating. Existing connections keep the address they were made with;
// NimBLE then reports the new address for them, so pairing on an existing link is not attempted after it.
static esp_err_t new_address(void) {
    ble_addr_t address;
    if (ble_hs_id_gen_rnd(0, &address))
        return ESP_FAIL;
    const int rc = ble_hs_id_set_rnd(address.val);
    ESP_LOGI(TAG, "address_changed=%d rc=%d", rc == 0, rc);
    return rc ? ESP_FAIL : ESP_OK;
}

static esp_err_t status(void) {
    for (unsigned i = 0; i < LINKS; ++i) {
        struct link *l = &links[i];
        struct ble_gap_conn_desc desc = {0};
        int8_t rssi = 0;
        uint8_t tx_phy = 0, rx_phy = 0;
        const bool up = l->conn != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(l->conn, &desc) == 0;
        if (up) {
            ble_gap_conn_rssi(l->conn, &rssi);
            ble_gap_read_le_phy(l->conn, &tx_phy, &rx_phy);
        }
        ESP_LOGI(TAG,
                 "status=1 ln=%s link=%u role=%u enc=%u auth=%u bonded=%u keysize=%u mtu=%u itvl_us=%u latency=%u "
                 "timeout_ms=%u rssi=%d txphy=%u rxphy=%u peer_type=%u",
                 NAME[i], (unsigned)up, (unsigned)desc.role, (unsigned)desc.sec_state.encrypted,
                 (unsigned)desc.sec_state.authenticated, (unsigned)desc.sec_state.bonded,
                 (unsigned)desc.sec_state.key_size, up ? (unsigned)ble_att_mtu(l->conn) : 0,
                 (unsigned)desc.conn_itvl * 1250, (unsigned)desc.conn_latency,
                 (unsigned)desc.supervision_timeout * 10, rssi, tx_phy, rx_phy, (unsigned)desc.peer_ota_addr.type);
    }
    // Two distinct links, never one link reused by both roles: distinct handles and opposite roles.
    // Address equality is reported as flags only; no address is logged.
    struct ble_gap_conn_desc a, b;
    const bool both = links[OBD].conn != BLE_HS_CONN_HANDLE_NONE && links[PHONE].conn != BLE_HS_CONN_HANDLE_NONE &&
                      ble_gap_conn_find(links[OBD].conn, &a) == 0 && ble_gap_conn_find(links[PHONE].conn, &b) == 0;
    ESP_LOGI(TAG,
             "status_global=1 running=%d advertising=%d scanning=%d both=%d distinct_handles=%d opposite_roles=%d "
             "peer_ota_equal=%d peer_id_equal=%d our_ota_equal=%d",
             running, running && adv_active(), running && ble_gap_disc_active(), both,
             both && links[OBD].conn != links[PHONE].conn, both && a.role != b.role,
             both && !ble_addr_cmp(&a.peer_ota_addr, &b.peer_ota_addr),
             both && !ble_addr_cmp(&a.peer_id_addr, &b.peer_id_addr),
             both && !ble_addr_cmp(&a.our_ota_addr, &b.our_ota_addr));
    return ESP_OK;
}

static esp_err_t statistics(void) {
    for (unsigned n = 0; n < LINKS; ++n) {
        const struct link *l = &links[n];
        for (unsigned i = 0; i < 26; ++i) {
            const struct seq_track *t = &l->rx[i];
            if (t->count || t->corrupt || t->duplicate || t->reordered)
                ESP_LOGI(TAG,
                         "rx=%c ln=%s count=%u bytes=%llu missing=%u duplicate=%u reordered=%u corrupt=%u "
                         "span_us=%lld min_gap_us=%lld max_gap_us=%lld last=%u",
                         (char)(65 + i), NAME[n], (unsigned)t->count, (unsigned long long)t->bytes,
                         (unsigned)t->missing, (unsigned)t->duplicate, (unsigned)t->reordered,
                         (unsigned)t->corrupt, (long long)(t->last_us - t->first_us), (long long)t->min_gap_us,
                         (long long)t->max_gap_us, (unsigned)t->last);
        }
        ESP_LOGI(TAG, "isolation=1 ln=%s foreign=%u wrong_conn=%u unexpected_notify=%u wrong_link_access=%u", NAME[n],
                 l->foreign, l->wrong_conn, l->unexpected_notify, l->wrong_link_access);
    }
    return ESP_OK;
}

// ---- Resource monitor: DMA-capable heap, CPU use per core, stack high-water marks, touch polling. ----

static int stack_left(const char *name) {
    TaskHandle_t task = xTaskGetHandle(name);
    return task ? (int)uxTaskGetStackHighWaterMark(task) : -1;
}

static void monitor(void *ctx) {
    configRUN_TIME_COUNTER_TYPE idle_before[2] = {0, 0};
    int64_t before = 0;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(monitor_ms ? monitor_ms : 1000));
        if (!monitor_ms)
            continue;
        configRUN_TIME_COUNTER_TYPE idle[2];
        const int64_t at = now();
        for (int core = 0; core < 2; ++core)
            idle[core] = ulTaskGetIdleRunTimeCounterForCore(core);
        unsigned busy[2] = {0, 0};
        if (before)
            for (int core = 0; core < 2; ++core) {
                const uint64_t idled = (configRUN_TIME_COUNTER_TYPE)(idle[core] - idle_before[core]);
                const uint64_t span = (uint64_t)(at - before);
                busy[core] = idled >= span ? 0 : (unsigned)(1000 - idled * 1000 / span);
            }
        idle_before[0] = idle[0];
        idle_before[1] = idle[1];
        before = at;
        multi_heap_info_t in, dma, ex;
        heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        heap_caps_get_info(&dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        heap_caps_get_info(&ex, MALLOC_CAP_SPIRAM);
        // Tasks that radio on/off creates and deletes are only inspected while holding a token.
        int host = -1, controller = -1;
        if (xSemaphoreTake(tokens, 0) == pdTRUE) {
            host = stack_left("nimble_host");
            controller = stack_left("btController");
            xSemaphoreGive(tokens);
        }
        const uint32_t polls = touch_polls, pressed = touch_pressed;
        const int64_t touch_max = touch_max_us;
        touch_polls = touch_pressed = 0;
        touch_max_us = 0;
        ESP_LOGI(TAG,
                 "res=1 us=%lld cpu0=%u cpu1=%u free=%u min=%u largest=%u dfree=%u dmin=%u dlargest=%u "
                 "psram=%u pslargest=%u st_lvgl=%d st_host=%d st_ctrl=%d st_obd=%d st_phone=%d st_console=%d "
                 "st_monitor=%d st_ptime=%d st_timer=%d touch_polls=%u touch_pressed=%u touch_max_us=%lld obd=%d phone=%d",
                 (long long)at, busy[0], busy[1], (unsigned)in.total_free_bytes, (unsigned)in.minimum_free_bytes,
                 (unsigned)in.largest_free_block, (unsigned)dma.total_free_bytes, (unsigned)dma.minimum_free_bytes,
                 (unsigned)dma.largest_free_block, (unsigned)ex.total_free_bytes, (unsigned)ex.largest_free_block,
                 stack_left("LVGL"), host, controller, stack_left("ble_obd"), stack_left("ble_phone"),
                 stack_left("ble_console"), stack_left("ble_monitor"), stack_left("ble_ptime"), stack_left("esp_timer"),
                 (unsigned)polls, (unsigned)pressed, (long long)touch_max,
                 links[OBD].conn != BLE_HS_CONN_HANDLE_NONE, links[PHONE].conn != BLE_HS_CONN_HANDLE_NONE);
    }
}

// ---- Link workers and the USB console. Every command line is "<id> <verb> [arguments]"; the
// reply "done=<status> id=<id>" lets the host run commands on both links at once. ----

// The phone link's GATT client (time reads, discovery) has its own worker, so the board's
// notifications on that link are not paused while it waits for a response.
static QueueHandle_t time_queue;

static void time_worker(void *arg) {
    char line[CMD_MAX];
    for (;;) {
        if (xQueueReceive(time_queue, line, portMAX_DELAY) != pdTRUE)
            continue;
        char *save = NULL;
        char *id = strtok_r(line, " ", &save);
        char *verb = strtok_r(NULL, " ", &save);
        char *args = strtok_r(NULL, "", &save);
        esp_err_t err = ESP_ERR_INVALID_STATE;
        if (xSemaphoreTake(tokens, pdMS_TO_TICKS(5000)) == pdTRUE) {
            if (running && verb && (!strcmp(verb, "discover") || !strcmp(verb, "time")))
                err = phone_client_command(verb, args);
            else if (running)
                err = ESP_ERR_NOT_SUPPORTED;
            xSemaphoreGive(tokens);
        }
        ESP_LOGI(TAG, "done=%d id=%s ln=ptime", err, id ? id : "0");
    }
}

static void link_worker(void *arg) {
    struct link *l = arg;
    char line[CMD_MAX];
    for (;;) {
        if (xQueueReceive(l->queue, line, pdMS_TO_TICKS(20)) == pdTRUE) {
            char *save = NULL;
            char *id = strtok_r(line, " ", &save);
            char *verb = strtok_r(NULL, " ", &save);
            char *args = strtok_r(NULL, "", &save);
            esp_err_t err = ESP_ERR_INVALID_STATE;
            if (xSemaphoreTake(tokens, pdMS_TO_TICKS(5000)) == pdTRUE) {
                if (!running)
                    err = ESP_ERR_INVALID_STATE;
                else if (!verb)
                    err = ESP_ERR_INVALID_ARG;
                else
                    err = l == &links[OBD] ? obd_command(verb, args) : phone_command(verb, args);
                xSemaphoreGive(tokens);
            }
            ESP_LOGI(TAG, "done=%d id=%s ln=%s", err, id ? id : "0", NAME[index_of(l)]);
            explicit_bzero(line, sizeof(line));
        } else if (running && xSemaphoreTake(tokens, 0) == pdTRUE) {
            if (running) {
                const int64_t t = now();
                if (l->conn != BLE_HS_CONN_HANDLE_NONE && t - l->link_us > AUTH_DEADLINE_US && !authenticated(l)) {
                    // Unknown or unauthenticated peers do not keep either link.
                    ESP_LOGI(TAG, "auth_timeout=1 ln=%s", NAME[index_of(l)]);
                    ble_gap_terminate(l->conn, BLE_ERR_AUTH_FAIL);
                    l->link_us = t;
                } else if (l == &links[OBD])
                    obd_poll();
                else
                    phone_poll();
            }
            xSemaphoreGive(tokens);
        }
    }
}

static esp_err_t console_command(char *line, const char **id_out) {
    char copy[CMD_MAX];
    strlcpy(copy, line, sizeof(copy));
    char *save = NULL;
    char *id = strtok_r(line, " ", &save);
    char *verb = strtok_r(NULL, " ", &save);
    char *args = strtok_r(NULL, "", &save);
    *id_out = id;
    if (!id || !verb || strspn(id, "0123456789") != strlen(id))
        return ESP_ERR_INVALID_ARG;
    lease_deadline = now() + LEASE_US;
    for (unsigned i = 0; i <= LINKS; ++i)
        if (i == LINKS ? !strcmp(verb, "ptime") : !strcmp(verb, NAME[i])) {
            // "<id> obd <verb> ..." runs on that link's worker; its reply carries the same id.
            if (!args)
                return ESP_ERR_INVALID_ARG;
            char forwarded[CMD_MAX];
            snprintf(forwarded, sizeof(forwarded), "%s %s", id, args);
            explicit_bzero(copy, sizeof(copy));
            if (xQueueSend(i == LINKS ? time_queue : links[i].queue, forwarded, 0) != pdTRUE)
                return ESP_ERR_NO_MEM;
            explicit_bzero(forwarded, sizeof(forwarded));
            *id_out = NULL; // The worker answers.
            return ESP_OK;
        }
    explicit_bzero(copy, sizeof(copy));
    if (!strcmp(verb, "ping"))
        return ESP_OK;
    if (!strcmp(verb, "on"))
        return radio(true, args);
    if (!strcmp(verb, "off"))
        return radio(false, NULL);
    if (!strcmp(verb, "restart")) {
        ESP_LOGI(TAG, "restarting=1");
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    }
    if (!strcmp(verb, "sample")) {
        sample("sample");
        return ESP_OK;
    }
    if (!strcmp(verb, "tasks")) {
        // Per-task run time (esp_timer microseconds), core affinity and stack high-water mark, so
        // the host can attribute per-core CPU use from two snapshots.
        const UBaseType_t capacity = uxTaskGetNumberOfTasks() + 4;
        TaskStatus_t *tasks = heap_caps_malloc(capacity * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM);
        if (!tasks)
            return ESP_ERR_NO_MEM;
        configRUN_TIME_COUNTER_TYPE total = 0;
        const UBaseType_t count = uxTaskGetSystemState(tasks, capacity, &total);
        for (UBaseType_t i = 0; i < count; ++i) {
            char name[configMAX_TASK_NAME_LEN + 1];
            strlcpy(name, tasks[i].pcTaskName, sizeof(name));
            for (char *c = name; *c; ++c)
                if (!isalnum((unsigned char)*c))
                    *c = '_';
            const BaseType_t core = xTaskGetCoreID(tasks[i].xHandle);
            ESP_LOGI(TAG, "task=%s core=%d prio=%u run_us=%lu stack=%u", name,
                     core == tskNO_AFFINITY ? -1 : (int)core,
                     (unsigned)tasks[i].uxCurrentPriority, (unsigned long)tasks[i].ulRunTimeCounter,
                     (unsigned)tasks[i].usStackHighWaterMark);
        }
        ESP_LOGI(TAG, "tasks_total=%u us=%lld", (unsigned)count, (long long)now());
        free(tasks);
        return ESP_OK;
    }
    if (!strcmp(verb, "monitor")) {
        unsigned value;
        if (!args || sscanf(args, "%u", &value) != 1 || (value && value < 100) || value > 60000)
            return ESP_ERR_INVALID_ARG;
        monitor_ms = value;
        return ESP_OK;
    }
    if (!running)
        return ESP_ERR_INVALID_STATE;
    if (!strcmp(verb, "key")) {
        // "<id> key <link> NNNNNN": a one-shot passkey for the next pairing on that link; never logged.
        char *save2 = NULL;
        char *which = args ? strtok_r(args, " ", &save2) : NULL;
        char *digits = which ? strtok_r(NULL, "", &save2) : NULL;
        for (unsigned i = 0; i < LINKS && which && digits; ++i)
            if (!strcmp(which, NAME[i]) && strlen(digits) == 6 && strspn(digits, "0123456789") == 6) {
                links[i].passkey = strtoul(digits, NULL, 10);
                links[i].passkey_set = true;
                return ESP_OK;
            }
        return ESP_ERR_INVALID_ARG;
    }
    if (!strcmp(verb, "status"))
        return status();
    if (!strcmp(verb, "stat"))
        return statistics();
    if (!strcmp(verb, "clear")) {
        for (unsigned i = 0; i < LINKS; ++i)
            if (!args || !strcmp(args, NAME[i])) {
                memset(links[i].rx, 0, sizeof(links[i].rx));
                links[i].foreign = links[i].wrong_conn = links[i].unexpected_notify = links[i].wrong_link_access = 0;
            }
        return ESP_OK;
    }
    if (!strcmp(verb, "addr"))
        return new_address();
    if (!strcmp(verb, "iddist")) {
        // Whether the board distributes its identity (IRK and identity address) when pairing.
        if (!args || (strcmp(args, "0") && strcmp(args, "1")))
            return ESP_ERR_INVALID_ARG;
        ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | (args[0] == '1' ? BLE_SM_PAIR_KEY_DIST_ID : 0);
        ESP_LOGI(TAG, "iddist=%c", args[0]);
        return ESP_OK;
    }
    if (!strcmp(verb, "theirdist")) {
        // Whether the board asks peers for their identity (IRK). Without it the controller cannot
        // resolve a peer's private address to the identity of the peer's other link.
        if (!args || (strcmp(args, "0") && strcmp(args, "1")))
            return ESP_ERR_INVALID_ARG;
        ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | (args[0] == '1' ? BLE_SM_PAIR_KEY_DIST_ID : 0);
        ESP_LOGI(TAG, "theirdist=%c", args[0]);
        return ESP_OK;
    }
    if (!strcmp(verb, "params")) {
        char name[8];
        unsigned min, max, latency, timeout;
        if (!args || sscanf(args, "%7s %u %u %u %u", name, &min, &max, &latency, &timeout) != 5)
            return ESP_ERR_INVALID_ARG;
        for (unsigned i = 0; i < LINKS; ++i)
            if (!strcmp(name, NAME[i]) && links[i].conn != BLE_HS_CONN_HANDLE_NONE) {
                struct ble_gap_upd_params params = {.itvl_min = min, .itvl_max = max, .latency = latency,
                                                    .supervision_timeout = timeout};
                return ble_gap_update_params(links[i].conn, &params) ? ESP_FAIL : ESP_OK;
            }
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_ERR_NOT_SUPPORTED;
}

static void console(void *ctx) {
    char line[CMD_MAX];
    size_t used = 0;
    bool discard = false;
    for (;;) {
        if (running && now() > lease_deadline)
            radio(false, NULL);
        const int ch = fgetc(stdin);
        if (ch == EOF) {
            clearerr(stdin);
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            if (used && !discard) {
                line[used] = 0;
                const char *id = NULL;
                const esp_err_t err = console_command(line, &id);
                if (id)
                    ESP_LOGI(TAG, "done=%d id=%s", err, id);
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
    host_events = xEventGroupCreate();
    tokens = xSemaphoreCreateCounting(TOKENS, TOKENS);
    bool good = host_events && tokens;
    for (unsigned i = 0; i < LINKS && good; ++i) {
        links[i].conn = BLE_HS_CONN_HANDLE_NONE;
        links[i].ev = xEventGroupCreate();
        links[i].queue = xQueueCreate(2, CMD_MAX);
        good = links[i].ev && links[i].queue &&
               xTaskCreate(link_worker, i == OBD ? "ble_obd" : "ble_phone", 6144, &links[i], 3, &links[i].task) == pdPASS;
    }
    time_queue = xQueueCreate(2, CMD_MAX);
    good = good && time_queue && xTaskCreate(time_worker, "ble_ptime", 4096, NULL, 3, NULL) == pdPASS &&
           xTaskCreate(console, "ble_console", 4096, NULL, 3, NULL) == pdPASS &&
           xTaskCreate(monitor, "ble_monitor", 3072, NULL, 2, NULL) == pdPASS;
    if (!good)
        ESP_LOGE(TAG, "worker allocation failed");
    sample("boot");
}
