// Wi-Fi maintenance mode, server side (issue #116). See maint_boot.h and docs/verification/radio/wifi-maintenance.md.
//
// A maintenance boot runs this instead of the dashboard links: no NimBLE, no OBD, no ride logger. It brings up a
// WPA2 access point and a small web page: image and card status, ride-log list and download (with Range), log
// clearing with the card's free space reported afterwards, and a firmware upload into the OTA slot that is not
// running. Everything the page does is also reported on the USB console as "MAINT ..." lines.
//
// Memory: the Wi-Fi and lwIP buffers go to PSRAM (CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP); the file-transfer and upload
// buffers are PSRAM; the display has a small internal draw buffer (panel.c). What stays internal is what must: the
// Wi-Fi/PHY driver's own needs, the DMA-capable SD and panel buffers, the HTTP task stack and the tasks that call
// flash-write code.
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include "bootloader_random.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "lwip/inet.h"
#include "maint_boot.h"
#include "sd_card.h"

#define SD_LOGS SD_MOUNT_POINT "/LOGS"

// The two card folders the page lists and downloads. The list, single-file and tar handlers serve both; each route names its folder.
typedef struct {
    const char *name; // under SD_MOUNT_POINT
    bool (*valid)(const char *name);
    const char *route, *tar; // the single-file address, and the archive's file name
} card_folder;
static const card_folder LOG_FOLDER = {"LOGS", mfd_log_name_valid, "/log/", "mfd-logs.tar"};
static const card_folder CRASH_FOLDER = {"COREDUMP", mfd_crash_name_valid, "/crash/", "mfd-crash-dumps.tar"};
#define XFER_BYTES (16 * 1024)
#define AP_SSID "MFD-MAINT"

extern const char page_start[] asm("_binary_maint_page_html_start");
extern const char page_end[] asm("_binary_maint_page_html_end");

static const char *TAG = "maint";

static struct {
    char ssid[33];
    char pass[64];
    bool pass_stored;
    char ip[16];
    volatile int clients;
    mfd_boot_mode mode;
    bool pending_verify;
    volatile bool confirmed;
    volatile bool ap_up, http_up;
    volatile bool exit_requested;
    volatile int64_t last_activity_ms;
    char state[48]; // what the board is doing, for the screen
    char card_state[40];
    bool card_ok;
    uint64_t card_total, card_free;
    char card_name[9];
    int64_t card_try_ms;
} S;

static SemaphoreHandle_t card_lock;
static httpd_handle_t server;
static esp_netif_t *ap_netif;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void touch_activity(void) { S.last_activity_ms = now_ms(); }

static void set_state(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(S.state, sizeof(S.state), fmt, args);
    va_end(args);
}

// ---------------------------------------------------------------------------------------------------------------
// The card. Never formatted here. Mounted on demand (the page's list request retries a failed mount at most every
// 3 s), so a card inserted after boot, or a corrupt one, is reported and does not stop anything else.
// ---------------------------------------------------------------------------------------------------------------
static void card_refresh_locked(bool force_retry) {
    if (!S.card_ok) {
        if (!force_retry && now_ms() - S.card_try_ms < 3000)
            return;
        S.card_try_ms = now_ms();
        const esp_err_t err = sd_maint_mount();
        if (err != ESP_OK) {
            // ESP_ERR_TIMEOUT: nothing answered on the bus (no card, or not seated). Other errors: a card answered
            // but its file system did not mount (corrupt, or exFAT, which FatFs here does not support).
            snprintf(S.card_state, sizeof(S.card_state), "%s (%s)",
                     err == ESP_ERR_TIMEOUT ? "no card found" : "card unreadable", esp_err_to_name(err));
            return;
        }
        S.card_ok = true;
    }
    if (sd_maint_info(&S.card_total, &S.card_free, S.card_name, sizeof(S.card_name))) {
        snprintf(S.card_state, sizeof(S.card_state), "ok");
    } else {
        S.card_ok = false;
        sd_maint_unmount();
        snprintf(S.card_state, sizeof(S.card_state), "card unreadable (info)");
    }
}

static void card_refresh(bool force) {
    xSemaphoreTake(card_lock, portMAX_DELAY);
    card_refresh_locked(force);
    xSemaphoreGive(card_lock);
}

// ---------------------------------------------------------------------------------------------------------------
// Memory figures, as the verification record needs them.
// ---------------------------------------------------------------------------------------------------------------
typedef struct {
    size_t int_free, int_min, int_largest, ps_free, ps_min, ps_largest;
} heap_figures;

static heap_figures heap_now(void) {
    heap_figures h;
    h.int_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    h.int_min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    h.int_largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    h.ps_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    h.ps_min = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
    h.ps_largest = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    return h;
}

static void print_mem(const char *tag) {
    const heap_figures h = heap_now();
    printf("MAINT mem tag=%s internal_free=%u internal_min=%u internal_largest=%u psram_free=%u psram_min=%u "
           "psram_largest=%u clients=%d state=\"%s\" uptime_ms=%lld\n",
           tag, (unsigned)h.int_free, (unsigned)h.int_min, (unsigned)h.int_largest, (unsigned)h.ps_free,
           (unsigned)h.ps_min, (unsigned)h.ps_largest, S.clients, S.state, (long long)now_ms());
}

// ---------------------------------------------------------------------------------------------------------------
// Slots.
// ---------------------------------------------------------------------------------------------------------------
static mfd_slot slot_of(const esp_partition_t *p) {
    if (!p) return MFD_SLOT_FACTORY;
    switch (p->subtype) {
    case ESP_PARTITION_SUBTYPE_APP_OTA_0: return MFD_SLOT_OTA0;
    case ESP_PARTITION_SUBTYPE_APP_OTA_1: return MFD_SLOT_OTA1;
    case ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 2: return MFD_SLOT_OTA2;
    default: return MFD_SLOT_FACTORY;
    }
}

static const esp_partition_t *partition_of(mfd_slot slot) {
    esp_partition_subtype_t subtype = ESP_PARTITION_SUBTYPE_APP_FACTORY;
    switch (slot) {
    case MFD_SLOT_OTA0: subtype = ESP_PARTITION_SUBTYPE_APP_OTA_0; break;
    case MFD_SLOT_OTA1: subtype = ESP_PARTITION_SUBTYPE_APP_OTA_1; break;
    case MFD_SLOT_OTA2: subtype = (esp_partition_subtype_t)(ESP_PARTITION_SUBTYPE_APP_OTA_MIN + 2); break;
    default: break;
    }
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, subtype, NULL);
}

static const char *ota_state_name(const esp_partition_t *p) {
    esp_ota_img_states_t st;
    if (esp_ota_get_state_partition(p, &st) != ESP_OK) return "no-ota-state";
    switch (st) {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending-verify";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    default: return "undefined";
    }
}

// ---------------------------------------------------------------------------------------------------------------
// HTTP handlers.
// ---------------------------------------------------------------------------------------------------------------
static esp_err_t send_json(httpd_req_t *req, const char *status, const char *body) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
}

static void note_first_request(const char *what) {
    static bool seen;
    if (!seen) {
        seen = true;
        printf("MAINT first-request=%s uptime_ms=%lld\n", what, (long long)now_ms());
    }
}

// Every request must name the board's own address in Host (a page on another site, or a rebinding attack, would not), and
// every request that changes anything must carry the custom action header (a browser cannot add it across sites without a
// preflight, which this server never answers). See mfd/maintenance.h.
static bool guard(httpd_req_t *req, bool changing) {
    char host[48] = {0};
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK || !mfd_host_header_ok(host, S.ip)) {
        printf("MAINT refused request uri=%.40s reason=host\n", req->uri);
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "wrong host");
        return false;
    }
    if (changing) {
        char action[24] = {0};
        if (httpd_req_get_hdr_value_str(req, MFD_MAINT_ACTION_HEADER, action, sizeof(action)) != ESP_OK ||
            !mfd_action_header_ok(action)) {
            printf("MAINT refused request uri=%.40s reason=action-header\n", req->uri);
            httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "missing action header");
            return false;
        }
    }
    return true;
}
#define GUARD_GET(req) do { if (!guard((req), false)) return ESP_OK; } while (0)
#define GUARD_POST(req) do { if (!guard((req), true)) return ESP_OK; } while (0)

static esp_err_t h_page(httpd_req_t *req) {
    GUARD_GET(req);
    note_first_request("page");
    touch_activity();
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, page_start, page_end - page_start - 1);
}

