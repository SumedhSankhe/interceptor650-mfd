// Bench-only phone time source: the board advertises as a peripheral soliciting the
// Current Time Service (0x1805), the phone connects as central, and the board reads the
// phone's Current Time (0x2A2B) and Local Time Information (0x2A0F) as a GATT client.
//
// Apple Accessory Design Guidelines R32 Update 1, chapter 57: the accessory takes the
// peripheral role, discovers by service UUID, must not assume the services exist right
// after connection, handles Service Changed indications and requests pairing only after
// an ATT request is rejected for insufficient authentication. LE Secure Connections with
// MITM protection and RAM-only bonds follow the BLE qualification bench (ADR-013).
//
// Read-only toward the phone apart from Client Characteristic Configuration writes.
// The RTC is written only by the explicit "rtc" console command (cts_clock.cpp).
// Every bench line starts with "CTS " for tools/cts/bench.py. No peer address, device
// name or passkey is ever printed.
#include <ctype.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "cts_bench.h"
#ifdef MFD_LIVE_COREDUMP_TEST
#include "live_coredump_test.h" // test-only console commands; the #line after each insertion keeps __LINE__ as in live
#endif
#line 35
#ifdef MFD_OBD_PHONE
#include "boot_switch.h"
#ifdef MFD_MAINTENANCE
#include "maint_boot.h"
#endif
#endif
#ifdef MFD_SCANNER
#include "scanner.h"
#endif
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE) // the adapter link shares this host
#include "mfd/ble_adv_gate.h"
#include "vgate_bench.h"
#ifdef MFD_HEALTH_LOG
#include "board_health.h"
#endif
#define ADV_GATE 1
#endif
// One ANCS client on the phone link: the bench capture (ancs_capture.c) or the phone alerts (ancs_alerts.c).
#if defined(MFD_ANCS_CAPTURE) || defined(MFD_PHONE_ALERTS)
#define MFD_ANCS_CLIENT 1
#include "ancs_capture.h"
#endif
#ifdef MFD_PHONE_LINK
#include "phone_link.h"
#endif
#ifdef MFD_POD_LISTEN
#include "pod_listen.h"
#endif
#ifdef MFD_PHONE_BATTERY
#include "phone_battery.h"
#endif
#ifdef MFD_LINK_SPEED
#include "link_speed.h"
#endif
#ifdef MFD_SD_CARD
#include "sd_card.h"
#endif
#ifdef MFD_CTS_PERSIST
#include "nvs.h"
#include "nvs_flash.h"
#endif
#ifdef MFD_PAIR_GESTURE
#ifndef MFD_CTS_PERSIST
#error "MFD_PAIR_GESTURE needs MFD_CTS_PERSIST: the bond and the board name live in NVS"
#endif
#include "esp_random.h"
#include "mfd/phone_pair.h"
static char board_name[MFD_PAIR_NAME_MAX + 1]; // the board's own name, defined with the pairing window below
#endif

#define UUID_CTS 0x1805
#define UUID_CURRENT_TIME 0x2a2b
#define UUID_LOCAL_TIME 0x2a0f
#define UUID_GATT 0x1801
#define UUID_SERVICE_CHANGED 0x2a05
#include "phone_gatt.h"
#define UUID_CCCD 0x2902
#ifdef MFD_PHONE_LINK
#define DEVICE_NAME PHONE_LINK_NAME // the phone link host's name (phone_link.h); the pod handler needs this one
#else
#define DEVICE_NAME "MFD-CTS-BENCH"
#endif
#define AUTH_DEADLINE_MS 60000
#define REDISCOVER_MS 2000
#define DISCOVERY_ATTEMPTS 5
#define ADV_FAST_UNITS 32   // 20 ms in 0.625 ms units
#define ADV_FAST_MS 30000
#define ADV_SLOW_UNITS 244  // 152.5 ms
// Safety bound on the advertising hold for an adapter connect (#126). The adapter link releases it when its
// connect ends; its stuck-connect watchdog gives up after at most 2 x 8 s (vgate_bench.c), so this only fires if
// a release was lost, and keeps the phone from being locked out.
#define ADV_HOLD_MAX_MS 20000

void ble_store_config_init(void);

// All connection state below is touched only in the NimBLE host task (GAP/GATT callbacks,
// callouts and posted events), so it needs no lock.
static uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
#ifdef MFD_HEALTH_LOG
static uint32_t phone_disconnects; // disconnects of the phone link since boot (host task writes, health task reads)
#endif
static uint8_t own_addr_type;
static bool advertise = true, synced;
// Off by default: CTS solicitation alone is the baseline; "solicit ancs" adds ANCS until restart.
static bool solicit_ancs;
// False until NimBLE is running; commands that use the host are refused before that.
static bool ble_ready;

#ifdef MFD_CTS_PERSIST
// Persistent variant (owner-authorized 2026-11-30): bonds live in NVS through NimBLE's store,
// and one static random identity address is generated once and kept in NVS so a bonded phone
// recognizes the board after a restart. The factory address is still never used. Keys and
// the address are stored unencrypted in flash (NVS encryption is not enabled).
#define NVS_NAMESPACE "mfd_cts"

static bool load_identity(ble_addr_t *address) {
    nvs_handle_t handle;
    size_t size = sizeof(address->val);
    bool ok = false;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        // Static random address: the two most significant bits are set.
        ok = nvs_get_blob(handle, "addr", address->val, &size) == ESP_OK && size == sizeof(address->val) &&
             (address->val[5] & 0xc0) == 0xc0;
        uint8_t ancs = 0;
        if (nvs_get_u8(handle, "solicit", &ancs) == ESP_OK)
            solicit_ancs = ancs != 0;
        nvs_close(handle);
    }
    address->type = BLE_ADDR_RANDOM;
    return ok;
}

static esp_err_t store_value(const char *key, const void *data, size_t size) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = size == 1 ? nvs_set_u8(handle, key, *(const uint8_t *)data) : nvs_set_blob(handle, key, data, size);
        if (err == ESP_OK)
            err = nvs_commit(handle);
        nvs_close(handle);
    }
    return err;
}

static esp_err_t erase_identity(void) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_erase_key(handle, "addr");
        if (err == ESP_ERR_NVS_NOT_FOUND)
            err = ESP_OK;
        if (err == ESP_OK)
            err = nvs_commit(handle);
        nvs_close(handle);
    }
    return err;
}

static unsigned bonded_count(void) {
    ble_addr_t peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count = 0;
    return ble_store_util_bonded_peers(peers, &count, MYNEWT_VAL(BLE_STORE_MAX_BONDS)) == 0 ? (unsigned)count : 0;
}
#endif
static bool passkey_set;
static uint32_t passkey;

static uint16_t svc_start, svc_end, ct_val, ct_end, ct_cccd, lti_val;
static uint16_t gatt_start, gatt_end, sc_val, sc_end, sc_cccd;
static unsigned discovery_attempts;
static bool discovered, busy, pending_read, security_requested, subscribed;
// Link generation. Every GATT request carries the generation of the link that issued it (in its callback argument,
// shifted left by one; bit 0 is free for on_cccd_written's flag). NimBLE completes the procedures of a dropped link
// after the disconnect, and on a fast reconnect (about 1 s on the 2026-12-03 ride) that completion can arrive on the
// new link: it then started a read with cleared handles, whose failure cleared `busy` while the new link's discovery
// ran, so the pod's discovery overlapped it and their responses crossed. Callbacks of an earlier generation are ignored.
static uint16_t link_gen;
#define GEN_ARG ((void *)(uintptr_t)((uintptr_t)link_gen << 1))
static bool stale_cb(void *arg) { return (uint16_t)((uintptr_t)arg >> 1) != link_gen; }
static struct cts_capture capture;
static uint8_t last_local[4];
static uint16_t last_local_size;
static bool last_local_valid;

static struct ble_npl_callout auth_timer, rediscover_timer;
static struct ble_npl_event read_event, adv_event, noadv_event, forget_event, solicit_event, pair_event;
#ifdef ADV_GATE
// Advertising beside the adapter link (#126, mfd/ble_adv_gate.h). Host task only, like the rest of this file.
static struct mfd_adv_gate adv_gate;
static struct ble_npl_callout adv_hold_timer;
#endif

static void start_discovery(void);
static void discover_gatt_service(void);
static void start_read(void);
static int gap_event(struct ble_gap_event *event, void *arg);

static struct cts_link link_now(void) {
    struct cts_link link = {0};
    struct ble_gap_conn_desc desc;
    if (conn != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(conn, &desc) == 0) {
        link.encrypted = desc.sec_state.encrypted;
        link.authenticated = desc.sec_state.authenticated;
        link.bonded = desc.sec_state.bonded;
        link.key_size = desc.sec_state.key_size;
    }
    return link;
}

