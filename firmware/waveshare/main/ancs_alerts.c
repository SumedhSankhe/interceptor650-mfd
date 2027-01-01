// ANCS client for the phone alerts (docs/research/phone-alerts.md). Built only with -DMFD_PHONE_ALERTS=ON; it replaces
// the bench capture (ancs_capture.c) in the image. Discovery and subscription are the capture's, proven on the bench
// (docs/verification/phone/ancs.md); what changes is what is asked of the phone and what is kept.
//
//  - It starts by itself once the phone link is encrypted and authenticated: no console command, nothing to enable.
//  - Notification Source events are decided by mfd_ancs_event_action() (mfd/phone_alert_text.h): PreExisting events,
//    the backlog iOS resends on every reconnect, are skipped before any request; Modified events and call
//    categories other than IncomingCall are ignored; an IncomingCall (any app) is fetched as a call; Removed clears a
//    matching message or call alert.
//  - Two requests per new notification, one in flight at a time, from a bounded drop-oldest queue of 8: the
//    AppIdentifier, then, only for an allowlisted app (any app, for a call: mfd_alert_call_app_from_bundle), the Title
//    (at most 64 bytes). The Message and Subtitle are never
//    requested. Responses are parsed as a stream, so fragment boundaries do not matter.
//  - The Title is cleaned (mfd_alert_clean_title: directional marks, emoji and accents) and queued for the face. The
//    sender name is personal data and is never printed; the log lines carry the app, the UID and lengths only.
//  - GATT stays serialized with CTS and the Tripper pod discovery exactly as the capture does it: discovery starts only
//    while the CTS client is idle, and cts_on_ancs_idle() hands the link back.
//  - Memory: static, about 0.6 KB, internal RAM. No heap, no PSRAM, no log task.
//
// Threading: every ancs_on_* call and every callback runs in the NimBLE host task. ancs_alerts_pop() runs in the LVGL
// task and shares only the inbox, under a spin lock.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "ancs_alerts.h"
#include "phone_gatt.h"
#include "ancs_capture.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"

#define TITLE_MAX 64          // the longest Title requested, in bytes
#define APP_BUF 64            // AppIdentifier kept; a longer one cannot be an allowlisted app
#define ATTR_BUF 72
#define RX_CHUNK 32
#define INBOX_MAX 4
#define RESPONSE_TIMEOUT_MS 3000
#define RESYNC_QUIET_MS 250
#define RETRY_MS 2000
#define RETRY_SUBSCRIBE_MS 5000
#define MAX_ATTEMPTS 5
#define SUBSCRIBE_TRIES 4

#define CMD_GET_NOTIFICATION_ATTRIBUTES 0
#define ATTR_APPID 0
#define ATTR_TITLE 1

// ANCS 7905F431-B5CE-4E99-A40F-4B1E122D00D0 and its characteristics, little-endian.
static const ble_uuid128_t uuid_ancs = BLE_UUID128_INIT(0xd0, 0x00, 0x2d, 0x12, 0x1e, 0x4b, 0x0f, 0xa4, 0x99, 0x4e,
                                                        0xce, 0xb5, 0x31, 0xf4, 0x05, 0x79);
static const ble_uuid128_t uuid_ns = BLE_UUID128_INIT(0xbd, 0x1d, 0xa2, 0x99, 0xe6, 0x25, 0x58, 0x8c, 0xd9, 0x42,
                                                      0x01, 0x63, 0x0d, 0x12, 0xbf, 0x9f);
static const ble_uuid128_t uuid_cp = BLE_UUID128_INIT(0xd9, 0xd9, 0xaa, 0xfd, 0xbd, 0x9b, 0x21, 0x98, 0xa8, 0x49,
                                                      0xe1, 0x45, 0xf3, 0xd8, 0xd1, 0x69);
static const ble_uuid128_t uuid_ds = BLE_UUID128_INIT(0xfb, 0x7b, 0x7c, 0xce, 0x6a, 0xb3, 0x44, 0xbe, 0xb5, 0x4b,
                                                      0xd6, 0x24, 0xe9, 0xc6, 0xea, 0x22);

