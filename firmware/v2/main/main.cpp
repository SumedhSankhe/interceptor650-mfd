// v2 bench image: the board as a Tripper Dash for the TripperDash++ iOS app.
// Wi-Fi access point at 192.168.1.1 (WPA2), UDP 2000: RSA-1024 handshake, heartbeat acks, navigation records
// logged to the console, RTP video received and decoded, map shown on the display. The packet layouts are in include/mfd/k1g.hpp.
//
// Not logged, by owner rule: anything from call, message, music or joystick records (their payloads are never
// read; only the segment type, sub-type and length are counted). The AES session key is never logged.
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/bignum.h"
#include "mbedtls/rsa.h"

#include "ble_scan.hpp"
#include "display.hpp"
#include "video.hpp"
#include "mfd/k1g.hpp"
#include "../../waveshare/main/maint_boot.h"
#include "../../waveshare/main/sd_log.h"
#include "../../waveshare/main/task_psram.h"
#include "../../waveshare/main/imu_task.hpp"

extern "C" maint_boot_info v2_maint_boot_early(void);  // maint_v2.c
extern "C" void v2_console_start(void);                // console_v2.c
extern "C" void v2_board_health_boot(void);            // board_log_v2.cpp
extern "C" void v2_board_health_sample(void);

static const char *TAG = "v2nav";

namespace {
constexpr char ap_ssid[] = "RE_V2NV_000001";  // the app asks for the network name; shaped like the dash's RE_XXXX_XXXXXX
constexpr char ap_pass[] = "12345678";        // the one passphrase the app uses for every Tripper network
constexpr std::size_t aes_key_size = 32;

mbedtls_rsa_context rsa;
std::array<std::uint8_t, 128> modulus{};
bool have_key = false;
std::uint8_t heartbeat_counter = 0;

int rng(void *, unsigned char *out, size_t len) {
    esp_fill_random(out, len);
    return 0;
}

bool make_key() {
    mbedtls_rsa_init(&rsa);
    mbedtls_rsa_set_padding(&rsa, MBEDTLS_RSA_PKCS_V15, MBEDTLS_MD_NONE);
    const int64_t t0 = esp_timer_get_time();
    int rc = mbedtls_rsa_gen_key(&rsa, rng, nullptr, 1024, 65537);
    if (rc != 0) {
        ESP_LOGE(TAG, "rsa key generation failed rc=-0x%04x", static_cast<unsigned>(-rc));
        return false;
    }
    mbedtls_mpi n;
    mbedtls_mpi_init(&n);
    rc = mbedtls_rsa_export(&rsa, &n, nullptr, nullptr, nullptr, nullptr);
    if (rc == 0) rc = mbedtls_mpi_write_binary(&n, modulus.data(), modulus.size());
    mbedtls_mpi_free(&n);
    if (rc != 0) {
        ESP_LOGE(TAG, "rsa export failed rc=-0x%04x", static_cast<unsigned>(-rc));
        return false;
    }
    ESP_LOGI(TAG, "rsa-1024 key ready in %lld ms", static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    return true;
}

void start_wifi() {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    esp_netif_dhcps_stop(ap);
    esp_netif_ip_info_t ip{};
    ip.ip.addr = esp_ip4addr_aton("192.168.1.1");
    ip.gw.addr = esp_ip4addr_aton("192.168.1.1");
    ip.netmask.addr = esp_ip4addr_aton("255.255.255.0");
    ESP_ERROR_CHECK(esp_netif_set_ip_info(ap, &ip));
    // Do not offer a default gateway: this network leads nowhere, and the phone must keep its cellular route for
    // map tiles, place search and routing (same rule as the v1 maintenance access point).
    uint8_t offer_router = 0;
    esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_ROUTER_SOLICITATION_ADDRESS, &offer_router,
                           sizeof offer_router);
    esp_netif_dhcps_start(ap);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    wifi_config_t wc{};
    std::memcpy(wc.ap.ssid, ap_ssid, sizeof ap_ssid - 1);
    wc.ap.ssid_len = sizeof ap_ssid - 1;
    std::memcpy(wc.ap.password, ap_pass, sizeof ap_pass - 1);
    wc.ap.channel = 6;
    wc.ap.max_connection = 2;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "access point %s up at 192.168.1.1", ap_ssid);
}