static esp_err_t h_status(httpd_req_t *req) {
    GUARD_GET(req);
    note_first_request("status");
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    const heap_figures h = heap_now();
    const mfd_slot run_slot = slot_of(running);
    const bool update_slot = run_slot == MFD_SLOT_OTA1 || run_slot == MFD_SLOT_OTA2;
    const esp_partition_t *other = update_slot ? partition_of(mfd_update_target(run_slot)) : NULL;
    char body[820];
    snprintf(body, sizeof(body),
             "{\"ok\":true,\"project\":\"%.31s\",\"version\":\"%.31s\",\"idf\":\"%.31s\",\"slot\":\"%s\","
             "\"ota_state\":\"%s\",\"boot\":\"%s\",\"update_target\":\"%s\",\"confirmed\":%s,\"clients\":%d,"
             "\"uptime_s\":%lld,\"state\":\"%s\",\"other_slot\":\"%s\",\"other_state\":\"%s\",\"heap\":{\"internal_free\":%u,\"internal_min\":%u,"
             "\"internal_largest\":%u,\"psram_free\":%u,\"psram_min\":%u,\"psram_largest\":%u}}",
             app->project_name, app->version, app->idf_ver, mfd_slot_name(slot_of(running)), ota_state_name(running),
             mfd_boot_name(S.mode), mfd_slot_name(mfd_update_target(slot_of(running))), S.confirmed ? "true" : "false",
             S.clients, (long long)(now_ms() / 1000), S.state, other ? mfd_slot_name(slot_of(other)) : "none",
             other ? ota_state_name(other) : "none", (unsigned)h.int_free, (unsigned)h.int_min,
             (unsigned)h.int_largest, (unsigned)h.ps_free, (unsigned)h.ps_min, (unsigned)h.ps_largest);
    return send_json(req, "200 OK", body);
}

typedef struct {
    httpd_req_t *req;
    const card_folder *folder;
    bool first;
    size_t used;
    char text[1024]; // many entries a send: one small packet per log was most of the time left
} log_items;

static void log_item(void *context, const char *name, uint32_t bytes) {
    log_items *l = context;
    if (!l->folder->valid(name)) return;
    if (l->used + 64 > sizeof(l->text)) {
        httpd_resp_send_chunk(l->req, l->text, (ssize_t)l->used);
        l->used = 0;
    }
    l->used += (size_t)snprintf(l->text + l->used, sizeof(l->text) - l->used, "%s{\"name\":\"%.12s\",\"bytes\":%" PRIu32 "}", l->first ? "" : ",", name, bytes);
    l->first = false;
}

// GET /logs and GET /crashes.
static esp_err_t h_list(httpd_req_t *req) {
    GUARD_GET(req);
    touch_activity();
    card_refresh(false);
    xSemaphoreTake(card_lock, portMAX_DELAY);
    char head[256];
    snprintf(head, sizeof(head),
             "{\"card\":{\"ok\":%s,\"state\":\"%s\",\"name\":\"%s\",\"total\":%" PRIu64 ",\"free\":%" PRIu64
             "},\"files\":[",
             S.card_ok ? "true" : "false", S.card_state, S.card_ok ? S.card_name : "", S.card_ok ? S.card_total : 0,
             S.card_ok ? S.card_free : 0);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_send_chunk(req, head, HTTPD_RESP_USE_STRLEN);
    log_items items = {.req = req, .folder = req->user_ctx, .first = true};
    if (S.card_ok) sd_maint_list(items.folder->name, log_item, &items);
    if (items.used) httpd_resp_send_chunk(req, items.text, (ssize_t)items.used);
    xSemaphoreGive(card_lock);
    httpd_resp_send_chunk(req, "]}", HTTPD_RESP_USE_STRLEN);
    return httpd_resp_send_chunk(req, NULL, 0);
}

static bool send_all(httpd_req_t *req, const char *buf, size_t len) {
    while (len) {
        const int n = httpd_send(req, buf, len);
        if (n <= 0)
            return false;
        buf += n;
        len -= (size_t)n;
    }
    return true;
}

// The card read and the network send overlap: a reader task fills PSRAM buffers from the card while this task sends the
// previous one (the card reads at about 0.7 MB/s and the radio sends at about 1.8 MB/s, so in series they add).
#define DL_BUFS 4
// The card reader task runs on core 1, with the HTTP task, not core 0 with the Wi-Fi task: five alternating 10 MB downloads took
// 7.60 to 7.86 s there against 8.77 to 8.87 s on core 0 (docs/verification/radio/wifi-maintenance.md).
#define MFD_DL_READER_CORE 1
typedef struct { int idx; size_t len; } dl_item;
typedef struct {
    int fd; // open()/read(), not fopen()/fread(): a stdio FILE refills through a 128-byte buffer, one sector per FatFs request
    uint64_t remaining;
    char *buf[DL_BUFS];
    QueueHandle_t freeq, fullq;
    SemaphoreHandle_t done;
    int64_t us_read, us_wait, us_send; // where the time goes (reader: card; sender: waiting for data, sending)
    uint32_t stack_free;               // reader task stack never used, bytes (uxTaskGetStackHighWaterMark)
} dl_ctx;

static void dl_reader(void *arg) {
    dl_ctx *c = (dl_ctx *)arg;
    for (;;) {
        int idx;
        dl_item item = {-1, 0};
        if (xQueueReceive(c->freeq, &idx, portMAX_DELAY) != pdTRUE) break;
        if (idx < 0 || c->remaining == 0) {
            xQueueSend(c->fullq, &item, portMAX_DELAY);
            break;
        }
        const size_t want = c->remaining < XFER_BYTES ? (size_t)c->remaining : XFER_BYTES;
        const int64_t tr = esp_timer_get_time();
        const int rn = read(c->fd, c->buf[idx], want);
        const size_t got = rn > 0 ? (size_t)rn : 0;
        c->us_read += esp_timer_get_time() - tr;
        if (got == 0) {
            xQueueSend(c->fullq, &item, portMAX_DELAY);
            break;
        }
        c->remaining -= got;
        item.idx = idx;
        item.len = got;
        xQueueSend(c->fullq, &item, portMAX_DELAY);
    }
    c->stack_free = uxTaskGetStackHighWaterMark(NULL);
    xSemaphoreGive(c->done);
    vTaskDelete(NULL);
}

// Sends `count` bytes from the open file at its current position. Returns the bytes sent; *ok is false on a failed send
// or a short read.
static uint64_t send_file_pipelined(httpd_req_t *req, int fd, uint64_t count, bool *ok) {
    dl_ctx c = {.fd = fd, .remaining = count};
    c.freeq = xQueueCreate(DL_BUFS + 1, sizeof(int));
    c.fullq = xQueueCreate(DL_BUFS + 1, sizeof(dl_item));
    c.done = xSemaphoreCreateBinary();
    bool ready = c.freeq && c.fullq && c.done;
    for (int i = 0; i < DL_BUFS && ready; ++i) {
        c.buf[i] = heap_caps_malloc(XFER_BYTES, MALLOC_CAP_SPIRAM);
        ready = c.buf[i] != NULL;
    }
    uint64_t sent = 0;
    *ok = ready;
    if (ready && xTaskCreatePinnedToCore(dl_reader, "dl_read", 4096, &c, 3, NULL, MFD_DL_READER_CORE) != pdPASS)
        ready = *ok = false;
    if (ready) {
        for (int i = 0; i < DL_BUFS; ++i)
            xQueueSend(c.freeq, &i, 0);
        bool failed = false;
        for (;;) {
            dl_item item;
            const int64_t tw = esp_timer_get_time();
            xQueueReceive(c.fullq, &item, portMAX_DELAY);
            c.us_wait += esp_timer_get_time() - tw;
            if (item.idx < 0)
                break;
            if (!failed) {
                const int64_t ts = esp_timer_get_time();
                failed = !send_all(req, c.buf[item.idx], item.len);
                c.us_send += esp_timer_get_time() - ts;
                if (!failed) {
                    sent += item.len;
                    touch_activity();
                } else {
                    *ok = false;
                }
            }
            int give = failed ? -1 : item.idx; // after a failure the reader is told to stop
            xQueueSend(c.freeq, &give, portMAX_DELAY);
        }
        xSemaphoreTake(c.done, portMAX_DELAY);
        if (sent < count) *ok = false;
        printf("MAINT download split read_ms=%lld wait_ms=%lld send_ms=%lld reader_stack_free=%u\n", (long long)(c.us_read / 1000),
               (long long)(c.us_wait / 1000), (long long)(c.us_send / 1000), (unsigned)c.stack_free);
    }
    for (int i = 0; i < DL_BUFS; ++i)
        heap_caps_free(c.buf[i]);
    if (c.freeq) vQueueDelete(c.freeq);
    if (c.fullq) vQueueDelete(c.fullq);
    if (c.done) vSemaphoreDelete(c.done);
    return sent;
}

// GET /all.tar and GET /crashes.tar: every file of the folder in one request, as a ustar archive (mode 0644, the file's size).
// One TCP connection and one request instead of one per file, and the Content-Length is known up front because every
// size is read first. No compression and no resume: an interrupted transfer starts again (the per-file route keeps Range).
// More than 2048 files are refused with a message, not truncated.
typedef struct {
    char name[16];
    uint32_t size;
} tar_entry;
typedef struct {
    dl_ctx c;
    const card_folder *folder;
    tar_entry *list;
    unsigned count;
} tar_ctx;

