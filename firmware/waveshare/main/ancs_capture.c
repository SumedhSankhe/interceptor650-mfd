// Bench-only ANCS capture. See ancs_capture.h. Log grammar: firmware/waveshare/README.md, "ANCS capture (bench)".
//
// Design notes (docs/research/native-google-maps-ios/esp32-feasibility.md section 5):
//  - Discovery starts only after the link is encrypted and authenticated; ANCS is never assumed to exist.
//  - Data Source is subscribed before Notification Source.
//  - Two-stage fetch: every Added/Modified event requests AppIdentifier only; Title, Subtitle, Message,
//    MessageSize and Date are requested only when the AppIdentifier is allowlisted.
//  - One Control Point request is in flight at a time, from a bounded drop-oldest queue. Responses are parsed
//    as a stream (fragment boundaries are irrelevant), each attribute into a bounded buffer.
//  - Nothing here blocks the host task: log lines go through a message buffer to a separate task, and the large
//    buffers live in PSRAM, allocated at the first "ancs on" (so the off state costs no internal RAM).
//  - Never Perform Notification Action, never Get App Attributes, no incoming-call handling.
#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "ancs_capture.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/message_buffer.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"

#define ALLOW_MAX 5            // slot 0 is the default (com.google.Maps); four more can be added
#define ALLOW_LEN 64
#define QUEUE_MAX 16
#define ATTR_BUF 520           // Message is requested with a 512-byte limit
#define RX_CHUNK 256
#define LOG_BUFFER 8192
#define RESPONSE_TIMEOUT_MS 3000
#define RESYNC_QUIET_MS 250
#define MEM_PERIOD_MS 30000
#define RETRY_MS 2000
#define RETRY_SUBSCRIBE_MS 5000
#define MAX_ATTEMPTS 5
#define NO_UID 0xffffffffu

#define CMD_GET_NOTIFICATION_ATTRIBUTES 0
#define ATTR_APPID 0
#define ATTR_TITLE 1
#define ATTR_SUBTITLE 2
#define ATTR_MESSAGE 3
#define ATTR_MSGSIZE 4
#define ATTR_DATE 5

// ANCS 7905F431-B5CE-4E99-A40F-4B1E122D00D0 and its characteristics, little-endian.
static const ble_uuid128_t uuid_ancs = BLE_UUID128_INIT(0xd0, 0x00, 0x2d, 0x12, 0x1e, 0x4b, 0x0f, 0xa4, 0x99, 0x4e,
                                                        0xce, 0xb5, 0x31, 0xf4, 0x05, 0x79);
static const ble_uuid128_t uuid_ns = BLE_UUID128_INIT(0xbd, 0x1d, 0xa2, 0x99, 0xe6, 0x25, 0x58, 0x8c, 0xd9, 0x42,
                                                      0x01, 0x63, 0x0d, 0x12, 0xbf, 0x9f);
static const ble_uuid128_t uuid_cp = BLE_UUID128_INIT(0xd9, 0xd9, 0xaa, 0xfd, 0xbd, 0x9b, 0x21, 0x98, 0xa8, 0x49,
                                                      0xe1, 0x45, 0xf3, 0xd8, 0xd1, 0x69);
static const ble_uuid128_t uuid_ds = BLE_UUID128_INIT(0xfb, 0x7b, 0x7c, 0xce, 0x6a, 0xb3, 0x44, 0xbe, 0xb5, 0x4b,
                                                      0xd6, 0x24, 0xe9, 0xc6, 0xea, 0x22);

// ---- Log records. The host task formats nothing: it sends a record, the log task prints the line.

enum { L_STATE, L_NS, L_APP, L_ATTR, L_DROP, L_MEM, L_RX };
enum { D_QUEUE, D_TIMEOUT, D_OVERFLOW, D_MALFORMED, D_KINDS };
static const char *const drop_names[D_KINDS] = {"queue", "timeout", "overflow", "malformed"};
static const char *const attr_names[] = {"appid", "title", "subtitle", "message", "msgsize", "date"};

struct log_msg {
    uint8_t kind;
    uint8_t a, b, c;     // kind specific small fields
    uint32_t uid;        // NO_UID prints as "-"
    uint32_t n;
    uint32_t m[4];
    int64_t t_us;
    char what[16];
    char detail[24];
    uint16_t len;        // bytes of data following the record
};

struct queue_entry {
    uint32_t uid;
    uint8_t stage;       // 1 = AppIdentifier only, 2 = text attributes
};

enum { P_CMD, P_UID, P_ID, P_LEN, P_DATA };

struct request {
    bool active;
    uint32_t uid;
    uint8_t stage;
    uint8_t attr_ids[5];
    uint8_t attr_count;
    uint32_t seq;
    int64_t sent_us;
    uint16_t frags;
    uint16_t bytes;
};

