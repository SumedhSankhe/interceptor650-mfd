// Phone battery logging (owner decision 2026-12-12; docs/verification/phone/phone-battery.md). Built only with
// -DMFD_PHONE_BATTERY=ON.
//
// The iPhone serves a Battery Service to the accessory (ADG R32 Update 1, 57.12.4). The read-only probe of 2026-12-12
// found one characteristic in it, Battery Level (0x2A19, read + notify, one byte); there is no charging state. On every
// phone link, once it is encrypted and authenticated, this client:
//   1. discovers the Battery Service by UUID, Battery Level in it, and the Client Characteristic Configuration
//      descriptor after it;
//   2. reads Battery Level once and logs it (src=read), so every connection starts with a known value;
//   3. subscribes to notifications (one CCCD write, the same kind of write the CTS and ANCS clients make) and logs each
//      notification (src=notify). iOS sends one when the percentage changes; nothing is polled.
// The lines are "PHONEBATT level ..." (mfd/phone_battery.h) and "PHONEBATT state ..." for the setup steps. Nothing is
// shown on the display. Nothing is logged while the link is down: the gap is the link's own log lines.
//
// GATT stays one procedure at a time on the phone link: the setup starts only while the CTS client, the ANCS setup and
// the Tripper pod discovery are idle (a timer retries), and they wait for phone_battery_busy(). When the setup ends it
// hands the link back to them, as the pod discovery does.
//
// Memory: static, a few dozen bytes. No task, no heap.
#include <stdio.h>
#include <string.h>
#include "phone_battery.h"
#include "phone_gatt.h"
#include "esp_timer.h"
#include "mfd/phone_battery.h"
#include "nimble/nimble_port.h"

bool cts_client_busy(void);   // cts_bench.c
void cts_on_ancs_idle(void);  // cts_bench.c: resumes a CTS read held back while another client was busy
#if defined(MFD_ANCS_CAPTURE) || defined(MFD_PHONE_ALERTS)
#include "ancs_capture.h"
#endif
#ifdef MFD_PHONE_LINK
#include "phone_link.h"
#endif

#define WAIT_MS 1000                            // retry while another client holds the link
static const uint32_t backoff_ms[] = {2000, 5000, 10000, 20000, 30000};  // after a failed step
#define TRIES (sizeof(backoff_ms) / sizeof(backoff_ms[0]))

static const ble_uuid16_t uuid_svc = BLE_UUID16_INIT(MFD_PHONE_BATTERY_SVC);
static const ble_uuid16_t uuid_level = BLE_UUID16_INIT(MFD_PHONE_BATTERY_LEVEL);

enum stage { S_IDLE, S_SVC, S_CHR, S_DSC, S_READ, S_SUBSCRIBE, S_DONE, S_ABSENT, S_GAVE_UP };

static uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
static bool secured, busy;
static enum stage stage = S_IDLE;
static uint16_t svc_start, svc_end, level_val, level_cccd;
static unsigned failures;
static uint32_t gen;  // link generation: a callback from an earlier link is ignored
static struct ble_npl_callout timer;

#define GEN_ARG ((void *)(uintptr_t)gen)
static bool stale(void *arg) { return (uint32_t)(uintptr_t)arg != gen; }

static void log_state(const char *what, const char *detail) {
    printf("PHONEBATT state t_us=%lld what=%s detail=%s\n", (long long)esp_timer_get_time(), what, detail);
}

static void log_level(const uint8_t *value, size_t len, enum mfd_phone_battery_src src) {
    char line[96];
    mfd_phone_battery_line(line, sizeof(line), (long long)esp_timer_get_time(), value, len, src);
    printf("%s\n", line);
}

static bool others_busy(void) {
    bool b = cts_client_busy();
#if defined(MFD_ANCS_CAPTURE) || defined(MFD_PHONE_ALERTS)
    b = b || ancs_setup_busy();
#endif
#ifdef MFD_PHONE_LINK
    b = b || phone_link_busy();
#endif
    return b;
}

// Hand the link back to the other clients, as the pod handler (pod_listen.c) does after its discovery.
static void release(void) {
    busy = false;
    cts_on_ancs_idle();
#if defined(MFD_ANCS_CAPTURE) || defined(MFD_PHONE_ALERTS)
    ancs_on_phone_idle();
#endif
#ifdef MFD_PHONE_LINK
    phone_link_on_idle();
#endif
}

static void schedule(uint32_t ms) { ble_npl_callout_reset(&timer, ble_npl_time_ms_to_ticks32(ms)); }

static void step(void);

static void failed(const char *what, int status) {
    char detail[24];
    snprintf(detail, sizeof(detail), "%s-%d", what, status);
    release();
    if (failures < TRIES) {
        log_state("error", detail);
        schedule(backoff_ms[failures++]);
        stage = S_IDLE;  // start again from discovery
    } else {
        log_state("gave-up", detail);
        stage = S_GAVE_UP;
    }
}

static int on_subscribed(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (stale(arg) || c != conn)
        return 0;
    if (error->status != 0) {
        failed("subscribe", error->status);
        return 0;
    }
    stage = S_DONE;
    failures = 0;
    release();
    log_state("subscribed", "notify");
    return 0;
}

static int on_read(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (stale(arg) || c != conn)
        return 0;
    if (error->status != 0 || !attr || !attr->om) {
        failed("read", error->status);
        return 0;
    }
    uint8_t value[8];
    uint16_t len = OS_MBUF_PKTLEN(attr->om);
    const uint16_t total = len;
    if (len > sizeof(value))
        len = sizeof(value);
    os_mbuf_copydata(attr->om, 0, len, value);
    log_level(value, total > len ? sizeof(value) + 1 : len, MFD_PHONE_BATTERY_READ);
    stage = S_SUBSCRIBE;
    step();
    return 0;
}

