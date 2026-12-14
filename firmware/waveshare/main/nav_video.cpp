// See nav_video.hpp.
#include "nav_video.hpp"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <new>

#include "esp_h264_dec_sw.h"
#include "esp_heap_caps.h"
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
constexpr bool roads_only = true;                      // see mfd/yuv_rgb.hpp: PLACEHOLDER thresholds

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

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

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

void decoder_task(void *) {
    decoder_task_handle.store(xTaskGetCurrentTaskHandle());
    // Parked first: the task (and its 12 KB stack) is created before the Wi-Fi takes its internal RAM, but the decoder allocates its working
    // memory only after the radios have started (decoding the warm-up unit before them took 41 KB and made esp_wifi_init fail in the v2
    // prototype). start() or cancel() releases it.
    xSemaphoreTake(go_sem, portMAX_DELAY);
    if (go_request.load() != 1) {
        decoder_task_handle.store(nullptr);
        if (warm_done) xSemaphoreGive(warm_done);
        vTaskDelete(nullptr);
        return;
    }
    esp_h264_dec_cfg_sw_t cfg{};
    cfg.pic_type = ESP_H264_RAW_FMT_I420;
    esp_h264_dec_handle_t dec = nullptr;
    if (esp_h264_dec_sw_new(&cfg, &dec) != ESP_H264_ERR_OK || esp_h264_dec_open(dec) != ESP_H264_ERR_OK) {
        ESP_LOGE(TAG, "decoder open failed");
        decoder_task_handle.store(nullptr);  // before the delete: nothing may read the stack mark of a freed task
        if (warm_done) xSemaphoreGive(warm_done);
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
            const esp_h264_err_t rc = esp_h264_dec_process(dec, &in, &out);
            ESP_LOGI(TAG, "warm-up decode rc=%d consume=%u out=%u", static_cast<int>(rc), static_cast<unsigned>(in.consume),
                     static_cast<unsigned>(out.out_size));
            if (rc != ESP_H264_ERR_OK || in.consume == 0) break;
            woff += in.consume;
        }
    }
    mem_mark("warmup-after");
    // The picture buffers, sized from the warm-up picture (a later picture that does not fit is counted, not shown).
    const bool known = resolution_of(dec, res);
    const std::size_t w = known ? static_cast<std::size_t>(res.width) : fallback_width,
                      h = known ? static_cast<std::size_t>(res.height) : fallback_height;
    pic_capacity_px = w * h;
    bool buffers_ok = true;
    for (auto &p : pic) {
        p = static_cast<std::uint16_t *>(heap_caps_malloc(pic_capacity_px * sizeof(std::uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        buffers_ok = buffers_ok && p;
    }
    if (!buffers_ok) {
        ESP_LOGE(TAG, "picture buffers not allocated (%ux%u)", unsigned(w), unsigned(h));
        for (auto &p : pic) {
            heap_caps_free(p);
            p = nullptr;
        }
    } else {
        ESP_LOGI(TAG, "picture buffers %ux%u x%d in PSRAM (%u KB)", unsigned(w), unsigned(h), pic_count, unsigned(pic_count * pic_capacity_px * 2 / 1024));
    }
    if (!buffers_ok) {  // nothing to decode into: the task ends and start() reports the failure
        decoder_task_handle.store(nullptr);
        if (warm_done) xSemaphoreGive(warm_done);
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "h264 task stack_hwm=%u after warm-up", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    ready.store(true);  // before the semaphore: start() sees it, and a warm-up that finishes after start() gave up is picked up by poll_late_start()
    if (warm_done) xSemaphoreGive(warm_done);

    bool wait_idr = true;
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
            if (rc != ESP_H264_ERR_OK) {
                ++n_decode_fail;
                wait_idr = true;  // a decode error: resynchronise on the next keyframe
                break;
            }
            if (out.out_size > 0 && out.outbuf) {
                esp_h264_resolution_t r{};
                if (resolution_of(dec, r) && out.out_size >= static_cast<std::uint32_t>(r.width) * static_cast<std::uint32_t>(r.height) * 3 / 2) {
                    if (static_cast<std::size_t>(r.width) * static_cast<std::size_t>(r.height) > pic_capacity_px) {
                        ++n_size_fail;  // the phone changed its picture size: the buffers would need to be larger
                    } else {
                        const int back = slots.claim_back();  // never the newest picture, never the one the face holds
                        const std::int64_t tc0 = esp_timer_get_time();
                        if (roads_only) mfd::yuv::i420_to_rgb565<true>(out.outbuf, r.width, r.height, pic[back]);
                        else mfd::yuv::i420_to_rgb565<false>(out.outbuf, r.width, r.height, pic[back]);
                        conv_us_sum += static_cast<std::uint64_t>(esp_timer_get_time() - tc0);
                        ++timed;
                        const std::uint64_t at = now_ms();
                        last_decoded_ms.store(at);
                        slots.publish(back, r.width, r.height, at);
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
    auto *buf = static_cast<std::uint8_t *>(heap_caps_malloc(1600, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));  // not on the stack: 4 KB is enough then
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
void free_all() {
    delete depack;
    depack = nullptr;
    heap_caps_free(au_buffer);
    au_buffer = nullptr;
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
    // 2026-12-13). Stack in internal RAM; its high-water mark is logged ("NAV stack", and once after the warm-up) so it can be trimmed.
    if (xTaskCreatePinnedToCore(decoder_task, "h264", 12 * 1024, nullptr, 4, nullptr, 1) != pdPASS) {
        ESP_LOGE(TAG, "video not prepared: decoder task not created (internal free %u, largest %u)",
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
        free_all();
        return false;
    }
    prepared = true;
    return true;
}

void cancel() {
    if (!prepared) return;
    prepared = false;
    go_request.store(2);
    xSemaphoreGive(go_sem);
    xSemaphoreTake(warm_done, pdMS_TO_TICKS(1000));  // the task gives it just before it deletes itself
    vTaskDelay(pdMS_TO_TICKS(50));
    free_all();
}

bool start() {
    if (!prepared) return false;
    bool task_may_run = true;  // the decoder task exists and may still use the objects of prepare()
    auto fail = [&](const char *why) {
        ESP_LOGE(TAG, "video not started: %s", why);
        if (!task_may_run) free_all();  // nothing else uses them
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
        vTaskDelay(pdMS_TO_TICKS(50));  // let it finish deleting itself
        task_may_run = false;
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
    // an unexplained interrupt-watchdog panic with PSRAM stacks); "NAV stack" logs its high-water mark so 4 KB can be trimmed or grown with evidence.
    if (xTaskCreatePinnedToCore(receiver_task, "rtp", 4096, nullptr, 7, nullptr, 0) != pdPASS) {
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
unsigned receiver_stack_hwm_bytes() {
    const TaskHandle_t h = receiver_task_handle.load();
    return h ? static_cast<unsigned>(uxTaskGetStackHighWaterMark(h)) : 0;
}

}  // namespace navvideo
