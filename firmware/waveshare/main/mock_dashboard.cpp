#include "dashboard.hpp"
#include "rtc.hpp"
#include "runtime_fixture.hpp"
#include "lvgl.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_heap_caps.h"

extern "C" uint32_t dashboard_boot_ms(void);

namespace {
using namespace mfd;
unsigned step;
unsigned design;
Settings settings;
// Bench presentation: US Pacific rules. Stored RTC time is UTC; no zone persistence yet.
ClockSettings clock_settings{HourFormat::H24, zones::us_pacific};
// The RTC is read at boot (and after a bench set); the monotonic timer advances it between reads.
RtcSample rtc;

Timestamp clock_now() {
    const auto anchor = rtc.reading.timestamp();
    if (!anchor.unix_ms) return {};
    return {*anchor.unix_ms + (esp_timer_get_time() - rtc.monotonic_us) / 1000, anchor.quality};
}

ApplicationSnapshot make_snapshot() {
    simulator::RuntimeFixture fixture(settings);
#ifdef MFD_ENDURANCE
    const unsigned scene=step%22;
    if (scene<18) {
        fixture.timeline(scene);
    } else {
        constexpr const char *fixtures[]{"stale","unsupported","disconnected","normal"};
        fixture.replay("running");
        const auto nav=scene==21?NavState::Stale:NavState::Active;
        fixture.apply_fixtures(fixtures[scene-18], {unsigned(nav),5,2400,2,0,0},false);
    }
#else
    fixture.timeline(step);
#endif
    fixture.set_clock(clock_now(), clock_settings);
    return fixture.snapshot();
}

void render() {
    render_dashboard(make_snapshot(),design);
#ifdef MFD_ENDURANCE
    // Read back the actual LVGL labels after the new tree has replaced the previous view.
    std::string labels;
    auto *screen=lv_scr_act();
    for (unsigned i=0;i<lv_obj_get_child_cnt(screen);++i) {
        auto *child=lv_obj_get_child(screen,i);
        if (lv_obj_check_type(child,&lv_label_class)) {
            labels+="|";
            labels+=lv_label_get_text(child);
        }
    }
    multi_heap_info_t internal{}, external{};
    heap_caps_get_info(&internal,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    heap_caps_get_info(&external,MALLOC_CAP_SPIRAM);
    const unsigned layout=dashboard_layout_conflicts();
    ESP_LOGI("bench","tick=%u design=%u mode=%u us=%lld rtc=%u layout=%u free=%u min=%u largest=%u psram=%u psmin=%u pslargest=%u reset=%u labels=%s",
             step,design,unsigned(settings.mode),(long long)esp_timer_get_time(),unsigned(rtc.reading.state),layout,
             unsigned(internal.total_free_bytes),unsigned(internal.minimum_free_bytes),unsigned(internal.largest_free_block),
             unsigned(external.total_free_bytes),unsigned(external.minimum_free_bytes),unsigned(external.largest_free_block),
             unsigned(esp_reset_reason()),labels.c_str());
#else
    ESP_LOGI("memory","psram_free=%u psram_min=%u",
             unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
             unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM)));
    ESP_LOGI("mfd","step=%u mode=%u uptime_us=%lld free=%u min=%u largest=%u design=%u first_dashboard_ms=%lu reset_reason=%u",
             step,unsigned(settings.mode),(long long)esp_timer_get_time(),
             unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),design,
             (unsigned long)dashboard_boot_ms(),unsigned(esp_reset_reason()));
#endif
}

void log_clock() {
    const auto &r = rtc.raw;
    ESP_LOGI("clock", "rtc=%s error=%s unix=%lld quality=%u raw=%02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x us=%lld",
             pcf85063a::name(rtc.reading.state).data(), esp_err_to_name(rtc.error),
             (long long)rtc.reading.unix_s.value_or(-1), unsigned(rtc.reading.quality()),
             r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], (long long)rtc.monotonic_us);
}
}

// Called with the LVGL lock held.
void dashboard_reload_clock() {
    rtc = rtc_read();
    log_clock();
}

extern "C" void dashboard_start(void) {
    dashboard_reload_clock();
    lv_obj_set_style_bg_color(lv_scr_act(),lv_color_hex(0x090d12),0);
    lv_obj_clear_flag(lv_scr_act(),LV_OBJ_FLAG_SCROLLABLE);
#ifndef MFD_ENDURANCE
    lv_obj_add_event_cb(lv_scr_act(),[](lv_event_t *) {
        auto direction=lv_indev_get_gesture_dir(lv_indev_get_act());
        if (direction == LV_DIR_TOP || direction == LV_DIR_BOTTOM) {
            design=(design+(direction==LV_DIR_TOP?1:2))%3;
        } else if (direction == LV_DIR_LEFT || direction == LV_DIR_RIGHT) {
            settings.mode=DisplayMode((unsigned(settings.mode)+(direction==LV_DIR_LEFT?1:2))%3);
        } else return;
        render();
    },LV_EVENT_GESTURE,nullptr);
#endif
    render();
    lv_timer_create([](lv_timer_t *) {
#ifdef MFD_ENDURANCE
        ++step;
        design=(step/22)%3;
        settings.mode=DisplayMode((step/66)%3);
        settings.temperature=TemperatureUnit((step/22)%2);
        settings.distance=DistanceUnit((step/22)%2);
        clock_settings.format=HourFormat((step/22)%2);
#else
        step=(step+1)%18;
#endif
        render();
    },1000,nullptr);
}
