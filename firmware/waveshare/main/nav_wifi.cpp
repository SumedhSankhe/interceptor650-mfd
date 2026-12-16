// See nav_wifi.hpp.
#include "nav_wifi.hpp"

#include <array>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <new>
#include <utility>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/bignum.h"
#include "mbedtls/rsa.h"
#include "mfd/k1g.hpp"
#include "mfd/k1g_session.hpp"
#ifdef MFD_MAPNAV_VIDEO
#include "nav_video.hpp"
#endif

namespace navwifi {
namespace {
const char *TAG = "nav";

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

// ---- The RSA key of the handshake ----------------------------------------------------------------------------------------
// A new 1024-bit key at every boot (nothing is stored: the phone checks only the modulus length, 6-app-source.md). The session key
// the phone sends back is decrypted to check the Wi-Fi name and then discarded (mfd/k1g_session.hpp).
int rng(void *, unsigned char *out, size_t len) {
    esp_fill_random(out, len);
    return 0;
}

class RsaCrypto final : public mfd::k1g::Crypto {
public:
    bool generate() {
        mbedtls_rsa_init(&rsa_);
        mbedtls_rsa_set_padding(&rsa_, MBEDTLS_RSA_PKCS_V15, MBEDTLS_MD_NONE);
        const std::int64_t t0 = esp_timer_get_time();
        int rc = mbedtls_rsa_gen_key(&rsa_, rng, nullptr, 1024, 65537);
        if (rc != 0) {
            ESP_LOGE(TAG, "rsa key generation failed rc=-0x%04x", static_cast<unsigned>(-rc));
            return false;
        }
        mbedtls_mpi n;
        mbedtls_mpi_init(&n);
        rc = mbedtls_rsa_export(&rsa_, &n, nullptr, nullptr, nullptr, nullptr);
        if (rc == 0) rc = mbedtls_mpi_write_binary(&n, modulus_.data(), modulus_.size());
        mbedtls_mpi_free(&n);
        if (rc != 0) {
            ESP_LOGE(TAG, "rsa export failed rc=-0x%04x", static_cast<unsigned>(-rc));
            return false;
        }
        ready_ = true;
        ESP_LOGI(TAG, "rsa-1024 key ready in %lld ms", static_cast<long long>((esp_timer_get_time() - t0) / 1000));
        return true;
    }
    bool ready() const override { return ready_; }
    const std::uint8_t *modulus() const override { return modulus_.data(); }
    std::optional<std::size_t> decrypt(const std::uint8_t *cipher, std::size_t size, std::uint8_t *out, std::size_t cap) override {
        if (!ready_ || size != mfd::k1g::rsa_ciphertext_size) return std::nullopt;
        std::size_t olen = 0;
        const int rc = mbedtls_rsa_pkcs1_decrypt(&rsa_, rng, nullptr, &olen, cipher, out, cap);
        if (rc != 0) return std::nullopt;
        return olen;
    }

private:
    mbedtls_rsa_context rsa_{};
    std::array<std::uint8_t, mfd::k1g::modulus_size> modulus_{};
    bool ready_ = false;
};

// ---- The navigation provider behind a lock ------------------------------------------------------------------------------
// The K1G task writes it; the LVGL task, the OBD supervisor (application snapshot) and the ride log read it.
class Source {
public:
    void init() {
        lock_ = xSemaphoreCreateMutex();
        ready_.store(lock_ != nullptr);
    }
    bool ready() const { return ready_.load(); }
    mfd::nav::NavState get(std::uint64_t now) const {
        mfd::nav::NavState st;
        if (!ready_.load()) return st;
        xSemaphoreTake(lock_, portMAX_DELAY);
        st = provider_.get(now);
        xSemaphoreGive(lock_);
        return st;
    }
    // Every call is a no-op without the lock (a failed init), so a navigation fault cannot crash the dash.
    bool ingest(const std::uint8_t *d, std::size_t n, std::uint64_t now) {
        if (!ready_.load()) return false;
        xSemaphoreTake(lock_, portMAX_DELAY);
        const bool k1g = provider_.ingest_packet(d, n, now);
        xSemaphoreGive(lock_);
        return k1g;
    }
    void session_up(std::uint64_t now) {
        if (!ready_.load()) return;
        xSemaphoreTake(lock_, portMAX_DELAY);
        provider_.session_up(now);
        xSemaphoreGive(lock_);
    }
    void session_down(std::uint64_t now) {
        if (!ready_.load()) return;
        xSemaphoreTake(lock_, portMAX_DELAY);
        provider_.session_down(now);
        xSemaphoreGive(lock_);
    }
    std::optional<std::uint32_t> clock(std::uint64_t now) const {
        if (!ready_.load()) return std::nullopt;
        xSemaphoreTake(lock_, portMAX_DELAY);
        auto v = provider_.phone_seconds_of_day(now);
        xSemaphoreGive(lock_);
        return v;
    }
    std::optional<std::uint8_t> battery() const {
        if (!ready_.load()) return std::nullopt;
        xSemaphoreTake(lock_, portMAX_DELAY);
        auto v = provider_.phone_battery_percent();
        xSemaphoreGive(lock_);
        return v;
    }
    void sets(std::uint32_t &incomplete, std::uint32_t &unsupported, std::uint32_t &published) const {
        if (!ready_.load()) return;
        xSemaphoreTake(lock_, portMAX_DELAY);
        incomplete = provider_.incomplete_sets();
        unsupported = provider_.unsupported_sets();
        published = provider_.published_sets();
        xSemaphoreGive(lock_);
    }

private:
    SemaphoreHandle_t lock_ = nullptr;
    std::atomic<bool> ready_{false};
    mfd::nav::K1gProvider provider_;
};

Source source;
RsaCrypto crypto;
std::atomic<int> station_count{0};
std::atomic<const char *> map_state_name{"-"};       // mapnav::name of the Nav++ state, set by the feed (nav_feed.cpp)
std::atomic<const char *> pending_reason{nullptr};  // why the session just ended, for the next "NAV link ev=down" line
std::atomic<TaskHandle_t> k1g_handle{nullptr};  // cleared by the task before it deletes itself

struct Counters {
    std::atomic<std::uint32_t> sessions{0}, handshakes{0}, auth_fail{0}, key_limited{0}, packets{0}, heartbeats{0};
} counters;

// The station's address is never logged: only the count.
// This runs on the system event task (sys_evt, 2304 B stack): it only updates atomics. Logging from here goes through the
// SD log tee (vfprintf into a funopen stream) and overflowed that stack on the first station join (2026-12-14); the k1g task
// logs the joins and leaves and ends the session (station_events()).
std::atomic<std::uint32_t> station_joins{0}, station_leaves{0};
std::atomic<bool> all_stations_left{false};

void wifi_event(void *, esp_event_base_t, std::int32_t id, void *) {
    if (id == WIFI_EVENT_AP_STACONNECTED) {
        station_count.fetch_add(1);
        station_joins.fetch_add(1);
    } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
        if (station_count.load() > 0) {
            if (station_count.fetch_sub(1) == 1) all_stations_left.store(true);
            station_leaves.fetch_add(1);
        }
    }
}

}  // namespace