static void tar_header(uint8_t *h, const char *name, uint32_t size) {
    memset(h, 0, 512);
    snprintf((char *)h, 100, "%s", name);
    snprintf((char *)h + 100, 8, "%07o", 0644);
    snprintf((char *)h + 108, 8, "%07o", 0);
    snprintf((char *)h + 116, 8, "%07o", 0);
    snprintf((char *)h + 124, 12, "%011lo", (unsigned long)size);
    snprintf((char *)h + 136, 12, "%011o", 0);
    memset(h + 148, ' ', 8);
    h[156] = '0';
    memcpy(h + 257, "ustar", 5);
    memcpy(h + 263, "00", 2);
    unsigned sum = 0;
    for (int i = 0; i < 512; ++i) sum += h[i];
    snprintf((char *)h + 148, 7, "%06o", sum);
    h[154] = 0;
    h[155] = ' ';
}

static void tar_reader(void *arg) {
    tar_ctx *t = (tar_ctx *)arg;
    dl_ctx *c = &t->c;
    int idx = -1;
    size_t fill = 0; // bytes in the buffer being built
    bool stop = false;
    dl_item item = {-1, 0};
    // Take a free buffer; a negative index from the sender means stop.
#define TAR_GET()                                                                    \
    do {                                                                             \
        if (xQueueReceive(c->freeq, &idx, portMAX_DELAY) != pdTRUE || idx < 0) { stop = true; } \
        fill = 0;                                                                    \
    } while (0)
#define TAR_FLUSH()                                                                  \
    do {                                                                             \
        if (!stop && fill) {                                                         \
            item.idx = idx; item.len = fill;                                         \
            xQueueSend(c->fullq, &item, portMAX_DELAY);                              \
            idx = -1; fill = 0;                                                      \
        }                                                                            \
    } while (0)
    TAR_GET();
    for (unsigned k = 0; k < t->count && !stop; ++k) {
        char path[48];
        snprintf(path, sizeof(path), SD_MOUNT_POINT "/%s/%s", t->folder->name, t->list[k].name);
        const int fd = open(path, O_RDONLY);
        uint32_t size = t->list[k].size;
        // A file that cannot be opened is archived as an empty member, but the Content-Length announced up front counts its
        // full size, so the transfer ends short and is logged complete=0. The archive is damaged then; it is not padded.
        if (fd < 0) size = 0;
        uint8_t header[512];
        tar_header(header, t->list[k].name, size);
        // header
        for (size_t off = 0; off < 512 && !stop;) {
            const size_t n = 512 - off < XFER_BYTES - fill ? 512 - off : XFER_BYTES - fill;
            memcpy(c->buf[idx] + fill, header + off, n);
            fill += n; off += n;
            if (fill == XFER_BYTES) { TAR_FLUSH(); TAR_GET(); }
        }
        // data
        uint32_t left = size;
        while (left && !stop) {
            const size_t room = XFER_BYTES - fill;
            const size_t want = left < room ? left : room;
            const int64_t tr = esp_timer_get_time();
            const int rn = fd >= 0 ? read(fd, c->buf[idx] + fill, want) : 0;
            const size_t got = rn > 0 ? (size_t)rn : 0;
            c->us_read += esp_timer_get_time() - tr;
            if (got == 0) { stop = true; c->remaining = 1; break; } // short file: the archive is damaged, flag it
            fill += got; left -= (uint32_t)got;
            if (fill == XFER_BYTES) { TAR_FLUSH(); TAR_GET(); }
        }
        if (fd >= 0) close(fd);
        // padding to 512
        size_t pad = (512 - (size % 512)) % 512;
        while (pad && !stop) {
            const size_t n = pad < XFER_BYTES - fill ? pad : XFER_BYTES - fill;
            memset(c->buf[idx] + fill, 0, n);
            fill += n; pad -= n;
            if (fill == XFER_BYTES) { TAR_FLUSH(); TAR_GET(); }
        }
        touch_activity();
    }
    // end of archive: two zero blocks
    size_t endpad = 1024;
    while (endpad && !stop) {
        const size_t n = endpad < XFER_BYTES - fill ? endpad : XFER_BYTES - fill;
        memset(c->buf[idx] + fill, 0, n);
        fill += n; endpad -= n;
        if (fill == XFER_BYTES) { TAR_FLUSH(); TAR_GET(); }
    }
    TAR_FLUSH();
    item.idx = -1; item.len = 0;
    xQueueSend(c->fullq, &item, portMAX_DELAY);
    c->stack_free = uxTaskGetStackHighWaterMark(NULL);
    xSemaphoreGive(c->done);
    vTaskDelete(NULL);
}

static esp_err_t h_tar(httpd_req_t *req) {
    GUARD_GET(req);
    const card_folder *folder = req->user_ctx;
    touch_activity();
    card_refresh(false);
    if (!S.card_ok)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no card");
    xSemaphoreTake(card_lock, portMAX_DELAY);
    tar_entry *list = heap_caps_malloc(sizeof(tar_entry) * 2048, MALLOC_CAP_SPIRAM);
    unsigned count = 0;
    uint64_t total = 1024;
    char dir[24];
    snprintf(dir, sizeof(dir), SD_MOUNT_POINT "/%s", folder->name);
    DIR *d = list ? opendir(dir) : NULL;
    bool too_many = false;
    for (struct dirent *e; d && (e = readdir(d));) {
        if (!folder->valid(e->d_name)) continue;
        if (count >= 2048) { too_many = true; break; }
        char path[sizeof(dir) + 2 + sizeof(e->d_name)];
        struct stat st;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || (uint64_t)st.st_size > 0x7fffffffull) continue;
        snprintf(list[count].name, sizeof(list[count].name), "%.15s", e->d_name); // valid names are at most 12 characters
        list[count].size = (uint32_t)st.st_size;
        total += 512 + (((uint64_t)st.st_size + 511) / 512) * 512;
        ++count;
    }
    if (d) closedir(d);
    if (too_many) { // never drop files without telling the client
        heap_caps_free(list);
        xSemaphoreGive(card_lock);
        printf("MAINT download-all refused files>2048\n");
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "more than 2048 files: download them one at a time");
    }
    static tar_ctx t;
    memset(&t, 0, sizeof(t));
    t.folder = folder;
    t.list = list;
    t.count = count;
    dl_ctx *c = &t.c;
    c->freeq = xQueueCreate(DL_BUFS + 1, sizeof(int));
    c->fullq = xQueueCreate(DL_BUFS + 1, sizeof(dl_item));
    c->done = xSemaphoreCreateBinary();
    bool ready = list && c->freeq && c->fullq && c->done;
    for (int i = 0; i < DL_BUFS && ready; ++i) {
        c->buf[i] = heap_caps_malloc(XFER_BYTES, MALLOC_CAP_SPIRAM);
        ready = c->buf[i] != NULL;
    }
    char head[220];
    const int hl = snprintf(head, sizeof(head),
                            "HTTP/1.1 200 OK\r\nContent-Type: application/x-tar\r\nContent-Length: %" PRIu64
                            "\r\nContent-Disposition: attachment; filename=\"%s\"\r\nConnection: close\r\n\r\n",
                            total, folder->tar);
    uint64_t sent = 0;
    bool ok = ready && send_all(req, head, (size_t)hl);
    const int64_t t0 = esp_timer_get_time();
    if (ok && xTaskCreatePinnedToCore(tar_reader, "tar_read", 4096, &t, 3, NULL, MFD_DL_READER_CORE) != pdPASS) ok = false;
    if (ok) {
        set_state("Sending all files");
        for (int i = 0; i < DL_BUFS; ++i) xQueueSend(c->freeq, &i, 0);
        bool failed = false;
        for (;;) {
            dl_item item;
            xQueueReceive(c->fullq, &item, portMAX_DELAY);
            if (item.idx < 0) break;
            if (!failed) {
                failed = !send_all(req, c->buf[item.idx], item.len);
                if (!failed) { sent += item.len; touch_activity(); }
            }
            int give = failed ? -1 : item.idx;
            xQueueSend(c->freeq, &give, portMAX_DELAY);
        }
        xSemaphoreTake(c->done, portMAX_DELAY);
        ok = !failed && sent == total && c->remaining == 0;
    }
    const int64_t us = esp_timer_get_time() - t0;
    for (int i = 0; i < DL_BUFS; ++i) heap_caps_free(c->buf[i]);
    if (c->freeq) vQueueDelete(c->freeq);
    if (c->fullq) vQueueDelete(c->fullq);
    if (c->done) vSemaphoreDelete(c->done);
    heap_caps_free(list);
    xSemaphoreGive(card_lock);
    printf("MAINT download-all folder=%s files=%u bytes=%" PRIu64 " announced=%" PRIu64 " complete=%d ms=%lld kbytes_per_s=%lld reader_stack_free=%u\n", folder->name, count,
           sent, total, ok, (long long)(us / 1000), us > 0 ? (long long)(sent * 1000000 / us / 1024) : 0, (unsigned)c->stack_free);
    print_mem("download-all-end");
    set_state("Ready");
    return ESP_OK;
}

