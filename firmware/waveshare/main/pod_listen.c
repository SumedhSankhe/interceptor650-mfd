// Bench-only Tripper pod stand-in, listen-only (see pod_listen.h). Facts: the owner's measurements of
// 2026-12-02. The board replies only where the real pod replies and never sends any other frame.
#include "pod_listen.h"
#include "link_log.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#if defined(MFD_ANCS_CAPTURE) || defined(MFD_PHONE_ALERTS)
#include "ancs_capture.h"
#endif
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "lvgl.h"
#include "nimble/nimble_port.h"
#include "phone_gatt.h"
#include "pod_frame.h"
#include "services/gatt/ble_svc_gatt.h"

bool cts_client_busy(void);   // cts_bench.c
void cts_on_ancs_idle(void);  // cts_bench.c
#ifdef MFD_PHONE_BATTERY
#include "phone_battery.h"
#endif
bool mfd_lvgl_lock(int timeout_ms);
void mfd_lvgl_unlock(void);

#define ID_SIZE 9
#define RETRY_COUNT 7
#define FRAME_RETRY_MIN_US 3000000
#define FRAME_RETRY_MAX 10

// 01FF0100-BA5E-F4EE-5CA1-EB1E5E4B1CE0 and 01FF0101-..., little-endian.
static const ble_uuid128_t svc_uuid = BLE_UUID128_INIT(0xE0, 0x1C, 0x4B, 0x5E, 0x1E, 0xEB, 0xA1, 0x5C, 0xEE, 0xF4,
                                                       0x5E, 0xBA, 0x00, 0x01, 0xFF, 0x01);
static const ble_uuid128_t chr_uuid = BLE_UUID128_INIT(0xE0, 0x1C, 0x4B, 0x5E, 0x1E, 0xEB, 0xA1, 0x5C, 0xEE, 0xF4,
                                                       0x5E, 0xBA, 0x01, 0x01, 0xFF, 0x01);

// ---- Log task: the host task only enqueues; this task formats, prints and updates the overlay.

enum { K_RX, K_TX, K_STATE, K_NAV };

struct msg {
    uint8_t kind;
    uint8_t len;
    uint8_t crc_ok;
    int16_t rc;
    int64_t t_us;
    uint8_t frame[POD_FRAME_SIZE];
    char what[20];
    char detail[24];
};

static QueueHandle_t log_queue;
static volatile uint32_t log_drops, rx_count, rx_bad, tx_count;

static void post(const struct msg *m) {
    if (!log_queue || xQueueSend(log_queue, m, 0) != pdTRUE)
        ++log_drops;
}

static void post_state(const char *what, const char *detail) {
    struct msg m = {.kind = K_STATE, .t_us = esp_timer_get_time()};
    snprintf(m.what, sizeof(m.what), "%s", what);
    snprintf(m.detail, sizeof(m.detail), "%s", detail ? detail : "-");
    post(&m);
}

static void print_hex40(const uint8_t *data, size_t size) {
    for (size_t i = 0; i < POD_FRAME_SIZE; ++i)
        printf("%02x", i < size ? data[i] : 0);
}

static const char *nav_result(int rc) {
    static const char *const states[] = {"idle", "active", "rerouting", "arrived", "unavailable"};
    if (rc >= 0 && rc < 5)
        return states[rc];
    return rc == POD_NAV_REJECTED ? "rejected" : "none";
}

static lv_obj_t *label;
static bool overlay_shown; // log task only