void log_start_step(const char *step) {
    constexpr std::uint32_t dma = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    ESP_LOGI(TAG, "NAV start step=%s t_ms=%llu int_free=%u int_min=%u int_largest=%u dma_free=%u dma_min=%u dma_largest=%u stack_hwm=%u", step,
             static_cast<unsigned long long>(now_ms()),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(dma)), static_cast<unsigned>(heap_caps_get_minimum_free_size(dma)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(dma)),
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));  // the calling task's stack margin: the task that runs the navigation start (navstart)
}

namespace {
bool start_ap() {
    log_start_step("wifi_before");
    esp_err_t e = esp_netif_init();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_netif_init: %s", esp_err_to_name(e));
        return false;
    }
    e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {  // INVALID_STATE: the default loop already exists
        ESP_LOGE(TAG, "event loop: %s", esp_err_to_name(e));
        return false;
    }
    log_start_step("netif_ready");
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    if (!ap) return false;
    esp_netif_dhcps_stop(ap);
    esp_netif_ip_info_t ip{};
    ip.ip.addr = esp_ip4addr_aton("192.168.1.1");
    ip.gw.addr = esp_ip4addr_aton("192.168.1.1");
    ip.netmask.addr = esp_ip4addr_aton("255.255.255.0");
    esp_netif_set_ip_info(ap, &ip);
    // This network leads nowhere: offer no default gateway, so the phone keeps its cellular route for map tiles, search and
    // routing (the same rule as the maintenance access point).
    std::uint8_t offer_router = 0;
    esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_ROUTER_SOLICITATION_ADDRESS, &offer_router, sizeof offer_router);
    esp_netif_dhcps_start(ap);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    log_start_step("wifi_init_before");
    // The driver's own information lines (station join with its address, block-ack add and delete) are printed on the Wi-Fi task's
    // stack through the SD log tee, which overflowed it during a phone join (2026-12-14, "stack overflow in task wifi" right after
    // "wifi:<ba-del>"). Warnings and errors stay; the joins and leaves are logged by the K1G task ("NAV wifi"), without the address.
    esp_log_level_set("wifi", ESP_LOG_WARN);
    e = esp_wifi_init(&cfg);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init: %s (internal free %u, largest %u)", esp_err_to_name(e),
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        return false;
    }
    log_start_step("wifi_init_after");
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, nullptr);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_AP);
    wifi_config_t wc{};
    std::memcpy(wc.ap.ssid, ssid, sizeof ssid - 1);
    wc.ap.ssid_len = sizeof ssid - 1;
    std::memcpy(wc.ap.password, passphrase, sizeof passphrase - 1);
    wc.ap.channel = 6;
    wc.ap.max_connection = 2;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;  // never an open network
    wc.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
    esp_wifi_set_config(WIFI_IF_AP, &wc);
    esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT20);
    e = esp_wifi_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start: %s", esp_err_to_name(e));
        return false;
    }
    ESP_LOGI(TAG, "access point %s up at 192.168.1.1 (no HTTP server)", ssid);
    log_start_step("wifi_ap");
    return true;
}