static esp_err_t h_file_get(httpd_req_t *req) {
    GUARD_GET(req);
    const card_folder *folder = req->user_ctx;
    touch_activity();
    const char *uri = req->uri;
    const size_t prefix = strlen(folder->route);
    if (strncmp(uri, folder->route, prefix) != 0)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such file");
    char name[24];
    const char *n = uri + prefix;
    size_t len = strcspn(n, "?");
    if (len >= sizeof(name))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    memcpy(name, n, len);
    name[len] = '\0';
    if (!folder->valid(name))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    card_refresh(false);
    if (!S.card_ok)
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no card");
    char path[64];
    snprintf(path, sizeof(path), SD_MOUNT_POINT "/%s/%s", folder->name, name);
    struct stat st;
    xSemaphoreTake(card_lock, portMAX_DELAY);
    const int fd = stat(path, &st) == 0 && S_ISREG(st.st_mode) ? open(path, O_RDONLY) : -1;
    if (fd < 0) {
        xSemaphoreGive(card_lock);
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no such file");
    }
    const uint64_t size = (uint64_t)st.st_size;
    uint64_t first = 0, last = size ? size - 1 : 0;
    bool partial = false;
    char range[64];
    if (httpd_req_get_hdr_value_str(req, "Range", range, sizeof(range)) == ESP_OK) {
        if (mfd_parse_range(range, size, &first, &last)) {
            partial = true;
        } else if (size > 0) { // unsatisfiable or unsupported form
            close(fd);
            xSemaphoreGive(card_lock);
            char h416[160];
            snprintf(h416, sizeof(h416),
                     "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%" PRIu64
                     "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
                     size);
            send_all(req, h416, strlen(h416));
            return ESP_OK;
        }
    }
    const uint64_t count = size ? last - first + 1 : 0;
    char head[300];
    int hl;
    if (partial)
        hl = snprintf(head, sizeof(head),
                      "HTTP/1.1 206 Partial Content\r\nContent-Type: application/octet-stream\r\nContent-Length: %" PRIu64
                      "\r\nContent-Range: bytes %" PRIu64 "-%" PRIu64 "/%" PRIu64
                      "\r\nAccept-Ranges: bytes\r\nContent-Disposition: attachment; filename=\"%s\"\r\n"
                      "Connection: close\r\n\r\n",
                      count, first, last, size, name);
    else
        hl = snprintf(head, sizeof(head),
                      "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %" PRIu64
                      "\r\nAccept-Ranges: bytes\r\nContent-Disposition: attachment; filename=\"%s\"\r\n"
                      "Connection: close\r\n\r\n",
                      count, name);
    const int64_t t0 = esp_timer_get_time();
    bool ok = send_all(req, head, (size_t)hl) && lseek(fd, (off_t)first, SEEK_SET) == (off_t)first;
    uint64_t sent = 0;
    set_state("Sending %s", name);
    if (ok)
        sent = send_file_pipelined(req, fd, count, &ok);
    const int64_t us = esp_timer_get_time() - t0;
    close(fd);
    xSemaphoreGive(card_lock);
    printf("MAINT download name=%s bytes=%" PRIu64 " range=%d complete=%d ms=%lld kbytes_per_s=%lld\n", name, sent,
           partial, ok && sent == count, (long long)(us / 1000), us > 0 ? (long long)(sent * 1000000 / us / 1024) : 0);
    print_mem("download-end");
    set_state("Ready");
    return ESP_OK;
}

static esp_err_t h_clear(httpd_req_t *req) {
    GUARD_POST(req);
    touch_activity();
    char confirm[24] = {0};
    if (httpd_req_get_hdr_value_str(req, "X-Confirm", confirm, sizeof(confirm)) != ESP_OK ||
        strcmp(confirm, "clear-logs") != 0)
        return send_json(req, "400 Bad Request", "{\"ok\":false,\"error\":\"missing confirmation\"}");
    card_refresh(true);
    xSemaphoreTake(card_lock, portMAX_DELAY);
    if (!S.card_ok) {
        char body[160];
        snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"card: %s\"}", S.card_state);
        xSemaphoreGive(card_lock);
        return send_json(req, "409 Conflict", body);
    }
    uint64_t total = 0, free_before = 0, free_after = 0;
    sd_maint_info(&total, &free_before, NULL, 0);
    set_state("Clearing logs");
    const int64_t clear_t0 = esp_timer_get_time();
    unsigned deleted = 0, failed = 0;
    uint64_t bytes = 0;
    DIR *d = opendir(SD_LOGS);
    // Only names the ride logger writes (mfd_log_name_valid) are ever deleted; nothing else on the card is touched.
    for (struct dirent *e; d && (e = readdir(d));) {
        if (!mfd_log_name_valid(e->d_name))
            continue;
        char path[sizeof(SD_LOGS) + 2 + sizeof(e->d_name)];
        struct stat st;
        snprintf(path, sizeof(path), SD_LOGS "/%s", e->d_name);
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        if (unlink(path) == 0) {
            ++deleted;
            bytes += (uint64_t)st.st_size;
        } else {
            ++failed;
        }
    }
    if (d)
        closedir(d);
    uint64_t total_after = 0;
    const bool info_ok = sd_maint_info(&total_after, &free_after, NULL, 0);
    S.card_total = total_after;
    S.card_free = free_after;
    xSemaphoreGive(card_lock);
    const long long clear_ms = (long long)((esp_timer_get_time() - clear_t0) / 1000);
    char body[360];
    snprintf(body, sizeof(body),
             "{\"ok\":%s,\"deleted\":%u,\"failed\":%u,\"deleted_bytes\":%" PRIu64 ",\"free_before\":%" PRIu64
             ",\"free_after\":%" PRIu64 ",\"total\":%" PRIu64 ",\"ms\":%lld}",
             failed == 0 && info_ok ? "true" : "false", deleted, failed, bytes, free_before, free_after, total_after,
             clear_ms);
    printf("MAINT clear deleted=%u failed=%u deleted_bytes=%" PRIu64 " free_before=%" PRIu64 " free_after=%" PRIu64
           " total=%" PRIu64 " ms=%lld\n",
           deleted, failed, bytes, free_before, free_after, total_after, clear_ms);
    set_state("Ready");
    return send_json(req, "200 OK", body);
}

#ifdef MFD_PICTURES
// The Pictures screen's files (docs/research/pictures-screen.md). The page shows them only when the user opens that part. The browser crops and
// converts: the board receives finished files and never decodes a photo. A file is written under a temporary name, read back and
// checked against the sender's CRC-32, and only then named, so a broken upload leaves nothing the screen would show.
#define SD_PICS SD_MOUNT_POINT "/PICS"
#define PIC_IO_BYTES 4096
#define PIC_THUMB_STEP 4 // a thumbnail is every fourth pixel of every fourth row: 117 x 117

static bool picture_name(const char *uri, char name[13]) {
    const char *n = strrchr(uri, '/');
    if (!n || !mfd_picture_name_valid(n + 1)) return false;
    snprintf(name, 13, "%s", n + 1);
    return true;
}

static esp_err_t picture_fail(httpd_req_t *req, const char *status, const char *reason) {
    char body[120];
    snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", reason);
    printf("MAINT picture ok=0 uri=%.40s reason=%s\n", req->uri, reason);
    set_state("Ready");
    return send_json(req, status, body);
}

static esp_err_t h_pics(httpd_req_t *req) {
    GUARD_GET(req);
    touch_activity();
    card_refresh(false);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    xSemaphoreTake(card_lock, portMAX_DELAY);
    httpd_resp_sendstr_chunk(req, S.card_ok ? "{\"ok\":true,\"files\":[" : "{\"ok\":false,\"files\":[");
    DIR *d = S.card_ok ? opendir(SD_PICS) : NULL;
    bool first = true;
    for (struct dirent *e; d && (e = readdir(d));) {
        if (!mfd_picture_name_valid(e->d_name)) continue;
        char item[20];
        snprintf(item, sizeof(item), "%s\"%.12s\"", first ? "" : ",", e->d_name);
        first = false;
        httpd_resp_sendstr_chunk(req, item);
    }
    if (d) closedir(d);
    xSemaphoreGive(card_lock);
    httpd_resp_sendstr_chunk(req, "]}");
    return httpd_resp_sendstr_chunk(req, NULL);
}