static void print_link(const char *what) {
    struct ble_gap_conn_desc desc;
    if (conn == BLE_HS_CONN_HANDLE_NONE || ble_gap_conn_find(conn, &desc))
        return;
    printf("CTS %s itvl_us=%u latency=%u timeout_ms=%u enc=%u auth=%u bonded=%u keysize=%u us=%lld\n",
           what, (unsigned)desc.conn_itvl * 1250, (unsigned)desc.conn_latency,
           (unsigned)desc.supervision_timeout * 10, (unsigned)desc.sec_state.encrypted,
           (unsigned)desc.sec_state.authenticated, (unsigned)desc.sec_state.bonded,
           (unsigned)desc.sec_state.key_size, (long long)esp_timer_get_time());
}

static void print_hex(const char *label, const uint8_t *data, size_t size) {
    printf(" %s=", label);
    for (size_t i = 0; i < size; ++i)
        printf("%02x", data[i]);
}

static int att_code(int status) {
    return status >= BLE_HS_ERR_ATT_BASE && status < BLE_HS_ERR_ATT_BASE + 0x100
               ? status - BLE_HS_ERR_ATT_BASE
               : -1;
}

static void reset_peer(void) {
    ++link_gen; // callbacks of the previous link are now stale
    svc_start = svc_end = ct_val = ct_end = ct_cccd = lti_val = 0;
    gatt_start = gatt_end = sc_val = sc_end = sc_cccd = 0;
    discovery_attempts = 0;
    discovered = busy = pending_read = security_requested = subscribed = false;
    last_local_valid = false;
    ble_npl_callout_stop(&auth_timer);
    ble_npl_callout_stop(&rediscover_timer);
}

// Apple ADG 57.4-57.5: flags, TX power, local name and services; 20 ms for the first 30 s,
// then 152.5 ms. The solicitation field names the phone services the accessory wants to use.
// With ANCS also solicited the 128-bit UUID needs the room, so the name and TX power move to
// the scan response (allowed by ADG 57.4). The board never subscribes to ANCS; it only reads CTS.
static void start_advertising(bool fast) {
#ifdef ADV_GATE
    const enum mfd_adv_gate_block block =
        mfd_adv_gate_request(&adv_gate, fast, conn != BLE_HS_CONN_HANDLE_NONE, vgate_link_connected());
    if (block != MFD_ADV_ALLOWED) { // remembered; resumed by the adapter link's hooks below
        ble_gap_adv_stop();
        printf("CTS advertising=0 held=%s resume=%s us=%lld\n", mfd_adv_gate_name(block), fast ? "fast" : "slow",
               (long long)esp_timer_get_time());
#ifdef MFD_POD_LISTEN
        pod_on_adv(block == MFD_ADV_HELD_ADAPTER_CONNECT ? "held-adapter-connect" : "held-links-full");
#endif
        return;
    }
#endif
    static const ble_uuid16_t solicited16[] = {BLE_UUID16_INIT(UUID_CTS)};
    // ANCS 7905F431-B5CE-4E99-A40F-4B1E122D00D0 (ADG 57.12.4), little-endian.
    static const ble_uuid128_t solicited128[] = {BLE_UUID128_INIT(0xd0, 0x00, 0x2d, 0x12, 0x1e, 0x4b, 0x0f, 0xa4,
                                                                  0x99, 0x4e, 0xce, 0xb5, 0x31, 0xf4, 0x05, 0x79)};
    struct ble_hs_adv_fields fields = {0}, response = {0};
#ifdef MFD_PHONE_LINK
    // Phone link host: flags and the complete name fill the advertisement; the CTS/ANCS solicitation and TX power
    // move to the scan response. With the pod handler the advertisement also carries the pod's 128-bit service UUID
    // (30 bytes in all); without it that UUID is not advertised.
    struct ble_hs_adv_fields *identity = &fields;
#ifdef MFD_POD_LISTEN
    fields.uuids128 = pod_service_uuid();
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
#endif
    response.sol_uuids16 = solicited16;
    response.sol_num_uuids16 = 1;
    if (solicit_ancs) {
        response.sol_uuids128 = solicited128;
        response.sol_num_uuids128 = 1;
    }
    response.tx_pwr_lvl_is_present = 1;
    response.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
#else
    struct ble_hs_adv_fields *identity = solicit_ancs ? &response : &fields;
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.sol_uuids16 = solicited16;
    fields.sol_num_uuids16 = 1;
    if (solicit_ancs) {
        fields.sol_uuids128 = solicited128;
        fields.sol_num_uuids128 = 1;
    }
    identity->tx_pwr_lvl_is_present = 1;
    identity->tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
#endif
#ifdef MFD_ADV_BOARD_NAME
    // Bench test (local only): advertise the board's own name in place of the pod's, to see whether the RE app still
    // finds the board (owner, 2026-12-18). The host task is the only writer after start-up, so no lock is needed here.
    identity->name = (const uint8_t *)board_name;
    identity->name_len = strlen(board_name);
#else
    identity->name = (const uint8_t *)DEVICE_NAME;
    identity->name_len = strlen(DEVICE_NAME);
#endif
    identity->name_is_complete = 1;
    const uint16_t interval = fast ? ADV_FAST_UNITS : ADV_SLOW_UNITS;
    struct ble_gap_adv_params params = {.conn_mode = BLE_GAP_CONN_MODE_UND,
                                        .disc_mode = BLE_GAP_DISC_MODE_GEN,
                                        .itvl_min = interval,
                                        .itvl_max = interval};
    ble_gap_adv_stop();
    int rc = ble_gap_adv_set_fields(&fields);
    if (!rc)
        rc = ble_gap_adv_rsp_set_fields(&response);
    if (!rc)
        rc = ble_gap_adv_start(own_addr_type, NULL, fast ? ADV_FAST_MS : BLE_HS_FOREVER, &params, gap_event, NULL);
    printf("CTS advertising=%d rc=%d interval_us=%u solicit=%s us=%lld\n", rc == 0, rc, interval * 625u,
           solicit_ancs ? "1805+ancs" : "1805", (long long)esp_timer_get_time());
#ifdef MFD_POD_LISTEN
    pod_on_adv(rc == 0 ? (fast ? "fast" : "slow") : "start-failed");
#endif
}

#ifdef ADV_GATE
// Hooks for the adapter link (vgate_bench.c), called on the host task (#126). The controller refuses an adapter
// connect while the pod advertises beside a linked phone (HCI 0x07), so the advertiser is stopped for the connect
// and comes back when it ends, unless both links are then up.
void cts_adapter_connect_begin(void) {
    if (mfd_adv_gate_begin_connect(&adv_gate, ble_gap_adv_active(), conn != BLE_HS_CONN_HANDLE_NONE)) {
        const int rc = ble_gap_adv_stop();
        printf("CTS advertising=0 held=adapter-connect resume=%s stop_rc=%d us=%lld\n",
               adv_gate.deferred_fast ? "fast" : "slow", rc, (long long)esp_timer_get_time());
#ifdef MFD_POD_LISTEN
        pod_on_adv("held-adapter-connect");
#endif
    }
    ble_npl_callout_reset(&adv_hold_timer, ble_npl_time_ms_to_ticks32(ADV_HOLD_MAX_MS));
}

void cts_adapter_connect_end(void) {
    ble_npl_callout_stop(&adv_hold_timer);
    bool fast = false;
    const bool adapter = vgate_link_connected();
    if (mfd_adv_gate_end_connect(&adv_gate, conn != BLE_HS_CONN_HANDLE_NONE, adapter, &fast) && advertise && synced) {
        printf("CTS advertising-resume after=adapter-connect adapter=%d us=%lld\n", adapter,
               (long long)esp_timer_get_time());
        start_advertising(fast);
    }
}

void cts_adapter_link_down(void) {
    bool fast = false;
    if (mfd_adv_gate_adapter_down(&adv_gate, conn != BLE_HS_CONN_HANDLE_NONE, &fast) && advertise && synced) {
        printf("CTS advertising-resume after=adapter-down us=%lld\n", (long long)esp_timer_get_time());
        start_advertising(fast);
    }
}

static void on_adv_hold_timeout(struct ble_npl_event *ev) {
    if (!adv_gate.connecting)
        return;
    printf("CTS advertising-hold-timeout ms=%d us=%lld\n", ADV_HOLD_MAX_MS, (long long)esp_timer_get_time());
    cts_adapter_connect_end();
}
#endif

