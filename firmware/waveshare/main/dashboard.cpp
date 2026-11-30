#include "runtime_fixture.hpp"
#include "lvgl.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
extern "C" uint32_t dashboard_boot_ms(void);
#include <cstdio>

LV_FONT_DECLARE(mfd_132);
LV_FONT_DECLARE(mfd_76);
LV_FONT_DECLARE(mfd_67);
LV_FONT_DECLARE(mfd_43);
LV_FONT_DECLARE(dial_101);
LV_FONT_DECLARE(dial_66);
LV_FONT_DECLARE(dial_59);
LV_FONT_DECLARE(dial_40);

namespace {
using namespace mfd;
#include "maneuvers.inc"
unsigned step;
unsigned design;
Settings settings;
struct Palette { unsigned bg, fg, secondary, accent, line; };
constexpr Palette cool{0x080c0d,0xf2faf8,0xbecbcc,0xa9f5da,0x080c0d};
constexpr Palette warm{0x10100e,0xfff6df,0xd9caa9,0xffc080,0x71604c};

void label(int x, int baseline, const char *text, const lv_font_t *font, unsigned color) {
    auto *obj = lv_label_create(lv_scr_act());
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x-233, baseline-font->line_height+font->base_line);
}

void ring(const ApplicationSnapshot &s, const Palette &p) {
    constexpr int starts[]{-67,210,101}, ends[]{67,259,150};
    static lv_point_t points[200][2];
    unsigned count = 0;
    auto point = [](int r, int angle) {
        const double a = angle * 0.01745329252;
        return lv_point_t{lv_coord_t(233+r*std::sin(a)),lv_coord_t(233-r*std::cos(a))};
    };
    auto stroke = [&](lv_point_t from, lv_point_t to, unsigned color, int width) {
        auto &pair = points[count++];
        pair[0]=from; pair[1]=to;
        auto *line=lv_line_create(lv_scr_act());
        lv_line_set_points(line,pair,2);
        lv_obj_set_style_line_color(line,lv_color_hex(color),0);
        lv_obj_set_style_line_width(line,width,0);
    };
    for (int i=0;i<3;i++) {
        bool current=s.telemetry[i].value.has_value() && settings.mode==DisplayMode::Telemetry;
        for (int a=starts[i];a<ends[i];a+=4) {
            int length=!current && settings.mode==DisplayMode::Telemetry ? 1:4;
            stroke(point(217,a),point(217,std::min(a+length,ends[i])),current?p.accent:p.line,3);
        }
        for (int a=starts[i]+5;a<ends[i];a+=8) stroke(point(203,a),point(209,a),p.line,2);
    }
    if (settings.mode!=DisplayMode::Navigation) {
        int y=settings.mode==DisplayMode::Telemetry?287:282;
        stroke({130,lv_coord_t(y)},{336,lv_coord_t(y)},p.line,2);
    }
}

void metric(int x, const char *title, const Reading &r, bool voltage, bool primary,
            const Palette &p, bool dial) {
    char value[32]="—";
    const char *unit=voltage?"V":"°C";
    if (r.value) std::snprintf(value,sizeof(value),voltage?"%.1f":"%.0f",*r.value);
    const char *status=r.value?name(r.source).data():name(r.quality).data();
    char detail[48];
    if (primary) {
        label(x,106,title,&lv_font_montserrat_26,p.secondary);
        label(x,dial?225:239,value,dial?&dial_101:&mfd_132,p.fg);
        std::snprintf(detail,sizeof(detail),"%s%s%s",r.value?unit:"",r.value?" · ":"",status);
        label(x,dial?266:280,detail,&lv_font_montserrat_28,p.secondary);
    } else {
        int y=dial?(settings.mode==DisplayMode::Hybrid?313:309):323;
        label(x,y,title,&lv_font_montserrat_20,p.secondary);
        std::snprintf(detail,sizeof(detail),"%s%s",value,r.value?unit:"");
        label(x,y+39,detail,dial?&dial_40:&mfd_43,p.fg);
        label(x,y+66,status,&lv_font_montserrat_20,p.secondary);
    }
}