void send_to(int sock, const sockaddr_in &peer, const mfd::k1g::Segment *segs, std::size_t n, std::uint8_t seq) {
    std::array<std::uint8_t, 320> out{};
    const auto size = mfd::k1g::build_envelope(segs, n, seq, out.data(), out.size());
    if (size == 0) return;
    sendto(sock, out.data(), size, 0, reinterpret_cast<const sockaddr *>(&peer), sizeof peer);
}

void log_nav(const mfd::k1g::ActiveNav &nav) {
    auto u = [](std::optional<std::uint8_t> v) { return v ? static_cast<int>(*v) : -1; };
    auto d = [](std::optional<std::uint16_t> v) { return v ? static_cast<int>(*v) : -1; };
    ESP_LOGI(TAG, "nav maneuver=%d then=%d dist=%d unit=0x%02x total=%d unit=0x%02x eta=%.4s left=%.6s road=%s",
             u(nav.primary_maneuver), u(nav.secondary_maneuver), d(nav.primary_distance), u(nav.primary_unit),
             d(nav.total_distance), u(nav.total_unit), nav.eta ? nav.eta->data() : "----",
             nav.remaining ? nav.remaining->data() : "------", nav.road_set ? nav.road.data() : "-");
}

void k1g_task(void *) {
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(mfd::k1g::control_port);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock < 0 || bind(sock, reinterpret_cast<sockaddr *>(&local), sizeof local) != 0) {
        ESP_LOGE(TAG, "udp %u bind failed", mfd::k1g::control_port);
        vTaskDelete(nullptr);
        return;
    }
    timeval rcv_timeout{1, 0};  // wake every second to age the screen
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &rcv_timeout, sizeof rcv_timeout);
    ESP_LOGI(TAG, "listening on udp %u", mfd::k1g::control_port);
    mfd::k1g::ActiveNav nav;
    std::array<std::uint8_t, 1500> buf{};
    std::array<mfd::k1g::Segment, mfd::k1g::max_segments> segs{};
    std::uint8_t reply_seq = 0;
    int64_t last_nav_log = 0, last_unk_log = 0, last_rx = 0, last_nav_rx = 0;
    unsigned unk_count = 0, hb_count = 0;
    std::array<std::array<std::uint16_t, 3>, 48> seen_types{};  // type, sub-type, length of every ignored kind
    std::size_t seen_count = 0;
    for (;;) {
        sockaddr_in peer{};
        socklen_t plen = sizeof peer;
        const int got = recvfrom(sock, buf.data(), buf.size(), 0, reinterpret_cast<sockaddr *>(&peer), &plen);
        const int64_t now = esp_timer_get_time();
        if (got <= 0) {
            display_show(nav, now - last_rx < 5000000, now - last_nav_rx < 3000000);
            if (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                static unsigned errors = 0;
                if (errors++ < 5) ESP_LOGE(TAG, "k1g recv failed errno=%d sock=%d count=%u", errno, sock, errors);
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            continue;
        }
        last_rx = now;
        const auto n = mfd::k1g::decode(buf.data(), static_cast<std::size_t>(got), segs.data(), segs.size());
        bool nav_changed = false;
        for (std::size_t i = 0; i < n; ++i) {
            const auto &s = segs[i];
            switch (mfd::k1g::classify(s)) {
            case mfd::k1g::Kind::request_pubkey: {
                if (!have_key) break;
                static const std::uint8_t exponent[3] = {0x01, 0x00, 0x01};
                const mfd::k1g::Segment reply[2] = {mfd::k1g::modulus_segment(modulus.data(), modulus.size()),
                                                    mfd::k1g::exponent_segment(exponent, sizeof exponent)};
                send_to(sock, peer, reply, 2, reply_seq++);
                ESP_LOGI(TAG, "handshake: public key sent");
                break;
            }
            case mfd::k1g::Kind::session_key: {
                std::array<std::uint8_t, 160> plain{};
                std::size_t olen = 0;
                const int rc = have_key ? mbedtls_rsa_pkcs1_decrypt(&rsa, rng, nullptr, &olen, s.payload,
                                                                    plain.data(), plain.size())
                                        : -1;
                bool ok = rc == 0 && olen > aes_key_size;
                bool name_ok = false;
                if (ok) {
                    const std::size_t name_len = olen - aes_key_size;  // the Wi-Fi name, then the 32-byte AES key
                    name_ok = name_len == sizeof ap_ssid - 1 && std::memcmp(plain.data(), ap_ssid, name_len) == 0;
                }
                ESP_LOGI(TAG, "handshake: session key rc=%d bytes=%u ssid_match=%d -> auth %s", rc,
                         static_cast<unsigned>(olen), name_ok ? 1 : 0, ok ? "ok" : "fail");
                const mfd::k1g::Segment reply = mfd::k1g::auth_result_segment(ok);
                send_to(sock, peer, &reply, 1, reply_seq++);
                break;
            }
            case mfd::k1g::Kind::heartbeat: {
                std::array<std::uint8_t, 17> ack{};
                const auto size = mfd::k1g::build_heartbeat_ack(heartbeat_counter++, ack.data(), ack.size());
                sendto(sock, ack.data(), size, 0, reinterpret_cast<sockaddr *>(&peer), sizeof peer);
                ++hb_count;
                break;
            }
            case mfd::k1g::Kind::nav_info:
            case mfd::k1g::Kind::projection:
            case mfd::k1g::Kind::decimal_flag:
                if (mfd::k1g::apply(nav, s)) nav_changed = true;
                break;
            case mfd::k1g::Kind::other:
                // Type, sub-type and length only: no payload bytes are read or printed.
                ++unk_count;
                {
                    bool seen = false;
                    for (std::size_t k = 0; k < seen_count; ++k)
                        if (seen_types[k][0] == s.type && seen_types[k][1] == s.sub && seen_types[k][2] == s.size) seen = true;
                    if (!seen && seen_count < seen_types.size()) {
                        seen_types[seen_count++] = {s.type, s.sub, static_cast<std::uint16_t>(s.size)};
                        ESP_LOGI(TAG, "new segment kind t=%02x s=%02x len=%u", s.type, s.sub,
                                 static_cast<unsigned>(s.size));
                    }
                }
                if (esp_timer_get_time() - last_unk_log > 5000000) {
                    last_unk_log = esp_timer_get_time();
                    ESP_LOGI(TAG, "ignored segments so far %u (last t=%02x s=%02x len=%u), heartbeats %u", unk_count,
                             s.type, s.sub, static_cast<unsigned>(s.size), hb_count);
                }
                break;
            }
        }
        if (nav_changed) last_nav_rx = esp_timer_get_time();
        display_show(nav, true, esp_timer_get_time() - last_nav_rx < 3000000);
        if (nav_changed && esp_timer_get_time() - last_nav_log > 1000000) {
            last_nav_log = esp_timer_get_time();
            log_nav(nav);
        }
    }
}