struct parser {
    uint8_t state;
    uint8_t fixed[4];
    uint8_t fixed_used;
    uint8_t attr_index;
    uint8_t attr_id;
    uint16_t attr_len;
    uint16_t attr_got;
    uint16_t stored;
    bool truncated;
    uint32_t uid;
    bool uid_known;
    uint8_t app[ALLOW_LEN];  // AppIdentifier of the current stage-1 response
    uint16_t app_len;
    bool app_seen;
};

// Large state, in PSRAM, allocated at the first "ancs on".
struct ctx {
    uint8_t rx[RX_CHUNK];
    uint8_t attr[ATTR_BUF];
    uint8_t scratch[sizeof(struct log_msg) + ATTR_BUF];
    uint8_t logrx[sizeof(struct log_msg) + ATTR_BUF];
    uint8_t log_storage[LOG_BUFFER];
    struct queue_entry queue[QUEUE_MAX];
};

static struct ctx *ctx;
static MessageBufferHandle_t log_buffer;
static StaticMessageBuffer_t log_buffer_struct;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

// Allowlist: written by the console task, read by the host task, under `lock`.
static char allow[ALLOW_MAX][ALLOW_LEN] = {"com.google.Maps"};

// Host-task state.
static uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
static bool enabled, want_enabled, secured, discovered, subscribed, discarding;
// True while an ANCS discovery procedure is in flight. Discovery starts only while the CTS client is idle:
// two concurrent discover-by-UUID procedures on one link crossed their responses on the first bench run
// (CTS was handed the ANCS handle range), so the procedures are serialized.
static bool discovering, subscribing;
#ifdef MFD_PHONE_LINK
#include "phone_link.h"
#endif
bool cts_client_busy(void);   // cts_bench.c
void cts_on_ancs_idle(void);  // cts_bench.c: runs a CTS read held back during ANCS setup
static uint16_t svc_start, svc_end, ns_val, ns_end, cp_val, ds_val, ds_end, ns_cccd, ds_cccd;
static uint16_t last_def; // def handle of the previous characteristic seen in discovery
static uint8_t last_chr;  // 0 none, 1 ns, 2 cp, 3 ds
static unsigned attempts, subscribe_tries;
static uint32_t drops[D_KINDS];
static struct request req;
static struct parser parser;
static unsigned q_head, q_count;
static bool burst_logged;
static uint32_t seq_counter;
static uint32_t events_seen;

static struct ble_npl_callout resp_timer, resync_timer, retry_timer, mem_timer;
static struct ble_npl_event apply_event;
static enum { R_NONE, R_DISCOVER, R_SUBSCRIBE } retry_action;

static void pump(void);
static void start_discovery(void);
static void subscribe(void);

// ---- Logging.

static void log_send(struct log_msg *m, const uint8_t *data, size_t len) {
    if (!log_buffer)
        return;
    if (len > ATTR_BUF)
        len = ATTR_BUF;
    m->len = (uint16_t)len;
    memcpy(ctx->scratch, m, sizeof(*m));
    if (len)
        memcpy(ctx->scratch + sizeof(*m), data, len);
    if (xMessageBufferSend(log_buffer, ctx->scratch, sizeof(*m) + len, 0) == 0)
        ++drops[D_OVERFLOW]; // the log task is behind: the record is lost and counted
}

static void log_base(struct log_msg *m, int kind) {
    memset(m, 0, sizeof(*m));
    m->kind = (uint8_t)kind;
    m->t_us = esp_timer_get_time();
    m->uid = NO_UID;
}

static void log_state(const char *what, const char *detail) {
    struct log_msg m;
    log_base(&m, L_STATE);
    snprintf(m.what, sizeof(m.what), "%s", what);
    snprintf(m.detail, sizeof(m.detail), "%s", detail);
    log_send(&m, NULL, 0);
}

static void log_state_num(const char *what, const char *prefix, int value) {
    char detail[24];
    snprintf(detail, sizeof(detail), "%s%d", prefix, value);
    log_state(what, detail);
}

static void log_drop(int kind, uint32_t uid) {
    ++drops[kind];
    struct log_msg m;
    log_base(&m, L_DROP);
    m.a = (uint8_t)kind;
    m.uid = uid;
    m.n = drops[kind];
    log_send(&m, NULL, 0);
}

static void log_mem(const char *phase) {
    struct log_msg m;
    log_base(&m, L_MEM);
    snprintf(m.detail, sizeof(m.detail), "%s", phase);
    m.m[0] = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    m.m[1] = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    m.m[2] = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    m.m[3] = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    log_send(&m, NULL, 0);
}

static void print_uid(uint32_t uid) {
    if (uid == NO_UID)
        printf(" uid=-");
    else
        printf(" uid=%" PRIu32, uid);
}

