// See nav_feed.h.
#include "nav_feed.h"
#include "gen3_clock.hpp"
#include "gen3_face.hpp"
#ifdef MFD_MAPNAV_VIDEO
#include "nav_video.hpp"
#endif
#include "nav_wifi.hpp"
#include "mfd/map_view.hpp"
#include <atomic>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#ifdef MFD_LATE_HEAP_TRACE
#include "esp_heap_trace.h"
#endif

namespace {
using namespace mfd;

// Decides the Nav++ state from the link, the navigation source and the age of the newest picture, and hands it with the picture to the
// face. The picture buffer is the video module's; the face points its canvas at it.
void feed_map(std::uint64_t now_ms, const nav::NavState &st) {
    // Decode only while Nav++ is on screen and no phone alert covers it.
    const bool shown = gen3_face_mode() == gen3::Mode::MapNav && !gen3_face_alert_on_screen(now_ms);
    mapnav::MapInputs in;
    in.stations = navwifi::stations();
    in.session_up = st.session_up;
    in.link_up = st.link_up;
    in.guidance_fresh = st.availability == nav::Availability::Fresh && st.guidance.has_value();
    Gen3MapView view;
#ifdef MFD_MAPNAV_VIDEO
    navvideo::set_active(shown);  // decode only while Nav++ is on screen
    navvideo::Picture pic;
    const bool have = navvideo::latest(pic);
    in.frame_held = have;
    if (have) {
        in.frame_since_resume = pic.serial > navvideo::serial_at_resume();
        in.frame_age_ms = now_ms >= pic.decoded_ms ? now_ms - pic.decoded_ms : 0;
        const auto resumed = navvideo::resumed_ms();
        in.resumed_ago_ms = shown && now_ms >= resumed ? now_ms - resumed : std::uint64_t(1) << 40;
        view.pixels = pic.pixels;
        view.width = pic.width;
        view.height = pic.height;
        view.serial = pic.serial;
    }
#else
    (void)shown;  // no video in this build: Nav++ shows its text states
#endif
    view.state = mapnav::classify(in);
    navwifi::note_map_state(mapnav::name(view.state));
    gen3_face_set_map(view);
}
}  // namespace