// RTP H.264 sink on udp 5000 (the phone's video stream). First step only: count and describe packets, never log or
// keep picture content (the map shows the rider's route). Reassembly and decoding come next.
// A UDP socket bound to `port` with a one-second receive timeout (and optionally a larger receive buffer), or -1. Used again when a
// socket has failed: the ride log of 2026-12-09 shows the video socket's recv() failing for good (ENOMEM, then ENOTCONN) some seconds
// after boot, and a loop that retried it at once starved the idle task until the watchdog fired. A new socket works again.
int open_udp(std::uint16_t port, int rcvbuf_bytes) {
    const int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (s < 0) return -1;
    if (bind(s, reinterpret_cast<sockaddr *>(&local), sizeof local) != 0) {
        close(s);
        return -1;
    }
    timeval tmo{1, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tmo, sizeof tmo);
    if (rcvbuf_bytes > 0) setsockopt(s, SOL_SOCKET, SO_RCVBUF, &rcvbuf_bytes, sizeof rcvbuf_bytes);
    return s;
}

void rtp_task(void *) {
    // a keyframe arrives as a burst of about 30 packets; the default buffer holds a few
    constexpr int rtp_rcvbuf = 48 * 1024;
    int sock = open_udp(mfd::k1g::video_port, rtp_rcvbuf);
    if (sock < 0) {
        ESP_LOGE(TAG, "udp %u bind failed", mfd::k1g::video_port);
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "listening on udp %u (rtp)", mfd::k1g::video_port);
    static std::uint8_t buf[1600];
    int64_t window = esp_timer_get_time();
    unsigned packets = 0, bytes = 0, frames = 0, lost = 0, idr = 0, nal_slice = 0, nal_other = 0;
    int last_seq = -1;
    std::uint8_t pt = 0;
    unsigned nal_seen_mask = 0;
    for (;;) {
        const int got = recv(sock, buf, sizeof buf, 0);
        const int64_t now = esp_timer_get_time();
        if (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            // A real socket error (not the one-second receive timeout): say so, then wait, so this never spins and starves the idle task.
            static unsigned errors = 0;
            if (errors++ < 20) ESP_LOGE(TAG, "rtp recv failed errno=%d sock=%d count=%u; reopening", errno, sock, errors);
            close(sock);
            vTaskDelay(pdMS_TO_TICKS(100));
            sock = open_udp(mfd::k1g::video_port, rtp_rcvbuf);
            continue;
        }
        if (got >= 12 && (buf[0] >> 6) == 2) {
            video_push_rtp(buf, static_cast<std::size_t>(got));
            ++packets;
            bytes += static_cast<unsigned>(got);
            pt = buf[1] & 0x7F;
            if (buf[1] & 0x80) ++frames;  // marker bit: the last packet of a picture
            const int seq = (buf[2] << 8) | buf[3];
            if (last_seq >= 0 && seq != ((last_seq + 1) & 0xFFFF)) lost += static_cast<unsigned>((seq - last_seq - 1) & 0xFFFF);
            last_seq = seq;
            const std::size_t hdr = 12 + 4 * (buf[0] & 0x0F);  // CSRC list; no extension handled
            if (static_cast<std::size_t>(got) > hdr) {
                std::uint8_t nal = buf[hdr] & 0x1F;
                if (nal == 28 && static_cast<std::size_t>(got) > hdr + 1) {  // FU-A: the real type is in the FU header
                    if (buf[hdr + 1] & 0x80) nal = buf[hdr + 1] & 0x1F; else nal = 0;
                }
                if (nal == 5) ++idr;
                else if (nal == 1) ++nal_slice;
                else if (nal != 0) ++nal_other;
                if (nal < 32) nal_seen_mask |= 1u << nal;
            }
        }
        if (now - window >= 1000000) {
            if (packets) {
                ESP_LOGI(TAG, "rtp pt=%u packets=%u bytes=%u pictures=%u lost=%u idr=%u slice=%u other=%u nal_types=0x%08x",
                         pt, packets, bytes, frames, lost, idr, nal_slice, nal_other, nal_seen_mask);
            }
            packets = bytes = frames = lost = idr = nal_slice = nal_other = 0;
            window = now;
        }
    }
}