static esp_err_t h_pic_thumb(httpd_req_t *req) {
    GUARD_GET(req);
    touch_activity();
    char name[13], path[32];
    if (!picture_name(req->uri, name)) return picture_fail(req, "400 Bad Request", "bad-name");
    snprintf(path, sizeof(path), SD_PICS "/%s", name);
    card_refresh(false);
    const size_t side = (MFD_PICTURE_SIDE + PIC_THUMB_STEP - 1) / PIC_THUMB_STEP, row = MFD_PICTURE_SIDE * 2;
    uint16_t *out = heap_caps_malloc(side * side * 2, MALLOC_CAP_SPIRAM);
    uint16_t *line = heap_caps_malloc(row, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    xSemaphoreTake(card_lock, portMAX_DELAY);
    const int fd = S.card_ok && out && line ? open(path, O_RDONLY) : -1;
    bool ok = fd >= 0;
    for (size_t y = 0; ok && y < side; ++y) {
        ok = lseek(fd, (off_t)(y * PIC_THUMB_STEP * row), SEEK_SET) >= 0 && read(fd, line, row) == (int)row;
        for (size_t x = 0; ok && x < side; ++x) out[y * side + x] = line[x * PIC_THUMB_STEP];
    }
    if (fd >= 0) close(fd);
    xSemaphoreGive(card_lock);
    heap_caps_free(line);
    esp_err_t err;
    if (ok) {
        httpd_resp_set_type(req, "application/octet-stream");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        err = httpd_resp_send(req, (const char *)out, (ssize_t)(side * side * 2));
    } else {
        err = picture_fail(req, "404 Not Found", "unreadable");
    }
    heap_caps_free(out);
    return err;
}

static const char *picture_receive(httpd_req_t *req, const char *path, uint32_t expected, uint8_t *buf) {
    struct stat st;
    if (stat(path, &st) == 0) return "name-taken";
    unsigned count = 0;
    mkdir(SD_PICS, 0775);
    DIR *d = opendir(SD_PICS);
    for (struct dirent *e; d && (e = readdir(d));) count += mfd_picture_name_valid(e->d_name);
    if (d) closedir(d);
    if (count >= MFD_PICTURES_MAX) return "too-many-pictures";
    const int fd = open(SD_PICS "/UPLOAD.TMP", O_WRONLY | O_CREAT | O_TRUNC, 0664);
    if (fd < 0) return "open-failed";
    const char *fail = NULL;
    size_t got = 0, held = 0;
    const int64_t t0 = now_ms();
    while (!fail && got < MFD_PICTURE_BYTES) {
        const size_t left = MFD_PICTURE_BYTES - got, room = PIC_IO_BYTES - held;
        const int n = httpd_req_recv(req, (char *)buf + held, left < room ? left : room);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && now_ms() - t0 < 60000) continue;
        if (n <= 0) { fail = "connection-lost"; break; }
        got += (size_t)n;
        held += (size_t)n;
        if (held == PIC_IO_BYTES || got == MFD_PICTURE_BYTES) { // whole sectors to the card
            if (write(fd, buf, held) != (int)held) fail = "write-failed";
            held = 0;
        }
        touch_activity();
    }
    if (close(fd) && !fail) fail = "close-failed";
    if (!fail) {
        uint32_t crc = 0;
        const int back = open(SD_PICS "/UPLOAD.TMP", O_RDONLY);
        for (int n; back >= 0 && (n = read(back, buf, PIC_IO_BYTES)) > 0;) crc = esp_rom_crc32_le(crc, buf, (uint32_t)n);
        if (back >= 0) close(back);
        if (crc != expected) fail = "crc-mismatch";
    }
    if (!fail && rename(SD_PICS "/UPLOAD.TMP", path)) fail = "rename-failed";
    if (fail) unlink(SD_PICS "/UPLOAD.TMP");
    return fail;
}

static esp_err_t h_pic_put(httpd_req_t *req) {
    GUARD_POST(req);
    touch_activity();
    char name[13], path[32], crc[12] = {0};
    if (!picture_name(req->uri, name)) return picture_fail(req, "400 Bad Request", "bad-name");
    if (req->content_len != MFD_PICTURE_BYTES) return picture_fail(req, "400 Bad Request", "bad-size");
    if (httpd_req_get_hdr_value_str(req, "X-Crc32", crc, sizeof(crc)) != ESP_OK || strlen(crc) != 8)
        return picture_fail(req, "400 Bad Request", "missing-crc");
    snprintf(path, sizeof(path), SD_PICS "/%s", name);
    card_refresh(false);
    uint8_t *buf = heap_caps_malloc(PIC_IO_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    const int64_t t0 = now_ms();
    set_state("Saving picture");
    xSemaphoreTake(card_lock, portMAX_DELAY);
    const char *fail = !buf ? "no-memory" : !S.card_ok ? "no-card" : picture_receive(req, path, (uint32_t)strtoul(crc, NULL, 16), buf);
    xSemaphoreGive(card_lock);
    heap_caps_free(buf);
    if (fail) return picture_fail(req, "409 Conflict", fail);
    printf("MAINT picture ok=1 name=%s ms=%lld stack_free=%u\n", name, (long long)(now_ms() - t0), (unsigned)uxTaskGetStackHighWaterMark(NULL));
    set_state("Ready");
    return send_json(req, "200 OK", "{\"ok\":true}");
}

static esp_err_t h_pic_delete(httpd_req_t *req) {
    GUARD_POST(req);
    touch_activity();
    char name[13], path[32];
    if (!picture_name(req->uri, name)) return picture_fail(req, "400 Bad Request", "bad-name");
    snprintf(path, sizeof(path), SD_PICS "/%s", name);
    card_refresh(false);
    xSemaphoreTake(card_lock, portMAX_DELAY);
    const bool ok = S.card_ok && unlink(path) == 0;
    xSemaphoreGive(card_lock);
    if (!ok) return picture_fail(req, "409 Conflict", "delete-failed");
    printf("MAINT picture deleted name=%s\n", name);
    return send_json(req, "200 OK", "{\"ok\":true}");
}
#endif

#ifdef MFD_IMU
// IMU radar tilt calibration (imu_task.cpp): the bike upright and still, one still second of the sensor's samples gives the housing's
// pitch and roll, stored in NVS; every attempt is also appended to LOGTILT.TXT in /LOGS (listed above with the ride logs, so it can be
// downloaded). The sampler runs in this boot for this alone (panel.c: imu_start_maintenance).
extern int imu_tilt_page_state(char *json, size_t n);
extern int imu_tilt_page_calibrate(char *json, size_t n);
extern int imu_tilt_page_clear(char *json, size_t n);

static esp_err_t h_tilt(httpd_req_t *req) {
    GUARD_GET(req);
    touch_activity();
    char body[200];
    imu_tilt_page_state(body, sizeof(body));
    return send_json(req, "200 OK", body);
}

static esp_err_t h_tilt_cal(httpd_req_t *req) {
    GUARD_POST(req);
    touch_activity();
    card_refresh(true); // the log file needs the card mounted; a missing card only means "logged":false
    char body[420];
    xSemaphoreTake(card_lock, portMAX_DELAY);
    set_state("Calibrating tilt");
    imu_tilt_page_calibrate(body, sizeof(body)); // about 8 s
    set_state("Ready");
    xSemaphoreGive(card_lock);
    touch_activity();
    return send_json(req, "200 OK", body);
}

static esp_err_t h_tilt_clear(httpd_req_t *req) {
    GUARD_POST(req);
    touch_activity();
    char body[120];
    imu_tilt_page_clear(body, sizeof(body));
    return send_json(req, "200 OK", body);
}
#endif

#ifdef MFD_MAINT_BENCH
// Network-only transfer for the speed record: GET /zero/<bytes> streams <bytes> from a PSRAM buffer, no card involved.
static esp_err_t h_zero(httpd_req_t *req) {
    GUARD_GET(req);
    touch_activity();
    const char *n = strrchr(req->uri, '/');
    const uint64_t total = n ? strtoull(n + 1, NULL, 10) : 0;
    char *buf = heap_caps_malloc(XFER_BYTES, MALLOC_CAP_SPIRAM);
    if (!buf || total == 0) {
        heap_caps_free(buf);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bytes");
    }
    memset(buf, 0x5a, XFER_BYTES);
    char head[160];
    const int hl = snprintf(head, sizeof(head),
                            "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %" PRIu64
                            "\r\nConnection: close\r\n\r\n", total);
    const int64_t t0 = esp_timer_get_time();
    bool ok = send_all(req, head, (size_t)hl);
    uint64_t sent = 0;
    while (ok && sent < total) {
        const size_t c = total - sent < XFER_BYTES ? (size_t)(total - sent) : XFER_BYTES;
        ok = send_all(req, buf, c);
        sent += c;
        touch_activity();
    }
    const int64_t us = esp_timer_get_time() - t0;
    heap_caps_free(buf);
    printf("MAINT zero bytes=%" PRIu64 " ok=%d ms=%lld kbytes_per_s=%lld\n", sent, ok, (long long)(us / 1000),
           us > 0 ? (long long)(sent * 1000000 / us / 1024) : 0);
    return ESP_OK;
}

// Card-read-only timing: `readbench <name> [chunk_kb]` reads the file with a PSRAM buffer and no network.
static void readbench_command(const char *arg) {
    char name[24] = {0};
    unsigned kb = 16;
    char where[8] = "psram", api[8] = "fread";
    sscanf(arg, "%23s %u %7s %7s", name, &kb, where, api);
    const bool internal = !strcmp(where, "dma");
    const bool use_read = !strcmp(api, "read"); // fread through the stdio buffer is the other choice
    if (!mfd_log_name_valid(name) || kb < 1 || kb > 256) { printf("MAINT readbench error=args\n"); return; }
    card_refresh(true);
    xSemaphoreTake(card_lock, portMAX_DELAY);
    char path[48];
    snprintf(path, sizeof(path), SD_LOGS "/%s", name);
    FILE *f = use_read ? NULL : fopen(path, "rb");
    int fd = use_read ? open(path, O_RDONLY) : -1;
    char *buf = heap_caps_malloc((size_t)kb * 1024, internal ? (MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL) : MALLOC_CAP_SPIRAM);
    uint64_t total = 0;
    const int64_t t0 = esp_timer_get_time();
    if (use_read) {
        for (int n; fd >= 0 && buf && (n = read(fd, buf, (size_t)kb * 1024)) > 0;) total += (uint64_t)n;
    } else {
        for (size_t n; f && buf && (n = fread(buf, 1, (size_t)kb * 1024, f)) > 0;) total += n;
    }
    const int64_t us = esp_timer_get_time() - t0;
    if (f) fclose(f);
    if (fd >= 0) close(fd);
    touch_activity();
    heap_caps_free(buf);
    xSemaphoreGive(card_lock);
    printf("MAINT readbench name=%s chunk_kb=%u buf=%s api=%s bytes=%" PRIu64 " ms=%lld kbytes_per_s=%lld\n", name, kb, where, api, total,
           (long long)(us / 1000), us > 0 ? (long long)(total * 1000000 / us / 1024) : 0);
}
#endif

// POST /rollback: boot the other update slot, if it holds an image that was confirmed (state valid). The slot that is
// running is never touched; the choice only changes which image starts next. The previous image comes up in maintenance
// mode (a selected slot starts pending verification) and confirms itself like an update; leave maintenance afterwards.
static esp_err_t h_rollback(httpd_req_t *req) {
    GUARD_POST(req);
    touch_activity();
    const esp_partition_t *running = esp_ota_get_running_partition();
    const mfd_slot run_slot = slot_of(running);
    if (run_slot != MFD_SLOT_OTA1 && run_slot != MFD_SLOT_OTA2)
        return send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"running image is not an update slot\"}");
    const esp_partition_t *other = partition_of(mfd_update_target(run_slot));
    esp_ota_img_states_t st;
    if (!other || esp_ota_get_state_partition(other, &st) != ESP_OK || st != ESP_OTA_IMG_VALID)
        return send_json(req, "409 Conflict", "{\"ok\":false,\"error\":\"the other slot holds no confirmed image\"}");
    if (esp_ota_set_boot_partition(other) != ESP_OK)
        return send_json(req, "500 Internal Server Error", "{\"ok\":false,\"error\":\"set-boot-failed\"}");
    printf("MAINT rollback to=%s\n", mfd_slot_name(slot_of(other)));
    send_json(req, "200 OK", "{\"ok\":true,\"restarting\":true}");
    set_state("Booting %s", mfd_slot_name(slot_of(other)));
    vTaskDelay(pdMS_TO_TICKS(1000));
    fflush(stdout);
    esp_restart();
    return ESP_OK;
}