template <typename T, typename... A>
T *psram_new(A &&...args) {
    void *p = heap_caps_malloc(sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? new (p) T(std::forward<A>(args)...) : nullptr;
}

// The system event task runs the Wi-Fi event handler and the Wi-Fi task the driver; their stack margins are logged with ours (2026-12-14 overflows).
unsigned task_stack_hwm_bytes(const char *name) {
    TaskHandle_t t = xTaskGetHandle(name);
    return t ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(t)) : 0u;
}

void log_stack_line() {
#ifdef MFD_MAPNAV_VIDEO
    ESP_LOGI(TAG, "NAV stack k1g=%u rtp=%u h264=%u sys_evt=%u wifi=%u", k1g_stack_hwm_bytes(), navvideo::receiver_stack_hwm_bytes(),
             navvideo::decoder_stack_hwm_bytes(), task_stack_hwm_bytes("sys_evt"), task_stack_hwm_bytes("wifi"));
    navvideo::log_decoder_alloc();
    navvideo::log_video_timing();
#else
    ESP_LOGI(TAG, "NAV stack k1g=%u sys_evt=%u wifi=%u", k1g_stack_hwm_bytes(), task_stack_hwm_bytes("sys_evt"), task_stack_hwm_bytes("wifi"));
#endif
}

// Called by the k1g task each time it wakes: logs the station joins and leaves the event handler counted, and ends the
// session once the last station has left the access point.
void station_events(std::uint32_t &seen_joins, std::uint32_t &seen_leaves) {
    const std::uint32_t joins = station_joins.load(), leaves = station_leaves.load();
    for (; seen_joins != joins; ++seen_joins) ESP_LOGI(TAG, "NAV wifi ev=station_join stations=%u", stations());
    for (; seen_leaves != leaves; ++seen_leaves) ESP_LOGI(TAG, "NAV wifi ev=station_leave stations=%u", stations());
    if (all_stations_left.exchange(false) && station_count.load() == 0 && source.ready()) {
        const auto now = now_ms();
        if (source.get(now).link_up) pending_reason.store("station_left");  // only a link that is up can end with this reason
        source.session_down(now);  // the phone left the access point: the session is over
    }
}