// Twice a second: the OBD screen's values. Only drawn while that screen is up (display_show_obd ignores the call otherwise).
void obd_screen_task(void *) {
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(500));
        const ObdSnapshot s = ble_obd_snapshot();
        ObdView v;
        v.rpm = s.rpm;
        v.speed_kmh = s.speed_kmh;
        v.oil_c = s.oil_c;
        v.intake_c = s.intake_c;
        v.volts = s.volts;
        v.load_pct = s.load_pct;
        v.throttle_pct = s.throttle_pct;
        v.map_kpa = s.map_kpa;
        v.advance_deg = s.advance_deg;
        v.stft1_pct = s.stft1_pct;
        v.stft2_pct = s.stft2_pct;
        v.ride_ms = s.ride_ms;
        v.data_lost = !s.linked || !s.rpm;  // v1: no adapter and a silent ECU are one rider-facing state
        display_show_obd(v);
    }
}

// Soak-test aid: one line every 10 s with the memory figures and the least stack ever left in each task, so a leak or a
// stack that is too small shows up over time. Nothing private is in it.
// Per-core load and the busiest tasks over the last interval, from FreeRTOS run-time counters (microseconds). One line:
//   cpu core0=23% core1=9% | lvgl:c0:11 h264:c1:6 ...   (task:core:percent of one core, only tasks at 1% or more)
// The two idle tasks give each core's idle share. Called by the health task only (the arrays are static to keep its stack small).
void cpu_stats() {
    constexpr UBaseType_t max_tasks = 40;
    static TaskStatus_t now_[max_tasks], before[max_tasks];
    static UBaseType_t before_n = 0;
    static std::uint64_t before_total = 0;
    configRUN_TIME_COUNTER_TYPE total_counter = 0;
    UBaseType_t n = uxTaskGetSystemState(now_, max_tasks, &total_counter);
    const std::uint64_t total = static_cast<std::uint64_t>(esp_timer_get_time());  // the counters are microseconds, as is this
    const std::uint64_t window = total - before_total;
    if (before_n && window > 0) {
        char line[200];
        int len = 0;
        double idle[2] = {0, 0};
        struct Row { const char *name; int core; double pct; } rows[max_tasks];
        int rn = 0;
        for (UBaseType_t i = 0; i < n; ++i) {
            for (UBaseType_t j = 0; j < before_n; ++j) {
                if (before[j].xHandle != now_[i].xHandle) continue;
                const double pct = 100.0 * static_cast<double>(now_[i].ulRunTimeCounter - before[j].ulRunTimeCounter) / static_cast<double>(window);
                const int core = now_[i].xCoreID == tskNO_AFFINITY ? -1 : static_cast<int>(now_[i].xCoreID);
                if (std::strncmp(now_[i].pcTaskName, "IDLE", 4) == 0) {
                    if (core == 0 || core == 1) idle[core] = pct;
                } else if (pct >= 1.0 && rn < static_cast<int>(max_tasks)) {
                    rows[rn++] = {now_[i].pcTaskName, core, pct};
                }
                break;
            }
        }
        len = std::snprintf(line, sizeof line, "cpu core0=%.0f%% core1=%.0f%% |", 100.0 - idle[0], 100.0 - idle[1]);
        for (int i = 0; i < rn && len < static_cast<int>(sizeof line) - 24; ++i)
            len += std::snprintf(line + len, sizeof line - len, " %s:c%c:%.0f", rows[i].name, rows[i].core < 0 ? '*' : '0' + rows[i].core, rows[i].pct);
        ESP_LOGI(TAG, "%s", line);
    }
    std::memcpy(before, now_, sizeof(TaskStatus_t) * n);
    before_n = n;
    before_total = total;
}