static esp_err_t h_exit(httpd_req_t *req) {
    GUARD_POST(req);
    send_json(req, "200 OK", "{\"ok\":true,\"restarting\":true}");
    S.exit_requested = true;
    return ESP_OK;
}

// POST /update: the body is the application image, as the release file interceptor650_mfd.bin. Order of checks:
// size against the slot, image header (ESP32-S3 application), then every byte is written to the slot that is not
// running and hashed, esp_ota_end() verifies the image's own checksum and hash, the project name must match this
// firmware, and the SHA-256 (header X-Sha256, from SHA256SUMS) must match if given. Only then is the slot selected for
// the next boot; the running image is never written.
static esp_err_t update_fail(httpd_req_t *req, const char *status, const char *reason) {
    char body[200];
    snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", reason);
    printf("MAINT update ok=0 reason=%s\n", reason);
    set_state("Ready (update refused)");
    return send_json(req, status, body);
}

static esp_err_t h_update(httpd_req_t *req) {
    GUARD_POST(req);
    touch_activity();
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *target = partition_of(mfd_update_target(slot_of(running)));
    if (!target)
        return update_fail(req, "500 Internal Server Error", "no-target-slot");
    if (target == running)
        return update_fail(req, "500 Internal Server Error", "target-is-running-slot");
    char expected[72] = {0};
    const bool have_digest = httpd_req_get_hdr_value_str(req, "X-Sha256", expected, sizeof(expected)) == ESP_OK;
#ifndef MFD_MAINT_BENCH
    // Outside the bench image the sender must say what image it means to send (a SHA256SUMS line, or the file's own digest).
    if (!have_digest)
        return update_fail(req, "400 Bad Request", "digest-required");
#endif
    if (have_digest && !mfd_hex64_valid(expected))
        return update_fail(req, "400 Bad Request", "bad-digest-format");
    const long long total = req->content_len > 0 ? (long long)req->content_len : -1;
    const mfd_upload_result size_ok = mfd_upload_check_size(total, target->size);
    if (size_ok != MFD_UPLOAD_OK)
        return update_fail(req, "400 Bad Request", mfd_upload_name(size_ok));
    char *buf = heap_caps_malloc(XFER_BYTES, MALLOC_CAP_SPIRAM);
    if (!buf)
        return update_fail(req, "500 Internal Server Error", "no-memory");
    esp_ota_handle_t handle = 0;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    bool begun = false;
    size_t received = 0;
    const char *fail = NULL;
    const int64_t t0 = esp_timer_get_time();
    int64_t t_recv = 0, t_hash = 0, t_write = 0, t_begin = 0;
    set_state("Receiving firmware 0%%");
    while (received < (size_t)total) {
        size_t want = (size_t)total - received;
        if (want > XFER_BYTES) want = XFER_BYTES;
        const int64_t ta = esp_timer_get_time();
        int n = httpd_req_recv(req, buf, want);
        t_recv += esp_timer_get_time() - ta;
        if (n == HTTPD_SOCK_ERR_TIMEOUT) { // keep waiting, up to 5 minutes in all
            if (esp_timer_get_time() - t0 > 300LL * 1000000) { fail = "upload-too-slow"; break; }
            continue;
        }
        if (n <= 0) { fail = "connection-lost"; break; }
        if (!begun) {
            // The first read carries at least the 24-byte header unless the sender splits it absurdly small.
            const mfd_upload_result hdr = mfd_upload_check_header((const uint8_t *)buf, (size_t)n);
            if (hdr != MFD_UPLOAD_OK) { fail = mfd_upload_name(hdr); break; }
            const int64_t tbg = esp_timer_get_time();
            if (esp_ota_begin(target, (size_t)total, &handle) != ESP_OK) { fail = "ota-begin-failed"; break; }
            t_begin = esp_timer_get_time() - tbg;
            begun = true;
        }
        const int64_t tb = esp_timer_get_time();
        mbedtls_sha256_update(&sha, (const unsigned char *)buf, (size_t)n);
        const int64_t tc = esp_timer_get_time();
        const esp_err_t werr = esp_ota_write(handle, buf, (size_t)n);
        t_hash += tc - tb;
        t_write += esp_timer_get_time() - tc;
        if (werr != ESP_OK) { fail = "flash-write-failed"; break; }
        received += (size_t)n;
        touch_activity();
        set_state("Receiving firmware %d%%", (int)(received * 100 / (size_t)total));
    }
    heap_caps_free(buf);
    uint8_t digest[32] = {0};
    mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + 2 * i, 3, "%02x", digest[i]);
    const int64_t us = esp_timer_get_time() - t0;
    if (fail) {
        if (begun) esp_ota_abort(handle);
        printf("MAINT update bytes=%u of=%lld ms=%lld\n", (unsigned)received, total, (long long)(us / 1000));
        return update_fail(req, "400 Bad Request", fail);
    }
    if (have_digest && mfd_upload_check_digest(digest, expected) != MFD_UPLOAD_OK) {
        esp_ota_abort(handle);
        return update_fail(req, "400 Bad Request", "digest-mismatch");
    }
    const int64_t te = esp_timer_get_time();
    if (esp_ota_end(handle) != ESP_OK) // the image's own checksum and hash
        return update_fail(req, "400 Bad Request", "image-validation-failed");
    const int64_t t_end = esp_timer_get_time() - te;
    esp_app_desc_t desc;
    if (esp_ota_get_partition_description(target, &desc) != ESP_OK)
        return update_fail(req, "400 Bad Request", "no-app-descriptor");
    if (strncmp(desc.project_name, esp_app_get_description()->project_name, sizeof(desc.project_name)) != 0)
        return update_fail(req, "400 Bad Request", "wrong-project");
    if (esp_ota_set_boot_partition(target) != ESP_OK)
        return update_fail(req, "500 Internal Server Error", "set-boot-failed");
    char body[400];
    snprintf(body, sizeof(body),
             "{\"ok\":true,\"slot\":\"%s\",\"bytes\":%u,\"sha256\":\"%s\",\"digest_checked\":%s,\"version\":\"%.31s\","
             "\"begin_ms\":%lld,\"recv_ms\":%lld,\"hash_ms\":%lld,\"write_ms\":%lld,\"end_verify_ms\":%lld,\"restarting\":true}",
             mfd_slot_name(slot_of(target)), (unsigned)received, hex, have_digest ? "true" : "false", desc.version,
             (long long)(t_begin / 1000), (long long)(t_recv / 1000), (long long)(t_hash / 1000),
             (long long)(t_write / 1000), (long long)(t_end / 1000));
    printf("MAINT update timing begin_ms=%lld recv_ms=%lld hash_ms=%lld write_ms=%lld end_verify_ms=%lld\n", (long long)(t_begin / 1000), (long long)(t_recv / 1000),
           (long long)(t_hash / 1000), (long long)(t_write / 1000), (long long)(t_end / 1000));
    printf("MAINT update ok=1 slot=%s bytes=%u ms=%lld kbytes_per_s=%lld sha256=%s digest_checked=%d version=%.31s\n",
           mfd_slot_name(slot_of(target)), (unsigned)received, (long long)(us / 1000),
           us > 0 ? (long long)((long long)received * 1000000 / us / 1024) : 0, hex, have_digest, desc.version);
    print_mem("update-end");
    send_json(req, "200 OK", body);
    set_state("Installed %s; restarting", mfd_slot_name(slot_of(target)));
    vTaskDelay(pdMS_TO_TICKS(1500)); // let the response reach the browser
    fflush(stdout);
    esp_restart();
    return ESP_OK;
}

