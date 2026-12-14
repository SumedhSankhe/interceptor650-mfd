#include "video.hpp"

#include <cstdio>
#include <cstring>

#include "display.hpp"
#include "esp_h264_dec_sw.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "video_warmup.h"

static const char *TAG = "v2video";

namespace {
constexpr std::size_t au_cap = 160 * 1024;  // one picture's NAL units with start codes
struct Unit {
    std::uint8_t *data;
    std::size_t size;
};
QueueHandle_t queue = nullptr;
std::uint8_t *au = nullptr;  // assembly buffer in PSRAM
std::size_t au_len = 0;
bool au_open = false, au_damaged = false, need_idr = true;
std::uint32_t au_ts = 0;
int last_seq = -1;
unsigned dropped = 0;
std::atomic<bool> active{true}, resync{false};
volatile unsigned queued = 0, au_bytes_max = 0;
unsigned calls = 0, rc_fail = 0, out_pic = 0, res_fail = 0, size_fail = 0;
int last_rc = 0;
int64_t dec_us = 0, conv_us = 0, commit_us = 0;
unsigned timed = 0;
bool dumped = false;
constexpr bool dump_one_frame = false;  // bench aid: print one decoded picture to the console, once per boot
SemaphoreHandle_t warm_done = nullptr;
unsigned last_out = 0, last_consume = 0, last_w = 0, last_h = 0;

bool append(const std::uint8_t *p, std::size_t n) {
    if (au_len + n > au_cap) {
        au_damaged = true;
        return false;
    }
    std::memcpy(au + au_len, p, n);
    au_len += n;
    return true;
}

void add_nal(const std::uint8_t *nal, std::size_t n) {
    static const std::uint8_t sc[4] = {0, 0, 0, 1};
    if (append(sc, 4)) append(nal, n);
}

void drop_au() {
    au_len = 0;
    au_open = false;
    au_damaged = false;
    need_idr = true;
    ++dropped;
}

void finish_au() {
    if (!au_open) return;
    if (au_damaged || au_len == 0) {
        drop_au();
        return;
    }
    auto *copy = static_cast<std::uint8_t *>(heap_caps_malloc(au_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (copy) std::memcpy(copy, au, au_len);
    if (au_len > au_bytes_max) au_bytes_max = static_cast<unsigned>(au_len);
    Unit u{copy, au_len};
    if (!copy || xQueueSend(queue, &u, 0) != pdTRUE) {  // the decoder is behind: drop, and wait for a keyframe
        if (copy) heap_caps_free(copy);
        drop_au();
        return;
    }
    au_len = 0;
    au_open = false;
    ++queued;
}

bool has_idr(const std::uint8_t *d, std::size_t n) {
    for (std::size_t i = 0; i + 4 < n; ++i)
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 0 && d[i + 3] == 1 && (d[i + 4] & 0x1F) == 5) return true;
    return false;
}

inline std::uint8_t clamp8(int v) { return static_cast<std::uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v)); }

// Roads-only look (owner request, 2026-12-08): the phone draws a detailed street map; the board keeps the roads, the
// route, the rider marker, labels and highways, and blanks the rest. Rules were tuned on one dark-theme picture (bench, iPhone, TripperDash++ App Store build).
constexpr bool roads_only = true;

inline std::uint16_t pack565(int r, int g, int b) {
    const std::uint16_t px = static_cast<std::uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    return static_cast<std::uint16_t>((px << 8) | (px >> 8));  // bytes swapped (LV_COLOR_16_SWAP)
}