static void log_task(void *param) {
    static const char digits[] = "0123456789abcdef";
    for (;;) {
        const size_t size = xMessageBufferReceive(log_buffer, ctx->logrx, sizeof(ctx->logrx), portMAX_DELAY);
        if (size < sizeof(struct log_msg))
            continue;
        struct log_msg m;
        memcpy(&m, ctx->logrx, sizeof(m));
        const uint8_t *data = ctx->logrx + sizeof(m);
        if (m.len > size - sizeof(m))
            m.len = (uint16_t)(size - sizeof(m));
        flockfile(stdout); // one line, never spliced by other tasks' logging
        switch (m.kind) {
        case L_STATE:
            printf("ANCS state t_us=%lld what=%s detail=%s\n", (long long)m.t_us, m.what, m.detail);
            break;
        case L_NS:
            printf("ANCS ns t_us=%lld ev=%s flags=0x%02x cat=%u count=%u", (long long)m.t_us,
                   m.a == 0 ? "added" : m.a == 1 ? "modified" : "removed", m.b, m.c, (unsigned)m.n);
            print_uid(m.uid);
            printf("\n");
            break;
        case L_APP:
            printf("ANCS app t_us=%lld", (long long)m.t_us);
            print_uid(m.uid);
            printf(" app=");
            for (uint16_t i = 0; i < m.len; ++i) { // bundle identifiers only: anything else prints as '?'
                const char ch = (char)data[i];
                putchar(isalnum((unsigned char)ch) || ch == '.' || ch == '-' || ch == '_' ? ch : '?');
            }
            printf(" allowed=%u\n", m.a);
            break;
        case L_ATTR: {
            printf("ANCS attr t_us=%lld", (long long)m.t_us);
            print_uid(m.uid);
            printf(" id=%s len=%u hex=", attr_names[m.a], m.len);
            char chunk[129];
            for (uint16_t i = 0; i < m.len;) {
                size_t k = 0;
                for (; i < m.len && k + 2 < sizeof(chunk); ++i) {
                    chunk[k++] = digits[data[i] >> 4];
                    chunk[k++] = digits[data[i] & 15];
                }
                fwrite(chunk, 1, k, stdout);
            }
            printf("\n");
            break;
        }
        case L_DROP:
            printf("ANCS drop t_us=%lld what=%s", (long long)m.t_us, drop_names[m.a]);
            print_uid(m.uid);
            printf(" count=%u\n", (unsigned)m.n);
            break;
        case L_MEM:
            printf("ANCS mem t_us=%lld phase=%s free_int=%u largest_int=%u min_int=%u free_psram=%u\n",
                   (long long)m.t_us, m.detail, (unsigned)m.m[0], (unsigned)m.m[1], (unsigned)m.m[2],
                   (unsigned)m.m[3]);
            break;
        case L_RX:
            printf("ANCS rx t_us=%lld", (long long)m.t_us);
            print_uid(m.uid);
            printf(" stage=%u frags=%u bytes=%u latency_us=%u\n", m.a, (unsigned)m.m[0], (unsigned)m.m[1],
                   (unsigned)m.m[2]);
            break;
        }
        funlockfile(stdout);
    }
}

// ---- Allowlist.

static bool is_allowed(const uint8_t *id, size_t length) {
    bool match = false;
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < ALLOW_MAX; ++i)
        if (allow[i][0] && strlen(allow[i]) == length && memcmp(allow[i], id, length) == 0)
            match = true;
    portEXIT_CRITICAL(&lock);
    return match;
}

// ---- Request queue (host task only).

static void enqueue(uint32_t uid, uint8_t stage) {
    if (q_count == QUEUE_MAX) { // drop the oldest, never block
        log_drop(D_QUEUE, ctx->queue[q_head].uid);
        q_head = (q_head + 1) % QUEUE_MAX;
        --q_count;
    }
    ctx->queue[(q_head + q_count) % QUEUE_MAX] = (struct queue_entry){.uid = uid, .stage = stage};
    ++q_count;
    if (q_count > QUEUE_MAX / 2 && !burst_logged) {
        burst_logged = true;
        log_mem("burst");
    }
}

static void request_done(void) {
    req.active = false;
    ble_npl_callout_stop(&resp_timer);
    if (q_count <= QUEUE_MAX / 4)
        burst_logged = false;
    pump();
}

static void begin_discard(void) {
    discarding = true; // fragments of a response we cannot delimit: wait for a quiet period
    ble_npl_callout_reset(&resync_timer, ble_npl_time_ms_to_ticks32(RESYNC_QUIET_MS));
}

static void on_resync(struct ble_npl_event *ev) {
    discarding = false;
    pump();
}

static void on_response_timeout(struct ble_npl_event *ev) {
    if (!req.active)
        return;
    log_drop(D_TIMEOUT, req.uid);
    begin_discard(); // a late response must not be taken for the next one
    request_done();
}

static int att_code(int status) {
    return status >= BLE_HS_ERR_ATT_BASE && status < BLE_HS_ERR_ATT_BASE + 0x100 ? status - BLE_HS_ERR_ATT_BASE : -1;
}