#ifdef MFD_HEALTH_LOG
// Board health line (board_health.cpp, issue #151). Any task. The RSSI is the local controller's figure (HCI Read RSSI),
// not a request to the phone.
bool cts_phone_health(struct board_link_health *out) {
    const uint16_t handle = __atomic_load_n(&conn, __ATOMIC_RELAXED);
    out->up = handle != BLE_HS_CONN_HANDLE_NONE;
    out->disconnects = __atomic_load_n(&phone_disconnects, __ATOMIC_RELAXED);
    int8_t rssi = 0;
    out->rssi_valid = out->up && ble_gap_conn_rssi(handle, &rssi) == 0;
    out->rssi_dbm = out->rssi_valid ? rssi : 0;
    return true;
}
#endif

static void request_security(const char *reason) {
    if (security_requested || conn == BLE_HS_CONN_HANDLE_NONE)
        return;
    security_requested = true;
#ifdef MFD_PHONE_LINK
    // A real Tripper pod never starts Bluetooth pairing. Starting it here put an iOS system PIN prompt in front
    // of the RE app's own pairing and the SMP timeout ended the link (bench 2026-12-02), so the stand-in never
    // initiates security; a bonded phone still encrypts on its own.
    printf("CTS pairing-request reason=%s skipped=pod us=%lld\n", reason, (long long)esp_timer_get_time());
    return;
#endif
    const int rc = ble_gap_security_initiate(conn);
    printf("CTS pairing-request reason=%s rc=%d us=%lld\n", reason, rc, (long long)esp_timer_get_time());
}

// ---- Discovery: CTS by UUID, its characteristics and the Current Time CCCD, then the
// GATT service's Service Changed characteristic.

static void discovery_failed(const char *what, int status) {
    printf("CTS discovery %s=absent status=%d attempt=%u\n", what, status, discovery_attempts);
    busy = false;
    if (discovery_attempts < DISCOVERY_ATTEMPTS)
        ble_npl_callout_reset(&rediscover_timer, ble_npl_time_ms_to_ticks32(REDISCOVER_MS));
}

static void discovery_done(void) {
    discovered = true;
    busy = false;
    printf("CTS discovery done ct=%u ct_cccd=%u lti=%u service_changed=%u sc_cccd=%u attempt=%u\n", ct_val,
           ct_cccd, lti_val, sc_val, sc_cccd, discovery_attempts);
    start_read();
}

static int on_gatt_dsc(uint16_t c, const struct ble_gatt_error *error, uint16_t chr, const struct ble_gatt_dsc *dsc,
                       void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_gatt_dsc status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    if (error->status == 0 && dsc && ble_uuid_u16(&dsc->uuid.u) == UUID_CCCD)
        sc_cccd = dsc->handle;
    else if (error->status != 0)
        discovery_done();
    return 0;
}

static int on_gatt_chr(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_gatt_chr status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    if (error->status == 0 && chr) {
        if (ble_uuid_u16(&chr->uuid.u) == UUID_SERVICE_CHANGED)
            sc_val = chr->val_handle;
        else if (sc_val && !sc_end && chr->def_handle > sc_val)
            sc_end = chr->def_handle - 1;
        return 0;
    }
    if (sc_val) {
        if (!sc_end)
            sc_end = gatt_end;
        if (sc_val < sc_end && ble_gattc_disc_all_dscs(conn, sc_val, sc_end, on_gatt_dsc, GEN_ARG) == 0)
            return 0;
    }
    discovery_done();
    return 0;
}

static int on_gatt_svc(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_gatt_svc status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    if (error->status == 0 && svc) {
        gatt_start = svc->start_handle;
        gatt_end = svc->end_handle;
        return 0;
    }
    if (gatt_start && ble_gattc_disc_all_chrs(conn, gatt_start, gatt_end, on_gatt_chr, GEN_ARG) == 0)
        return 0;
    discovery_done();
    return 0;
}

static void discover_gatt_service(void) {
    if (ble_gattc_disc_svc_by_uuid(conn, BLE_UUID16_DECLARE(UUID_GATT), on_gatt_svc, GEN_ARG))
        discovery_done();
}

static int on_cts_dsc(uint16_t c, const struct ble_gatt_error *error, uint16_t chr, const struct ble_gatt_dsc *dsc,
                      void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_cts_dsc status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    if (error->status == 0 && dsc && ble_uuid_u16(&dsc->uuid.u) == UUID_CCCD)
        ct_cccd = dsc->handle;
    else if (error->status != 0)
        discover_gatt_service();
    return 0;
}

static int on_cts_chr(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr, void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_cts_chr status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    if (error->status == 0 && chr) {
        const uint16_t uuid = ble_uuid_u16(&chr->uuid.u);
        printf("CTS characteristic uuid=%04x value=%u properties=%02x\n", uuid, chr->val_handle, chr->properties);
        if (uuid == UUID_CURRENT_TIME)
            ct_val = chr->val_handle;
        else if (ct_val && !ct_end && chr->def_handle > ct_val)
            ct_end = chr->def_handle - 1;
        if (uuid == UUID_LOCAL_TIME)
            lti_val = chr->val_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !ct_val) {
        discovery_failed("current-time", error->status);
        return 0;
    }
    if (!ct_end)
        ct_end = svc_end;
    if (ct_val < ct_end && ble_gattc_disc_all_dscs(conn, ct_val, ct_end, on_cts_dsc, GEN_ARG) == 0)
        return 0;
    discover_gatt_service();
    return 0;
}

static int on_cts_svc(uint16_t c, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc, void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_cts_svc status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    if (error->status == 0 && svc) {
        svc_start = svc->start_handle;
        svc_end = svc->end_handle;
        printf("CTS discovery service=1805 start=%u end=%u attempt=%u\n", svc_start, svc_end, discovery_attempts);
        return 0;
    }
    if (!mfd_svc_search_complete(error->status, svc_start != 0) || !svc_start) {
        discovery_failed("service", error->status);
        return 0;
    }
    if (ble_gattc_disc_all_chrs(conn, svc_start, svc_end, on_cts_chr, GEN_ARG))
        discovery_failed("characteristics", -1);
    return 0;
}

static void start_discovery(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE)
        return;
    if (busy
#ifdef MFD_PHONE_LINK
        || phone_link_busy() // one GATT procedure at a time on the phone link
#endif
#ifdef MFD_ANCS_CLIENT
        || ancs_setup_busy() // after Service Changed ANCS starts first (phone_gatt.h)
#endif
#ifdef MFD_PHONE_BATTERY
        || phone_battery_busy()
#endif
    ) {
        ble_npl_callout_reset(&rediscover_timer, ble_npl_time_ms_to_ticks32(REDISCOVER_MS));
        return;
    }
    svc_start = svc_end = ct_val = ct_end = ct_cccd = lti_val = 0;
    gatt_start = gatt_end = sc_val = sc_end = sc_cccd = 0;
    discovered = subscribed = false;
    busy = true;
    ++discovery_attempts;
    if (ble_gattc_disc_svc_by_uuid(conn, BLE_UUID16_DECLARE(UUID_CTS), on_cts_svc, GEN_ARG))
        discovery_failed("service", -1);
}

static void on_rediscover(struct ble_npl_event *ev) { start_discovery(); }

// ---- Reads, conversion and subscription.

static void finish_busy(void) {
    busy = false;
    if (pending_read) {
        pending_read = false;
        start_read();
    }
    if (!busy) {
#ifdef MFD_ANCS_CLIENT
        ancs_on_phone_idle();
#endif
#ifdef MFD_PHONE_LINK
        phone_link_on_idle();
#endif
    }
}

#if defined(MFD_ANCS_CLIENT) || defined(MFD_PHONE_LINK)
bool cts_client_busy(void) { return busy; }

void cts_on_ancs_idle(void) {
    if (pending_read && !busy) {
        pending_read = false;
        start_read();
    }
#ifdef MFD_PHONE_LINK
    if (!busy)
        phone_link_on_idle();
#endif
}
#endif

static int on_cccd_written(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_cccd_written status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 0;
    }
    const bool service_changed = ((uintptr_t)arg & 1u) != 0;
    printf("CTS subscribe chr=%s status=%d att=%d\n", service_changed ? "2a05" : "2a2b", error->status,
           att_code(error->status));
    if (!service_changed) {
        subscribed = error->status == 0;
        static const uint8_t indicate[] = {0x02, 0x00};
        if (sc_cccd &&
            ble_gattc_write_flat(conn, sc_cccd, indicate, sizeof(indicate), on_cccd_written, (void *)((uintptr_t)GEN_ARG | 1u)) == 0)
            return 0;
    }
    finish_busy();
    return 0;
}