static int on_dsc(uint16_t c, const struct ble_gatt_error *error, uint16_t chr_val, const struct ble_gatt_dsc *dsc,
                  void *arg) {
    if (stale(arg) || c != conn)
        return 0;
    if (error->status == 0 && dsc) {
        if (ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16 && !level_cccd)
            level_cccd = dsc->handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE) {
        failed("dsc", error->status);
        return 0;
    }
    if (!level_cccd)
        log_state("no-cccd", "read-only");  // still read once; no notifications on this link
    stage = S_READ;
    step();
    return 0;
}

static int on_chr(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg) {
    if (stale(arg) || c != conn)
        return 0;
    if (error->status == 0 && chr) {
        if (!level_val && (chr->properties & BLE_GATT_CHR_PROP_READ))
            level_val = chr->val_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE) {
        failed("chr", error->status);
        return 0;
    }
    if (!level_val) {
        stage = S_ABSENT;
        release();
        log_state("absent", "no-level");
        return 0;
    }
    stage = S_DSC;
    step();
    return 0;
}

static int on_svc(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg) {
    if (stale(arg) || c != conn)
        return 0;
    if (error->status == 0 && svc) {
        svc_start = svc->start_handle;
        svc_end = svc->end_handle;
        return 0;
    }
    if (!mfd_svc_search_complete(error->status, svc_end != 0) &&
        error->status != BLE_HS_ATT_ERR(BLE_ATT_ERR_ATTR_NOT_FOUND)) {
        failed("svc", error->status);
        return 0;
    }
    if (!svc_end) {
        stage = S_ABSENT;
        release();
        log_state("absent", "no-service");
        return 0;
    }
    stage = S_CHR;
    step();
    return 0;
}

// Start the procedure for the current stage. Every callback above either calls step() for the next one or ends the
// setup with release().
static void step(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE || !secured)
        return;
    int rc = 0;
    switch (stage) {
    case S_IDLE:
        if (others_busy()) {
            schedule(WAIT_MS);
            return;
        }
        busy = true;
        svc_start = svc_end = level_val = level_cccd = 0;
        stage = S_SVC;
        log_state("start", "-");
        rc = ble_gattc_disc_svc_by_uuid(conn, &uuid_svc.u, on_svc, GEN_ARG);
        break;
    case S_CHR:
        rc = ble_gattc_disc_chrs_by_uuid(conn, svc_start, svc_end, &uuid_level.u, on_chr, GEN_ARG);
        break;
    case S_DSC:
        if (level_val >= svc_end) {  // no room for a descriptor
            stage = S_READ;
            step();
            return;
        }
        rc = ble_gattc_disc_all_dscs(conn, level_val, svc_end, on_dsc, GEN_ARG);
        break;
    case S_READ:
        rc = ble_gattc_read(conn, level_val, on_read, GEN_ARG);
        break;
    case S_SUBSCRIBE: {
        if (!level_cccd) {
            stage = S_DONE;
            failures = 0;
            release();
            return;
        }
        static const uint8_t notify[] = {0x01, 0x00};
        rc = ble_gattc_write_flat(conn, level_cccd, notify, sizeof(notify), on_subscribed, GEN_ARG);
        break;
    }
    default:
        return;
    }
    if (rc != 0)
        failed("start", rc);
}

static void on_timer(struct ble_npl_event *ev) {
    if (stage == S_IDLE)
        step();
}

static void reset(void) {
    ++gen;
    ble_npl_callout_stop(&timer);
    busy = false;
    stage = S_IDLE;
    failures = 0;
    svc_start = svc_end = level_val = level_cccd = 0;
}

void phone_battery_init(void) { ble_npl_callout_init(&timer, nimble_port_get_dflt_eventq(), on_timer, NULL); }

void phone_battery_on_connect(uint16_t conn_handle) {
    reset();
    conn = conn_handle;
    secured = false;
}

void phone_battery_on_disconnect(void) {
    if (stage != S_IDLE || busy)
        log_state("link-lost", "-");
    reset();
    conn = BLE_HS_CONN_HANDLE_NONE;
    secured = false;
}

void phone_battery_on_secured(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE)
        return;
    secured = true;
    if (stage == S_IDLE)
        schedule(WAIT_MS);  // after the CTS read and the ANCS setup have had their turn
}

void phone_battery_on_service_changed(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE)
        return;
    const bool was_busy = busy;
    reset();
    if (was_busy)
        release();
    log_state("service-changed", "-");
    if (secured)
        schedule(MFD_SC_SETTLE_MS + MFD_SC_BATTERY_AFTER_MS);  // last, after the pod, ANCS and CTS (phone_gatt.h)
}

bool phone_battery_on_notify(const struct ble_gap_event *event) {
    if (!level_val || event->notify_rx.attr_handle != level_val)
        return false;
    uint8_t value[8];
    uint16_t len = OS_MBUF_PKTLEN(event->notify_rx.om);
    const uint16_t total = len;
    if (len > sizeof(value))
        len = sizeof(value);
    os_mbuf_copydata(event->notify_rx.om, 0, len, value);
    log_level(value, total > len ? sizeof(value) + 1 : len, MFD_PHONE_BATTERY_NOTIFY);
    return true;
}

bool phone_battery_busy(void) { return busy; }
