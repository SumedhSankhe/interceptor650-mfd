// See nav_video.hpp.
#include "nav_video.hpp"

#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <new>

#include "esp_attr.h"
#include "esp_h264_dec_sw.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mfd/k1g.hpp"
#include "mfd/picture_slots.hpp"
#include "mfd/rtp_h264.hpp"
#include "mfd/yuv_rgb.hpp"
#include "video_warmup.h"

namespace navvideo {
namespace {
const char *TAG = "navvideo";

constexpr std::size_t au_capacity = 128 * 1024;        // one picture's NAL units with start codes (typical picture 16 KB, IDR larger)
constexpr int queue_depth = 3;                         // pictures waiting for the decoder; a full queue drops the new one
constexpr int rtp_rcvbuf_bytes = 48 * 1024;            // a keyframe arrives as a burst of about 30 packets
constexpr int fallback_width = 528, fallback_height = 304;  // the phone's picture (526x300 cropped from 33x19 macroblocks)
constexpr int max_drain_calls = 16;  // decoder calls per access unit (SPS, PPS and the slices of one picture); counted when hit
constexpr bool roads_only = false;  // off (owner, 2026-12-14): Nav++ shows the app's own light or dark map as drawn; the filter (mfd/yuv_rgb.hpp, PLACEHOLDER thresholds) stays available

struct Unit {
    std::uint8_t *data;
    std::size_t size;
    bool idr;
};

std::uint8_t *au_buffer = nullptr;
mfd::rtp::H264Depacketiser *depack = nullptr;
QueueHandle_t queue = nullptr;
SemaphoreHandle_t warm_done = nullptr, go_sem = nullptr;
std::atomic<int> go_request{0};  // 0 wait, 1 warm up now, 2 cancel: the decoder task is created parked and released by start() or cancel()
// Task handles for the stack high-water readers. Cleared by the task itself before it deletes itself, so a reader never touches a freed task.
std::atomic<TaskHandle_t> decoder_task_handle{nullptr}, receiver_task_handle{nullptr};
// True from the creation of the decoder task until its last statement before vTaskDelete (every exit path of decoder_task clears it). cancel() and
// start()'s failure path free the shared objects only after it reads false, and leak them (with an error line) when it never does.
std::atomic<bool> decoder_alive{false};
std::atomic<bool> ready{false};  // the decoder has warmed up and the picture buffers exist: the receiver may run (set by the decoder task)
std::atomic<bool> late_pending{false};  // start() gave up waiting for the warm-up; a late finish still starts the receiver (poll_late_start)
std::atomic<bool> receiver_started{false};
std::uint64_t start_ms = 0;

// Three picture buffers and their bookkeeping (mfd/picture_slots.hpp): the decoder writes one that is neither the newest picture nor the one
// the face last took with latest(), which the canvas may be drawing; metadata belongs to the buffer slot. The face calls latest() in the LVGL
// task between refreshes, so the buffer it took before is not being read any more.
constexpr int pic_count = mfd::picture::PictureSlots::count;
std::uint16_t *pic[pic_count] = {nullptr, nullptr, nullptr};
std::size_t pic_capacity_px = 0;
mfd::picture::PictureSlots slots;

std::atomic<bool> is_active{false};
std::atomic<bool> resync_request{false};
std::atomic<std::uint64_t> resumed{0};
std::atomic<std::uint32_t> resumed_serial{0};

// Counters (one writing task each; read by the ride log).
std::atomic<std::uint32_t> rtp_packets_all{0}, queue_full{0};
std::atomic<std::uint32_t> n_decoded{0}, n_decode_fail{0}, n_size_fail{0}, n_res_fail{0}, n_drain_limit{0};
std::atomic<std::uint64_t> last_decoded_ms{0};
std::atomic<std::uint64_t> dec_us_sum{0}, conv_us_sum{0};
std::atomic<std::uint32_t> timed{0};
// The 60 s timing window (log_video_timing): decode time by picture kind, conversions done and skipped. Written by the decoder task.
struct Window {
    std::uint64_t idr_us = 0, p_us = 0, conv_us = 0;
    std::uint32_t idr_n = 0, p_n = 0, conv_n = 0, conv_skipped = 0, idr_max_us = 0, p_max_us = 0;
};
Window win;
portMUX_TYPE win_mux = portMUX_INITIALIZER_UNLOCKED;
// The round panel the picture is centred on (gen3_face.cpp, map_point_canvas): only what its glass shows is converted.
constexpr int panel_px = 466;
// Nav++ fills the round glass (owner, 2026-12-14): the centred square of the phone's picture scaled to the panel, a panel x panel
// buffer. false: the whole picture width as a band across the middle, unscaled. The phone draws 526 x 300
// (docs/research/v1-v2-integration/6-app-source.md); the decoder returns it padded to whole macroblocks (528 x 304).
constexpr bool map_fill_glass = true;
constexpr int content_w = 526, content_h = 300;
EXT_RAM_BSS_ATTR mfd::yuv::CoverMap cover_map;  // the decoder task's (about 5.7 KB, in PSRAM); rebuilt when the picture size changes
// A decoded picture is not converted while a newer access unit waits, unless the screen has had no new picture for this long:
// the decoder catches up instead of spending about 50 ms on a picture that is replaced at once.
constexpr std::uint64_t skip_convert_max_ms = 500;

// The decoder's working memory in PSRAM (see the wrappers at the end of this file). A policy switch: false puts the decoder's allocations
// back to the library's own order (internal RAM first), which costs about 33 KB of internal RAM (board, 2026-12-13).
constexpr bool decoder_work_in_psram = true;
// Allocations the decoder task made through the wrapped heap_caps_*_prefer calls, by where they landed. One writer (the decoder task).
volatile std::uint32_t dec_alloc_psram_n = 0, dec_alloc_psram_bytes = 0, dec_alloc_internal_n = 0, dec_alloc_internal_bytes = 0;
volatile std::uint32_t prefs_clipped = 0;  // wrapped calls with more than max_prefs preference entries (see the wrappers)

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

struct MemSnap {
    long int_free, dma_free, dma_largest, psram_free;
};
MemSnap mem_snap() {
    constexpr std::uint32_t dma = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    return {static_cast<long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<long>(heap_caps_get_free_size(dma)),
            static_cast<long>(heap_caps_get_largest_free_block(dma)), static_cast<long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM))};
}