static void after_capture(void) {
    const struct cts_link link = link_now();
    if (link.encrypted && link.authenticated && !subscribed && ct_cccd) {
        static const uint8_t notify[] = {0x01, 0x00};
        if (ble_gattc_write_flat(conn, ct_cccd, notify, sizeof(notify), on_cccd_written, GEN_ARG) == 0)
            return; // busy stays set until the writes complete
    } else if (!link.encrypted) {
        // The phone answered without encryption: the value stays unverified, and a bond
        // is still needed before any value can be trusted.
        request_security("unencrypted-read");
    }
    finish_busy();
}

static void finish_capture(void) {
    cts_evaluate(&capture);
    after_capture();
}

static void copy_value(struct os_mbuf *om, uint8_t *buffer, size_t capacity, uint16_t *size) {
    const uint16_t length = OS_MBUF_PKTLEN(om);
    *size = length;
    os_mbuf_copydata(om, 0, length < capacity ? length : capacity, buffer);
}

// Local Time Information is read immediately before and after Current Time. Only identical
// readings confirm that the offsets belong to the Current Time value (mfd::cts::Offsets).
static uint8_t local_before[4];
static uint16_t local_before_size;
static bool local_before_ok;

static void print_local(const char *phase, const struct ble_gatt_error *error, const uint8_t *data, uint16_t size,
                        bool ok) {
    printf("CTS read chr=2a0f phase=%s status=%d att=%d", phase, error->status, att_code(error->status));
    if (ok)
        print_hex("raw", data, size < 4 ? size : 4);
}

static int on_local_after(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_local_after status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    const bool ok = error->status == 0 && attr;
    if (ok) {
        copy_value(attr->om, capture.local, sizeof(capture.local), &capture.local_size);
        capture.local_present = true;
        capture.local_confirmed = local_before_ok && local_before_size == capture.local_size &&
                                  capture.local_size <= sizeof(capture.local) &&
                                  memcmp(local_before, capture.local, capture.local_size) == 0;
        memcpy(last_local, capture.local, sizeof(last_local));
        last_local_size = capture.local_size;
        last_local_valid = true;
    }
    flockfile(stdout); // one line, never spliced by other tasks' logging
    print_local("after", error, capture.local, capture.local_size, ok);
    printf(" confirmed=%d\n", capture.local_confirmed);
    funlockfile(stdout);
    finish_capture();
    return 0;
}

static int on_current_read(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_current_read status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    const struct cts_link link = link_now();
    flockfile(stdout); // one line, never spliced by other tasks' logging
    printf("CTS read chr=2a2b status=%d att=%d enc=%u auth=%u bonded=%u", error->status, att_code(error->status),
           link.encrypted, link.authenticated, link.bonded);
    if (error->status != 0 || !attr) {
        printf("\n");
        funlockfile(stdout);
        const int att = att_code(error->status);
        // Apple ADG 57.10: request pairing only after an insufficient-authentication rejection.
        if (!link.encrypted && (att == BLE_ATT_ERR_INSUFFICIENT_AUTHEN || att == BLE_ATT_ERR_INSUFFICIENT_ENC))
            request_security("att-rejected");
        finish_busy();
        return 0;
    }
    memset(&capture, 0, sizeof(capture));
    capture.received_us = esp_timer_get_time();
    capture.link = link;
    capture.source = "read";
    copy_value(attr->om, capture.current, sizeof(capture.current), &capture.current_size);
    print_hex("raw", capture.current,
              capture.current_size < sizeof(capture.current) ? capture.current_size : sizeof(capture.current));
    printf(" us=%lld\n", (long long)capture.received_us);
    funlockfile(stdout);
    if (lti_val && ble_gattc_read(conn, lti_val, on_local_after, GEN_ARG) == 0)
        return 0;
    finish_capture();
    return 0;
}

static void read_current(void) {
    const int rc = ble_gattc_read(conn, ct_val, on_current_read, GEN_ARG);
    if (rc) {
        printf("CTS read chr=2a2b start_rc=%d\n", rc);
        finish_busy();
    }
}

static int on_local_before(uint16_t c, const struct ble_gatt_error *error, struct ble_gatt_attr *attr, void *arg) {
    if (stale_cb(arg)) {
        printf("CTS stale-callback cb=on_local_before status=%d gen=%u now=%u\n", error ? error->status : 0,
               (unsigned)((uintptr_t)arg >> 1), (unsigned)link_gen);
        return 1; // an earlier link: stop, touch nothing
    }
    local_before_ok = error->status == 0 && attr;
    if (local_before_ok)
        copy_value(attr->om, local_before, sizeof(local_before), &local_before_size);
    flockfile(stdout);
    print_local("before", error, local_before, local_before_size, local_before_ok);
    printf("\n");
    funlockfile(stdout);
    read_current();
    return 0;
}

static void start_read(void) {
    if (conn == BLE_HS_CONN_HANDLE_NONE || !discovered || !ct_val)
        return;
    if (busy) {
        pending_read = true;
        return;
    }
#ifdef MFD_ANCS_CLIENT
    if (ancs_setup_busy()) { // one GATT procedure at a time on the phone link; cts_on_ancs_idle() resumes
        pending_read = true;
        return;
    }
#endif
#ifdef MFD_PHONE_LINK
    if (phone_link_busy()) { // the pod's own discovery ends with cts_on_ancs_idle()
        pending_read = true;
        return;
    }
#endif
#ifdef MFD_PHONE_BATTERY
    if (phone_battery_busy()) { // the battery setup ends with cts_on_ancs_idle()
        pending_read = true;
        return;
    }
#endif
    busy = true;
    local_before_ok = false;
    local_before_size = 0;
    if (!lti_val || ble_gattc_read(conn, lti_val, on_local_before, GEN_ARG) != 0)
        read_current();
}

static void on_notify(const struct ble_gap_event *event) {
    if (event->notify_rx.attr_handle == sc_val && sc_val) {
        printf("CTS service-changed indication=%u us=%lld\n", event->notify_rx.indication,
               (long long)esp_timer_get_time());
#ifdef MFD_ANCS_CLIENT
        ancs_on_service_changed();
#endif
#ifdef MFD_POD_LISTEN
        pod_on_service_changed();
#endif
#ifdef MFD_PHONE_BATTERY
        phone_battery_on_service_changed();
#endif
        // Wait for the phone's database to settle, after the pod and ANCS (phone_gatt.h). The old handles are not used
        // meanwhile; sc_val stays, because the next indication arrives on it.
        ct_val = ct_end = ct_cccd = lti_val = 0;
        discovered = subscribed = false;
        discovery_attempts = 0;
        ble_npl_callout_reset(&rediscover_timer,
                              ble_npl_time_ms_to_ticks32(MFD_SC_SETTLE_MS + MFD_SC_CTS_AFTER_MS));
        return;
    }
#ifdef MFD_ANCS_CLIENT
    if (ancs_on_notify(event))
        return;
#endif
#ifdef MFD_PHONE_BATTERY
    if (phone_battery_on_notify(event))
        return;
#endif
    if (event->notify_rx.attr_handle != ct_val || !ct_val)
        return;
    // A notification carries no offsets. Log it with the last read offsets (never trusted:
    // the zone may have changed with it), then read the offsets and Current Time again.
    struct cts_capture notified = {0};
    notified.received_us = esp_timer_get_time();
    notified.link = link_now();
    notified.source = "notify";
    copy_value(event->notify_rx.om, notified.current, sizeof(notified.current), &notified.current_size);
    flockfile(stdout);
    printf("CTS notify chr=2a2b indication=%u", event->notify_rx.indication);
    print_hex("raw", notified.current,
              notified.current_size < sizeof(notified.current) ? notified.current_size : sizeof(notified.current));
    printf(" us=%lld\n", (long long)notified.received_us);
    funlockfile(stdout);
    if (last_local_valid) {
        memcpy(notified.local, last_local, sizeof(last_local));
        notified.local_size = last_local_size;
        notified.local_present = true;
        notified.local_cached = true;
    }
    cts_evaluate(&notified);
    start_read();
}

// ---- GAP.

static void on_auth_deadline(struct ble_npl_event *ev) {
    const struct cts_link link = link_now();
    if (conn != BLE_HS_CONN_HANDLE_NONE && !(link.encrypted && link.authenticated)) {
#ifdef MFD_PHONE_LINK
        // The official app's link to the pod is unencrypted by design: log, never drop it.
        printf("CTS auth-timeout=1 link-kept=1\n");
#else
        printf("CTS auth-timeout=1\n");
        ble_gap_terminate(conn, BLE_ERR_AUTH_FAIL);
#endif
    }
}

