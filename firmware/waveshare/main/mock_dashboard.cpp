#include "dashboard.hpp"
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
    ESP_LOGI("bench","tick=%u design=%u mode=%u us=%lld free=%u min=%u largest=%u psram=%u psmin=%u pslargest=%u reset=%u labels=%s",
             step,design,unsigned(settings.mode),(long long)esp_timer_get_time(),
             unsigned(internal.total_free_bytes),unsigned(internal.minimum_free_bytes),unsigned(internal.largest_free_block),
             unsigned(external.total_free_bytes),unsigned(external.minimum_free_bytes),unsigned(external.largest_free_block),
             unsigned(esp_reset_reason()),labels.c_str());
#else
    ESP_LOGI("memory","psram_free=%u psram_min=%u",
             unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
             unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM)));
    ESP_LOGI("mfd","step=%u mode=%u uptime_us=%lld free=%u min=%u design=%u first_dashboard_ms=%lu reset_reason=%u",
             step,unsigned(settings.mode),(long long)esp_timer_get_time(),
             unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),design,
             (unsigned long)dashboard_boot_ms(),unsigned(esp_reset_reason()));
#endif
}
}
extern "C" void dashboard_start(void) {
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
#else
        step=(step+1)%18;
#endif
        render();
    },1000,nullptr);
}