// The navigation start-up (see nav_start_links), run in its own task; the tasks that follow it are started by a short-lived task of
// their own once the start task's stack is freed.
namespace {
constexpr const char *TAG = "navfeed";
constexpr int start_wait_ms = 15000;  // if the memory-taking steps have not ended by then, the other tasks start anyway

std::atomic<const char *> pending_step{"not_started"};  // the step the start task is in, for the wait_timeout line
// Who starts the tasks that follow the navigation (late_start, from app_main): exactly one of the two paths below wins this exchange.
//  0 running; 1 the start task finished in time (the late task waits for the start task's stack to be freed, then starts them);
//  2 the 15 s timer fired first (the late task starts them at once; the sequence goes on in its task and starts nothing).
// Memory pass Build B, 2026-12-15: until then app_main waited for the sequence (its 12 KB stack held through the Wi-Fi start) and the
// start task ran late_start itself (its 8 KB stack held while the IMU, IMU log and health stacks were taken: the lifetime internal-RAM
// low of 29,580 B at 7.4 s, 2026-12-14). Now app_main returns at once and late_start runs on a 4 KB stack after the 8 KB one is freed.
std::atomic<int> handoff{0};
void (*late_start_fn)(void) = nullptr;
constexpr int gone_wait_ms = 3000;     // a deleted task's stack is freed by the idle task, normally within a few ms
#ifdef MFD_LATE_HEAP_TRACE
constexpr uint32_t late_stack = 8192;  // the trace dump prints from this task
#else
constexpr uint32_t late_stack = 4096;  // late_start: task creation, PSRAM allocations and log lines; its mark is logged (late_done)
#endif
StaticTimer_t timeout_storage;          // static: nothing to allocate or fail at the start
TimerHandle_t timeout_timer = nullptr;

void begin_step(const char *step) { pending_step.store(step); }

void mem_line(const char *what, int by, int navstart_gone, int main_gone, int waited_ms) {
    ESP_LOGI(TAG, "NAV start %s by=%s navstart_gone=%d main_gone=%d waited_ms=%d int_free=%u int_largest=%u dma_free=%u dma_largest=%u",
             what, by == 1 ? "nav" : "timeout", navstart_gone, main_gone, waited_ms,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
}

// Runs late_start once, on its own small stack. Path 1 first waits until the start task and the main task are gone, which in
// FreeRTOS means their stacks are freed: xTaskGetHandle also searches the list of deleted tasks the idle task has not cleaned up yet.
void late_task(void *arg) {
    const int by = static_cast<int>(reinterpret_cast<intptr_t>(arg));
    int waited = 0;
    if (by == 2) {
        ESP_LOGE(TAG, "NAV start step=wait_timeout wait_ms=%d pending=%s (the sequence continues in its task; the other tasks start now)",
                 start_wait_ms, pending_step.load());
    }
    if (by == 1) {
        while ((xTaskGetHandle("navstart") != nullptr || xTaskGetHandle("main") != nullptr) && waited < gone_wait_ms) {
            vTaskDelay(pdMS_TO_TICKS(10));
            waited += 10;
        }
    }
    mem_line("late_start", by, xTaskGetHandle("navstart") == nullptr ? 1 : 0, xTaskGetHandle("main") == nullptr ? 1 : 0, waited);
#ifdef MFD_LATE_HEAP_TRACE
    // Bench diagnostic only (variant live-nav-latetrace): every heap allocation and free for 1.5 s from the late start, with callers, to
    // find the transient that sets the boot's internal-RAM low; the records live in PSRAM. Dumped below for internal RAM only.
    constexpr size_t trace_records = 600;
    auto *records = static_cast<heap_trace_record_t *>(heap_caps_calloc(trace_records, sizeof(heap_trace_record_t), MALLOC_CAP_SPIRAM));
    const bool tracing = records && heap_trace_init_standalone(records, trace_records) == ESP_OK && heap_trace_start(HEAP_TRACE_ALL) == ESP_OK;
    heap_caps_monitor_local_minimum_free_size_start();
#endif
    if (late_start_fn) late_start_fn();
#ifdef MFD_LATE_HEAP_TRACE
    vTaskDelay(pdMS_TO_TICKS(1500));
    if (tracing) heap_trace_stop();
    ESP_LOGI(TAG, "NAV start late_trace window_ms=1500 int_low=%u int_free=%u",
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    heap_caps_monitor_local_minimum_free_size_stop();
    if (tracing) heap_trace_dump_caps(MALLOC_CAP_INTERNAL);
#endif
    ESP_LOGI(TAG, "NAV start late_done stack_hwm=%u", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    vTaskDelete(nullptr);
}

// Creates the late task; false if it could not be created (no internal RAM for its stack).
bool spawn_late(int by) {
    return xTaskCreatePinnedToCore(late_task, "navlate", late_stack, reinterpret_cast<void *>(static_cast<intptr_t>(by)), 1, nullptr, 1) == pdPASS;
}

// The 15 s timer (timer service task, 2 KB stack: nothing is logged here, the late task logs the timeout). The sequence has not
// ended, so the other tasks start now. If the late task cannot be created the one-shot timer is restarted for 1 s and tries again.
void timeout_cb(TimerHandle_t t) {
    int expected = 0;
    if (handoff.load() == 2 || handoff.compare_exchange_strong(expected, 2)) {
        if (!spawn_late(2)) xTimerChangePeriod(t, pdMS_TO_TICKS(1000), 0);
    }
}

void nav_start_task(void *) {
    // Order, from the first-boot measurement of aeaf466 (the Wi-Fi had taken 60 KB and the decoder task could not get its stack):
    //  1. the decoder task is created PARKED, while internal RAM is whole (it only reserves its stack);
    //  2. the access point, the RSA key and the K1G listener;
    //  3. the decoder is released to warm up (its working memory is taken after the radios), then the RTP receiver;
    //  4. the late task is created to start the other tasks (the IMU sampler first) once this task's stack is freed.
    // Step 3 is not free of internal RAM: the warm-up decode dips it while it runs and the RTP task takes its stack. With the other tasks
    // started before step 3 (until 2026-12-14) the IMU start (11.5 KB) ran during the warm-up and the two stacked into the boot's lowest
    // internal RAM (14.2 KB); the decoder itself keeps no internal RAM after the warm-up.
    // If the access point does not start, the parked decoder is ended and the dash runs without navigation Wi-Fi.
#ifdef MFD_NAV_START_TEST_DELAY_MS
    // Bench only (variant live-nav-slowstart): hold the sequence so that the 15 s timeout path runs.
    begin_step("test_delay");
    vTaskDelay(pdMS_TO_TICKS(MFD_NAV_START_TEST_DELAY_MS));
#endif
    begin_step("nav_begin");
    navwifi::log_start_step("nav_begin");
#ifdef MFD_MAPNAV_VIDEO
    begin_step("decoder_prepare");
    const bool video = navvideo::prepare();
    navwifi::log_start_step(video ? "decoder_task" : "video_failed");
#endif
    begin_step("wifi_rsa_k1g");
    const bool wifi_ok = navwifi::start();
#ifdef MFD_MAPNAV_VIDEO
    if (!wifi_ok && video) {
        begin_step("decoder_cancel");
        navvideo::cancel();
    }
#endif
#ifdef MFD_MAPNAV_VIDEO
    if (wifi_ok && video) {
        begin_step("decoder_warmup");
        if (navvideo::start()) {
            navwifi::log_start_step("decoder_warmup");
            begin_step("rtp_receiver");
            if (navvideo::start_receiver()) navwifi::log_start_step("rtp_receiver");
            else navwifi::log_start_step("video_failed");
        } else {
            navwifi::log_start_step("video_failed");  // the K1G session still runs: Nav++ shows its text states
        }
    }
#else
    (void)wifi_ok;
#endif
    // Every memory-taking step has run (or failed): the tasks that allocate after the animation may start.
    begin_step("done");
    navwifi::log_start_step("nav_done");  // its stack_hwm field is this task's margin
    int expected = 0;
    if (handoff.compare_exchange_strong(expected, 1)) {
        if (timeout_timer) xTimerStop(timeout_timer, 0);
        ESP_LOGI(TAG, "NAV start step=wait_done pending=done");
        if (!spawn_late(1)) {
            // No room for the late task's stack: start the other tasks here, as before Build B (this task's 8 KB is held meanwhile).
            ESP_LOGE(TAG, "NAV start late task not created; the start task starts the other tasks");
            mem_line("late_start", 1, 0, xTaskGetHandle("main") == nullptr ? 1 : 0, 0);
            if (late_start_fn) late_start_fn();
        }
    }
    vTaskDelete(nullptr);
}
}  // namespace

extern "C" bool nav_start_links(void (*late_start)(void)) {
    // Core 1, priority 1, stack 8 KB in internal RAM (freed when the sequence ends).
    //  - Core 1: the Bluetooth controller and host, the Wi-Fi tasks, lwIP and the K1G and RTP tasks are on core 0, so the sequence (the RSA key is
    //    CPU work of unmeasured length; "NAV start step=rsa_before" and "rsa_key" time it) does not compete with them for the core; the decoder
    //    it releases is on core 1 as well. The animation has ended and the IMU sampler (core 1, priority 6) is not started until the late task.
    //  - Priority 1, above idle: the sequence gets the core ahead of the idle task, so it finishes as soon as the rotation workers and the decoder
    //    (priorities 5 and 4) leave room. The task watchdog watches both idle tasks (CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0/1, 5 s) but only
    //    warns here (CONFIG_ESP_TASK_WDT_PANIC is not set); a key generation that starved idle for over 5 s would print a warning, not reset.
    //  - app_main does not wait (Build B): it returns, and its 12 KB stack is freed while the Wi-Fi starts. The tasks that follow (imu_start, the
    //    health log) are started by the late task after the sequence, or after 15 s by the timer if the sequence has not ended.
    // Returns true when the navigation side owns late_start (it runs exactly once, later); false when the caller must run it now.
    late_start_fn = late_start;
    timeout_timer = xTimerCreateStatic("navwait", pdMS_TO_TICKS(start_wait_ms), pdFALSE, nullptr, timeout_cb, &timeout_storage);
    if (xTaskCreatePinnedToCore(nav_start_task, "navstart", 8192, nullptr, 1, nullptr, 1) != pdPASS) {
        ESP_LOGE(TAG, "NAV start step=task_failed: navigation start task not created; the dash runs without navigation Wi-Fi");
        return false;
    }
    if (!timeout_timer || xTimerStart(timeout_timer, 0) != pdPASS) {
        // No timer: fall back to the bounded wait here (app_main's stack is then held until the sequence ends, as before Build B).
        ESP_LOGW(TAG, "NAV start timer not started; app_main waits for the sequence");
        int waited = 0;
        while (handoff.load() == 0 && waited < start_wait_ms) {
            vTaskDelay(pdMS_TO_TICKS(10));
            waited += 10;
        }
        int expected = 0;
        if (handoff.compare_exchange_strong(expected, 2)) {
            ESP_LOGE(TAG, "NAV start step=wait_timeout wait_ms=%d pending=%s (the sequence continues in its task; the other tasks start now)",
                     waited, pending_step.load());
            return false;
        }
        return late_start != nullptr;
    }
    ESP_LOGI(TAG, "NAV start step=handoff app_main_returns=1 timeout_ms=%d", start_wait_ms);
    return late_start != nullptr;
}

extern "C" void nav_feed_render(uint64_t now_ms) {
    const auto st = navwifi::state(now_ms);
    gen3_face_set_k1g(nav::adapt(st).extras);
    gen3_clock_set_phone_time(navwifi::phone_seconds_of_day(now_ms));
    feed_map(now_ms, st);
}

extern "C" bool nav_feed_tick(uint64_t now_ms) {
    const auto st = navwifi::state(now_ms);
    feed_map(now_ms, st);
    return gen3_face_map_tick(now_ms);
}