#ifdef MFD_PAIR_GESTURE
// ---- Pairing started at the board (issue #123; owner decisions 2026-12-18, mfd/phone_pair.h).
// A Radar hold (mock_dashboard.cpp) opens a 60 s window with a random passkey that the panel shows. While the window is
// open, a linked phone that is not already encrypted with a stored key is asked to pair; the phone types the passkey.
// A pairing that completes in the window forgets every other phone bond (one phone at a time); a window that fails or
// runs out changes nothing. The passkey is never printed or stored. Host task only, except the status, which the LVGL
// task reads under pair_mux.
#define PAIR_CHECK_MS 1500 // after a connect, time for a bonded phone to encrypt on its own before the board asks
static portMUX_TYPE pair_mux = portMUX_INITIALIZER_UNLOCKED;
static mfd_pair_state pair_state;           // under pair_mux
static uint32_t pair_key;                   // under pair_mux; meaningful only while the window is open
static int64_t pair_opened_us;              // under pair_mux
static char board_name[MFD_PAIR_NAME_MAX + 1] = MFD_PAIR_DEFAULT_NAME; // under pair_mux
static bool pair_window, pair_key_used;     // host task
static struct ble_npl_event pair_open_event;
static struct ble_npl_callout pair_deadline_timer, pair_check_timer;

static void pair_set(mfd_pair_state state) {
    portENTER_CRITICAL(&pair_mux);
    pair_state = state;
    portEXIT_CRITICAL(&pair_mux);
    printf("CTS pair-gesture state=%s us=%lld\n", mfd_pair_state_name(state), (long long)esp_timer_get_time());
}

static void pair_close(mfd_pair_state final_state) {
    pair_window = false;
#ifdef MFD_LINK_SPEED
    link_speed_note_pairing(false); // the link returns to the speed the engine and navigation call for
#endif
    pair_key_used = false;
    passkey_set = false;
    passkey = 0;
    ble_npl_callout_stop(&pair_deadline_timer);
    ble_npl_callout_stop(&pair_check_timer);
    portENTER_CRITICAL(&pair_mux);
    pair_key = 0;
    portEXIT_CRITICAL(&pair_mux);
    pair_set(final_state);
}

// Ask the linked phone to pair, unless it is already encrypted with a stored key.
static void pair_try_link(void) {
    if (!pair_window || conn == BLE_HS_CONN_HANDLE_NONE)
        return;
    const struct cts_link link = link_now();
    if (link.encrypted && link.bonded) {
        pair_set(MFD_PAIR_ALREADY);
        return;
    }
    if (link.encrypted)
        return; // encrypted without a bond: not a state this board makes; leave it
    portENTER_CRITICAL(&pair_mux);
    passkey = pair_key;
    portEXIT_CRITICAL(&pair_mux);
    passkey_set = true;
    const int rc = ble_gap_security_initiate(conn);
    printf("CTS pair-gesture initiate rc=%d us=%lld\n", rc, (long long)esp_timer_get_time());
    if (rc == 0 || rc == BLE_HS_EALREADY)
        pair_set(MFD_PAIR_PROMPTED);
}

static void on_pair_check(struct ble_npl_event *ev) { pair_try_link(); }

static void on_pair_deadline(struct ble_npl_event *ev) {
    if (pair_window)
        pair_close(MFD_PAIR_EXPIRED);
}

static void on_pair_open_event(struct ble_npl_event *ev) {
    const uint32_t key = mfd_pair_passkey_from(esp_random());
    portENTER_CRITICAL(&pair_mux);
    pair_key = key;
    pair_opened_us = esp_timer_get_time();
    portEXIT_CRITICAL(&pair_mux);
    pair_window = true;
    pair_key_used = false;
    passkey_set = false; // set only when a phone is asked to pair
#ifdef MFD_LINK_SPEED
    // Passkey entry is 20 rounds after the code is typed: at Slow (300 ms) that took about 34 s (bench, 2026-12-18).
    link_speed_note_pairing(true);
#endif
    ble_npl_callout_reset(&pair_deadline_timer, ble_npl_time_ms_to_ticks32(MFD_PAIR_WINDOW_MS));
    printf("CTS pair-gesture open window_ms=%u linked=%d bonds=%u us=%lld\n", (unsigned)MFD_PAIR_WINDOW_MS,
           conn != BLE_HS_CONN_HANDLE_NONE, bonded_count(), (long long)esp_timer_get_time());
    pair_set(MFD_PAIR_WAITING);
    pair_try_link();
}

// Every stored phone bond except `keep` is deleted. The adapter never bonds (store_write refuses it), so these are phones.
static unsigned pair_forget_others(const ble_addr_t *keep) {
    ble_addr_t peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count = 0;
    unsigned removed = 0;
    if (ble_store_util_bonded_peers(peers, &count, MYNEWT_VAL(BLE_STORE_MAX_BONDS)))
        return 0;
    for (int i = 0; i < count; ++i)
        if (ble_addr_cmp(&peers[i], keep) != 0 && ble_store_util_delete_peer(&peers[i]) == 0)
            ++removed;
    return removed;
}

static void pair_on_connect(void) {
    if (pair_window)
        ble_npl_callout_reset(&pair_check_timer, ble_npl_time_ms_to_ticks32(PAIR_CHECK_MS));
}

static void pair_on_disconnect(void) {
    if (!pair_window)
        return;
    ble_npl_callout_stop(&pair_check_timer);
    pair_key_used = false;
    passkey_set = false;
    pair_set(MFD_PAIR_WAITING);
}

static void pair_on_passkey_used(void) {
    if (pair_window)
        pair_key_used = true;
}

static void pair_on_secured(uint16_t handle) {
    if (!pair_window)
        return;
    if (!pair_key_used) { // encrypted with a stored key: this phone was already paired
        pair_set(MFD_PAIR_ALREADY);
        return;
    }
    struct ble_gap_conn_desc desc;
    unsigned removed = 0;
    if (ble_gap_conn_find(handle, &desc) == 0)
        removed = pair_forget_others(&desc.peer_id_addr);
    printf("CTS pair-gesture paired=1 others-removed=%u bonds=%u us=%lld\n", removed, bonded_count(),
           (long long)esp_timer_get_time());
    pair_close(MFD_PAIR_PAIRED);
}

static void pair_on_security_failed(void) {
    if (!pair_window || !pair_key_used)
        return;
    pair_key_used = false;
    passkey_set = false;
    pair_set(MFD_PAIR_FAILED); // the window stays open: the phone may try again with the same passkey
}

static void load_board_name(void) {
    nvs_handle_t handle;
    char name[MFD_PAIR_NAME_MAX + 1];
    size_t size = sizeof(name);
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK)
        return;
    if (nvs_get_str(handle, "name", name, &size) == ESP_OK && mfd_pair_name_valid(name)) {
        portENTER_CRITICAL(&pair_mux);
        memcpy(board_name, name, sizeof(board_name));
        portEXIT_CRITICAL(&pair_mux);
    }
    nvs_close(handle);
}

static esp_err_t store_board_name(const char *name) {
    if (!mfd_pair_name_valid(name))
        return ESP_ERR_INVALID_ARG;
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "name", name);
        if (err == ESP_OK)
            err = nvs_commit(handle);
        nvs_close(handle);
    }
    if (err == ESP_OK) {
        portENTER_CRITICAL(&pair_mux);
        strlcpy(board_name, name, sizeof(board_name));
        portEXIT_CRITICAL(&pair_mux);
    }
    return err;
}

bool phone_pair_open(void) {
    if (!ble_ready)
        return false;
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &pair_open_event);
    return true;
}

void phone_pair_get(struct phone_pair_status *out) {
    portENTER_CRITICAL(&pair_mux);
    out->state = (int)pair_state;
    out->passkey = pair_key;
    out->opened_ms = (uint64_t)(pair_opened_us / 1000);
    memcpy(out->name, board_name, sizeof(out->name));
    portEXIT_CRITICAL(&pair_mux);
}
#endif