static bool att_is_denied(int att) {
    return att == BLE_ATT_ERR_INSUFFICIENT_AUTHEN || att == BLE_ATT_ERR_INSUFFICIENT_AUTHOR ||
           att == BLE_ATT_ERR_INSUFFICIENT_ENC;
}

static int on_cp_written(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (error->status == 0 || !req.active || (uint32_t)(uintptr_t)arg != req.seq)
        return 0;
    const int att = att_code(error->status);
    if (att_is_denied(att))
        log_state_num("denied", "cp-att-", att);
    else if (att >= 0)
        log_state_num("error", "cp-att-", att); // 0xA2: the notification is already gone
    else
        log_state_num("error", "cp-status-", error->status);
    request_done();
    return 0;
}

static void send_request(uint32_t uid, uint8_t stage) {
    uint8_t cmd[16];
    size_t n = 0;
    cmd[n++] = CMD_GET_NOTIFICATION_ATTRIBUTES;
    for (int i = 0; i < 4; ++i)
        cmd[n++] = (uint8_t)(uid >> (8 * i));
    memset(&req, 0, sizeof(req));
    req.uid = uid;
    req.stage = stage;
    if (stage == 1) {
        cmd[n++] = ATTR_APPID;
        req.attr_ids[req.attr_count++] = ATTR_APPID;
    } else {
        static const struct { uint8_t id; uint16_t max; } text[] = {{ATTR_TITLE, 256}, {ATTR_SUBTITLE, 128},
                                                                    {ATTR_MESSAGE, 512}};
        for (unsigned i = 0; i < 3; ++i) {
            cmd[n++] = text[i].id;
            cmd[n++] = (uint8_t)(text[i].max & 0xff);
            cmd[n++] = (uint8_t)(text[i].max >> 8);
            req.attr_ids[req.attr_count++] = text[i].id;
        }
        cmd[n++] = ATTR_MSGSIZE;
        req.attr_ids[req.attr_count++] = ATTR_MSGSIZE;
        cmd[n++] = ATTR_DATE;
        req.attr_ids[req.attr_count++] = ATTR_DATE;
    }
    req.seq = ++seq_counter;
    req.sent_us = esp_timer_get_time();
    req.active = true;
    memset(&parser, 0, sizeof(parser));
    parser.state = P_CMD;
    const int rc = ble_gattc_write_flat(conn, cp_val, cmd, (uint16_t)n, on_cp_written, (void *)(uintptr_t)req.seq);
    if (rc) {
        log_state_num("error", "cp-rc-", rc);
        req.active = false;
        return;
    }
    ble_npl_callout_reset(&resp_timer, ble_npl_time_ms_to_ticks32(RESPONSE_TIMEOUT_MS));
}

static void pump(void) {
    while (enabled && subscribed && !req.active && !discarding && q_count && conn != BLE_HS_CONN_HANDLE_NONE) {
        const struct queue_entry entry = ctx->queue[q_head];
        q_head = (q_head + 1) % QUEUE_MAX;
        --q_count;
        send_request(entry.uid, entry.stage); // on a failed write req.active stays false: take the next
    }
    if (q_count <= QUEUE_MAX / 4)
        burst_logged = false;
}

// ---- Data Source parser (streaming; fragment boundaries do not matter).

static void abort_malformed(void) {
    log_drop(D_MALFORMED, req.active ? req.uid : NO_UID);
    memset(&parser, 0, sizeof(parser));
    begin_discard();
    if (req.active)
        request_done();
}

static void finish_attribute(void) {
    const uint8_t id = parser.attr_id;
    if (req.stage == 1 && id == ATTR_APPID) {
        size_t length = parser.stored;
        while (length && ctx->attr[length - 1] == 0)
            --length;
        parser.app_len = (uint16_t)(length < sizeof(parser.app) ? length : sizeof(parser.app));
        memcpy(parser.app, ctx->attr, parser.app_len);
        parser.app_seen = true;
    } else if (req.stage == 2) {
        struct log_msg m;
        log_base(&m, L_ATTR);
        m.a = id;
        m.uid = req.uid;
        log_send(&m, ctx->attr, parser.stored);
    }
}

static void finish_response(void) {
    if (req.stage == 1) {
        // Allowlist decision on the AppIdentifier alone; nothing else was fetched for other apps.
        const bool allowed = parser.app_seen && parser.app_len && is_allowed(parser.app, parser.app_len);
        struct log_msg m;
        log_base(&m, L_APP);
        m.uid = req.uid;
        m.a = allowed;
        log_send(&m, parser.app, parser.app_len);
        if (allowed)
            enqueue(req.uid, 2);
    }
    struct log_msg m;
    log_base(&m, L_RX);
    m.a = req.stage;
    m.uid = req.uid;
    m.m[0] = req.frags;
    m.m[1] = req.bytes;
    m.m[2] = (uint32_t)(m.t_us - req.sent_us);
    log_send(&m, NULL, 0);
    memset(&parser, 0, sizeof(parser));
    request_done();
}