// I420 to RGB565, BT.601 limited range, one chroma sample shared by a pair of pixels.
void convert(const std::uint8_t *yuv, int w, int h, std::uint16_t *out) {
    const std::uint8_t *Y = yuv, *U = yuv + w * h, *V = U + (w / 2) * (h / 2);
    const std::uint16_t background = pack565(8, 8, 10), road = pack565(84, 86, 92);
    for (int y = 0; y < h; ++y) {
        const std::uint8_t *yr = Y + y * w, *ur = U + (y / 2) * (w / 2), *vr = V + (y / 2) * (w / 2);
        std::uint16_t *o = out + y * w;
        for (int x = 0; x < w; x += 2) {
            const int d = ur[x / 2] - 128, e = vr[x / 2] - 128;
            const int rv = 409 * e + 128, gv = -100 * d - 208 * e + 128, bu = 516 * d + 128;
            const int sat = (d < 0 ? -d : d) > (e < 0 ? -e : e) ? (d < 0 ? -d : d) : (e < 0 ? -e : e);
            for (int k = 0; k < 2; ++k) {
                const int yy = yr[x + k], c = (yy - 16) * 298;
                const int r = clamp8((c + rv) >> 8), g = clamp8((c + gv) >> 8), b = clamp8((c + bu) >> 8);
                if (roads_only) {
                    const bool keep = yy > 140 || (yy > 95 && sat < 22) || (b > r + 50 && b > g - 10 && yy > 60) ||
                                      (r > 140 && g < 110 && b > 80);
                    if (keep) o[x + k] = pack565(r, g, b);
                    else if (yy < 30 && sat < 14 && d <= 3) o[x + k] = road;  // neutral dark: a road (the sky is blue-tinted)
                    else o[x + k] = background;
                } else {
                    o[x + k] = pack565(r, g, b);
                }
            }
        }
    }
}

// One-time bench aid: print one decoded picture (I420, base64) between markers so a PC script can rebuild it. The picture
// is the rider's own map; the console log that holds it stays in the private folder.
void dump_frame(const std::uint8_t *yuv, int w, int h) {
    const std::size_t total = static_cast<std::size_t>(w) * h * 3 / 2;
    std::printf("\nFRAME-BEGIN %d %d\n", w, h);
    unsigned char line[160];
    for (std::size_t off = 0; off < total; off += 96) {
        const std::size_t n = total - off < 96 ? total - off : 96;
        std::size_t olen = 0;
        mbedtls_base64_encode(line, sizeof line, &olen, yuv + off, n);
        line[olen] = 0;
        std::printf("F %s\n", reinterpret_cast<char *>(line));
        if ((off / 96) % 40 == 39) vTaskDelay(1);  // let other tasks run during the long print
    }
    std::printf("FRAME-END\n");
    std::fflush(stdout);
}

}  // namespace