static int gap_event(struct ble_gap_event *event, void *arg) {
    struct ble_gap_conn_desc desc;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
#ifdef MFD_PHONE_LINK
            // The phone link keeps advertising while the phone is linked (iOS reuses that link for the RE
            // app). A second, different central is refused so the single phone-link state is never replaced.
            if (conn != BLE_HS_CONN_HANDLE_NONE && conn != event->connect.conn_handle) {
                printf("CTS second-link handle=%u refused us=%lld\n", event->connect.conn_handle,
                       (long long)esp_timer_get_time());
                ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
                if (advertise)
                    start_advertising(false);
                break;
            }
#endif
            conn = event->connect.conn_handle;
            reset_peer();
#ifdef MFD_ANCS_CLIENT
            ancs_on_connect(conn);
#endif
#ifdef MFD_PHONE_LINK
            phone_link_on_connect(conn);
#endif
#ifdef MFD_PHONE_BATTERY
            phone_battery_on_connect(conn);
#endif
#ifdef MFD_LINK_SPEED
            link_speed_on_connect(conn);
#endif
            print_link("link=1");
            ble_npl_callout_reset(&auth_timer, ble_npl_time_ms_to_ticks32(AUTH_DEADLINE_MS));
            start_discovery();
#ifdef MFD_PAIR_GESTURE
            pair_on_connect();
#endif
#ifdef MFD_PHONE_LINK
            if (advertise)
                start_advertising(false);
#endif
        } else {
            printf("CTS connect-failed status=%d\n", event->connect.status);
            if (advertise)
                start_advertising(true);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        printf("CTS link=0 reason=%d gen=%u us=%lld\n", event->disconnect.reason, (unsigned)link_gen,
               (long long)esp_timer_get_time());
#ifdef MFD_HEALTH_LOG
        if (event->disconnect.conn.conn_handle == conn)
            __atomic_fetch_add(&phone_disconnects, 1, __ATOMIC_RELAXED);
#endif
        conn = BLE_HS_CONN_HANDLE_NONE;
        reset_peer();
#ifdef MFD_PAIR_GESTURE
        pair_on_disconnect();
#endif
#ifdef MFD_ANCS_CLIENT
        ancs_on_disconnect();
#endif
#ifdef MFD_PHONE_LINK
        phone_link_on_disconnect(event->disconnect.reason);
#endif
#ifdef MFD_PHONE_BATTERY
        phone_battery_on_disconnect();
#endif
#ifdef MFD_LINK_SPEED
        link_speed_on_disconnect();
#endif
        if (advertise)
            start_advertising(true);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        // The fast phase ends by timeout; continue at the slower interval.
#ifdef MFD_PHONE_LINK
        if (advertise && event->adv_complete.reason == BLE_HS_ETIMEOUT)
#else
        if (advertise && conn == BLE_HS_CONN_HANDLE_NONE && event->adv_complete.reason == BLE_HS_ETIMEOUT)
#endif
            start_advertising(false);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE: {
        const struct cts_link link = link_now();
        if (event->enc_change.status == 0 && link.encrypted && link.authenticated) {
            ble_npl_callout_stop(&auth_timer);
            print_link("secured=1");
#ifdef MFD_PAIR_GESTURE
            pair_on_secured(event->enc_change.conn_handle);
#endif
#ifdef MFD_ANCS_CLIENT
            ancs_on_secured();
#endif
#ifdef MFD_PHONE_BATTERY
            phone_battery_on_secured();
#endif
            start_read();
        } else {
            // A peer that no longer holds the key must pair again; the stale key is discarded.
            const bool stale = event->enc_change.status == BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING);
            if (stale && ble_gap_conn_find(event->enc_change.conn_handle, &desc) == 0)
                ble_store_util_delete_peer(&desc.peer_id_addr);
            printf("CTS secured=0 status=%d enc=%u auth=%u stale_key=%d\n", event->enc_change.status,
                   link.encrypted, link.authenticated, stale);
#ifdef MFD_PAIR_GESTURE
            pair_on_security_failed();
#endif
#ifdef MFD_PHONE_LINK
            printf("CTS secured-failed link-kept=1\n"); // an unencrypted link carries the official app's frames
#else
            // Unauthenticated security never keeps the link.
            ble_gap_terminate(event->enc_change.conn_handle, BLE_ERR_AUTH_FAIL);
#endif
        }
        break;
    }
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP && passkey_set) {
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = passkey};
            passkey_set = false;
            passkey = 0;
            ble_sm_inject_io(event->passkey.conn_handle, &io);
            printf("CTS passkey-used=1\n");
#ifdef MFD_PAIR_GESTURE
            pair_on_passkey_used();
#endif
        } else {
            printf("CTS pairing-refused action=%d key_provisioned=%d\n", event->passkey.params.action, passkey_set);
#ifndef MFD_PHONE_LINK // the pairing attempt fails on its own; the link may carry the official app
            ble_gap_terminate(event->passkey.conn_handle, BLE_ERR_AUTH_FAIL);
#endif
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        // A phone that lost its key must prove a fresh passkey again.
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0)
            ble_store_util_delete_peer(&desc.peer_id_addr);
        printf("CTS repeat-pairing=1\n");
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (event->notify_rx.conn_handle == conn)
            on_notify(event);
        break;
    case BLE_GAP_EVENT_MTU:
        printf("CTS mtu=%u\n", event->mtu.value);
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        print_link("updated=1");
#ifdef MFD_LINK_SPEED
        link_speed_on_update(event->conn_update.conn_handle, event->conn_update.status);
#endif
        break;
#ifdef MFD_LINK_SPEED
    case BLE_GAP_EVENT_CONN_UPDATE_REQ:
        // The phone asks for new parameters: logged, and accepted (returning 0 keeps the host default).
        link_speed_on_update_req(event->conn_update_req.peer_params);
        break;
#endif
    default:
        break;
    }
    return 0;
}

// ---- Host lifecycle and console.

static void on_sync(void) {
    // A static random address; the factory address is not used. The RAM-bond bench takes a
    // fresh one at every start; the persistent variant keeps one identity in NVS.
    ble_addr_t address;
    const char *origin = "new";
#ifdef MFD_CTS_PERSIST
    bool have = load_identity(&address);
    if (have) {
        origin = "stored";
    } else if (ble_hs_id_gen_rnd(0, &address) == 0 && store_value("addr", address.val, sizeof(address.val)) == ESP_OK) {
        have = true;
        origin = "new-stored";
    }
    if (have && ble_hs_id_set_rnd(address.val) == 0) {
#else
    if (ble_hs_id_gen_rnd(0, &address) == 0 && ble_hs_id_set_rnd(address.val) == 0) {
#endif
        own_addr_type = BLE_OWN_ADDR_RANDOM;
        synced = true;
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE) // the adapter link shares this host
        vgate_client_sync(own_addr_type); // the adapter link uses the same static random identity
#endif
#ifdef MFD_CTS_PERSIST
        printf("CTS identity=%s persist=1 bonds=%u solicit=%s\n", origin, bonded_count(),
               solicit_ancs ? "1805+ancs" : "1805");
#else
        printf("CTS identity=%s persist=0\n", origin);
#endif
        if (advertise)
            start_advertising(true);
    } else {
        printf("CTS address-error=1\n");
    }
}

static void on_reset(int reason) {
    printf("CTS host-reset reason=%d\n", reason);
#ifdef MFD_ANCS_CLIENT
    ancs_on_disconnect();
#endif
#ifdef MFD_PHONE_LINK
    phone_link_on_disconnect(PHONE_LINK_REASON_HOST_RESET);
#endif
#ifdef MFD_PHONE_BATTERY
    phone_battery_on_disconnect();
#endif
#ifdef MFD_LINK_SPEED
    link_speed_on_disconnect();
#endif
#ifdef ADV_GATE
    mfd_adv_gate_reset(&adv_gate); // every link and procedure ended; advertising restarts at the next sync
    ble_npl_callout_stop(&adv_hold_timer);
#endif
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE) // the adapter link shares this host
    vgate_client_reset(reason);
#endif
}

#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE) // the adapter link shares this host
// Combined image (two links): NimBLE's round-robin policy (ble_store_util_status_rr) unpairs the
// oldest peer when the bond store overflows, and unpairing a connected peer terminates its link
// (#32, ADR-015). Evict only bonds whose peer is not connected; with none, refuse the new bond.
static int store_status(struct ble_store_status_event *event, void *arg) {
    if (event->event_code != BLE_STORE_EVENT_OVERFLOW)
        return ble_store_util_status_rr(event, arg);
    ble_addr_t peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count = 0;
    if (ble_store_util_bonded_peers(peers, &count, MYNEWT_VAL(BLE_STORE_MAX_BONDS)))
        return BLE_HS_EUNKNOWN;
    // As in ble_store_util_status_rr, a CCCD or CSFC overflow never evicts the record's own peer.
    const ble_addr_t *own = event->overflow.obj_type == BLE_STORE_OBJ_TYPE_CCCD   ? &event->overflow.value->cccd.peer_addr
                            : event->overflow.obj_type == BLE_STORE_OBJ_TYPE_CSFC ? &event->overflow.value->csfc.peer_addr
                                                                                  : NULL;
    for (int i = 0; i < count; ++i) {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find_by_addr(&peers[i], &desc) == 0 || (own && ble_addr_cmp(own, &peers[i]) == 0))
            continue; // a connected peer's bond is never evicted
        const int rc = ble_store_util_delete_peer(&peers[i]);
        printf("CTS bond-evicted=1 rc=%d type=%d bonds=%d\n", rc, event->overflow.obj_type, count);
        return rc;
    }
    printf("CTS bond-store-full=1 type=%d bonds=%d\n", event->overflow.obj_type, count);
    return BLE_HS_ESTORE_CAP;
}