static void parse_byte(uint8_t b) {
    switch (parser.state) {
    case P_CMD:
        if (b != CMD_GET_NOTIFICATION_ATTRIBUTES) {
            abort_malformed();
            return;
        }
        parser.state = P_UID;
        parser.fixed_used = 0;
        return;
    case P_UID:
        parser.fixed[parser.fixed_used++] = b;
        if (parser.fixed_used < 4)
            return;
        parser.uid = (uint32_t)parser.fixed[0] | (uint32_t)parser.fixed[1] << 8 | (uint32_t)parser.fixed[2] << 16 |
                     (uint32_t)parser.fixed[3] << 24;
        if (parser.uid != req.uid) {
            abort_malformed();
            return;
        }
        parser.state = P_ID;
        return;
    case P_ID:
        if (parser.attr_index >= req.attr_count || b != req.attr_ids[parser.attr_index]) {
            abort_malformed();
            return;
        }
        parser.attr_id = b;
        parser.fixed_used = 0;
        parser.state = P_LEN;
        return;
    case P_LEN:
        parser.fixed[parser.fixed_used++] = b;
        if (parser.fixed_used < 2)
            return;
        parser.attr_len = (uint16_t)(parser.fixed[0] | parser.fixed[1] << 8);
        parser.attr_got = parser.stored = 0;
        parser.truncated = false;
        if (parser.attr_len == 0) {
            finish_attribute();
            ++parser.attr_index;
            if (parser.attr_index == req.attr_count)
                finish_response();
            else
                parser.state = P_ID;
        } else {
            parser.state = P_DATA;
        }
        return;
    case P_DATA:
        if (parser.stored < ATTR_BUF) {
            ctx->attr[parser.stored++] = b;
        } else if (!parser.truncated) {
            parser.truncated = true; // keep consuming the declared length, keep the prefix
            log_drop(D_OVERFLOW, req.uid);
        }
        if (++parser.attr_got < parser.attr_len)
            return;
        finish_attribute();
        ++parser.attr_index;
        if (parser.attr_index == req.attr_count)
            finish_response();
        else
            parser.state = P_ID;
        return;
    }
}

static void on_data_source(struct os_mbuf *om) {
    const uint16_t total = OS_MBUF_PKTLEN(om);
    if (discarding) {
        ble_npl_callout_reset(&resync_timer, ble_npl_time_ms_to_ticks32(RESYNC_QUIET_MS));
        return;
    }
    if (!req.active) { // a response nobody asked for
        log_drop(D_MALFORMED, NO_UID);
        begin_discard();
        return;
    }
    ++req.frags;
    req.bytes = (uint16_t)(req.bytes + total);
    for (uint16_t offset = 0; offset < total && req.active && !discarding;) {
        const uint16_t chunk = total - offset < RX_CHUNK ? total - offset : RX_CHUNK;
        if (os_mbuf_copydata(om, offset, chunk, ctx->rx) != 0) {
            abort_malformed();
            return;
        }
        for (uint16_t i = 0; i < chunk && req.active && !discarding; ++i)
            parse_byte(ctx->rx[i]);
        offset = (uint16_t)(offset + chunk);
    }
}

static void on_notification_source(struct os_mbuf *om) {
    uint8_t b[8];
    if (OS_MBUF_PKTLEN(om) != sizeof(b) || os_mbuf_copydata(om, 0, sizeof(b), b) != 0) {
        log_drop(D_MALFORMED, NO_UID);
        return;
    }
    const uint32_t uid = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    if (b[0] > 2) {
        log_drop(D_MALFORMED, uid);
        return;
    }
    ++events_seen;
    struct log_msg m;
    log_base(&m, L_NS);
    m.a = b[0];
    m.b = b[1]; // EventFlags: 0x01 silent, 0x02 important, 0x04 pre-existing, 0x08 positive, 0x10 negative action
    m.c = b[2];
    m.n = b[3];
    m.uid = uid;
    log_send(&m, NULL, 0);
    if (b[0] != 2) { // a removed notification cannot be fetched
        enqueue(uid, 1); // AppIdentifier only; text follows only for allowlisted apps
        pump();
    }
}

// ---- Discovery and subscription (host task).

static void schedule_retry(int action, unsigned ms) {
    retry_action = action;
    ble_npl_callout_reset(&retry_timer, ble_npl_time_ms_to_ticks32(ms));
}

static void on_retry(struct ble_npl_event *ev) {
    const int action = retry_action;
    retry_action = R_NONE;
    if (action == R_DISCOVER)
        start_discovery();
    else if (action == R_SUBSCRIBE)
        subscribe();
}

