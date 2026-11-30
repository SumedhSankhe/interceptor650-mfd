#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <inttypes.h>
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "wifi_bench.h"

#define LINK BIT0
#define ADDRESS BIT1
#define LOST BIT2
#define TAG "wifiq"
static EventGroupHandle_t events;
static esp_netif_t *station, *access_point;
static bool initialized, started, ap_mode;
static int64_t association_us, address_us, lease_deadline;
static uint32_t peer;
static unsigned reason;
extern void wifi_exchange(uint32_t address, char kind, unsigned size, unsigned count);

static void sample(const char *state) {
    multi_heap_info_t in, ex;
    heap_caps_get_info(&in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&ex, MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "state=%s us=%lld free=%u min=%u largest=%u psram=%u psmin=%u pslargest=%u",
             state, (long long)esp_timer_get_time(), (unsigned)in.total_free_bytes,
             (unsigned)in.minimum_free_bytes, (unsigned)in.largest_free_block,
             (unsigned)ex.total_free_bytes, (unsigned)ex.minimum_free_bytes,
             (unsigned)ex.largest_free_block);
}

static void event(void *ctx, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT &&
        (id == WIFI_EVENT_STA_CONNECTED || id == WIFI_EVENT_AP_STACONNECTED)) {
        association_us = esp_timer_get_time();
        xEventGroupClearBits(events, LOST);
        xEventGroupSetBits(events, LINK);
    } else if (base == IP_EVENT && (id == IP_EVENT_STA_GOT_IP || id == IP_EVENT_AP_STAIPASSIGNED)) {
        peer = id == IP_EVENT_STA_GOT_IP ? ((ip_event_got_ip_t *)data)->ip_info.gw.addr
                                         : ((ip_event_ap_staipassigned_t *)data)->ip.addr;
        address_us = esp_timer_get_time();
        xEventGroupSetBits(events, ADDRESS);
    } else if (base == WIFI_EVENT &&
               (id == WIFI_EVENT_STA_DISCONNECTED || id == WIFI_EVENT_AP_STADISCONNECTED)) {
        peer = 0;
        reason =
            id == WIFI_EVENT_STA_DISCONNECTED ? ((wifi_event_sta_disconnected_t *)data)->reason : 0;
        xEventGroupClearBits(events, LINK | ADDRESS);
        xEventGroupSetBits(events, LOST);
    }
}

static esp_err_t shutdown_radio(void) {
    if (started) {
        esp_err_t err = esp_wifi_stop();
        if (err != ESP_OK)
            return err;
        started = false;
    }
    if (initialized) {
        esp_err_t err = esp_wifi_deinit();
        if (err != ESP_OK)
            return err;
        initialized = false;
    }
    peer = 0;
    xEventGroupClearBits(events, LINK | ADDRESS | LOST);
    sample("off");
    return ESP_OK;
}

static esp_err_t start_radio(bool ap, const char *ssid, const char *password) {
    if (initialized || !ssid || !password || strlen(ssid) > 32 || !strlen(ssid) ||
        strlen(password) < 12 || strlen(password) > 63)
        return ESP_ERR_INVALID_ARG;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable = 0;
    sample("before_init");
    int64_t start = esp_timer_get_time();
    esp_err_t err = esp_wifi_init(&init);
    if (err != ESP_OK)
        return err;
    initialized = true;
    ESP_LOGI(TAG, "init_us=%lld", (long long)(esp_timer_get_time() - start));
    sample("initialized");
    wifi_config_t config = {0};
    if (ap) {
        memcpy(config.ap.ssid, ssid, strlen(ssid));
        memcpy(config.ap.password, password, strlen(password));
        config.ap.ssid_len = strlen(ssid);
        config.ap.authmode = WIFI_AUTH_WPA2_PSK;
        config.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
        config.ap.channel = 6;
        config.ap.max_connection = 1;
    } else {
        memcpy(config.sta.ssid, ssid, strlen(ssid));
        memcpy(config.sta.password, password, strlen(password));
        config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    }
    if ((err = esp_wifi_set_storage(WIFI_STORAGE_RAM)) == ESP_OK &&
        (err = esp_wifi_set_mode(ap ? WIFI_MODE_AP : WIFI_MODE_STA)) == ESP_OK &&
        (err = esp_wifi_set_config(ap ? WIFI_IF_AP : WIFI_IF_STA, &config)) == ESP_OK)
        err = esp_wifi_start();
    explicit_bzero(&config, sizeof(config));
    if (err != ESP_OK) {
        shutdown_radio();
        return err;
    }
    ap_mode = ap;
    started = true;
    lease_deadline = esp_timer_get_time() + 1200000000LL;
    sample(ap ? "ap_started" : "disconnected");
    return ESP_OK;
}