// ---------------------------------------------------------------------------------------------------------------
// Access point and server.
// ---------------------------------------------------------------------------------------------------------------
static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    (void)base;
    (void)data;
    if (id == WIFI_EVENT_AP_START) {
        S.ap_up = true;
    } else if (id == WIFI_EVENT_AP_STOP) {
        S.ap_up = false;
    } else if (id == WIFI_EVENT_AP_STACONNECTED) {
        ++S.clients;
        touch_activity();
        printf("MAINT client=joined clients=%d uptime_ms=%lld\n", S.clients, (long long)now_ms());
    } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
        if (S.clients > 0)
            --S.clients;
        printf("MAINT client=left clients=%d\n", S.clients);
    }
}

static void make_password(void) {
    S.pass_stored = maint_get_password(S.pass, sizeof(S.pass));
    if (S.pass_stored)
        return;
    uint8_t random[10];
    bootloader_random_enable(); // a true random source before the radio runs
    esp_fill_random(random, sizeof(random));
    bootloader_random_disable();
    for (size_t i = 0; i < sizeof(random); ++i)
        S.pass[i] = mfd_ap_password_char(random[i]);
    S.pass[sizeof(random)] = '\0';
}

static esp_err_t wifi_ap_start(void) {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ap_netif = esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    wifi_config_t ap = {0};
    snprintf(S.ssid, sizeof(S.ssid), "%s", AP_SSID);
    memcpy(ap.ap.ssid, S.ssid, strlen(S.ssid));
    ap.ap.ssid_len = (uint8_t)strlen(S.ssid);
    memcpy(ap.ap.password, S.pass, strlen(S.pass));
    ap.ap.channel = 1;
    ap.ap.max_connection = 2;
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK; // never an open network
    ap.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
    ap.ap.pmf_cfg.required = false;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    // Do not offer a default gateway: this network leads nowhere, and a client must keep its own internet path.
    for (int i = 0; i < 40; ++i) {
        esp_netif_dhcp_status_t st;
        if (esp_netif_dhcps_get_status(ap_netif, &st) == ESP_OK && st == ESP_NETIF_DHCP_STARTED) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    uint8_t offer_router = 0;
    esp_netif_dhcps_stop(ap_netif);
    esp_netif_dhcps_option(ap_netif, ESP_NETIF_OP_SET, ESP_NETIF_ROUTER_SOLICITATION_ADDRESS, &offer_router, sizeof(offer_router));
    esp_netif_dhcps_start(ap_netif);
    esp_netif_ip_info_t ip;
    if (esp_netif_get_ip_info(ap_netif, &ip) == ESP_OK)
        snprintf(S.ip, sizeof(S.ip), IPSTR, IP2STR(&ip.ip));
    return ESP_OK;
}

static esp_err_t server_start(void) {
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.stack_size = 8192; // internal: the handlers call flash-write code (esp_ota_write)
    c.core_id = 1;       // the Wi-Fi task is on core 0; BLE never runs in this boot
    c.max_open_sockets = 3; // httpd needs 3 of the CONFIG_LWIP_MAX_SOCKETS for itself; one client plus the self-test
    c.max_uri_handlers = 24;
    c.lru_purge_enable = true;
    c.recv_wait_timeout = 10;
    c.send_wait_timeout = 10;
    c.uri_match_fn = httpd_uri_match_wildcard;
    const esp_err_t err = httpd_start(&server, &c);
    if (err != ESP_OK)
        return err;
    static const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = h_page},
        {.uri = "/status", .method = HTTP_GET, .handler = h_status},
        {.uri = "/logs", .method = HTTP_GET, .handler = h_list, .user_ctx = (void *)&LOG_FOLDER},
        {.uri = "/log/*", .method = HTTP_GET, .handler = h_file_get, .user_ctx = (void *)&LOG_FOLDER},
        {.uri = "/all.tar", .method = HTTP_GET, .handler = h_tar, .user_ctx = (void *)&LOG_FOLDER},
        {.uri = "/crashes", .method = HTTP_GET, .handler = h_list, .user_ctx = (void *)&CRASH_FOLDER},
        {.uri = "/crash/*", .method = HTTP_GET, .handler = h_file_get, .user_ctx = (void *)&CRASH_FOLDER},
        {.uri = "/crashes.tar", .method = HTTP_GET, .handler = h_tar, .user_ctx = (void *)&CRASH_FOLDER},
        {.uri = "/clear", .method = HTTP_POST, .handler = h_clear},
        {.uri = "/update", .method = HTTP_POST, .handler = h_update},
        {.uri = "/exit", .method = HTTP_POST, .handler = h_exit},
        {.uri = "/rollback", .method = HTTP_POST, .handler = h_rollback},
#ifdef MFD_PICTURES
        {.uri = "/pics", .method = HTTP_GET, .handler = h_pics},
        {.uri = "/pic/*", .method = HTTP_GET, .handler = h_pic_thumb},
        {.uri = "/pic/*", .method = HTTP_POST, .handler = h_pic_put},
        {.uri = "/pic-delete/*", .method = HTTP_POST, .handler = h_pic_delete},
#endif
#ifdef MFD_IMU
        {.uri = "/tilt", .method = HTTP_GET, .handler = h_tilt},
        {.uri = "/tilt/cal", .method = HTTP_POST, .handler = h_tilt_cal},
        {.uri = "/tilt/clear", .method = HTTP_POST, .handler = h_tilt_clear},
#endif
#ifdef MFD_MAINT_BENCH
        {.uri = "/zero/*", .method = HTTP_GET, .handler = h_zero},
#endif
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); ++i)
        httpd_register_uri_handler(server, &uris[i]);
    S.http_up = true;
    return ESP_OK;
}

// An installed update confirms itself only after the access point is up and the page answers a request made through
// the TCP/IP stack to the board's own address: the point at which maintenance mode is available again.
static bool self_test(void) {
    if (!S.ap_up || !S.http_up || !S.ip[0])
        return false;
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    struct timeval tv = {.tv_sec = 3};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(80)};
    addr.sin_addr.s_addr = inet_addr(S.ip);
    bool ok = false;
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
        char req[96];
        const int rl = snprintf(req, sizeof(req), "GET /status HTTP/1.0\r\nHost: %s\r\n\r\n", S.ip);
        char reply[200] = {0};
        if (send(fd, req, (size_t)rl, 0) > 0) {
            const int n = recv(fd, reply, sizeof(reply) - 1, 0);
            ok = n > 0 && strstr(reply, "200 OK") != NULL;
        }
    }
    close(fd);
    return ok;
}

