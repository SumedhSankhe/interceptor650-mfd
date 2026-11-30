#include "runtime_fixture.hpp"
#include "lvgl.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <cstdio>

namespace {
using namespace mfd;
#include "maneuvers.inc"
unsigned step;
Settings settings;
constexpr unsigned blue = 0x8cc7eb;
constexpr unsigned white = 0xedf2f7;

void label(int x, int y, const char *text, const lv_font_t *font, unsigned color = white) {
    auto *obj = lv_label_create(lv_scr_act());
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_align(obj, LV_ALIGN_CENTER, x - 233, y - 233);
}

void metric(int x, int y, const char *title, const Reading &r, bool voltage, bool large) {
    char value[32] = "--";
    if (r.value) std::snprintf(value, sizeof(value), voltage ? "%.1f V" : "%.0f °C", *r.value);
    label(x, y-39, title, &lv_font_montserrat_16);
    label(x, y, value, large ? &lv_font_montserrat_48 : &lv_font_montserrat_32);
    label(x, y+31, r.value ? name(r.source).data() : name(r.quality).data(), &lv_font_montserrat_16, blue);
}

void render() {
    simulator::RuntimeFixture fixture(settings);
    fixture.timeline(step);
    const auto s = fixture.snapshot();
    lv_obj_clean(lv_scr_act());
    label(233, 60, "SIMULATOR  /  MOCK ONLY", &lv_font_montserrat_16, blue);
    if (settings.mode == DisplayMode::Telemetry) {
        metric(233, 192, "OIL TEMP", s.telemetry[0], false, true);
        metric(147, 324, "INTAKE", s.telemetry[1], false, false);
        metric(319, 324, "VOLTAGE", s.telemetry[2], true, false);
    } else {
        const auto &nav = s.navigation;
        constexpr const char *states[] = {"IDLE","ACTIVE","REROUTING","ARRIVED","UNAVAILABLE","DISCONNECTED","STALE"};
        constexpr const char *turns[] = {"UNKNOWN","STRAIGHT","LEFT","RIGHT","U-TURN","ROUNDABOUT","SLIGHT LEFT","SLIGHT RIGHT","KEEP LEFT","KEEP RIGHT"};
        if (nav.state == NavState::Active) {
            static lv_img_dsc_t icon{};
            icon.header.cf = LV_IMG_CF_ALPHA_1BIT;
            icon.header.w = icon.header.h = 120;
            icon.data_size = sizeof(glyphs[0]);
            icon.data = glyphs[unsigned(nav.maneuver)];
            auto *image = lv_img_create(lv_scr_act());
            lv_img_set_src(image, &icon);
            lv_obj_set_style_img_recolor(image, lv_color_hex(white), 0);
            lv_obj_set_pos(image, 173, 87);
        }
        label(233, nav.state == NavState::Active ? 261 : 144, nav.state == NavState::Active ? turns[unsigned(nav.maneuver)] : states[unsigned(nav.state)], &lv_font_montserrat_16);
        if (nav.distance_m) {
            char distance[40];
            std::snprintf(distance,sizeof(distance),"%lu m",static_cast<unsigned long>(*nav.distance_m));
            label(233,224,distance,&lv_font_montserrat_48);
        }
        if (nav.exit_number) {
            char exit_no[24];
            std::snprintf(exit_no,sizeof(exit_no),"EXIT %u",unsigned(*nav.exit_number));
            label(233,150,exit_no,&lv_font_montserrat_16);
        }
        if (settings.mode == DisplayMode::Hybrid) {
            metric(147,324,"OIL TEMP",s.telemetry[0],false,false);
            metric(319,324,"VOLTAGE",s.telemetry[2],true,false);
        }
    }
    label(233,386,s.ecu_connected ? "ECU CONNECTED" : "ECU DISCONNECTED",&lv_font_montserrat_16);
    label(233,408,s.phone_connected ? "PHONE CONNECTED" : "PHONE DISCONNECTED",&lv_font_montserrat_16);
    label(233, 86, s.recording.last_error == StorageResult::Ok ? name(s.engine).data() :
          name(s.recording.last_error).data(), &lv_font_montserrat_16,
          s.recording.last_error == StorageResult::Ok ? white : 0xffad55);
    ESP_LOGI("memory", "psram_free=%u psram_min=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI("mfd","step=%u mode=%u uptime_us=%lld free=%u min=%u",step,unsigned(settings.mode),
             (long long)esp_timer_get_time(),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
}
}
extern "C" void dashboard_start(void) {
    lv_obj_set_style_bg_color(lv_scr_act(),lv_color_hex(0x090d12),0);
    lv_obj_clear_flag(lv_scr_act(),LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(lv_scr_act(),[](lv_event_t *) {
        auto direction=lv_indev_get_gesture_dir(lv_indev_get_act());
        if (direction != LV_DIR_LEFT && direction != LV_DIR_RIGHT) return;
        settings.mode=DisplayMode((unsigned(settings.mode)+(direction==LV_DIR_LEFT?1:2))%3);
        render();
    },LV_EVENT_GESTURE,nullptr);
    render();
    lv_timer_create([](lv_timer_t *) { step=(step+1)%18; render(); },1000,nullptr);
}