void mem_mark(const char *tag) {
    ESP_LOGI(TAG, "MEM %s int_free=%u int_largest=%u int_min=%u psram_free=%u", tag,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

bool resolution_of(esp_h264_dec_handle_t dec, esp_h264_resolution_t &res) {
    esp_h264_dec_param_sw_handle_t ph = nullptr;
    return esp_h264_dec_sw_get_param_hd(dec, &ph) == ESP_H264_ERR_OK && esp_h264_dec_get_resolution(ph, &res) == ESP_H264_ERR_OK &&
           res.width > 0 && res.height > 0 && !((res.width | res.height) & 1);  // the colour conversion needs even sizes
}


// The NAL unit types of an Annex B access unit, "7,8,5" style, for the decode diagnostics; at most what fits.
void nal_types(const std::uint8_t *d, std::size_t n, char *outs, std::size_t cap) {
    std::size_t w = 0;
    outs[0] = 0;
    for (std::size_t i = 0; i + 4 < n && w + 4 < cap; ++i) {
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 0 && d[i + 3] == 1) {
            w += static_cast<std::size_t>(std::snprintf(outs + w, cap - w, w ? ",%u" : "%u", unsigned(d[i + 4] & 0x1F)));
            i += 3;
        }
    }
}

void decoder_task(void *) {
    decoder_task_handle.store(xTaskGetCurrentTaskHandle());
    // Parked first: the task (and its stack) is created before the Wi-Fi takes its internal RAM, but the decoder allocates its working
    // memory only after the radios have started (decoding the warm-up unit before them took 41 KB and made esp_wifi_init fail in the v2
    // prototype). start() or cancel() releases it.
    xSemaphoreTake(go_sem, portMAX_DELAY);
    if (go_request.load() != 1) {
        decoder_task_handle.store(nullptr);
        if (warm_done) xSemaphoreGive(warm_done);
        decoder_alive.store(false);  // last: nothing of the shared objects is touched after this
        vTaskDelete(nullptr);
        return;
    }
    const MemSnap mem_before = mem_snap();  // for the "NAV decoder mem" line after the warm-up: what the decoder took, by pool
    esp_h264_dec_cfg_sw_t cfg{};
    cfg.pic_type = ESP_H264_RAW_FMT_I420;
    esp_h264_dec_handle_t dec = nullptr;
    if (esp_h264_dec_sw_new(&cfg, &dec) != ESP_H264_ERR_OK || esp_h264_dec_open(dec) != ESP_H264_ERR_OK) {
        ESP_LOGE(TAG, "decoder open failed");
        if (dec) {  // esp_h264_dec_sw_new frees its own handle when it fails; after it succeeded the handle is ours to delete
            esp_h264_dec_close(dec);
            esp_h264_dec_del(dec);
        }
        decoder_task_handle.store(nullptr);  // before the delete: nothing may read the stack mark of a freed task
        if (warm_done) xSemaphoreGive(warm_done);
        decoder_alive.store(false);
        vTaskDelete(nullptr);
        return;
    }
    // The decoder takes its working memory when it first sees the stream's parameter sets. Decoding a flat intra picture that
    // carries the phone's parameter sets makes that allocation here, after the radios have started and before the other tasks
    // fragment internal RAM; the phone's own first keyframe then finds the same parameter sets active (v2 prototype, measured
    // 2026-12-13: the first keyframe changed free internal RAM by 0 B afterwards).
    mem_mark("warmup-before");
    esp_h264_resolution_t res{};
    {
        std::size_t woff = 0;
        int guard = 0;
        while (woff < video_warmup_size && guard++ < 8) {
            esp_h264_dec_in_frame_t in{};
            esp_h264_dec_out_frame_t out{};
            in.raw_data.buffer = const_cast<std::uint8_t *>(video_warmup_au) + woff;
            in.raw_data.len = static_cast<std::uint32_t>(video_warmup_size - woff);
            // Internal RAM around the decode call alone, with the low point inside it (a system-wide low: other tasks count too).
            const std::size_t f0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
            const bool mon = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
            const esp_h264_err_t rc = esp_h264_dec_process(dec, &in, &out);
            const std::size_t lmin = mon ? heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) : 0;
            if (mon) heap_caps_monitor_local_minimum_free_size_stop();
            const std::size_t f1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
            ESP_LOGI(TAG, "warm-up decode rc=%d consume=%u out=%u int_free_before=%u int_free_after=%u int_low_during=%u",
                     static_cast<int>(rc), static_cast<unsigned>(in.consume), static_cast<unsigned>(out.out_size), unsigned(f0), unsigned(f1),
                     unsigned(lmin));
            if (rc != ESP_H264_ERR_OK || in.consume == 0) break;
            woff += in.consume;
        }
    }
    mem_mark("warmup-after");
    {
        // Free sizes before the decoder was created and now; a negative delta is memory the decoder holds. The counters are the allocations the
        // wrapper saw from this task and where they landed (psram = the preferred pool; internal = PSRAM was full or the policy is off).
        const MemSnap a = mem_snap();
        ESP_LOGI(TAG,
                 "NAV decoder mem int_delta=%ld dma_delta=%ld psram_delta=%ld int_free=%ld dma_free=%ld dma_largest=%ld psram_free=%ld "
                 "allocs_psram=%u/%uB allocs_internal=%u/%uB psram_first=%d",
                 a.int_free - mem_before.int_free, a.dma_free - mem_before.dma_free, a.psram_free - mem_before.psram_free, a.int_free,
                 a.dma_free, a.dma_largest, a.psram_free, static_cast<unsigned>(dec_alloc_psram_n), static_cast<unsigned>(dec_alloc_psram_bytes),
                 static_cast<unsigned>(dec_alloc_internal_n), static_cast<unsigned>(dec_alloc_internal_bytes), decoder_work_in_psram ? 1 : 0);
    }
    // The picture buffers, sized from the warm-up picture (a later picture that does not fit is counted, not shown).
    const bool known = resolution_of(dec, res);
    const std::size_t w = known ? static_cast<std::size_t>(res.width) : fallback_width,
                      h = known ? static_cast<std::size_t>(res.height) : fallback_height;
    pic_capacity_px = map_fill_glass ? static_cast<std::size_t>(panel_px) * panel_px : w * h;
    bool buffers_ok = true;
    for (auto &p : pic) {
        p = static_cast<std::uint16_t *>(heap_caps_malloc(pic_capacity_px * sizeof(std::uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (p) std::memset(p, 0, pic_capacity_px * sizeof(std::uint16_t));  // the pixels outside the glass are never written
        buffers_ok = buffers_ok && p;
    }
    if (!buffers_ok) {
        ESP_LOGE(TAG, "picture buffers not allocated (%ux%u)", unsigned(w), unsigned(h));
        for (auto &p : pic) {
            heap_caps_free(p);
            p = nullptr;
        }
    } else {
        ESP_LOGI(TAG, "picture buffers %ux%u x%d in PSRAM (%u KB) fill_glass=%d", map_fill_glass ? unsigned(panel_px) : unsigned(w),
                 map_fill_glass ? unsigned(panel_px) : unsigned(h), pic_count, unsigned(pic_count * pic_capacity_px * 2 / 1024), map_fill_glass ? 1 : 0);
    }
    if (!buffers_ok) {  // nothing to decode into: the task ends and start() reports the failure
        esp_h264_dec_close(dec);
        esp_h264_dec_del(dec);
        decoder_task_handle.store(nullptr);
        if (warm_done) xSemaphoreGive(warm_done);
        decoder_alive.store(false);
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "h264 task stack_hwm=%u after warm-up", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    ready.store(true);  // before the semaphore: start() sees it, and a warm-up that finishes after start() gave up is picked up by poll_late_start()
    if (warm_done) xSemaphoreGive(warm_done);

    bool wait_idr = true;
    int diag_left = 12, fail_logged = 0;
    for (;;) {
        Unit u{};
        if (xQueueReceive(queue, &u, pdMS_TO_TICKS(500)) != pdTRUE) continue;
        if (!is_active.load() || !pic[0]) {
            heap_caps_free(u.data);
            wait_idr = true;
            continue;
        }
        if (wait_idr && !u.idr) {
            heap_caps_free(u.data);
            continue;
        }
        wait_idr = false;
        std::size_t off = 0;
        int guard = 0;
        while (off < u.size) {
            if (guard++ >= max_drain_calls) {
                ++n_drain_limit;  // the rest of this access unit is not decoded: the decoder stands mid-unit, so wait for the next IDR
                wait_idr = true;
                break;
            }
            esp_h264_dec_in_frame_t in{};
            esp_h264_dec_out_frame_t out{};
            in.raw_data.buffer = u.data + off;
            in.raw_data.len = static_cast<std::uint32_t>(u.size - off);
            const std::int64_t td0 = esp_timer_get_time();
            const esp_h264_err_t rc = esp_h264_dec_process(dec, &in, &out);
            const std::int64_t td1 = esp_timer_get_time();
            dec_us_sum += static_cast<std::uint64_t>(td1 - td0);
            {
                const auto us = static_cast<std::uint32_t>(td1 - td0);
                portENTER_CRITICAL(&win_mux);
                if (u.idr) {
                    win.idr_us += us;
                    ++win.idr_n;
                    if (us > win.idr_max_us) win.idr_max_us = us;
                } else {
                    win.p_us += us;
                    ++win.p_n;
                    if (us > win.p_max_us) win.p_max_us = us;
                }
                portEXIT_CRITICAL(&win_mux);
            }
            if (rc != ESP_H264_ERR_OK || diag_left > 0) {
                // The first decode calls of a session, and the first failures, with the NAL unit types of the access unit:
                // the evidence for what the decoder refuses (2026-12-14: every keyframe failed with a real stream).
                if (diag_left > 0 || fail_logged < 20) {
                    if (diag_left > 0) --diag_left;
                    if (rc != ESP_H264_ERR_OK) ++fail_logged;
                    char types[64];
                    nal_types(u.data, u.size, types, sizeof types);
                    ESP_LOGI(TAG, "NAV decode rc=%d idr=%d size=%u off=%u consume=%u out=%u call=%d nals=%s", static_cast<int>(rc),
                             u.idr ? 1 : 0, static_cast<unsigned>(u.size), static_cast<unsigned>(off), static_cast<unsigned>(in.consume),
                             static_cast<unsigned>(out.out_size), guard, types);
                }
            }
            if (rc != ESP_H264_ERR_OK) {
                ++n_decode_fail;
                wait_idr = true;  // a decode error: resynchronise on the next keyframe
                break;
            }
            if (out.out_size > 0 && out.outbuf) {
                esp_h264_resolution_t r{};
                if (resolution_of(dec, r) && out.out_size >= static_cast<std::uint32_t>(r.width) * static_cast<std::uint32_t>(r.height) * 3 / 2) {
                    if (!map_fill_glass && static_cast<std::size_t>(r.width) * static_cast<std::size_t>(r.height) > pic_capacity_px) {
                        ++n_size_fail;  // the phone changed its picture size: the buffers would need to be larger
                    } else if (uxQueueMessagesWaiting(queue) > 0 && now_ms() - last_decoded_ms.load() < skip_convert_max_ms) {
                        portENTER_CRITICAL(&win_mux);
                        ++win.conv_skipped;  // a newer picture is already waiting: decode it instead of showing this one
                        portEXIT_CRITICAL(&win_mux);
                    } else {
                        const int back = slots.claim_back();  // never the newest picture, never the one the face holds
                        const std::int64_t tc0 = esp_timer_get_time();
                        int pw = r.width, ph = r.height;
                        if (map_fill_glass) {
                            pw = ph = panel_px;
                            if (cover_map.w != r.width || cover_map.h != r.height)
                                mfd::yuv::make_cover_map(cover_map, r.width, r.height, content_w, content_h, panel_px);
                            if (roads_only) mfd::yuv::i420_to_rgb565_cover<true>(out.outbuf, cover_map, pic[back]);
                            else mfd::yuv::i420_to_rgb565_cover<false>(out.outbuf, cover_map, pic[back]);
                        } else if (roads_only) {
                            mfd::yuv::i420_to_rgb565_visible<true>(out.outbuf, r.width, r.height, panel_px, pic[back]);
                        } else {
                            mfd::yuv::i420_to_rgb565_visible<false>(out.outbuf, r.width, r.height, panel_px, pic[back]);
                        }
                        const auto conv_us = static_cast<std::uint64_t>(esp_timer_get_time() - tc0);
                        conv_us_sum += conv_us;
                        portENTER_CRITICAL(&win_mux);
                        win.conv_us += conv_us;
                        ++win.conv_n;
                        portEXIT_CRITICAL(&win_mux);
                        ++timed;
                        const std::uint64_t at = now_ms();
                        last_decoded_ms.store(at);
                        slots.publish(back, pw, ph, at);
                        ++n_decoded;
                    }
                } else {
                    ++n_res_fail;
                }
            }
            if (in.consume == 0) break;
            off += in.consume;
        }
        heap_caps_free(u.data);
        // The decoder runs back to back while units queue up; one tick here lets the core's idle task run (task watchdog: IDLE1 was
        // not fed for 5 s with a real stream, 2026-12-14) and the lower-priority core-1 tasks in.
        vTaskDelay(1);
    }
}

int open_udp(std::uint16_t port, int rcvbuf) {
    const int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return -1;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, reinterpret_cast<sockaddr *>(&local), sizeof local) != 0) {
        close(s);
        return -1;
    }
    timeval tmo{1, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tmo, sizeof tmo);
    if (rcvbuf > 0) setsockopt(s, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
    return s;
}

void receiver_task(void *) {
    receiver_task_handle.store(xTaskGetCurrentTaskHandle());
    // A failed socket is closed and opened again, after a pause: a loop that retried at once starved the idle task in the v2
    // prototype (ride log 2026-12-09: recv() failing for good a few seconds after boot).
    int sock = open_udp(mfd::k1g::video_port, rtp_rcvbuf_bytes);
    if (sock < 0) ESP_LOGE(TAG, "udp %u bind failed", unsigned(mfd::k1g::video_port));
    else ESP_LOGI(TAG, "listening on udp %u (rtp)", unsigned(mfd::k1g::video_port));
    auto *buf = static_cast<std::uint8_t *>(heap_caps_malloc(1600, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));  // not on the stack
    if (!buf) {
        ESP_LOGE(TAG, "rtp buffer not allocated");
        if (sock >= 0) close(sock);
        receiver_task_handle.store(nullptr);
        receiver_started.store(false);
        vTaskDelete(nullptr);
        return;
    }
    unsigned errors = 0;
    for (;;) {
        if (sock < 0) {
            vTaskDelay(pdMS_TO_TICKS(500));
            sock = open_udp(mfd::k1g::video_port, rtp_rcvbuf_bytes);
            continue;
        }
        const int got = recv(sock, buf, 1600, 0);
        if (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            if (errors++ < 20) ESP_LOGE(TAG, "rtp recv failed errno=%d count=%u; reopening", errno, errors);
            close(sock);
            vTaskDelay(pdMS_TO_TICKS(100));
            sock = open_udp(mfd::k1g::video_port, rtp_rcvbuf_bytes);
            continue;
        }
        if (got < 12) continue;
        ++rtp_packets_all;
        if (!is_active.load()) continue;  // counted, not assembled: the decoder is off while Nav++ is not on screen
        if (resync_request.exchange(false)) depack->reset();
        if (depack->push(buf, static_cast<std::size_t>(got)) != mfd::rtp::H264Depacketiser::Event::FrameReady) continue;
        const std::size_t n = depack->frame_size();
        auto *copy = static_cast<std::uint8_t *>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (copy) std::memcpy(copy, depack->frame(), n);  // the access unit itself (missing until 2026-12-14: the decoder got uninitialised memory)
        Unit u{copy, n, depack->frame_has_idr()};
        if (!copy || xQueueSend(queue, &u, 0) != pdTRUE) {  // the decoder is behind (or memory is short): drop, wait for a keyframe
            heap_caps_free(copy);
            ++queue_full;
            depack->resync();
        }
        depack->release();
    }
}
}  // namespace

namespace {
// `stats_reader_may_run`: the K1G task's NAV stat line reads depack (fill_counters) and may already be running, so depack and the buffer it
// points into are then left allocated (a few hundred bytes of internal RAM and 128 KB of PSRAM, only on a failed start) rather than freed under it.
void free_all(bool stats_reader_may_run = false) {
    if (stats_reader_may_run) {
        ESP_LOGE(TAG, "video start failed after the K1G task started: the RTP assembly objects are left allocated (the stat reader may use them)");
    } else {
        delete depack;
        depack = nullptr;
        heap_caps_free(au_buffer);
        au_buffer = nullptr;
    }
    if (queue) vQueueDelete(queue);
    queue = nullptr;
    if (warm_done) vSemaphoreDelete(warm_done);
    warm_done = nullptr;
    if (go_sem) vSemaphoreDelete(go_sem);
    go_sem = nullptr;
}
bool prepared = false;
}  // namespace

bool prepare() {
    au_buffer = static_cast<std::uint8_t *>(heap_caps_malloc(au_capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    depack = new (std::nothrow) mfd::rtp::H264Depacketiser(au_buffer, au_capacity);
    queue = xQueueCreate(queue_depth, sizeof(Unit));
    warm_done = xSemaphoreCreateBinary();
    go_sem = xSemaphoreCreateBinary();
    if (!au_buffer || !depack || !queue || !warm_done || !go_sem) {
        ESP_LOGE(TAG, "video not prepared: buffers not allocated");
        free_all();
        return false;
    }
    // Priority 4 on core 1: below the IMU sampler (6) and the rotation workers (5), so pictures are shed before samples (owner,
    // 2026-12-13). Stack in internal RAM, 9 KB (was 12 KB): the board's mark after the warm-up (an intra picture through the whole decode
    // path, 2026-12-13) was 9,276 B left of 12,288, so 3,012 B used. Pending a real-stream mark (a stream has P pictures, several slices
    // and inter prediction the warm-up did not run): 9,216 B leaves 6,204 B beyond the warm-up's use. The mark is logged once after the
    // warm-up and every 60 s ("NAV stack h264=") so it can be trimmed with evidence from a real session.
    decoder_alive.store(true);
    // 7 KB: the least left of 9 KB over the 2026-12-14 bench sessions (real streams, IDR and P pictures, decode errors logged) was 5,240 B,
    // so 3,976 B used and 3,192 B left at 7 KB. "NAV stack h264=" every 60 s.
    if (xTaskCreatePinnedToCore(decoder_task, "h264", 7 * 1024, nullptr, 4, nullptr, 1) != pdPASS) {
        decoder_alive.store(false);
        ESP_LOGE(TAG, "video not prepared: decoder task not created (internal free %u, largest %u)",
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        free_all();
        return false;
    }
    prepared = true;
    return true;
}

namespace {
// Waits (bounded) until the decoder task has made its last statement. False when it never did.
bool wait_decoder_exit(int max_ms) {
    for (int waited = 0; decoder_alive.load(); waited += 10) {
        if (waited >= max_ms) return false;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}
}  // namespace

void cancel() {
    if (!prepared) return;
    prepared = false;
    go_request.store(2);
    xSemaphoreGive(go_sem);
    // Deterministic: the task clears decoder_alive as its last act on every exit path. Freed only after that; if it never does (starved
    // for 3 s, or stuck), the objects are leaked rather than freed under a task that may still take go_sem.
    if (wait_decoder_exit(3000)) {
        free_all();
    } else {
        ESP_LOGE(TAG, "video cancel: decoder task did not exit in 3 s; its objects are left allocated");
    }
}

bool start() {
    if (!prepared) return false;
    bool task_may_run = true;  // the decoder task exists and may still use the objects of prepare()
    auto fail = [&](const char *why) {
        ESP_LOGE(TAG, "video not started: %s", why);
        if (!task_may_run) {
            if (wait_decoder_exit(500)) {
                free_all(true);  // start() runs after navwifi::start(): the K1G task, and with it the stat reader, is live
                prepared = false;  // the objects are gone: a later start() or cancel() must not touch them
            } else {
                ESP_LOGE(TAG, "video start: decoder task did not exit in 0.5 s; its objects are left allocated");
            }
        }
        return false;
    };
    start_ms = now_ms();
    go_request.store(1);
    xSemaphoreGive(go_sem);
    // Returns after the decoder has taken its memory, so the caller can start the other tasks next.
    if (xSemaphoreTake(warm_done, pdMS_TO_TICKS(3000)) != pdTRUE) {
        // The task may still run: nothing is freed, and a late finish enables the video (poll_late_start). The wait is not extended, so
        // the other tasks are not held up longer.
        late_pending.store(true);
        return fail("decoder warm-up did not finish in 3 s");
    }
    if (!pic[0]) {  // the task ended itself (decoder open or buffers failed) after giving the semaphore
        task_may_run = false;  // it is ending; fail() waits for its exit signal
        return fail("decoder or picture buffers failed");
    }
    return ready.load();
}

bool start_receiver() {
    if (receiver_started.exchange(true)) return true;  // already running (a late start and the normal one cannot both create it)
    // Only after start() succeeded: queue, assembly buffer, pictures and the decoder task are all up.
    if (!ready.load() || !depack || !queue || !au_buffer || !pic[0]) {
        ESP_LOGE(TAG, "rtp receiver not started: video is not up");
        receiver_started.store(false);
        return false;
    }
    // Priority 7 on core 0, beside the Wi-Fi task: it only receives, copies and queues. The stack is in internal RAM (docs/verification-imu.md:
    // an unexplained interrupt-watchdog panic with PSRAM stacks). 6 KB (back from 4 KB, review 2026-12-13): the deepest path is a log call
    // (ESP_LOG, the SD log tee's vprintf, vfprintf, snprintf nesting in sd_log.c). Pending a real-session mark ("NAV stack rtp=", every 60 s); the
    // receive buffer stays in PSRAM.
    // 5 KB: the least left of 6 KB over the 2026-12-14 bench sessions (streams with loss) was 3,396 B, so 2,748 B used and 2,372 B left at
    // 5 KB. "NAV stack rtp=" every 60 s.
    if (xTaskCreatePinnedToCore(receiver_task, "rtp", 5120, nullptr, 7, nullptr, 0) != pdPASS) {
        ESP_LOGE(TAG, "rtp task not created: internal RAM low (free %u, largest %u)",
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        receiver_started.store(false);
        return false;
    }
    return true;
}

bool poll_late_start(std::uint64_t &ready_ms) {
    if (!late_pending.load() || !ready.load()) return false;
    if (!late_pending.exchange(false)) return false;
    ready_ms = now_ms() - start_ms;
    return start_receiver();
}

void set_active(bool on) {
    if (on == is_active.load()) return;
    if (on) {
        resumed.store(now_ms());
        resumed_serial.store(slots.serial());
        resync_request.store(true);  // start again from a keyframe
    }
    is_active.store(on);
    if (!on) resync_request.store(true);
}

bool active() { return is_active.load(); }

bool latest(Picture &out) {
    static Picture last;  // the face's thread only: what the canvas was given last
    mfd::picture::Snapshot snap;
    if (!ready.load()) return false;
    if (!slots.take(snap) || snap.index < 0 || !pic[snap.index]) {  // take() restores the held buffer when it gives up
        if (!last.pixels) return false;
        out = last;  // the canvas stays on its old buffer, which is still protected
        return true;
    }
    out.pixels = pic[snap.index];
    out.width = snap.width;
    out.height = snap.height;
    out.serial = snap.serial;
    out.decoded_ms = snap.time_ms;
    last = out;
    return true;
}

std::uint64_t resumed_ms() { return resumed.load(); }
std::uint32_t serial_at_resume() { return resumed_serial.load(); }

void fill_counters(mfd::navlog::NavCounters &c, bool reset_averages) {
    c.rtp_packets = rtp_packets_all.load();
    if (depack) {
        const auto &s = depack->stats();
        c.rtp_frames = s.frames;
        c.rtp_lost = s.lost;
        c.rtp_dropped = s.dropped + queue_full.load();
        c.rtp_waiting = s.waiting;
        c.max_au_bytes = s.max_frame_bytes;
    }
    c.decoded = n_decoded.load();
    c.decode_fail = n_decode_fail.load();
    c.drain_limit = n_drain_limit.load();
    const std::uint32_t t = timed.load();
    c.decode_ms_avg = t ? static_cast<std::uint32_t>(dec_us_sum.load() / t / 1000) : 0;
    c.convert_ms_avg = t ? static_cast<std::uint32_t>(conv_us_sum.load() / t / 1000) : 0;
    c.shown = is_active.load() ? 1 : 0;
    const std::uint64_t d = last_decoded_ms.load();
    c.frame_age_ms = d ? static_cast<std::uint32_t>(now_ms() - d) : 0;
    if (reset_averages) {
        dec_us_sum.store(0);
        conv_us_sum.store(0);
        timed.store(0);
    }
}

unsigned decoder_stack_hwm_bytes() {
    const TaskHandle_t h = decoder_task_handle.load();
    return h ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(h)) : 0;
}
void log_video_timing() {
    portENTER_CRITICAL(&win_mux);
    const Window w = win;
    win = Window{};
    portEXIT_CRITICAL(&win_mux);
    const auto avg = [](std::uint64_t us, std::uint32_t n) { return n ? static_cast<unsigned>(us / n / 1000) : 0u; };
    ESP_LOGI(TAG, "NAV video idr_n=%u idr_ms=%u idr_max_ms=%u p_n=%u p_ms=%u p_max_ms=%u conv_n=%u conv_ms=%u conv_skipped=%u queue_full=%u",
             unsigned(w.idr_n), avg(w.idr_us, w.idr_n), unsigned(w.idr_max_us / 1000), unsigned(w.p_n), avg(w.p_us, w.p_n),
             unsigned(w.p_max_us / 1000), unsigned(w.conv_n), avg(w.conv_us, w.conv_n), unsigned(w.conv_skipped),
             unsigned(queue_full.load()));
}

void log_decoder_alloc() {
    ESP_LOGI(TAG, "NAV decoder alloc psram=%u/%uB internal=%u/%uB psram_first=%d prefs_clipped=%u", static_cast<unsigned>(dec_alloc_psram_n),
             static_cast<unsigned>(dec_alloc_psram_bytes), static_cast<unsigned>(dec_alloc_internal_n),
             static_cast<unsigned>(dec_alloc_internal_bytes), decoder_work_in_psram ? 1 : 0, static_cast<unsigned>(prefs_clipped));
}
unsigned receiver_stack_hwm_bytes() {
    const TaskHandle_t h = receiver_task_handle.load();
    return h ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(h)) : 0;
}

}  // namespace navvideo

// ---- Decoder working memory in PSRAM ---------------------------------------------------------------------------------------------------
// libtinyh264.a (espressif/esp_h264 1.5.1, prebuilt, no source) makes every allocation with heap_caps_malloc_prefer / heap_caps_calloc_prefer
// (the two functions it imports besides the plain heap_caps_free; checked with nm and objdump on libtinyh264.a for esp32s3). Each call asks for
// 0x804 (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) first and 0x404 (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) second (literals read from the
// disassembly), so the library takes internal RAM whenever a block fits: on the board the decoder warm-up took about 33.5 KB (NAV start
// lines, 2026-12-13). The sizes the code computes for the phone's 33 x 19 macroblock picture are: handle structures about 5.2 KB, a
// 32-bytes-per-macroblock table about 20 KB, a 4-bytes-per-macroblock table about 2.5 KB, parameter sets and picture-buffer lists about 1 KB
// (estimates from the disassembly; the large per-macroblock tables and the picture buffers do not fit and already fell back to PSRAM).
// Every NAL unit is also copied into a buffer of its own size (h264bsdExtractNalUnitEx, the input is read-only), the same way.
//
// The linker option --wrap (main/CMakeLists.txt, MFD_MAPNAV only) sends the calls to the functions below. For the decoder task, and only for
// it, the preference list is reordered so a PSRAM entry comes first; the internal entry stays as the fallback. Every other caller (Wi-Fi,
// lwIP, mbedTLS) gets exactly the list it passed, forwarded to the real function. The decoder is software only (the dual-task option is
// off), so all of its allocations are made in the decoder task, and none is used by DMA, by an interrupt or while the flash cache is off:
// the decoder runs in an ordinary task, and for a flash operation ESP-IDF suspends the scheduler and the non-IRAM interrupts on both
// cores before it turns the cache off, so no task touches PSRAM then (ESP-IDF 5.5.6 components/spi_flash/cache_utils.c,
// spi_flash_disable_interrupts_caches_and_other_cpu: "None of these CPUs will touch external RAM or flash this way"). The decoder's stack
// stays in internal RAM (see prepare()): that is the rule for code that interrupt handlers may run on top of.
// The wrappers are IRAM_ATTR because the real functions are (HEAP_IRAM_ATTR), so that a caller that allocates with the cache off, if there
// is one, finds no flash access in the added code: no jump tables (if-chains below), no log calls, no flash constants.
// Cost: the decoder's small tables are read through the data cache instead of from internal RAM; the large tables were already in PSRAM.
// Not measured: read decode_ms and core1 in the LOAD and NAV stat lines against the previous image.
extern "C" {
void *__real_heap_caps_malloc_prefer(size_t size, size_t num, ...);
void *__real_heap_caps_calloc_prefer(size_t n, size_t size, size_t num, ...);
}

namespace navvideo {
namespace {
constexpr std::size_t max_prefs = 6;  // caps entries forwarded; IDF's own callers pass 2 or 3. A call with more is clipped to the first 6
                                      // (the entries beyond are lost) and counted in prefs_clipped, which "NAV decoder alloc" prints: no
                                      // log call here, because this code is IRAM and a log call reads flash strings.

IRAM_ATTR bool from_decoder_task() {
    if (!decoder_work_in_psram || xPortInIsrContext()) return false;
    const TaskHandle_t h = decoder_task_handle.load();
    return h != nullptr && h == xTaskGetCurrentTaskHandle();
}

// Stable partition: entries that name PSRAM first, the others after them.
IRAM_ATTR void psram_first(std::uint32_t *caps, std::size_t n) {
    std::uint32_t out[max_prefs];
    std::size_t k = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (caps[i] & MALLOC_CAP_SPIRAM) out[k++] = caps[i];
    for (std::size_t i = 0; i < n; ++i)
        if (!(caps[i] & MALLOC_CAP_SPIRAM)) out[k++] = caps[i];
    for (std::size_t i = 0; i < n; ++i) caps[i] = out[i];
}

IRAM_ATTR void note_alloc(const void *p, std::size_t bytes) {
    if (!p) return;
    if (esp_ptr_external_ram(p)) {
        dec_alloc_psram_n = dec_alloc_psram_n + 1;
        dec_alloc_psram_bytes = dec_alloc_psram_bytes + static_cast<std::uint32_t>(bytes);
    } else {
        dec_alloc_internal_n = dec_alloc_internal_n + 1;
        dec_alloc_internal_bytes = dec_alloc_internal_bytes + static_cast<std::uint32_t>(bytes);
    }
}

// If-chains, not switches: a switch can compile to a jump table in flash .rodata, which IRAM code must not read. Checked in the linked ELF.
IRAM_ATTR void *forward_malloc_prefer(std::size_t size, std::size_t n, const std::uint32_t *c) {
    if (n == 0) return __real_heap_caps_malloc_prefer(size, 0);
    if (n == 1) return __real_heap_caps_malloc_prefer(size, 1, c[0]);
    if (n == 2) return __real_heap_caps_malloc_prefer(size, 2, c[0], c[1]);
    if (n == 3) return __real_heap_caps_malloc_prefer(size, 3, c[0], c[1], c[2]);
    if (n == 4) return __real_heap_caps_malloc_prefer(size, 4, c[0], c[1], c[2], c[3]);
    if (n == 5) return __real_heap_caps_malloc_prefer(size, 5, c[0], c[1], c[2], c[3], c[4]);
    return __real_heap_caps_malloc_prefer(size, 6, c[0], c[1], c[2], c[3], c[4], c[5]);
}

IRAM_ATTR void *forward_calloc_prefer(std::size_t cnt, std::size_t size, std::size_t n, const std::uint32_t *c) {
    if (n == 0) return __real_heap_caps_calloc_prefer(cnt, size, 0);
    if (n == 1) return __real_heap_caps_calloc_prefer(cnt, size, 1, c[0]);
    if (n == 2) return __real_heap_caps_calloc_prefer(cnt, size, 2, c[0], c[1]);
    if (n == 3) return __real_heap_caps_calloc_prefer(cnt, size, 3, c[0], c[1], c[2]);
    if (n == 4) return __real_heap_caps_calloc_prefer(cnt, size, 4, c[0], c[1], c[2], c[3]);
    if (n == 5) return __real_heap_caps_calloc_prefer(cnt, size, 5, c[0], c[1], c[2], c[3], c[4]);
    return __real_heap_caps_calloc_prefer(cnt, size, 6, c[0], c[1], c[2], c[3], c[4], c[5]);
}
}  // namespace
}  // namespace navvideo

extern "C" IRAM_ATTR void *__wrap_heap_caps_malloc_prefer(size_t size, size_t num, ...) {
    std::uint32_t caps[navvideo::max_prefs];
    const std::size_t n = num < navvideo::max_prefs ? num : navvideo::max_prefs;
    if (num > navvideo::max_prefs) navvideo::prefs_clipped = navvideo::prefs_clipped + 1;
    va_list ap;
    va_start(ap, num);
    for (std::size_t i = 0; i < n; ++i) caps[i] = va_arg(ap, std::uint32_t);
    va_end(ap);
    const bool mine = navvideo::from_decoder_task();
    if (mine) navvideo::psram_first(caps, n);
    void *p = navvideo::forward_malloc_prefer(size, n, caps);
    if (mine) navvideo::note_alloc(p, size);
    return p;
}

extern "C" IRAM_ATTR void *__wrap_heap_caps_calloc_prefer(size_t cnt, size_t size, size_t num, ...) {
    std::uint32_t caps[navvideo::max_prefs];
    const std::size_t n = num < navvideo::max_prefs ? num : navvideo::max_prefs;
    if (num > navvideo::max_prefs) navvideo::prefs_clipped = navvideo::prefs_clipped + 1;
    va_list ap;
    va_start(ap, num);
    for (std::size_t i = 0; i < n; ++i) caps[i] = va_arg(ap, std::uint32_t);
    va_end(ap);
    const bool mine = navvideo::from_decoder_task();
    if (mine) navvideo::psram_first(caps, n);
    void *p = navvideo::forward_calloc_prefer(cnt, size, n, caps);
    if (mine) navvideo::note_alloc(p, cnt * size);
    return p;
}
