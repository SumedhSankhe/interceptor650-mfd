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
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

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

// The navigation start-up (see nav_start_links), run in its own task so that app_main can bound its wait.
namespace {
constexpr const char *TAG = "navfeed";
constexpr int start_wait_ms = 15000;  // app_main waits at most this long for the memory-taking steps; the sequence itself is not abandoned

StaticSemaphore_t mem_done_storage;  // static: a start that outlives the wait can still give it
SemaphoreHandle_t mem_done = nullptr;
std::atomic<const char *> pending_step{"not_started"};  // the step the start task is in, for the wait_timeout line

void begin_step(const char *step) { pending_step.store(step); }

void nav_start_task(void *) {
    // Order, from the first-boot measurement of aeaf466 (the Wi-Fi had taken 60 KB and the decoder task could not get its stack):
    //  1. the decoder task is created PARKED, while internal RAM is whole (it only reserves its stack);
    //  2. the access point, the RSA key and the K1G listener;   -> mem_done is given here: app_main goes on to start its tasks
    //  3. the decoder is released to warm up (its working memory is taken after the radios), then the RTP receiver.
    // If the access point does not start, the parked decoder is ended and the dash runs without navigation Wi-Fi.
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
    // Wi-Fi, the RSA key and the K1G task have taken their internal RAM (or failed): the tasks that allocate after the animation may start.
    // The decoder warm-up and the RTP receiver below take almost no internal RAM (the decoder works in PSRAM, nav_video.cpp).
    xSemaphoreGive(mem_done);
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
    begin_step("done");
    navwifi::log_start_step("nav_done");  // its stack_hwm field is this task's margin
    vTaskDelete(nullptr);
}
}  // namespace

extern "C" void nav_start_links(void) {
    // Core 1, priority 1, stack 8 KB in internal RAM (freed when the sequence ends).
    //  - Core 1: the Bluetooth controller and host, the Wi-Fi tasks, lwIP and the K1G and RTP tasks are on core 0, so the sequence (the RSA key is
    //    CPU work of unmeasured length; "NAV start step=rsa_before" and "rsa_key" time it) does not compete with them for the core; the decoder
    //    it releases is on core 1 as well. The animation has ended and the IMU sampler (core 1, priority 6) is not started until the wait below.
    //  - Priority 1, above idle: the sequence gets the core ahead of the idle task, so it finishes as soon as the rotation workers and the decoder
    //    (priorities 5 and 4) leave room. The task watchdog watches both idle tasks (CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0/1, 5 s) but only
    //    warns here (CONFIG_ESP_TASK_WDT_PANIC is not set); a key generation that starved idle for over 5 s would print a warning, not reset.
    //  - app_main waits for the memory-taking part (Wi-Fi, RSA, K1G), at most 15 s, so that imu_start, the health log and the other tasks do not
    //    allocate while Wi-Fi bring-up still does; the warm-up and RTP start continue in the task afterwards.
    mem_done = xSemaphoreCreateBinaryStatic(&mem_done_storage);
    if (xTaskCreatePinnedToCore(nav_start_task, "navstart", 8192, nullptr, 1, nullptr, 1) != pdPASS) {
        ESP_LOGE(TAG, "NAV start step=task_failed: navigation start task not created; the dash runs without navigation Wi-Fi");
        return;
    }
    const std::int64_t t0 = esp_timer_get_time();
    const bool done = xSemaphoreTake(mem_done, pdMS_TO_TICKS(start_wait_ms)) == pdTRUE;
    const long waited_ms = static_cast<long>((esp_timer_get_time() - t0) / 1000);
    if (done) ESP_LOGI(TAG, "NAV start step=wait_done wait_ms=%ld pending=%s", waited_ms, pending_step.load());
    else ESP_LOGE(TAG, "NAV start step=wait_timeout wait_ms=%ld pending=%s (the sequence continues in its task; the other tasks start now)", waited_ms, pending_step.load());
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