// A small overlay on LVGL's top layer; the lock is the display mutex shared with the dashboard task.
static void overlay(const char *text) {
    if (!mfd_lvgl_lock(200))
        return;
    if (!label) {
        label = lv_label_create(lv_layer_top());
        lv_obj_set_style_bg_color(label, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(label, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(label, lv_color_white(), 0);
        lv_obj_set_style_pad_all(label, 6, 0);
        lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
    }
    if (text[0]) {
        lv_label_set_text(label, text);
        lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -40);
        lv_obj_clear_flag(label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
    }
    overlay_shown = text[0] != '\0';
    mfd_lvgl_unlock();
}

// The LINK event name of a POD state line: lower case, hyphens as underscores. Empty for the states not repeated as LINK
// lines: "pin" (the pairing PIN is a secret), "time" (the phone clock), "connected" and "disconnected".
static void link_name_of_state(const char *what, char *out, size_t size) {
    out[0] = '\0';
    if (!strcmp(what, "pin") || !strcmp(what, "time") || !strcmp(what, "connected") || !strcmp(what, "disconnected"))
        return;
    size_t i = 0;
    for (; what[i] && i + 1 < size; ++i)
        out[i] = what[i] == '-' ? '_' : what[i];
    out[i] = '\0';
}

static void log_task(void *param) {
    struct msg m;
    for (;;) {
        if (xQueueReceive(log_queue, &m, portMAX_DELAY) != pdTRUE)
            continue;
        char want[32];
        char link_what[20]; // LINK event name for a state line, filled for the states that are not logged otherwise
        bool update = false;
        want[0] = '\0';
        link_what[0] = '\0';
        flockfile(stdout); // one line, never spliced by other tasks' logging
        switch (m.kind) {
        case K_RX:
            printf("POD rx t_us=%lld op=unk len=%u crc=%s hex=", (long long)m.t_us, m.len, m.crc_ok ? "ok" : "bad");
            print_hex40(m.frame, m.len);
            printf("\n");
            // Navigation or resume means pairing is over: hide the PIN. The face itself shows the link state.
            if (m.crc_ok && (m.frame[0] == 0x10 || (m.frame[0] == 0x21 && m.frame[1] == 0x00)))
                update = true;
            break;
        case K_TX:
            printf("POD tx t_us=%lld hex=", (long long)m.t_us);
            print_hex40(m.frame, POD_FRAME_SIZE);
            printf(" rc=%d\n", m.rc);
            break;
        case K_STATE:
            printf("POD state t_us=%lld what=%s detail=%s\n", (long long)m.t_us, m.what, m.detail);
            link_name_of_state(m.what, link_what, sizeof(link_what));
            update = true;
            // The overlay shows only the pairing PIN; pin-ok and disconnected hide it. Link text would cover the
            // face's footer, and the Navigation screen already shows the link state.
            if (!strcmp(m.what, "pin"))
                snprintf(want, sizeof(want), "PIN %s", m.detail);
            else if (strcmp(m.what, "pin-ok") && strcmp(m.what, "disconnected"))
                update = false;
            break;
        case K_NAV:
            // Raw field split, then the v1 state the application accepted, or why none was.
            printf("POD nav t_us=%lld b1=%02x icon=%02x dist=%u unit=%u b6=%02x next=%02x b8_9=%u b10=%02x "
                   "b11_13=%02x%02x%02x applied=%s\n",
                   (long long)m.t_us, m.frame[1], m.frame[2], (unsigned)((m.frame[3] << 8) | m.frame[4]),
                   m.frame[5], m.frame[6], m.frame[7], (unsigned)((m.frame[8] << 8) | m.frame[9]), m.frame[10],
                   m.frame[11], m.frame[12], m.frame[13], nav_result(m.rc));
            break;
        }
        funlockfile(stdout);
        // The same state as one LINK line (link_log.h), after the console lock is released. The PIN and the clock are
        // never repeated there, and connected/disconnected are logged by pod_on_connect/pod_on_disconnect with their
        // counters.
        if (link_what[0]) {
            if (!strcmp(m.detail, "-"))
                link_event_bare(LINK_PHONE, link_what);
            else
                link_event(LINK_PHONE, link_what, "detail=%s", m.detail);
        }
        if (update && (want[0] || overlay_shown))
            overlay(want);
    }
}

// ---- State (host task, except where noted).

static uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
// Link generation, as in cts_bench.c: a discovery callback of a dropped link must not touch the next link's state.
static uint16_t pod_gen;
#define POD_GEN_ARG ((void *)(uintptr_t)pod_gen)
static bool pod_stale(void *arg) { return (uint16_t)(uintptr_t)arg != pod_gen; }

static uint16_t svc_start, svc_end, chr_val;
static uint8_t chr_props;
static bool found, discovering, want_discover;
static bool redo; // Service Changed arrived during a search: its handles may be the old ones, search again
static unsigned attempts, frame_attempts;
static int64_t last_attempt_us;
static struct ble_npl_callout retry_timer;
static uint8_t pending[POD_FRAME_SIZE];
static bool pending_valid;
// Read by the console task: small values, torn reads are harmless on this bench.
static volatile bool pin_valid;
static char pin[7];
static char identifier[ID_SIZE + 1] = "000000000"; // RAM only

// Rider clock from the RE app's set-time frame (`50 hh mm`; hour byte decoded by pod_time_hour24 in pod_frame.h).
// Local time only: no date, seconds or zone, so it is never written to the RTC. Owner decision 2026-12-02 (option 1): show it while no trusted time exists.
static portMUX_TYPE time_mux = portMUX_INITIALIZER_UNLOCKED;
static uint16_t time_minutes; // minutes since local midnight when received
static int64_t time_rx_us;
static bool time_valid;

bool pod_local_time(unsigned *hour, unsigned *minute) {
    portENTER_CRITICAL(&time_mux);
    const bool valid = time_valid;
    const uint16_t base = time_minutes;
    const int64_t rx = time_rx_us;
    portEXIT_CRITICAL(&time_mux);
    if (!valid)
        return false;
    const int64_t elapsed_min = (esp_timer_get_time() - rx) / 60000000;
    const unsigned now = (unsigned)((base + elapsed_min) % (24 * 60));
    *hour = now / 60;
    *minute = now % 60;
    return true;
}

static void set_local_time(uint8_t hour_byte, uint8_t minute) {
    unsigned h24;
    if (!pod_time_hour24(hour_byte, &h24) || minute > 59) {
        post_state("time", "unparsed");
        return;
    }
    portENTER_CRITICAL(&time_mux);
    time_minutes = (uint16_t)(h24 * 60 + minute);
    time_rx_us = esp_timer_get_time();
    time_valid = true;
    portEXIT_CRITICAL(&time_mux);
    char detail[8];
    snprintf(detail, sizeof(detail), "%02u:%02u", h24, (unsigned)minute);
    post_state("time", detail);
}

const ble_uuid128_t *pod_service_uuid(void) { return &svc_uuid; }
#define REPLY_PRIORITY_US 30000000 // how long a queued reply keeps the link for the pod's own discovery

static int64_t pending_since_us;

// Busy while the pod's discovery runs, and while the app waits for a reply and the characteristic is not found yet:
// the CTS, ANCS and battery clients then start nothing new on the link (phone_gatt.h), for at most REPLY_PRIORITY_US.
bool pod_busy(void) {
    if (discovering)
        return true;
    return pending_valid && !found && conn != BLE_HS_CONN_HANDLE_NONE &&
           esp_timer_get_time() - pending_since_us < REPLY_PRIORITY_US;
}
void pod_note(const char *what, const char *detail) { post_state(what, detail); }
void pod_on_adv(const char *detail) { post_state("adv", detail); }

static void try_discover(void);

static void schedule_retry(uint32_t ms) { ble_npl_callout_reset(&retry_timer, ble_npl_time_ms_to_ticks32(ms)); }

static void discovery_failed(const char *what) {
    discovering = redo = false;
    post_state(what, "-");
    static const uint32_t backoff_ms[RETRY_COUNT] = {1500, 3000, 6000, 10000, 15000, 20000, 30000};
    if (attempts < RETRY_COUNT)
        schedule_retry(backoff_ms[attempts]);
    else
        post_state("error", "discovery-gave-up");
    cts_on_ancs_idle();
#if defined(MFD_ANCS_CAPTURE) || defined(MFD_PHONE_ALERTS)
    ancs_on_phone_idle();
#endif
}

static void send_frame(const uint8_t *frame) {
    struct msg m = {.kind = K_TX, .t_us = esp_timer_get_time(), .len = POD_FRAME_SIZE};
    memcpy(m.frame, frame, POD_FRAME_SIZE);
    m.rc = (int16_t)ble_gattc_write_no_rsp_flat(conn, chr_val, frame, POD_FRAME_SIZE);
    ++tx_count;
    post(&m);
}

static void discovery_done(void) {
    discovering = false;
    if (redo) {
        redo = false;
        try_discover();
        return;
    }
    found = true;
    char detail[12];
    snprintf(detail, sizeof(detail), "props=%02x", chr_props);
    post_state("phone-char", detail);
    if (pending_valid) { // only the single latest reply is kept
        pending_valid = false;
        send_frame(pending);
    }
    cts_on_ancs_idle();
#if defined(MFD_ANCS_CAPTURE) || defined(MFD_PHONE_ALERTS)
    ancs_on_phone_idle();
#endif
}

static int on_chr(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg) {
    if (pod_stale(arg)) {
        post_state("stale-callback", "on_chr");
        return 1; // an earlier link
    }
    if (error->status == 0 && chr) {
        chr_val = chr->val_handle; // the VALUE handle; no descriptor is needed
        chr_props = chr->properties;
        discovery_done();
        return 1; // the only one: do not spend a round trip (up to 0.6 s at the Slow link) on asking for more
    } else if (error->status == BLE_HS_EDONE) {
        discovery_failed("no-phone-service");
    } else {
        discovery_failed("error");
    }
    return 0;
}

static int on_svc(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg) {
    if (pod_stale(arg)) {
        post_state("stale-callback", "on_svc");
        return 1; // an earlier link
    }
    if (error->status == 0 && svc) {
        svc_start = svc->start_handle;
        svc_end = svc->end_handle;
        post_state("phone-service", "found");
        if (ble_gattc_disc_chrs_by_uuid(conn, svc_start, svc_end, &chr_uuid.u, on_chr, POD_GEN_ARG) != 0)
            discovery_failed("error");
        return 1; // the only one: stop this search, as in on_chr
    } else if (error->status == BLE_HS_EDONE) {
        discovery_failed("no-phone-service");
    } else {
        discovery_failed("error");
    }
    return 0;
}

// One GATT client procedure at a time on the phone link: wait for the CTS and ANCS clients.
static void try_discover(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE || found || discovering)
        return;
    bool busy = cts_client_busy();
#if defined(MFD_ANCS_CAPTURE) || defined(MFD_PHONE_ALERTS)
    busy = busy || ancs_setup_busy();
#endif
#ifdef MFD_PHONE_BATTERY
    busy = busy || phone_battery_busy(); // the battery setup ends with pod_on_phone_idle()
#endif
    if (busy) {
        want_discover = true; // pod_on_phone_idle() resumes; the timer is the backstop
        schedule_retry(1000);
        return;
    }
    want_discover = false;
    discovering = true;
    ++attempts;
    last_attempt_us = esp_timer_get_time();
    svc_start = svc_end = chr_val = 0;
    if (ble_gattc_disc_svc_by_uuid(conn, &svc_uuid.u, on_svc, POD_GEN_ARG) != 0)
        discovery_failed("error");
}

static void on_retry(struct ble_npl_event *ev) { try_discover(); }

void pod_on_phone_idle(void) {
    if (want_discover)
        try_discover();
}

static void reset_link(void) {
    ++pod_gen;
    svc_start = svc_end = chr_val = 0;
    chr_props = 0;
    found = discovering = want_discover = pending_valid = redo = false;
    attempts = frame_attempts = 0;
    ble_npl_callout_stop(&retry_timer);
}

// The LINK connect/disconnect lines and counters are logged by phone_link.c, which calls these.
void pod_on_connect(uint16_t conn_handle) {
    conn = conn_handle;
    reset_link();
    post_state("connected", "-");
    pod_nav_link(true);
    schedule_retry(1500); // the app may not have published its service yet
}

void pod_on_disconnect(void) {
    const bool was = conn != BLE_HS_CONN_HANDLE_NONE;
    conn = BLE_HS_CONN_HANDLE_NONE;
    reset_link();
    pin_valid = false;
    if (was) {
        pod_nav_link(false);
        post_state("disconnected", "-");
    }
}

void pod_on_service_changed(void) {
    found = false;
    redo = discovering;
    chr_val = 0;
    attempts = 0;
    schedule_retry(MFD_SC_POD_MS); // before the app asks (phone_gatt.h); a search under way is repeated (redo)
}

// ---- Frames.

static void reply(const uint8_t *payload, size_t size) {
    uint8_t frame[POD_FRAME_SIZE];
    pod_frame_build(frame, payload, size);
    if (found && conn != BLE_HS_CONN_HANDLE_NONE) {
        send_frame(frame);
    } else {
        memcpy(pending, frame, sizeof(frame)); // sent after discovery
        if (!pending_valid)
            pending_since_us = esp_timer_get_time();
        pending_valid = true;
        post_state("phone-char", "reply-queued");
        if (!discovering) {
            attempts = 0; // the app is running and waiting: its service is there now
            try_discover();
        }
    }
}

static void handle_frame(const uint8_t *frame) {
    switch (frame[0]) {
    case 0x30:
        if (frame[1] == 0x00) { // identity query
            uint8_t payload[1 + ID_SIZE] = {0x30};
            memcpy(payload + 1, identifier, ID_SIZE);
            reply(payload, sizeof(payload));
        }
        break;
    case 0x21:
        if (frame[1] == 0x01) { // show PIN: no reply frame
            snprintf(pin, sizeof(pin), "%06" PRIu32, esp_random() % 1000000u);
            pin_valid = true;
            post_state("pin", pin);
        }
        break;
    case 0x20: { // PIN entry: 20 + six ASCII digits
        bool digits = true;
        for (int i = 1; i <= 6; ++i)
            digits = digits && frame[i] >= '0' && frame[i] <= '9';
        const bool ok = digits && pin_valid && !memcmp(frame + 1, pin, 6);
        const uint8_t payload[2] = {0x20, ok ? 0x01 : 0x00};
        post_state(ok ? "pin-ok" : "pin-bad", digits ? (pin_valid ? "compared" : "no-pin") : "not-digits");
        reply(payload, sizeof(payload));
        if (ok)
            pin_valid = false;
        break;
    }
    case 0x10: {
        struct msg m = {.kind = K_NAV, .t_us = esp_timer_get_time(), .len = POD_FRAME_SIZE};
        memcpy(m.frame, frame, POD_FRAME_SIZE);
        m.rc = (int16_t)pod_nav_frame(frame, POD_FRAME_SIZE); // into the application (pod_nav.cpp)
        post(&m);
        break;
    }
    case 0x03:
        if (frame[1] == 0x00) { // version query. Reply as captured from the owner's real pod pairing on
            // 2026-12-02 (`03 12 10 01`, rest zero); without it the RE app drops the link about 40 s later.
            static const uint8_t payload[4] = {0x03, 0x12, 0x10, 0x01};
            reply(payload, sizeof(payload));
        }
        break;
    case 0x50: // set time
        set_local_time(frame[1], frame[2]);
        break;
    default: // 21 00 resume, anything else: log only
        break;
    }
}

static int access_cb(uint16_t conn_handle, uint16_t attr_handle, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR)
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    const uint16_t total = OS_MBUF_PKTLEN(ctxt->om);
    struct msg m = {.kind = K_RX, .t_us = esp_timer_get_time(), .len = total > 255 ? 255 : (uint8_t)total};
    os_mbuf_copydata(ctxt->om, 0, total < POD_FRAME_SIZE ? total : POD_FRAME_SIZE, m.frame);
    m.crc_ok = total == POD_FRAME_SIZE && pod_frame_valid(m.frame, total);
    ++rx_count;
    link_note_rx(LINK_PHONE);
    if (!m.crc_ok) {
        ++rx_bad;
        link_note_bad(LINK_PHONE);
    }
    post(&m);
    if (m.crc_ok) {
        // The app is evidently running: look for its mirror service again, at most every 3 s and 10 times.
        if (!found && !discovering && frame_attempts < FRAME_RETRY_MAX &&
            esp_timer_get_time() - last_attempt_us > FRAME_RETRY_MIN_US) {
            ++frame_attempts;
            try_discover();
        }
        handle_frame(m.frame);
    }
    return 0;
}