static void mem_mark(const char *tag) {
    ESP_LOGI(TAG, "MEM %s int_free=%u int_largest=%u int_min=%u psram_free=%u", tag,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

namespace {

void decoder_task(void *) {
    esp_h264_dec_cfg_sw_t cfg{};
    cfg.pic_type = ESP_H264_RAW_FMT_I420;
    esp_h264_dec_handle_t dec = nullptr;
    if (esp_h264_dec_sw_new(&cfg, &dec) != ESP_H264_ERR_OK || esp_h264_dec_open(dec) != ESP_H264_ERR_OK) {
        ESP_LOGE(TAG, "decoder open failed");
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "h264 software decoder open");
    // The decoder takes its working memory (about 15 KB of internal RAM and 0.5 MB of PSRAM) when it first sees the stream's
    // parameter sets. A flat intra picture with the phone's parameter sets makes that allocation here, at start, before the radios
    // and the animation fragment internal RAM; the phone's own first keyframe then finds the same parameter sets already active.
    mem_mark("warmup-before");
    {
        std::size_t woff = 0;
        int wguard = 0;
        while (woff < video_warmup_size && wguard++ < 8) {
            esp_h264_dec_in_frame_t in{};
            esp_h264_dec_out_frame_t out{};
            in.raw_data.buffer = const_cast<std::uint8_t *>(video_warmup_au) + woff;
            in.raw_data.len = static_cast<std::uint32_t>(video_warmup_size - woff);
            const esp_h264_err_t rc = esp_h264_dec_process(dec, &in, &out);
            ESP_LOGI(TAG, "warm-up decode rc=%d consume=%u out=%u", static_cast<int>(rc), static_cast<unsigned>(in.consume), static_cast<unsigned>(out.out_size));
            if (rc != ESP_H264_ERR_OK || in.consume == 0) break;
            woff += in.consume;
        }
    }
    mem_mark("warmup-after");
    if (warm_done) xSemaphoreGive(warm_done);
    bool wait_idr = true;
    unsigned decoded = 0, failed = 0;
    int64_t window = esp_timer_get_time(), busy_us = 0;
    for (;;) {
        {
            const int64_t tnow = esp_timer_get_time();
            if (tnow - window >= 3000000) {
                ESP_LOGI(TAG, "queued=%u dropped=%u au_max=%u | calls=%u rc_fail=%u pictures=%u res_fail=%u size_fail=%u | last rc=%d consume=%u out=%u res=%ux%u | busy=%lld%% ms/pic decode=%u convert=%u commit=%u free_psram=%u",
                         queued, dropped, au_bytes_max, calls, rc_fail, out_pic, res_fail, size_fail, last_rc, last_consume,
                         last_out, last_w, last_h, static_cast<long long>(busy_us * 100 / (tnow - window)),
                         timed ? static_cast<unsigned>(dec_us / timed / 1000) : 0u,
                         timed ? static_cast<unsigned>(conv_us / timed / 1000) : 0u,
                         timed ? static_cast<unsigned>(commit_us / timed / 1000) : 0u,
                         static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
                dec_us = conv_us = commit_us = 0;
                timed = 0;
                busy_us = 0;
                window = tnow;
            }
        }
        Unit u{};
        if (xQueueReceive(queue, &u, pdMS_TO_TICKS(500)) != pdTRUE) continue;
        if (resync.exchange(false)) wait_idr = true;
        if (!active.load()) {
            heap_caps_free(u.data);
            continue;
        }
        if (wait_idr && !has_idr(u.data, u.size)) {
            heap_caps_free(u.data);
            continue;
        }
        wait_idr = false;
        const int64_t t0 = esp_timer_get_time();
        std::size_t off = 0;
        int guard = 0;
        while (off < u.size && guard++ < 8) {
            esp_h264_dec_in_frame_t in{};
            esp_h264_dec_out_frame_t out{};
            in.raw_data.buffer = u.data + off;
            in.raw_data.len = static_cast<std::uint32_t>(u.size - off);
            const int64_t td0 = esp_timer_get_time();
            const esp_h264_err_t rc = esp_h264_dec_process(dec, &in, &out);
            dec_us += esp_timer_get_time() - td0;
            ++calls;
            last_rc = rc;
            last_consume = in.consume;
            last_out = out.out_size;
            if (rc != ESP_H264_ERR_OK) {
                ++failed;
                ++rc_fail;
                wait_idr = true;  // a decode error: resync on the next keyframe
                break;
            }
            if (out.out_size > 0 && out.outbuf) {
                ++out_pic;
                esp_h264_resolution_t res{};
                esp_h264_dec_param_sw_handle_t ph = nullptr;
                if (esp_h264_dec_sw_get_param_hd(dec, &ph) == ESP_H264_ERR_OK &&
                    esp_h264_dec_get_resolution(ph, &res) == ESP_H264_ERR_OK && res.width > 0 && res.height > 0 &&
                    out.out_size >= static_cast<std::uint32_t>(res.width) * res.height * 3 / 2) {
                    last_w = res.width;
                    last_h = res.height;
                    if (std::uint16_t *dst = display_video_back_buffer(res.width, res.height)) {
                        const int64_t tc0 = esp_timer_get_time();
                        convert(out.outbuf, res.width, res.height, dst);
                        const int64_t tc1 = esp_timer_get_time();
                        display_video_commit();
                        conv_us += tc1 - tc0;
                        commit_us += esp_timer_get_time() - tc1;
                        ++timed;
                        ++decoded;
                        if (dump_one_frame && decoded >= 100 && !dumped) {
                            dumped = true;
                            dump_frame(out.outbuf, res.width, res.height);
                        }
                    }
                } else {
                    ++res_fail;
                }
            }
            if (in.consume == 0) break;
            off += in.consume;
        }
        busy_us += esp_timer_get_time() - t0;
        heap_caps_free(u.data);
    }
}
}  // namespace

void video_start() {
    au = static_cast<std::uint8_t *>(heap_caps_malloc(au_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    queue = xQueueCreate(3, sizeof(Unit));
    if (!au || !queue) {
        ESP_LOGE(TAG, "video buffers not allocated");
        return;
    }
    warm_done = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(decoder_task, "h264", 12 * 1024, nullptr, 5, nullptr, 1);
    // Returns after the decoder has taken its memory, so the caller can start the radios next.
    if (warm_done && xSemaphoreTake(warm_done, pdMS_TO_TICKS(3000)) != pdTRUE) ESP_LOGE(TAG, "decoder warm-up did not finish in 3 s");
}

void video_set_active(bool on) {
    if (on) resync = true;  // start again from a keyframe
    active = on;
}

void video_push_rtp(const std::uint8_t *p, std::size_t size) {
    if (!au || size < 13 || (p[0] >> 6) != 2) return;
    if (!active.load()) {
        au_open = false;
        au_len = 0;
        last_seq = -1;
        return;
    }
    const bool marker = p[1] & 0x80;
    const int seq = (p[2] << 8) | p[3];
    const std::uint32_t ts = (std::uint32_t{p[4]} << 24) | (std::uint32_t{p[5]} << 16) | (std::uint32_t{p[6]} << 8) | p[7];
    if (last_seq >= 0 && seq != ((last_seq + 1) & 0xFFFF)) {
        if (au_open) au_damaged = true;
        need_idr = true;
    }
    last_seq = seq;
    if (au_open && ts != au_ts) drop_au();  // the next picture started before this one's last packet arrived
    if (!au_open) {
        au_open = true;
        au_damaged = false;
        au_len = 0;
        au_ts = ts;
    }
    std::size_t off = 12 + 4 * static_cast<std::size_t>(p[0] & 0x0F);  // fixed header, then the CSRC list
    if (p[0] & 0x10) {                                                   // header extension
        if (size < off + 4) return;
        off += 4 + 4 * static_cast<std::size_t>((p[off + 2] << 8) | p[off + 3]);
    }
    std::size_t end = size;
    if (p[0] & 0x20) end -= p[size - 1];  // padding
    if (off >= end) return;
    const std::uint8_t *pl = p + off;
    const std::size_t n = end - off;
    const std::uint8_t type = pl[0] & 0x1F;
    if (type >= 1 && type <= 23) {
        add_nal(pl, n);
    } else if (type == 24) {  // STAP-A: several NAL units, each with a 2-byte length
        std::size_t i = 1;
        while (i + 2 <= n) {
            const std::size_t len = (std::size_t{pl[i]} << 8) | pl[i + 1];
            i += 2;
            if (i + len > n) break;
            add_nal(pl + i, len);
            i += len;
        }
    } else if (type == 28 && n >= 2) {  // FU-A: one NAL unit split over packets
        if (pl[1] & 0x80) {
            static const std::uint8_t sc[4] = {0, 0, 0, 1};
            const std::uint8_t nal_header = static_cast<std::uint8_t>((pl[0] & 0xE0) | (pl[1] & 0x1F));
            append(sc, 4);
            append(&nal_header, 1);
        }
        append(pl + 2, n - 2);
    }
    if (marker) finish_au();
}