static void clear_handles(void) {
    svc_start = svc_end = ns_val = ns_end = cp_val = ds_val = ds_end = ns_cccd = ds_cccd = 0;
    last_def = 0;
    last_chr = 0;
}

static void clear_session(void) {
    ble_npl_callout_stop(&resp_timer);
    ble_npl_callout_stop(&resync_timer);
    ble_npl_callout_stop(&retry_timer);
    ble_npl_callout_stop(&mem_timer);
    retry_action = R_NONE;
    discovered = subscribed = discarding = discovering = subscribing = false;
    req.active = false;
    q_head = q_count = 0;
    burst_logged = false;
    memset(&parser, 0, sizeof(parser));
    clear_handles();
}

static void on_mem_timer(struct ble_npl_event *ev) {
    if (enabled && subscribed) {
        log_mem("periodic");
        ble_npl_callout_reset(&mem_timer, ble_npl_time_ms_to_ticks32(MEM_PERIOD_MS));
    }
}

static int on_cccd_written(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    const bool is_ns = arg != NULL;
    if (!enabled || c != conn)
        return 0;
    if (error->status != 0) {
        const int att = att_code(error->status);
        char detail[24];
        snprintf(detail, sizeof(detail), "%s-att-%d", is_ns ? "ns" : "ds", att);
        // iOS asks the user for notification-sharing permission when ANCS is first accessed.
        log_state(att_is_denied(att) ? "denied" : "error", detail);
        subscribing = false;
        cts_on_ancs_idle();
        if (++subscribe_tries < 4)
            schedule_retry(R_SUBSCRIBE, RETRY_SUBSCRIBE_MS);
        return 0;
    }
    if (!is_ns) {
        static const uint8_t notify[] = {0x01, 0x00};
        if (ble_gattc_write_flat(conn, ns_cccd, notify, sizeof(notify), on_cccd_written, (void *)1) != 0)
            log_state("error", "ns-cccd-start");
        return 0;
    }
    subscribed = true;
    subscribing = false;
    subscribe_tries = 0;
    cts_on_ancs_idle();
    log_state("subscribed", "ds+ns");
    log_mem("subscribed");
    ble_npl_callout_reset(&mem_timer, ble_npl_time_ms_to_ticks32(MEM_PERIOD_MS));
    return 0;
}

static void subscribe(void) {
    if (!enabled || conn == BLE_HS_CONN_HANDLE_NONE || !discovered)
        return;
    static const uint8_t notify[] = {0x01, 0x00};
    // Data Source first, so no response can be missed once Notification Source events start.
    subscribing = true;
    if (ble_gattc_write_flat(conn, ds_cccd, notify, sizeof(notify), on_cccd_written, NULL) != 0) {
        subscribing = false;
        log_state("error", "ds-cccd-start");
        cts_on_ancs_idle();
    }
}

static void discovery_finished(void) {
    discovering = false;
    if (!ns_val || !cp_val || !ds_val || !ns_cccd || !ds_cccd) {
        char detail[40];
        snprintf(detail, sizeof(detail), "inc%u.%u.%u.%u.%u", ns_val, cp_val, ds_val, ns_cccd, ds_cccd);
        log_state("error", detail);
        cts_on_ancs_idle();
        return;
    }
    discovered = true;
    log_state("discovered", "ok");
    log_mem("discovered");
    subscribe_tries = 0;
    subscribe();
}

static int on_ds_dsc(uint16_t c, const struct ble_gatt_error *error, uint16_t chr, const struct ble_gatt_dsc *dsc,
                     void *arg) {
    if (error->status == 0 && dsc) {
        if (ble_uuid_u16(&dsc->uuid.u) == 0x2902)
            ds_cccd = dsc->handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE)
        log_state_num("error", "dsd-st-", error->status);
    discovery_finished();
    return 0;
}

static int on_ns_dsc(uint16_t c, const struct ble_gatt_error *error, uint16_t chr, const struct ble_gatt_dsc *dsc,
                     void *arg) {
    if (error->status == 0 && dsc) {
        if (ble_uuid_u16(&dsc->uuid.u) == 0x2902)
            ns_cccd = dsc->handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE)
        log_state_num("error", "nsd-st-", error->status);
    if (ds_val < ds_end && ble_gattc_disc_all_dscs(conn, ds_val, ds_end, on_ds_dsc, NULL) == 0)
        return 0;
    discovery_finished();
    return 0;
}