// The adapter link never bonds. NimBLE persists keys before the application sees the encryption
// event, so the store itself refuses security and subscription records for the adapter's addresses.
bool vgate_is_adapter(const ble_addr_t *addr);
static ble_store_write_fn *store_write_next;

static int store_write(int obj_type, const union ble_store_value *val) {
    const ble_addr_t *peer = obj_type == BLE_STORE_OBJ_TYPE_OUR_SEC || obj_type == BLE_STORE_OBJ_TYPE_PEER_SEC
                                 ? &val->sec.peer_addr
                             : obj_type == BLE_STORE_OBJ_TYPE_CCCD ? &val->cccd.peer_addr
                             : obj_type == BLE_STORE_OBJ_TYPE_CSFC ? &val->csfc.peer_addr
                                                                   : NULL;
    const bool rpa_match = obj_type == BLE_STORE_OBJ_TYPE_PEER_ADDR &&
                           (vgate_is_adapter(&val->rpa_rec.peer_addr) || vgate_is_adapter(&val->rpa_rec.peer_rpa_addr));
    if (rpa_match || (peer && vgate_is_adapter(peer))) {
        printf("CTS store-refused=adapter type=%d\n", obj_type);
        return BLE_HS_EREJECT;
    }
    return store_write_next(obj_type, val);
}
#endif

static void host_task(void *param) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void on_read_event(struct ble_npl_event *ev) {
    if (conn == BLE_HS_CONN_HANDLE_NONE || !discovered)
        printf("CTS read-skipped link=%d discovered=%d\n", conn != BLE_HS_CONN_HANDLE_NONE, discovered);
    start_read();
}

static void on_adv_event(struct ble_npl_event *ev) {
    advertise = true;
    if (synced && conn == BLE_HS_CONN_HANDLE_NONE && !ble_gap_adv_active())
        start_advertising(true);
}

static void on_noadv_event(struct ble_npl_event *ev) {
    advertise = false;
#ifdef ADV_GATE
    mfd_adv_gate_forget(&adv_gate); // nothing held is resumed after "noadv"
#endif
    ble_gap_adv_stop();
    printf("CTS advertising=0\n");
}

static void on_solicit_event(struct ble_npl_event *ev) {
    // Restart advertising with the new solicitation set; an open link is left alone.
    if (advertise && synced && conn == BLE_HS_CONN_HANDLE_NONE)
        start_advertising(true);
    else
        printf("CTS solicit=%s applies-at-next-advertising=1\n", solicit_ancs ? "1805+ancs" : "1805");
}

// Console-only pairing request, for a one-time pairing with the owner's phone at the desk (owner decision
// 2026-12-10). request_security() never starts pairing on the pod link, so this is the only way to bond:
// the owner types `key NNNNNN`, then `pair`, then enters the passkey on the phone. It is never called by the
// firmware on its own.
static void on_pair_event(struct ble_npl_event *ev) {
    if (conn == BLE_HS_CONN_HANDLE_NONE) {
        printf("CTS pair rc=no-link\n");
        return;
    }
    const int rc = ble_gap_security_initiate(conn);
    printf("CTS pair rc=%d passkey_set=%d us=%lld\n", rc, passkey_set ? 1 : 0, (long long)esp_timer_get_time());
}

static void on_forget_event(struct ble_npl_event *ev) {
    if (conn != BLE_HS_CONN_HANDLE_NONE)
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    printf("CTS forget rc=%d\n", ble_store_clear());
}

esp_err_t cts_request_read(void) {
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &read_event);
    return ESP_OK;
}

static unsigned stored_bonds(void) {
    ble_addr_t peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count = 0;
    return ble_store_util_bonded_peers(peers, &count, MYNEWT_VAL(BLE_STORE_MAX_BONDS)) == 0 ? (unsigned)count : 0;
}

static void status(void) {
    if (!ble_ready) {
        printf("CTS status ble=0\n");
        return;
    }
    const struct cts_link link = link_now();
    multi_heap_info_t in;
    heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    printf("CTS status link=%d advertising=%d discovered=%d subscribed=%d enc=%u auth=%u bonded=%u keysize=%u "
           "captures=%" PRIu32 " auto=%d bonds=%u free=%u largest=%u us=%lld\n",
           conn != BLE_HS_CONN_HANDLE_NONE, ble_gap_adv_active(), discovered, subscribed, link.encrypted,
           link.authenticated, link.bonded, link.key_size, cts_capture_count(), cts_auto_enabled(), stored_bonds(),
           (unsigned)in.total_free_bytes,
           (unsigned)in.largest_free_block, (long long)esp_timer_get_time());
}

static esp_err_t command(char *line) {
    char *argument = strchr(line, ' ');
    if (argument)
        *argument++ = '\0';
    if (!strcmp(line, "status")) {
        status();
        return ESP_OK;
    }
#ifdef MFD_REFRESH_TIMING
    if (!strcmp(line, "swipe")) { // see mock_dashboard.cpp
        extern bool mfd_dashboard_swipe(const char *direction);
        return mfd_dashboard_swipe(argument) ? ESP_OK : ESP_ERR_INVALID_ARG;
    }
#ifdef MFD_DISPLAY_ROTATION_EXPERIMENT
    if (!strcmp(line, "rotx")) { // measurement only: choose the rotation loop at run time (display_rotation_flush.cpp)
        extern void mfd_rot_experiment(int mode);
        mfd_rot_experiment(argument ? atoi(argument) : 0);
        printf("ROTX mode=%d\n", argument ? atoi(argument) : 0);
        return ESP_OK;
    }
#endif
#endif
#ifdef MFD_SD_CARD
    if (!strcmp(line, "sd"))
        return sd_command(argument);
#endif
#ifdef MFD_PICTURES
    if (!strcmp(line, "pic")) { // the Pictures screen's files (pictures.cpp)
        extern int pictures_command(const char *argument);
        return pictures_command(argument) ? ESP_FAIL : ESP_OK;
    }
#endif
#ifdef MFD_OBD_PHONE
    // Switch between the live image and the #130 scanner image (docs/research/did-scanner.md).
    if (!strcmp(line, "live") || !strcmp(line, "scanner"))
        return boot_switch(line);
#endif
#ifdef MFD_LIVE_COREDUMP_TEST
    if (!strcmp(line, "crash") || !strcmp(line, "dump"))
        return coredump_test_command(line, argument);
#endif
#ifdef MFD_THERMAL_TEST
    // Thermal derate bench hook (board_health.cpp, docs/verification/board/thermal-derate.md): `thermal sim <C>`, `thermal sim off`,
    // `thermal status`. Only in the live-thermal-test image.
    if (!strcmp(line, "thermal")) {
        extern int mfd_thermal_command(const char *argument);
        return mfd_thermal_command(argument) ? ESP_ERR_INVALID_ARG : ESP_OK;
    }
#endif
#ifdef MFD_IMU
    // IMU radar tilt calibration (imu_task.cpp): `tilt` shows it, `tilt cal` sets it from one still second, `tilt clear` forgets it.
    if (!strcmp(line, "tilt")) {
        extern int imu_tilt_command(const char *argument);
        return imu_tilt_command(argument);
    }
#endif
#line 1117
#ifdef MFD_MAINTENANCE
    // Wi-Fi maintenance mode (#116): `maint` restarts into it; `maint pass <8-63 characters>` stores the access point
    // password (`maint pass` alone clears it, and a random one is shown on the screen at each maintenance boot).
    if (!strcmp(line, "maint")) {
        if (argument && !strncmp(argument, "pass", 4) && (argument[4] == ' ' || argument[4] == '\0')) {
            const esp_err_t err = maint_set_password(argument[4] == ' ' ? argument + 5 : "");
            printf("MAINT pass=%s\n", esp_err_to_name(err));
            return err;
        }
        return maint_request_restart();
    }
#endif
#ifdef MFD_SCANNER
    if (!strcmp(line, "scan"))
        return scanner_command(argument);
#endif
#ifdef MFD_PAIR_GESTURE
    if (!strcmp(line, "name")) {
        // The board's own name, shown above the passkey (owner, 2026-12-18: "I650" on the bike, "I650 Dev" on the bench).
        // `name` alone prints it. Not the advertised Bluetooth name, which stays the pod's for the RE app.
        esp_err_t err = ESP_OK;
        if (argument)
            err = store_board_name(argument);
        struct phone_pair_status now;
        phone_pair_get(&now);
        printf("CTS name=%s set=%s\n", now.name, argument ? esp_err_to_name(err) : "-");
        return err;
    }
#endif
    if (!strcmp(line, "key")) {
        // One-shot passkey provisioned over USB for the next pairing; never logged or stored.
        if (!argument || strlen(argument) != 6 || strspn(argument, "0123456789") != 6)
            return ESP_ERR_INVALID_ARG;
        passkey = strtoul(argument, NULL, 10);
        passkey_set = true;
        return ESP_OK;
    }
#ifdef MFD_CTS_PERSIST
    if (!strcmp(line, "newid")) {
        // A new identity takes effect at the next start; phones must then forget the board.
        const esp_err_t err = erase_identity();
        printf("CTS newid=%s applies-at-restart=1\n", esp_err_to_name(err));
        return err;
    }
    if (!strcmp(line, "nvs-erase")) {
        // Explicit only: erases the whole NVS partition, then restarts.
        const esp_err_t err = nvs_flash_erase();
        printf("CTS nvs-erase=%s restart=1\n", esp_err_to_name(err));
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_restart();
    }
#endif
    if (strcmp(line, "clock") && strcmp(line, "rtc") && strcmp(line, "restart") && !ble_ready)
        return ESP_ERR_INVALID_STATE;
#ifdef MFD_ANCS_CAPTURE
    if (!strcmp(line, "ancs"))
        return ancs_command(argument);
#endif
#ifdef MFD_POD_LISTEN
    if (!strcmp(line, "pod")) {
        if (argument && !strcmp(argument, "adv")) { // same as "adv": restarts only when not connected
            ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &adv_event);
            return ESP_OK;
        }
        return pod_command(argument);
    }