#ifdef MFD_MAINT_BENCH
// Test files for the speed record (docs/verification/radio/wifi-maintenance.md): `mkbench file <bytes>` writes
// /LOGS/LOG90000.TXT and `mkbench set` writes 329 files LOG90001..LOG90329 with the size spread of a real ride-log set
// (about 85 MB). Content is a xorshift32 stream seeded by the file number, so the PC can regenerate any byte
// independently (tools/maint/bench_content.py) and compare it with what came over Wi-Fi. Never in a release image.
static uint32_t bench_state(unsigned seed) { return (uint32_t)seed * 0x9E3779B1u + 1u; }
static uint32_t bench_next(uint32_t *x) {
    uint32_t v = *x;
    v ^= v << 13;
    v ^= v >> 17;
    v ^= v << 5;
    return *x = v;
}
static uint64_t bench_set_size(unsigned k) { // k = 1..329
    uint32_t x = bench_state(1000u + k);
    const uint64_t u = bench_next(&x) >> 16, u2 = u * u, q = (u2 * u2) >> 32;
    return 4096u + ((q * 1270000ull) >> 32);
}
static bool bench_write(const char *name, unsigned seed, uint64_t bytes, uint64_t *written) {
    char path[48];
    snprintf(path, sizeof(path), SD_LOGS "/%s", name);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    static uint8_t *buf;
    if (!buf) buf = heap_caps_malloc(XFER_BYTES, MALLOC_CAP_SPIRAM);
    uint32_t x = bench_state(seed);
    bool ok = buf != NULL;
    for (uint64_t off = 0; ok && off < bytes;) {
        const size_t n = bytes - off < XFER_BYTES ? (size_t)(bytes - off) : XFER_BYTES;
        for (size_t i = 0; i < n; i += 4) {
            const uint32_t v = bench_next(&x);
            for (size_t j = 0; j < 4 && i + j < n; ++j) buf[i + j] = (uint8_t)(v >> (8 * j));
        }
        ok = fwrite(buf, 1, n, f) == n;
        off += n;
        *written += n;
    }
    ok = (fclose(f) == 0) && ok;
    touch_activity();
    return ok;
}
static void bench_command(const char *arg) {
    card_refresh(true);
    xSemaphoreTake(card_lock, portMAX_DELAY);
    mkdir(SD_LOGS, 0775);
    uint64_t written = 0;
    unsigned files = 0;
    const int64_t t0 = esp_timer_get_time();
    bool ok = S.card_ok;
    if (ok && !strncmp(arg, "file ", 5)) {
        ok = bench_write("LOG90000.TXT", 0, strtoull(arg + 5, NULL, 10), &written);
        files = ok;
    } else if (ok && !strcmp(arg, "set")) {
        for (unsigned k = 1; ok && k <= 329; ++k) {
            char name[16];
            snprintf(name, sizeof(name), "LOG%05u.TXT", 90000u + k);
            ok = bench_write(name, k, bench_set_size(k), &written);
            files += ok;
        }
    } else {
        ok = false;
    }
    const int64_t us = esp_timer_get_time() - t0;
    uint64_t total = 0, free_b = 0;
    sd_maint_info(&total, &free_b, NULL, 0);
    S.card_free = free_b;
    xSemaphoreGive(card_lock);
    printf("MAINT mkbench ok=%d files=%u bytes=%" PRIu64 " ms=%lld kbytes_per_s=%lld\n", ok, files, written,
           (long long)(us / 1000), us > 0 ? (long long)(written * 1000000 / us / 1024) : 0);
}
#endif

static void console_task(void *arg) {
    (void)arg;
    char line[96];
    size_t used = 0;
    for (;;) {
        char ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1)
            continue;
        if (ch == '\r')
            continue;
        if (ch != '\n') {
            if (isprint((unsigned char)ch) && used + 1 < sizeof(line))
                line[used++] = ch;
            continue;
        }
        line[used] = '\0';
        used = 0;
        if (!strcmp(line, "exit") || !strcmp(line, "live") || !strcmp(line, "restart")) {
            S.exit_requested = true;
        } else if (!strcmp(line, "status")) {
            print_mem("console");
            printf("MAINT status ap=%d http=%d clients=%d confirmed=%d card=\"%s\" ssid=%s ip=%s\n", S.ap_up,
                   S.http_up, S.clients, S.confirmed, S.card_state, S.ssid, S.ip);
        } else if (!strncmp(line, "pass ", 5)) {
            const esp_err_t err = maint_set_password(line + 5);
            printf("MAINT pass=%s applies-at-next-maintenance-boot=1\n", esp_err_to_name(err));
#ifdef MFD_MAINT_BENCH
        } else if (!strncmp(line, "mkbench ", 8)) {
            bench_command(line + 8);
        } else if (!strncmp(line, "readbench ", 10)) {
            readbench_command(line + 10);
#endif
        } else if (!strcmp(line, "showpass")) {
            printf("MAINT ssid=%s password=%s stored=%d\n", S.ssid, S.pass, S.pass_stored);
        }
        fflush(stdout);
    }
}

void maint_status_text(char *out, size_t size) {
    char card[48];
    if (S.card_ok)
        snprintf(card, sizeof(card), "Card %.1f of %.1f GB free", (double)S.card_free / 1e9, (double)S.card_total / 1e9);
    else
        snprintf(card, sizeof(card), "Card: %s", S.card_state[0] ? S.card_state : "checking");
    const esp_partition_t *running = esp_ota_get_running_partition();
    int64_t left = ((int64_t)MFD_MAINT_IDLE_EXIT_MS - (now_ms() - S.last_activity_ms)) / 1000;
    if (left < 0) left = 0;
    snprintf(out, size,
             "MAINTENANCE MODE\nNo bike data. Restarts in %d:%02d\nWi-Fi  %s\nPassword  %s\nhttp://%s\n%s\n%s\nslot %s  %d client%s",
             (int)(left / 60), (int)(left % 60), S.ssid, S.pass, S.ip[0] ? S.ip : "...", S.state, card,
             running ? running->label : "?", S.clients, S.clients == 1 ? "" : "s");
}

static void maint_task(void *arg) {
    (void)arg;
    int64_t last_mem = 0, last_selftest = 0;
    print_mem("maintenance-idle-start");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(500));
        const int64_t t = now_ms();
        if (S.http_up && !strcmp(S.state, "Starting"))
            set_state("Ready");
        if (S.pending_verify && !S.confirmed && t - last_selftest >= 2000) {
            last_selftest = t;
            if (self_test()) {
                const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
                maint_boot_cancel_deadline();
                S.confirmed = err == ESP_OK;
                printf("MAINT confirmed=%d err=%s ap=%d http=%d\n", S.confirmed, esp_err_to_name(err), S.ap_up,
                       S.http_up);
                set_state("Update confirmed");
            }
        }
        if (t - last_mem >= 5000) {
            last_mem = t;
            print_mem("periodic");
        }
        if (mfd_maint_should_exit(S.exit_requested, (uint64_t)t, (uint64_t)S.last_activity_ms)) {
            printf("MAINT exit reason=%s restart=1\n", S.exit_requested ? "requested" : "idle-timeout");
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(800)); // let the page's reply go out
            esp_restart();
        }
    }
}

void maint_server_start(maint_boot_info info) {
    S.mode = info.mode;
    S.pending_verify = info.pending_verify;
    set_state("Starting");
    touch_activity();
    card_lock = xSemaphoreCreateMutex();
    usb_serial_jtag_driver_config_t usb = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    if (usb_serial_jtag_driver_install(&usb) == ESP_OK)
        usb_serial_jtag_vfs_use_driver();
    print_mem("before-wifi");
    make_password();
    card_refresh(true); // report the card state at once; a failure changes nothing else
    printf("MAINT card=\"%s\" total=%" PRIu64 " free=%" PRIu64 "\n", S.card_state, S.card_ok ? S.card_total : 0,
           S.card_ok ? S.card_free : 0);
    const esp_err_t wifi = wifi_ap_start();
    const esp_err_t http = server_start();
    printf("MAINT ap=%s http=%s ssid=%s ip=%s auth=wpa2-psk password_stored=%d uptime_ms=%lld\n", esp_err_to_name(wifi),
           esp_err_to_name(http), S.ssid, S.ip, S.pass_stored, (long long)now_ms());
    print_mem("after-wifi-http");
    xTaskCreate(console_task, "maint_con", 6144, NULL, 1, NULL);
    xTaskCreate(maint_task, "maint", 4096, NULL, 2, NULL);
}