void health_task(void *) {
    static const char *names[] = {"k1g", "rtp", "lvgl", "obd", "h264", "obdscr", "nimble_host", "main"};
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        char stacks[160] = "";
        for (const char *n : names) {
            TaskHandle_t t = xTaskGetHandle(n);
            if (t) std::snprintf(stacks + std::strlen(stacks), sizeof stacks - std::strlen(stacks), " %s=%u", n,
                                 static_cast<unsigned>(uxTaskGetStackHighWaterMark(t)));
        }
        ESP_LOGI(TAG, "health up=%us int_free=%u int_min=%u int_largest=%u psram_free=%u psram_min=%u stack_left:%s",
                 static_cast<unsigned>(esp_timer_get_time() / 1000000),
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
                 static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM)), stacks);
        v2_board_health_sample();
        cpu_stats();
    }
}
}  // namespace

void start_links() {
    // The decoder first (about 15 KB of internal RAM), then Bluetooth: its controller needs one 30 KB block of internal RAM (BLE_INIT "Malloc failed" otherwise), and the animation and the
    // other starts below use and fragment that RAM within milliseconds.
    ble_scan_start();
    start_wifi();
    video_start();  // the decoder takes its working memory here (video.cpp), after the radios' buffers and before the other tasks
    have_key = make_key();
    if (MFD_TASK_CREATE(k1g_task, "k1g", 8192, nullptr, 5, nullptr) != pdPASS) ESP_LOGE(TAG, "task k1g not created: internal RAM low (free %u, largest %u)", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    if (MFD_TASK_CREATE(rtp_task, "rtp", 6144, nullptr, 7, nullptr) != pdPASS) ESP_LOGE(TAG, "task rtp not created: internal RAM low (free %u, largest %u)", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    ESP_LOGI(TAG, "internal RAM before the last tasks: free %u, largest block %u", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    if (MFD_TASK_CREATE(health_task, "health", 6144, nullptr, 1, nullptr) != pdPASS) ESP_LOGE(TAG, "task health not created");
    if (MFD_TASK_CREATE(obd_screen_task, "obdscr", 6144, nullptr, 3, nullptr) != pdPASS) ESP_LOGE(TAG, "task obdscr not created: internal RAM low (free %u, largest %u)", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
}

void links_task(void *) {
    start_links();
    vTaskDelete(nullptr);
}

extern "C" void app_main(void) {
    // The ride log is first, as in v1: every console line from here on is also written to the card. Maintenance boots skip it (the
    // card is the maintenance page's then).
    const maint_boot_info maint = v2_maint_boot_early();
    if (maint.mode == MFD_BOOT_NORMAL) {
        sd_log_start();
        v2_board_health_boot();  // the reset reason and this boot's id, the first board line of the log
    }
    ESP_LOGI(TAG, "v2 nav image");
    // Maintenance first, as v1 does: a requested or freshly installed image boots into v1's maintenance server (its access point,
    // page, upload and rollback) and starts nothing else: no K1G, no video, no Bluetooth.
    if (maint.mode != MFD_BOOT_NORMAL) {
        ESP_LOGI(TAG, "maintenance boot (mode %d)", static_cast<int>(maint.mode));
        display_init(true);
        maint_server_start(maint);
        return;
    }
    // NVS is not opened on purpose: this image shares the v1 partition table (the nvs partition holds v1's phone bond), and
    // opening it costs about 24 KB of internal RAM, which this image cannot spare. The radio therefore calibrates in full at
    // every boot (CONFIG_ESP_PHY_CALIBRATION_AND_DATA_STORAGE=n), as it always did.
    v2_console_start();
    display_init();
    // The radios, the decoder and the tasks start on core 1 while the animation plays on this core (v1's parallel start, #75). The
    // links task has a stack in internal RAM, not PSRAM: the radio and PHY start read flash, which a PSRAM stack must never be on.
    if (xTaskCreatePinnedToCore(links_task, "links", 6144, nullptr, 1, nullptr, 1) != pdPASS) {
        ESP_LOGE(TAG, "links task not created; starting after the animation");
        start_links();
    }
    display_play_startup();
    imu_start();  // after the animation, as in v1: the QMI8658 sampler and the raw writer (LOGnnnnn.IMU next to the text log)
}