#endif
    if (!strcmp(line, "read"))
        return cts_request_read();
    if (!strcmp(line, "adv")) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &adv_event);
        return ESP_OK;
    }
    if (!strcmp(line, "noadv")) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &noadv_event);
        return ESP_OK;
    }
    if (!strcmp(line, "solicit")) {
        if (!argument || (strcmp(argument, "cts") && strcmp(argument, "ancs")))
            return ESP_ERR_INVALID_ARG;
        solicit_ancs = !strcmp(argument, "ancs");
#ifdef MFD_CTS_PERSIST
        const uint8_t ancs = solicit_ancs;
        store_value("solicit", &ancs, 1);
#endif
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &solicit_event);
        return ESP_OK;
    }
    if (!strcmp(line, "pair")) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &pair_event);
        return ESP_OK;
    }
    if (!strcmp(line, "forget")) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &forget_event);
        return ESP_OK;
    }
    if (!strcmp(line, "auto")) {
        // Automatic RTC setting from trusted phone time; on at every start.
        if (!argument || (strcmp(argument, "on") && strcmp(argument, "off")))
            return ESP_ERR_INVALID_ARG;
        cts_set_auto(!strcmp(argument, "on"));
        printf("CTS auto=%d\n", cts_auto_enabled());
        return ESP_OK;
    }
    if (!strcmp(line, "clock"))
        return cts_print_rtc();
    if (!strcmp(line, "rtc"))
        return cts_commit_rtc();
    if (!strcmp(line, "restart")) {
        printf("CTS restart\n");
        fflush(stdout);
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_restart();
    }
    return ESP_ERR_NOT_SUPPORTED;
}

static void console(void *param) {
    char line[64];
    size_t used = 0;
    bool discard = false;
    printf("CTS boot us=%lld\n", (long long)esp_timer_get_time());
#ifdef MFD_LIVE_COREDUMP_TEST
    coredump_test_boot_line();
#endif
#line 1223
    for (;;) {
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1)
            continue;
        if (ch == '\r')
            continue;
        if (ch != '\n') {
            if (isprint((unsigned char)ch) && used + 1 < sizeof(line))
                line[used++] = ch;
            else
                discard = true;
            continue;
        }
        if (used && !discard) {
            line[used] = '\0';
            const bool key = !strncmp(line, "key", 3);
            const esp_err_t err = command(line);
            // The key command is acknowledged without echoing its argument.
            printf("CTS done cmd=%s error=%s\n", key ? "key" : line, esp_err_to_name(err));
        } else if (discard) {
            printf("CTS done cmd=? error=%s\n", esp_err_to_name(ESP_ERR_INVALID_ARG));
        }
        memset(line, 0, sizeof(line));
        used = 0;
        discard = false;
        fflush(stdout);
    }
}

void cts_bench_start(void) {
    esp_log_level_set("NimBLE", ESP_LOG_ERROR);
    esp_log_level_set("phy_init", ESP_LOG_ERROR);
    esp_log_level_set("BLE_INIT", ESP_LOG_ERROR);
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&config));
    usb_serial_jtag_vfs_use_driver();

    if (xTaskCreate(console, "cts_bench", 4096, NULL, 1, NULL) != pdPASS)
        printf("CTS console-error=1\n");
#ifdef MFD_CTS_PERSIST
    // Never erase NVS automatically: it may hold data written by other firmware.
    const esp_err_t nvs = nvs_flash_init();
    printf("CTS nvs=%s\n", esp_err_to_name(nvs));
    if (nvs != ESP_OK) {
        printf("CTS persist-blocked=1 hint=nvs-erase\n");
        return;
    }
#endif
    const int64_t begin = esp_timer_get_time();
    const esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        printf("CTS init-error=%d\n", err);
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE) // the adapter link shares this host
    ble_hs_cfg.store_status_cb = store_status;
#else
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
#endif
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
#ifdef MFD_ADV_BOARD_NAME
    load_board_name();
    ble_svc_gap_device_name_set(board_name);
    printf("CTS adv-name=board name=%s\n", board_name);
#else
    ble_svc_gap_device_name_set(DEVICE_NAME);
#endif
    // RAM only unless built with MFD_CTS_PERSIST, the only build allowed CONFIG_BT_NIMBLE_NVS_PERSIST.
    ble_store_config_init();
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE) // the adapter link shares this host
    store_write_next = ble_hs_cfg.store_write_cb;
    ble_hs_cfg.store_write_cb = store_write;
#endif

    struct ble_npl_eventq *queue = nimble_port_get_dflt_eventq();
    ble_npl_callout_init(&auth_timer, queue, on_auth_deadline, NULL);
    ble_npl_callout_init(&rediscover_timer, queue, on_rediscover, NULL);
    ble_npl_event_init(&read_event, on_read_event, NULL);
    ble_npl_event_init(&adv_event, on_adv_event, NULL);
    ble_npl_event_init(&noadv_event, on_noadv_event, NULL);
    ble_npl_event_init(&forget_event, on_forget_event, NULL);
    ble_npl_event_init(&pair_event, on_pair_event, NULL);
    ble_npl_event_init(&solicit_event, on_solicit_event, NULL);
#ifdef MFD_PAIR_GESTURE
    ble_npl_event_init(&pair_open_event, on_pair_open_event, NULL);
    ble_npl_callout_init(&pair_deadline_timer, queue, on_pair_deadline, NULL);
    ble_npl_callout_init(&pair_check_timer, queue, on_pair_check, NULL);
    load_board_name();
#endif
#ifdef ADV_GATE
    ble_npl_callout_init(&adv_hold_timer, queue, on_adv_hold_timeout, NULL);
#endif
#ifdef MFD_ANCS_CLIENT
    ancs_init();
#endif
#ifdef MFD_POD_LISTEN
    pod_init();
#endif
#ifdef MFD_PHONE_BATTERY
    phone_battery_init();
#endif
#ifdef MFD_LINK_SPEED
    link_speed_init();
#endif
    nimble_port_freertos_init(host_task);
    ble_ready = true;
    cts_auto_start();
#if defined(MFD_VGATE_CTS_BENCH) || defined(MFD_OBD_PHONE) // the adapter link shares this host
    vgate_client_start();
#endif

    multi_heap_info_t in;
    heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    printf("CTS init us=%lld free=%u largest=%u\n", (long long)(esp_timer_get_time() - begin),
           (unsigned)in.total_free_bytes, (unsigned)in.largest_free_block);
}