enum { P_CMD, P_UID, P_ID, P_LEN, P_DATA };

struct request {
    bool active;
    bool cancelled;      // the notification was removed while this request was out: parse, do not post
    bool call;           // an IncomingCall (category 1), not a message
    uint32_t uid;
    uint8_t stage;       // 1 = AppIdentifier, 2 = Title
    uint8_t app;         // stage 2: the app found by stage 1
    uint8_t attr_id;     // the one attribute asked for
    uint32_t seq;
};

struct parser {
    uint8_t state;
    uint8_t fixed[4];
    uint8_t fixed_used;
    uint8_t attr_count;  // attributes finished (one is asked for)
    uint16_t attr_len;
    uint16_t attr_got;
    uint16_t stored;
    bool truncated;
};

// ---- State (host task, except the inbox).

static portMUX_TYPE inbox_lock = portMUX_INITIALIZER_UNLOCKED;
static ancs_alert_event inbox[INBOX_MAX];
static uint8_t inbox_head, inbox_count;
static uint32_t inbox_dropped;

// The missed-call count (Stage 3, mfd_missed_* in phone_alert_text.h). Written by the host task from every Notification
// Source event, read by the render task; both under inbox_lock (a few microseconds: 16 small entries). RAM only: it is
// gone at power-off, as the owner decided.
static struct mfd_missed missed;
static unsigned missed_logged;

static uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
static bool secured, discovered, subscribed, discarding, discovering, subscribing;
bool cts_client_busy(void);   // cts_bench.c
void cts_on_ancs_idle(void);  // cts_bench.c: runs a CTS read held back during ANCS setup
#ifdef MFD_PHONE_LINK
#include "phone_link.h"
#endif
#ifdef MFD_PHONE_BATTERY
#include "phone_battery.h"
#endif
static uint16_t svc_start, svc_end, ns_val, ns_end, cp_val, ds_val, ds_end, ns_cccd, ds_cccd;
static uint8_t last_chr;  // 0 none, 1 ns, 2 cp, 3 ds
static unsigned attempts, subscribe_tries;

static struct request req;
static struct parser parser;
static struct mfd_ancs_queue queue;
static uint8_t attr[ATTR_BUF];
static uint8_t rx[RX_CHUNK];
static uint32_t seq_counter;
static struct mfd_ancs_quiet quiet;  // the window after each completed subscription (phone_alert_text.h)
static uint32_t last_posted_uid;  // the newest message handed to the face: the only one a removal can clear
static bool last_posted_valid;
static uint32_t call_uid;     // the call handed to the face: its removal, or the loss of the link, ends it
static bool call_valid;

// Counters, for the log lines (no personal data).
static uint32_t n_events, n_preexisting, n_ignored, n_fetch, n_fetch_call, n_posted, n_calls, n_other_app, n_timeout, n_malformed, n_removed, n_quiet;

static struct ble_npl_callout resp_timer, resync_timer, retry_timer;
static enum { R_NONE, R_DISCOVER, R_SUBSCRIBE } retry_action;

static void pump(void);
static void start_discovery(void);
static void subscribe(void);

// ---- Log lines: "ALERTS <what> ..." with numbers and states only.