void render() {
    simulator::RuntimeFixture fixture(settings);
    fixture.timeline(step);
    const auto s=fixture.snapshot();
    const auto &p=design==0?cool:warm;
    bool dial=design==2, hybrid=settings.mode==DisplayMode::Hybrid;
    lv_obj_clean(lv_scr_act());
    lv_obj_set_style_bg_color(lv_scr_act(),lv_color_hex(p.bg),0);
    if (dial) ring(s,p);
    constexpr const char *headers[]{"MOCK / COOL","MOCK / WARM","MOCK / INSTRUMENT"};
    label(233,57,headers[design],&lv_font_montserrat_16,p.accent);
    if (settings.mode==DisplayMode::Telemetry) {
        metric(233,dial?"OIL TEMP":"Oil temp",s.telemetry[0],false,true,p,dial);
        metric(147,"INTAKE",s.telemetry[1],false,false,p,dial);
        metric(319,"VOLTAGE",s.telemetry[2],true,false,p,dial);
    } else {
        const auto &nav=s.navigation;
        if (nav.state==NavState::Active) {
            static lv_img_dsc_t icon{};
            lv_img_cache_invalidate_src(&icon);
            icon.header.cf=LV_IMG_CF_ALPHA_1BIT;
            icon.header.w=icon.header.h=120;
            icon.data_size=sizeof(glyphs[0]);
            icon.data=glyphs[unsigned(nav.maneuver)];
            auto *image=lv_img_create(lv_scr_act());
            lv_img_set_src(image,&icon);
            lv_obj_set_style_img_recolor(image,lv_color_hex(p.accent),0);
            lv_obj_set_style_img_recolor_opa(image,LV_OPA_COVER,0);
            int y=hybrid?(dial?136:133):(dial?169:160);
            lv_obj_set_pos(image,173,y-60);
            lv_img_set_zoom(image,hybrid?(dial?233:241):(dial?325:366));
            char value[48];
            if (nav.exit_number) {
                std::snprintf(value,sizeof(value),"%u",unsigned(*nav.exit_number));
                label(233,y+12,value,&lv_font_montserrat_26,p.fg);
            }
            if (nav.distance_m) {
                std::snprintf(value,sizeof(value),"%lu m",(unsigned long)*nav.distance_m);
                label(233,hybrid?(dial?231:235):(dial?294:299),value,
                      hybrid?(dial?&dial_59:&mfd_67):(dial?&dial_66:&mfd_76),p.fg);
            }
            constexpr const char *turns[]{"Unknown","Straight ahead","Turn left","Turn right","U-turn","Roundabout","Slight left","Slight right","Keep left","Keep right"};
            std::string caption=turns[unsigned(nav.maneuver)];
            if (nav.exit_number) caption+=" · Exit "+std::to_string(*nav.exit_number);
            label(233,hybrid?(dial?262:266):(dial?335:343),caption.c_str(),&lv_font_montserrat_22,p.secondary);
        } else {
            constexpr const char *titles[]{"No route","","Rerouting","Arrived","No guidance","No guidance","No guidance"};
            constexpr const char *details[]{"Start on phone","","Waiting for new route","Destination reached","Route unavailable","Phone offline","Guidance expired"};
            int y=hybrid?(dial?179:183):235;
            label(233,y,titles[unsigned(nav.state)],&lv_font_montserrat_40,p.fg);
            label(233,y+34,details[unsigned(nav.state)],&lv_font_montserrat_22,p.secondary);
        }
        if (hybrid) {
            metric(147,"OIL TEMP",s.telemetry[0],false,false,p,dial);
            metric(319,"VOLTAGE",s.telemetry[2],true,false,p,dial);
        }
    }
    char footer[64];
    std::snprintf(footer,sizeof(footer),"ECU %s · PHONE %s",s.ecu_connected?"ON":"OFF",s.phone_connected?"ON":"OFF");
    label(233,415,footer,&lv_font_montserrat_16,p.secondary);
    if(s.recording.last_error!=StorageResult::Ok)
        label(233,78,name(s.recording.last_error).data(),&lv_font_montserrat_16,p.accent);
    ESP_LOGI("memory", "psram_free=%u psram_min=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI("mfd","step=%u mode=%u uptime_us=%lld free=%u min=%u design=%u first_dashboard_ms=%lu reset_reason=%u",step,unsigned(settings.mode),
             (long long)esp_timer_get_time(),(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),design,(unsigned long)dashboard_boot_ms(),unsigned(esp_reset_reason()));
}
}
extern "C" void dashboard_start(void) {
    lv_obj_set_style_bg_color(lv_scr_act(),lv_color_hex(0x090d12),0);
    lv_obj_clear_flag(lv_scr_act(),LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(lv_scr_act(),[](lv_event_t *) {
        auto direction=lv_indev_get_gesture_dir(lv_indev_get_act());
        if (direction == LV_DIR_TOP || direction == LV_DIR_BOTTOM) {
            design=(design+(direction==LV_DIR_TOP?1:2))%3;
        } else if (direction == LV_DIR_LEFT || direction == LV_DIR_RIGHT) {
            settings.mode=DisplayMode((unsigned(settings.mode)+(direction==LV_DIR_LEFT?1:2))%3);
        } else return;
        render();
    },LV_EVENT_GESTURE,nullptr);
    render();
    lv_timer_create([](lv_timer_t *) { step=(step+1)%18; render(); },1000,nullptr);
}