void k1g_task(void *) {
    k1g_handle.store(xTaskGetCurrentTaskHandle());
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(mfd::k1g::control_port);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock < 0 || bind(sock, reinterpret_cast<sockaddr *>(&local), sizeof local) != 0) {
        ESP_LOGE(TAG, "udp %u bind failed", unsigned(mfd::k1g::control_port));
        if (sock >= 0) close(sock);
        k1g_handle.store(nullptr);
        vTaskDelete(nullptr);
        return;
    }
    timeval tmo{0, 250 * 1000};  // wake four times a second to run the log rules and age the state
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tmo, sizeof tmo);
    ESP_LOGI(TAG, "listening on udp %u (k1g)", unsigned(mfd::k1g::control_port));

    auto *responder = psram_new<mfd::k1g::Responder>(ssid, sizeof ssid - 1, crypto);
    auto *buf = static_cast<std::uint8_t *>(heap_caps_malloc(1500, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!responder || !buf) {
        ESP_LOGE(TAG, "k1g buffers not allocated");
        close(sock);
        k1g_handle.store(nullptr);
        vTaskDelete(nullptr);
        return;
    }
    mfd::navlog::NavLogger logger;
    // The log line buffer is in PSRAM, not on the stack (8 KB) (a log line is only formatted and written, never read by hardware).
    auto *line = static_cast<char *>(heap_caps_malloc(mfd::navlog::line_max, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!line) {
        ESP_LOGE(TAG, "k1g log buffer not allocated");
        close(sock);
        k1g_handle.store(nullptr);
        vTaskDelete(nullptr);
        return;
    }
    constexpr std::size_t line_size = mfd::navlog::line_max;
    std::uint64_t next_stat = now_ms() + 10000, next_stack = now_ms() + 60000;
    std::uint32_t seen_joins = 0, seen_leaves = 0;
    for (;;) {
        sockaddr_in peer{};
        socklen_t plen = sizeof peer;
        const int got = recvfrom(sock, buf, 1500, 0, reinterpret_cast<sockaddr *>(&peer), &plen);
        std::uint64_t now = now_ms();
        if (got > 0) {
            if (source.ingest(buf, static_cast<std::size_t>(got), now)) {
                ++counters.packets;
                const auto &o = responder->handle(buf, static_cast<std::size_t>(got), ntohl(peer.sin_addr.s_addr), now);
                // Replies go to the phone's address on port 2002. TripperDash++ behaviour (DashSocket.swift:25-27, :94-98,
                // K1GConstants.swift:43): one socket bound to local port 2002 sends to :2000 and receives on it, so the
                // packet's source port is 2002 as well and the reply port is the one the phone listens on.
                peer.sin_port = htons(mfd::k1g::reply_port);
                for (std::size_t i = 0; i < o.reply_count; ++i)
                    sendto(sock, o.replies[i].bytes.data(), o.replies[i].size, 0, reinterpret_cast<sockaddr *>(&peer), sizeof peer);
                counters.heartbeats += o.heartbeats;
                counters.key_limited += o.key_rate_limited;
                if (o.new_handshake) {
                    ++counters.handshakes;
                    if (source.get(now).link_up) pending_reason.store("new_handshake");
                    source.session_down(now);  // a new handshake ends any session in progress
                    if (o.pubkey_unanswered) ESP_LOGW(TAG, "public-key request before the key was ready");
                }
                if (o.auth_failed) {
                    ++counters.auth_fail;
                    ESP_LOGW(TAG, "handshake: session key refused");
                }
                if (o.session_established) {
                    source.session_up(now);
                    ++counters.sessions;
                    ESP_LOGI(TAG, "handshake: session up ssid_match=%d", o.ssid_match ? 1 : 0);
                }
            }
        } else if (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            static unsigned errors = 0;
            if (errors++ < 5) ESP_LOGE(TAG, "k1g recv failed errno=%d", errno);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        station_events(seen_joins, seen_leaves);
        now = now_ms();
#ifdef MFD_MAPNAV_VIDEO
        {   // the decoder finished its warm-up after start() stopped waiting: the video starts now
            std::uint64_t late_ms = 0;
            if (navvideo::poll_late_start(late_ms)) {
                char step[48];
                std::snprintf(step, sizeof step, "decoder_late ready_ms=%llu", static_cast<unsigned long long>(late_ms));
                log_start_step(step);
            }
        }
#endif
        const auto st = source.get(now);
        const char *why = pending_reason.load();
        if (!why && st.session_up && !st.link_up) why = "silent";
        if (logger.link_line(st, now, why, line, line_size)) {
            ESP_LOGI(TAG, "%s", line);
            pending_reason.store(nullptr);
        }
        if (logger.state_line(st, now, line, line_size)) ESP_LOGI(TAG, "%s", line);
        else if (logger.overflowed()) ESP_LOGW(TAG, "NAV state line did not fit (%u bytes)", unsigned(line_size));
        if (now >= next_stat) {
            next_stat = now + 10000;
            mfd::navlog::NavCounters c;
            fill_counters(c);
#ifdef MFD_MAPNAV_VIDEO
            navvideo::fill_counters(c, true);
#endif
            std::uint32_t incomplete = 0, unsupported = 0, published = 0;
            source.sets(incomplete, unsupported, published);
            c.incomplete = incomplete;
            c.unsupported = unsupported;
            c.records = published;
            c.map_state = map_state_name.load();
            if (mfd::navlog::format_stat(line, line_size, static_cast<std::uint32_t>(now / 1000), c)) ESP_LOGI(TAG, "%s", line);
            else ESP_LOGW(TAG, "NAV stat line did not fit (%u bytes)", unsigned(line_size));
        }
        if (now >= next_stack) {
            next_stack = now + 60000;
            log_stack_line();
        }
    }
}
}  // namespace

bool start() {
    source.init();
    if (!start_ap()) {
        ESP_LOGE(TAG, "navigation Wi-Fi not started");
        log_start_step("wifi_failed");
        return false;
    }
    // The handshake needs the key before the first public-key request is answered. The phone retries for about 26 s after joining
    // (6-app-source.md); the key takes under a few seconds, generated here, in the navigation start task (priority 0).
    log_start_step("rsa_before");
    crypto.generate();
    log_start_step("rsa_key");
    // The stack is in internal RAM: docs/verification-imu.md records an unexplained interrupt-watchdog panic with PSRAM stacks on this
    // image and did not show them safe. 8 KB (back from 6 KB, review 2026-12-13): the task decrypts with the RSA private key (mbedTLS unpadding
    // buffer about 1 KB, the exponentiation window, blinding) and holds the responder, logger and AES contexts. Pending a real-session mark
    // ("NAV stack k1g=", every 60 s); the log line buffer stays in PSRAM.
    // 6 KB: the least left of 8 KB over the 2026-12-14 bench sessions (handshakes with the RSA decrypt, a stream, reconnects) was 4,380 B,
    // so 3,812 B used and 2,332 B left at 6 KB. "NAV stack k1g=" every 60 s.
    const bool created = xTaskCreatePinnedToCore(k1g_task, "k1g", 6144, nullptr, 5, nullptr, 0) == pdPASS;  // the task publishes its own handle
    if (!created)
        ESP_LOGE(TAG, "k1g task not created: internal RAM low (free %u, largest %u)",
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    log_start_step("k1g_listener");
    return created;
}

mfd::nav::NavState state(std::uint64_t now) { return source.get(now); }
std::optional<std::uint32_t> phone_seconds_of_day(std::uint64_t now) { return source.clock(now); }
std::optional<std::uint8_t> phone_battery_percent() { return source.battery(); }
void note_map_state(const char *name) { map_state_name.store(name ? name : "-"); }
unsigned stations() { return static_cast<unsigned>(station_count.load() < 0 ? 0 : station_count.load()); }

void fill_counters(mfd::navlog::NavCounters &c) {
    c.stations = stations();
    c.sessions = counters.sessions.load();
    c.handshakes = counters.handshakes.load();
    c.auth_fail = counters.auth_fail.load();
    c.key_limited = counters.key_limited.load();
    c.packets = counters.packets.load();
    c.heartbeats = counters.heartbeats.load();
}

unsigned k1g_stack_hwm_bytes() {
    const TaskHandle_t h = k1g_handle.load();
    return h ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(h)) : 0;
}

}  // namespace navwifi