// One write-without-response characteristic, as on the real pod (properties 0x04). A Write Request is still
// served by NimBLE (both write flags map to the same attribute permission); the access callback cannot tell
// the two ATT opcodes apart.
static const struct ble_gatt_svc_def pod_services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = &svc_uuid.u,
     .characteristics = (struct ble_gatt_chr_def[]){
         {.uuid = &chr_uuid.u, .access_cb = access_cb, .flags = BLE_GATT_CHR_F_WRITE_NO_RSP},
         {0}}},
    {0}};

void pod_init(void) {
    log_queue = xQueueCreate(32, sizeof(struct msg));
    if (!log_queue || xTaskCreate(log_task, "pod_log", 4096, NULL, 1, NULL) != pdPASS) {
        printf("POD state t_us=%lld what=error detail=log-task\n", (long long)esp_timer_get_time());
        return;
    }
    ble_npl_callout_init(&retry_timer, nimble_port_get_dflt_eventq(), on_retry, NULL);
    int rc = ble_gatts_count_cfg(pod_services);
    if (rc == 0)
        rc = ble_gatts_add_svcs(pod_services);
    if (rc != 0)
        post_state("error", "gatts-register");
}

// ---- Console (console task).

esp_err_t pod_command(const char *argument) {
    if (!argument)
        return ESP_ERR_INVALID_ARG;
    if (!strcmp(argument, "status")) {
        printf("POD status link=%d phone_char=%d props=%02x rx=%u bad=%u tx=%u drops=%u pin_valid=%d id=%s us=%lld\n",
               conn != BLE_HS_CONN_HANDLE_NONE, found, chr_props, (unsigned)rx_count, (unsigned)rx_bad,
               (unsigned)tx_count, (unsigned)log_drops, pin_valid, identifier, (long long)esp_timer_get_time());
        return ESP_OK;
    }
    if (!strcmp(argument, "pin")) {
        printf("POD pin valid=%d pin=%s\n", pin_valid, pin_valid ? pin : "-");
        return ESP_OK;
    }
    if (!strncmp(argument, "id ", 3)) {
        const char *id = argument + 3;
        if (strlen(id) != ID_SIZE)
            return ESP_ERR_INVALID_ARG;
        for (size_t i = 0; i < ID_SIZE; ++i)
            if (id[i] < 0x21 || id[i] > 0x7e)
                return ESP_ERR_INVALID_ARG;
        memcpy(identifier, id, ID_SIZE);
        printf("POD id=%s\n", identifier);
        return ESP_OK;
    }
    return ESP_ERR_NOT_SUPPORTED;
}