static int on_chr(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg) {
    if (error->status == 0 && chr) {
        // Characteristics arrive in handle order: the previous one ends just before this declaration.
        if (last_chr == 1)
            ns_end = chr->def_handle - 1;
        else if (last_chr == 3)
            ds_end = chr->def_handle - 1;
        last_chr = 0;
        if (ble_uuid_cmp(&chr->uuid.u, &uuid_ns.u) == 0) {
            ns_val = chr->val_handle;
            last_chr = 1;
        } else if (ble_uuid_cmp(&chr->uuid.u, &uuid_cp.u) == 0) {
            cp_val = chr->val_handle;
            last_chr = 2;
        } else if (ble_uuid_cmp(&chr->uuid.u, &uuid_ds.u) == 0) {
            ds_val = chr->val_handle;
            last_chr = 3;
        }
        return 0;
    }
    if (error->status != BLE_HS_EDONE)
        log_state_num("error", "chr-st-", error->status);
    if (!ns_end && ns_val)
        ns_end = svc_end;
    if (!ds_end && ds_val)
        ds_end = svc_end;
    if (ns_val && ns_val < ns_end && ble_gattc_disc_all_dscs(conn, ns_val, ns_end, on_ns_dsc, NULL) == 0)
        return 0;
    discovery_finished();
    return 0;
}

static int on_svc(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg) {
    if (error->status == 0 && svc) {
        svc_start = svc->start_handle;
        svc_end = svc->end_handle;
        return 0;
    }
    if (!enabled || c != conn) {
        discovering = false;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !svc_start) {
        discovering = false;
        cts_on_ancs_idle();
        const int att = att_code(error->status);
        if (att_is_denied(att)) {
            log_state_num("denied", "disc-att-", att);
        } else {
            // ANCS may appear later (the user shares notifications, or Service Changed): never assume it.
            log_state("unavailable", att >= 0 ? "disc-att-error" : "service-absent");
        }
        if (attempts < MAX_ATTEMPTS)
            schedule_retry(R_DISCOVER, RETRY_MS);
        return 0;
    }
    if (ble_gattc_disc_all_chrs(conn, svc_start, svc_end, on_chr, NULL) != 0) {
        discovering = false;
        log_state("error", "chr-discovery-start");
    }
    return 0;
}

static void start_discovery(void) {
    if (!enabled || !secured || conn == BLE_HS_CONN_HANDLE_NONE || discovered || discovering)
        return;
    if (cts_client_busy())
        return; // ancs_on_phone_idle() starts it when the CTS client finishes
#ifdef MFD_PHONE_LINK
    if (phone_link_busy())
        return; // the pod's own discovery ends with ancs_on_phone_idle()
#endif
    clear_handles();
    ++attempts;
    discovering = true;
    if (ble_gattc_disc_svc_by_uuid(conn, &uuid_ancs.u, on_svc, NULL) != 0) {
        discovering = false;
        log_state("error", "svc-discovery-start");
    }
}

bool ancs_setup_busy(void) { return discovering || subscribing; }

void ancs_on_phone_idle(void) {
    if (enabled && secured && !discovered && !discovering && retry_action == R_NONE)
        start_discovery();
}

// ---- Console-initiated state changes, applied in the host task.

static void write_unsubscribe(uint16_t cccd) {
    static const uint8_t off[] = {0x00, 0x00};
    if (cccd)
        ble_gattc_write_flat(conn, cccd, off, sizeof(off), NULL, NULL);
}

static void on_apply(struct ble_npl_event *ev) {
    const bool want = want_enabled;
    if (want == enabled)
        return;
    enabled = want;
    if (enabled) {
        log_state("enabled", "console");
        attempts = 0;
        start_discovery();
    } else {
        if (conn != BLE_HS_CONN_HANDLE_NONE && subscribed) { // only the two CCCDs are written
            write_unsubscribe(ns_cccd);
            write_unsubscribe(ds_cccd);
        }
        clear_session();
        log_state("disabled", "console");
    }
}

// ---- Entry points.

void ancs_init(void) {
    struct ble_npl_eventq *queue = nimble_port_get_dflt_eventq();
    ble_npl_callout_init(&resp_timer, queue, on_response_timeout, NULL);
    ble_npl_callout_init(&resync_timer, queue, on_resync, NULL);
    ble_npl_callout_init(&retry_timer, queue, on_retry, NULL);
    ble_npl_callout_init(&mem_timer, queue, on_mem_timer, NULL);
    ble_npl_event_init(&apply_event, on_apply, NULL);
}

void ancs_on_connect(uint16_t conn_handle) {
    conn = conn_handle;
    secured = false;
    clear_session();
}

void ancs_on_disconnect(void) {
    const bool was = enabled && (discovered || subscribed);
    conn = BLE_HS_CONN_HANDLE_NONE;
    secured = false;
    clear_session();
    if (was)
        log_state("unavailable", "link-lost"); // phone-link loss for navigation
}

void ancs_on_secured(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE)
        return;
    secured = true;
    if (enabled && !discovered) {
        attempts = 0;
        start_discovery();
    }
}

void ancs_on_service_changed(void) {
    if (!enabled)
        return;
    const bool was = discovered;
    clear_session();
    log_state("service-changed", was ? "was-available" : "was-unavailable");
    if (was)
        log_state("unavailable", "rediscovering"); // guidance must not stay current across this
    attempts = 0;
    schedule_retry(R_DISCOVER, 1000); // after the CTS rediscovery
}