static void log_mem(const char *phase) {
    printf("ALERTS mem t_us=%lld phase=%s free_int=%u largest_int=%u min_int=%u\n", (long long)esp_timer_get_time(),
           phase, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
}

static void log_state(const char *what, const char *detail) {
    printf("ALERTS state t_us=%lld what=%s detail=%s\n", (long long)esp_timer_get_time(), what, detail);
}

static void log_state_num(const char *what, const char *prefix, int value) {
    printf("ALERTS state t_us=%lld what=%s detail=%s%d\n", (long long)esp_timer_get_time(), what, prefix, value);
}

// ---- Inbox: finished alerts for the face (bounded, drop-oldest).

static void inbox_put(const ancs_alert_event *event) {
    portENTER_CRITICAL(&inbox_lock);
    if (inbox_count == INBOX_MAX) {
        inbox_head = (uint8_t)((inbox_head + 1) % INBOX_MAX);
        --inbox_count;
        ++inbox_dropped;
    }
    inbox[(inbox_head + inbox_count) % INBOX_MAX] = *event;
    ++inbox_count;
    portEXIT_CRITICAL(&inbox_lock);
}

bool ancs_alerts_pop(ancs_alert_event *out) {
    bool got = false;
    portENTER_CRITICAL(&inbox_lock);
    if (inbox_count) {
        *out = inbox[inbox_head];
        inbox_head = (uint8_t)((inbox_head + 1) % INBOX_MAX);
        --inbox_count;
        got = true;
    }
    portEXIT_CRITICAL(&inbox_lock);
    return got;
}

unsigned ancs_alerts_missed_count(void) {
    const uint64_t now_ms = (uint64_t)(esp_timer_get_time() / 1000);
    portENTER_CRITICAL(&inbox_lock);
    mfd_missed_settle(&missed, now_ms);
    const unsigned n = mfd_missed_count(&missed, now_ms);
    const bool changed = n != missed_logged;
    missed_logged = n;
    portEXIT_CRITICAL(&inbox_lock);
    if (changed)
        printf("ALERTS missed t_us=%lld count=%u\n", (long long)esp_timer_get_time(), n);
    return n;
}

// ---- Request queue and the one request in flight.

static void request_done(void) {
    req.active = false;
    ble_npl_callout_stop(&resp_timer);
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
    ++n_timeout;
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

static int on_cp_written(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr_, void *arg) {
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

static void send_request(const struct mfd_ancs_entry *entry) {
    uint8_t cmd[8];
    size_t n = 0;
    cmd[n++] = CMD_GET_NOTIFICATION_ATTRIBUTES;
    for (int i = 0; i < 4; ++i)
        cmd[n++] = (uint8_t)(entry->uid >> (8 * i));
    memset(&req, 0, sizeof(req));
    req.uid = entry->uid;
    req.stage = entry->stage;
    req.app = entry->app;
    req.call = entry->call != 0;
    if (entry->stage == 1) {
        req.attr_id = ATTR_APPID;  // no length: the AppIdentifier is a bundle identifier
        cmd[n++] = ATTR_APPID;
    } else {
        req.attr_id = ATTR_TITLE;  // Title only, at most TITLE_MAX bytes; never Subtitle or Message
        cmd[n++] = ATTR_TITLE;
        cmd[n++] = (uint8_t)(TITLE_MAX & 0xff);
        cmd[n++] = (uint8_t)(TITLE_MAX >> 8);
    }
    req.seq = ++seq_counter;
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
    struct mfd_ancs_entry entry;
    while (subscribed && !req.active && !discarding && conn != BLE_HS_CONN_HANDLE_NONE && mfd_ancs_queue_pop(&queue, &entry))
        send_request(&entry); // on a failed write req.active stays false: take the next
}

// ---- Data Source parser (streaming; fragment boundaries do not matter). One attribute is asked for per request.

static void abort_malformed(void) {
    ++n_malformed;
    memset(&parser, 0, sizeof(parser));
    begin_discard();
    if (req.active)
        request_done();
}

static void finish_response(void) {
    if (req.stage == 1) {
        size_t length = parser.stored;
        while (length && attr[length - 1] == 0)
            --length;
        const bool fits = length < APP_BUF && !parser.truncated;
        const enum mfd_alert_app app =
            !fits ? MFD_ALERT_APP_NONE
                  : req.call ? mfd_alert_call_app_from_bundle((const char *)attr, length)
                             : mfd_alert_app_from_bundle((const char *)attr, length);
        if (req.call) { // the bundle of a call is logged (an app identifier, no personal data): the apps are not all observed yet
            char bundle[APP_BUF];
            const size_t n = fits ? length : 0;
            for (size_t i = 0; i < n; ++i)
                bundle[i] = attr[i] >= 0x20 && attr[i] < 0x7f ? (char)attr[i] : '?';
            bundle[n] = '\0';
            printf("ALERTS call-app t_us=%lld uid=%" PRIu32 " bundle=%s app=%u\n", (long long)esp_timer_get_time(), req.uid,
                   bundle, (unsigned)app);
        }
        if (app == MFD_ALERT_APP_NONE) {
            ++n_other_app;
        } else if (!req.cancelled) {
            mfd_ancs_queue_push_kind(&queue, req.uid, 2, (uint8_t)app, req.call);
        }
    } else if (!req.cancelled) {
        ancs_alert_event event;
        memset(&event, 0, sizeof(event));
        event.type = req.call ? ANCS_ALERT_CALL : ANCS_ALERT_MESSAGE;
        event.app = req.app;
        event.uid = req.uid;
        const size_t length = mfd_alert_clean_title(attr, parser.stored, event.sender, sizeof(event.sender));
        inbox_put(&event);
        if (req.call) {
            call_uid = req.uid;
            call_valid = true;
            ++n_calls;
        } else {
            last_posted_uid = req.uid;
            last_posted_valid = true;
            ++n_posted;
        }
        printf("ALERTS %s t_us=%lld app=%u uid=%" PRIu32 " title_bytes=%u shown_len=%u free_int=%u min_int=%u\n",
               req.call ? "call" : "msg", (long long)esp_timer_get_time(), event.app, event.uid, (unsigned)parser.stored, (unsigned)length,
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
               (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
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
    case P_UID: {
        parser.fixed[parser.fixed_used++] = b;
        if (parser.fixed_used < 4)
            return;
        const uint32_t uid = (uint32_t)parser.fixed[0] | (uint32_t)parser.fixed[1] << 8 |
                             (uint32_t)parser.fixed[2] << 16 | (uint32_t)parser.fixed[3] << 24;
        if (uid != req.uid) {
            abort_malformed();
            return;
        }
        parser.state = P_ID;
        return;
    }
    case P_ID:
        if (b != req.attr_id) {
            abort_malformed();
            return;
        }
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
        if (parser.attr_len == 0)
            finish_response();
        else
            parser.state = P_DATA;
        return;
    case P_DATA:
        if (parser.stored < ATTR_BUF)
            attr[parser.stored++] = b;
        else
            parser.truncated = true; // keep consuming the declared length, keep the prefix
        if (++parser.attr_got < parser.attr_len)
            return;
        finish_response();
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
        ++n_malformed;
        begin_discard();
        return;
    }
    for (uint16_t offset = 0; offset < total && req.active && !discarding;) {
        const uint16_t chunk = total - offset < RX_CHUNK ? total - offset : RX_CHUNK;
        if (os_mbuf_copydata(om, offset, chunk, rx) != 0) {
            abort_malformed();
            return;
        }
        for (uint16_t i = 0; i < chunk && req.active && !discarding; ++i)
            parse_byte(rx[i]);
        offset = (uint16_t)(offset + chunk);
    }
}

static void on_notification_source(struct os_mbuf *om) {
    uint8_t b[8];
    if (OS_MBUF_PKTLEN(om) != sizeof(b) || os_mbuf_copydata(om, 0, sizeof(b), b) != 0) {
        ++n_malformed;
        return;
    }
    const uint32_t uid = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    ++n_events;
    const uint32_t dropped_before = quiet.dropped;
    const uint64_t now_ms = (uint64_t)(esp_timer_get_time() / 1000);
    const enum mfd_ancs_action action = mfd_ancs_event_action_quiet(&quiet, now_ms, b[0], b[1], b[2]);
    {   // the missed-call count follows every event (it decides for itself what counts; no names or text are involved)
        portENTER_CRITICAL(&inbox_lock);
        mfd_missed_event(&missed, now_ms, b[0], b[1], b[2], uid, mfd_ancs_quiet_active(&quiet, now_ms));
        const unsigned n = mfd_missed_count(&missed, now_ms);
        const bool changed = n != missed_logged;
        missed_logged = n;
        portEXIT_CRITICAL(&inbox_lock);
        if (changed)
            printf("ALERTS missed t_us=%lld count=%u\n", (long long)esp_timer_get_time(), n);
    }
    if (!(b[1] & MFD_ANCS_FLAG_PREEXISTING)) // the backlog is only counted; every other event is logged (no names or text)
        printf("ALERTS ns t_us=%lld ev=%u flags=0x%02x cat=%u uid=%" PRIu32 " action=%s\n", (long long)esp_timer_get_time(),
               b[0], b[1], b[2], uid,
               quiet.dropped != dropped_before ? "quiet" : action == MFD_ANCS_FETCH ? "fetch" : action == MFD_ANCS_FETCH_CALL ? "fetch-call" : action == MFD_ANCS_REMOVED ? "removed" : "ignore");
    switch (action) {
    case MFD_ANCS_FETCH:
        ++n_fetch;
        mfd_ancs_queue_push(&queue, uid, 1, 0);
        pump();
        break;
    case MFD_ANCS_FETCH_CALL:
        ++n_fetch_call;
        mfd_ancs_queue_push_kind(&queue, uid, 1, 0, 1);
        pump();
        break;
    case MFD_ANCS_REMOVED: {
        ++n_removed;
        // Drop what is still waiting for this UID, mark an answer on its way, and tell the face.
        mfd_ancs_queue_remove(&queue, uid);
        if (req.active && req.uid == uid)
            req.cancelled = true;
        const bool was_call = call_valid && uid == call_uid;
        // other removals (the phone clearing its list) are not the face's business
        if (was_call || (last_posted_valid && uid == last_posted_uid)) {
            ancs_alert_event event;
            memset(&event, 0, sizeof(event));
            event.type = ANCS_ALERT_REMOVED;
            event.uid = uid;
            inbox_put(&event);
            if (was_call) {
                call_valid = false;
                printf("ALERTS call-removed t_us=%lld uid=%" PRIu32 "\n", (long long)esp_timer_get_time(), uid);
            } else {
                last_posted_valid = false;
            }
        }
        break;
    }
    default:
        if (quiet.dropped != dropped_before)
            ++n_quiet;
        else if (b[0] == MFD_ANCS_EVENT_ADDED)
            ++n_preexisting; // an Added event is ignored only for PreExisting or a call category
        else
            ++n_ignored;
        break;
    }
}

// ---- Discovery and subscription (host task), as the capture does it.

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
    last_chr = 0;
}

static void clear_session(void) {
    ble_npl_callout_stop(&resp_timer);
    ble_npl_callout_stop(&resync_timer);
    ble_npl_callout_stop(&retry_timer);
    retry_action = R_NONE;
    discovered = subscribed = discarding = discovering = subscribing = false;
    req.active = false;
    mfd_ancs_queue_clear(&queue);
    memset(&parser, 0, sizeof(parser));
    last_posted_valid = false;  // UIDs belong to one connection
    if (call_valid) { // a call on show can no longer be tracked: the face clears it
        ancs_alert_event event;
        memset(&event, 0, sizeof(event));
        event.type = ANCS_ALERT_LINK_LOST;
        inbox_put(&event);
        call_valid = false;
    }
    mfd_ancs_quiet_stop(&quiet);
    portENTER_CRITICAL(&inbox_lock);
    mfd_missed_link_lost(&missed, (uint64_t)(esp_timer_get_time() / 1000));  // counted calls stay; see phone_alert_text.h
    portEXIT_CRITICAL(&inbox_lock);
    clear_handles();
}

static int on_cccd_written(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr_, void *arg) {
    const bool is_ns = arg != NULL;
    if (c != conn)
        return 0;
    if (error->status != 0) {
        const int att = att_code(error->status);
        char detail[24];
        snprintf(detail, sizeof(detail), "%s-att-%d", is_ns ? "ns" : "ds", att);
        // iOS asks the user for notification-sharing permission when ANCS is first accessed.
        log_state(att_is_denied(att) ? "denied" : "error", detail);
        subscribing = false;
        cts_on_ancs_idle();
        if (++subscribe_tries < SUBSCRIBE_TRIES)
            schedule_retry(R_SUBSCRIBE, RETRY_SUBSCRIBE_MS);
        return 0;
    }
    if (!is_ns) {
        static const uint8_t notify[] = {0x01, 0x00};
        if (ble_gattc_write_flat(conn, ns_cccd, notify, sizeof(notify), on_cccd_written, (void *)1) != 0) {
            log_state("error", "ns-cccd-start");
            subscribing = false;
            cts_on_ancs_idle();
        }
        return 0;
    }
    subscribed = true;
    subscribing = false;
    mfd_ancs_quiet_start(&quiet, esp_timer_get_time() / 1000);
    subscribe_tries = 0;
    cts_on_ancs_idle();
    log_state("subscribed", "ds+ns");
    log_mem("subscribed");
    return 0;
}

static void subscribe(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE || !discovered)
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
    if (c != conn) {
        discovering = false;
        return 0;
    }
    if (!mfd_svc_search_complete(error->status, svc_start != 0) || !svc_start) {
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
        cts_on_ancs_idle();
    }
    return 0;
}

static void start_discovery(void) {
    if (!secured || conn == BLE_HS_CONN_HANDLE_NONE || discovered || discovering)
        return;
    if (cts_client_busy())
        return; // ancs_on_phone_idle() starts it when the CTS client finishes
#ifdef MFD_PHONE_LINK
    if (phone_link_busy())
        return; // the pod's own discovery ends with ancs_on_phone_idle()
#endif
#ifdef MFD_PHONE_BATTERY
    if (phone_battery_busy())
        return; // the battery setup ends with ancs_on_phone_idle()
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
    if (secured && !discovered && !discovering && retry_action == R_NONE)
        start_discovery();
}

// ---- Entry points (names and meaning as ancs_capture.h).

void ancs_init(void) {
    struct ble_npl_eventq *eventq = nimble_port_get_dflt_eventq();
    ble_npl_callout_init(&resp_timer, eventq, on_response_timeout, NULL);
    ble_npl_callout_init(&resync_timer, eventq, on_resync, NULL);
    ble_npl_callout_init(&retry_timer, eventq, on_retry, NULL);
}

void ancs_on_connect(uint16_t conn_handle) {
    conn = conn_handle;
    secured = false;
    clear_session();
}

void ancs_on_disconnect(void) {
    const bool was = discovered || subscribed;
    conn = BLE_HS_CONN_HANDLE_NONE;
    secured = false;
    clear_session();
    if (was)
        printf("ALERTS state t_us=%lld what=unavailable detail=link-lost events=%" PRIu32 " preexisting_or_call=%" PRIu32
               " quiet_dropped=%" PRIu32 " fetched=%" PRIu32 " calls_fetched=%" PRIu32 " posted=%" PRIu32 " calls=%" PRIu32 " other_app=%" PRIu32 " removed=%" PRIu32 " timeouts=%" PRIu32
               " malformed=%" PRIu32 " queue_dropped=%" PRIu32 " inbox_dropped=%" PRIu32 "\n",
               (long long)esp_timer_get_time(), n_events, n_preexisting, n_quiet, n_fetch, n_fetch_call, n_posted, n_calls, n_other_app, n_removed,
               n_timeout, n_malformed, queue.dropped, inbox_dropped);
}

void ancs_on_secured(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE)
        return;
    secured = true;
    if (!discovered) {
        attempts = 0;
        start_discovery();
    }
}

void ancs_on_service_changed(void) {
    const bool was = discovered;
    clear_session();
    log_state("service-changed", was ? "was-available" : "was-unavailable");
    attempts = 0;
    schedule_retry(R_DISCOVER, MFD_SC_SETTLE_MS + MFD_SC_ANCS_AFTER_MS); // after the pod (phone_gatt.h)
}

bool ancs_on_notify(const struct ble_gap_event *event) {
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

bool ancs_available(void) { return discovered && subscribed; }