static esp_err_t scan(void) {
    wifi_config_t cfg;
    esp_err_t err = esp_wifi_get_config(WIFI_IF_STA, &cfg);
    if (err != ESP_OK)
        return err;
    wifi_scan_config_t scan = {.ssid = cfg.sta.ssid};
    int64_t begin = esp_timer_get_time();
    err = esp_wifi_scan_start(&scan, true);
    wifi_ap_record_t record = {0};
    uint16_t n = 1;
    if (err == ESP_OK)
        err = esp_wifi_scan_get_ap_records(&n, &record);
    bool allowed = err == ESP_OK && n && record.authmode == WIFI_AUTH_WPA2_PSK &&
                   !strncmp((char *)record.ssid, (char *)cfg.sta.ssid, 32);
    if (allowed) {
        cfg.sta.bssid_set = true;
        memcpy(cfg.sta.bssid, record.bssid, 6);
        err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    }
    ESP_LOGI(TAG, "discovered=%d auth=%u scan_us=%lld", allowed, (unsigned)record.authmode,
             (long long)(esp_timer_get_time() - begin));
    explicit_bzero(&cfg, sizeof(cfg));
    return allowed ? err : ESP_ERR_NOT_FOUND;
}

static esp_err_t connect_once(void) {
    wifi_config_t cfg;
    if (esp_wifi_get_config(WIFI_IF_STA, &cfg) != ESP_OK)
        return ESP_FAIL;
    bool pinned = cfg.sta.bssid_set;
    explicit_bzero(&cfg, sizeof(cfg));
    if (!pinned)
        return ESP_ERR_INVALID_STATE;
    xEventGroupClearBits(events, LINK | ADDRESS | LOST);
    int64_t begin = esp_timer_get_time();
    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK)
        return err;
    EventBits_t bits =
        xEventGroupWaitBits(events, ADDRESS | LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(12000));
    if (!(bits & ADDRESS)) {
        ESP_LOGI(TAG, "connect_failed=1 associated=%u reason=%u", (unsigned)!!(bits & LINK),
                 reason);
        esp_wifi_disconnect();
        return ESP_ERR_TIMEOUT;
    }
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK)
        return ESP_FAIL;
    ESP_LOGI(TAG, "assoc_us=%lld dhcp_us=%lld rssi=%d auth=%u", (long long)(association_us - begin),
             (long long)(address_us - association_us), ap.rssi, (unsigned)ap.authmode);
    sample("connected");
    return ESP_OK;
}

static esp_err_t command(char *line) {
    char *cmd = strtok(line, " ");
    if (!cmd)
        return ESP_ERR_INVALID_ARG;
    if (!strcmp(cmd, "sta") || !strcmp(cmd, "ap")) {
        char *ssid = strtok(NULL, " "), *key = strtok(NULL, " ");
        return start_radio(!strcmp(cmd, "ap"), ssid, key);
    }
    if (!strcmp(cmd, "off"))
        return shutdown_radio();
    if (!strcmp(cmd, "ping"))
        return ESP_OK;
    if (!started)
        return ESP_ERR_INVALID_STATE;
    if (!strcmp(cmd, "status")) {
        ESP_LOGI(TAG, "link=%u ip=%u", (unsigned)!!(xEventGroupGetBits(events) & LINK),
                 (unsigned)!!(xEventGroupGetBits(events) & ADDRESS));
        return ESP_OK;
    }
    if (!ap_mode && !strcmp(cmd, "scan"))
        return scan();
    if (!ap_mode && !strcmp(cmd, "join"))
        return connect_once();
    if (!ap_mode && !strcmp(cmd, "leave")) {
        esp_err_t err = esp_wifi_disconnect();
        if (err != ESP_OK)
            return err;
        return xEventGroupWaitBits(events, LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(3000)) & LOST
                   ? ESP_OK
                   : ESP_ERR_TIMEOUT;
    }
    if (!ap_mode && !strcmp(cmd, "nodhcp"))
        return esp_netif_dhcpc_stop(station);
    if (!ap_mode && !strcmp(cmd, "dhcp"))
        return esp_netif_dhcpc_start(station);
    if (!strcmp(cmd, "tx") && (xEventGroupGetBits(events) & ADDRESS) && peer) {
        char *args = strtok(NULL, "");
        char kind;
        unsigned size, count;
        if (!args || sscanf(args, "%c %u %u", &kind, &size, &count) != 3 || !strchr("TUH", kind) ||
            size < 8 || size > 32768 || !count || count > 64 || (kind == 'U' && size > 1200))
            return ESP_ERR_INVALID_ARG;
        wifi_exchange(peer, kind, size, count);
        return ESP_OK;
    }
    return ESP_ERR_INVALID_STATE;
}

static void worker(void *ctx) {
    char line[160];
    size_t used = 0;
    bool discard = false;
    for (;;) {
        if (started && esp_timer_get_time() > lease_deadline)
            shutdown_radio();
        int ch = fgetc(stdin);
        if (ch == EOF) {
            clearerr(stdin);
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            if (used && !discard) {
                line[used] = 0;
                esp_err_t err = command(line);
                ESP_LOGI(TAG, "done=%d", err);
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

void wifi_bench_start(void) {
    esp_log_level_set("wifi", ESP_LOG_ERROR);
    esp_log_level_set("wifi_init", ESP_LOG_ERROR);
    esp_log_level_set("esp_netif_handlers", ESP_LOG_NONE);
    events = xEventGroupCreate();
    if (!events || esp_netif_init() != ESP_OK || esp_event_loop_create_default() != ESP_OK)
        return;
    station = esp_netif_create_default_wifi_sta();
    access_point = esp_netif_create_default_wifi_ap();
    if (!station || !access_point)
        return;
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, event, NULL));
    if (xTaskCreate(worker, "wifi_qualification", 6144, NULL, 3, NULL) != pdPASS)
        ESP_LOGE(TAG, "worker allocation failed");
}