bool ancs_on_notify(const struct ble_gap_event *event) {
    if (!enabled || !ctx)
        return false;
    const uint16_t handle = event->notify_rx.attr_handle;
    if (subscribed && handle == ns_val && ns_val) {
        on_notification_source(event->notify_rx.om);
        return true;
    }
    if (handle == ds_val && ds_val) {
        on_data_source(event->notify_rx.om);
        return true;
    }
    return false;
}

bool ancs_available(void) { return enabled && discovered && subscribed; }

static bool valid_bundle(const char *id) {
    const size_t length = strlen(id);
    if (!length || length >= ALLOW_LEN)
        return false;
    for (size_t i = 0; i < length; ++i)
        if (!isalnum((unsigned char)id[i]) && id[i] != '.' && id[i] != '-' && id[i] != '_')
            return false;
    return true;
}

static void print_config(void) {
    flockfile(stdout);
    printf("ANCS config t_us=%lld allow=", (long long)esp_timer_get_time());
    portENTER_CRITICAL(&lock);
    char copy[ALLOW_MAX][ALLOW_LEN];
    memcpy(copy, allow, sizeof(copy));
    portEXIT_CRITICAL(&lock);
    bool first = true;
    for (int i = 0; i < ALLOW_MAX; ++i)
        if (copy[i][0]) {
            printf("%s%s", first ? "" : ",", copy[i]);
            first = false;
        }
    printf("\n");
    funlockfile(stdout);
}

static esp_err_t allocate(void) {
    if (ctx)
        return ESP_OK;
    struct ctx *created = heap_caps_calloc(1, sizeof(*created), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!created)
        return ESP_ERR_NO_MEM;
    ctx = created;
    log_buffer = xMessageBufferCreateStatic(LOG_BUFFER, ctx->log_storage, &log_buffer_struct);
    if (!log_buffer || xTaskCreate(log_task, "ancs_log", 3584, NULL, 1, NULL) != pdPASS) {
        log_buffer = NULL;
        heap_caps_free(ctx);
        ctx = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t ancs_command(const char *argument) {
    if (!argument)
        return ESP_ERR_INVALID_ARG;
    if (!strcmp(argument, "on") || !strcmp(argument, "off")) {
        const bool on = argument[1] == 'n';
        if (!on && !ctx) {
            printf("ANCS state t_us=%lld what=disabled detail=already-off\n", (long long)esp_timer_get_time());
            return ESP_OK;
        }
        const esp_err_t err = allocate();
        if (err != ESP_OK) {
            printf("ANCS state t_us=%lld what=error detail=no-mem\n", (long long)esp_timer_get_time());
            return err;
        }
        want_enabled = on;
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &apply_event);
        return ESP_OK;
    }
    if (!strcmp(argument, "status")) {
        multi_heap_info_t in;
        heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        printf("ANCS status t_us=%lld enabled=%d link=%d secured=%d discovered=%d subscribed=%d queue=%u "
               "ns_events=%" PRIu32 " drop_queue=%" PRIu32 " drop_timeout=%" PRIu32 " drop_overflow=%" PRIu32
               " drop_malformed=%" PRIu32 " free_int=%u\n",
               (long long)esp_timer_get_time(), enabled, conn != BLE_HS_CONN_HANDLE_NONE, secured, discovered,
               subscribed, q_count, events_seen, drops[D_QUEUE], drops[D_TIMEOUT], drops[D_OVERFLOW],
               drops[D_MALFORMED], (unsigned)in.total_free_bytes);
        print_config();
        return ESP_OK;
    }
    if (!strncmp(argument, "allow ", 6)) {
        const char *id = argument + 6;
        if (!valid_bundle(id))
            return ESP_ERR_INVALID_ARG;
        esp_err_t err = ESP_ERR_NO_MEM;
        portENTER_CRITICAL(&lock);
        for (int i = 0; i < ALLOW_MAX; ++i)
            if (!strcmp(allow[i], id)) {
                err = ESP_OK;
                break;
            }
        if (err != ESP_OK)
            for (int i = 1; i < ALLOW_MAX; ++i)
                if (!allow[i][0]) {
                    snprintf(allow[i], ALLOW_LEN, "%s", id);
                    err = ESP_OK;
                    break;
                }
        portEXIT_CRITICAL(&lock);
        print_config();
        return err;
    }
    if (!strcmp(argument, "clear")) {
        portENTER_CRITICAL(&lock);
        for (int i = 1; i < ALLOW_MAX; ++i)
            allow[i][0] = '\0'; // the default entry stays
        portEXIT_CRITICAL(&lock);
        print_config();
        return ESP_OK;
    }
    return ESP_ERR_INVALID_ARG;
}
