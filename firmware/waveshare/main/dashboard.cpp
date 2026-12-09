#include "dashboard.hpp"
#include "mfd/display_format.hpp"
#include "lvgl.h"
#include <algorithm>
#include <cmath>
#include <iterator>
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
static_assert(sizeof(glyphs) / sizeof(glyphs[0]) == unsigned(last_maneuver) + 1,
              "maneuvers.inc needs one glyph per Maneuver value (navigation.hpp)");
struct Palette { unsigned bg, fg, secondary, accent, line; };
constexpr Palette cool{0x080c0d,0xf2faf8,0xbecbcc,0xa9f5da,0x080c0d};
constexpr Palette warm{0x10100e,0xfff6df,0xd9caa9,0xffc080,0x71604c};

lv_obj_t *label(int x, int baseline, const char *text, const lv_font_t *font, unsigned color) {
    auto *obj = lv_label_create(lv_scr_act());
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, x-233, baseline-font->line_height+font->base_line);
    return obj;
}

// Candidate rider-clock arrangement for owner review (host study: simulator/design_gallery/clock_study.js).
// The clock takes the top-center header. Diagnostic builds keep the mock/design label on a
// footer line, and the storage warning moves from below the header to above the link footer.
constexpr int clock_baseline = 72;
constexpr int mock_baseline = 437;
constexpr int storage_baseline = 392;
lv_obj_t *checked[3];   // Clock, mock label and storage warning from the latest render.
lv_area_t maneuver_ink; // Set pixels of the latest maneuver mask, in screen coordinates.

// LVGL 8 decodes a packed alpha mask one row at a time. Supply the final
// resolution so the software renderer never applies a transform to single rows.
void maneuver_icon(Maneuver maneuver, int center_y, unsigned size, unsigned accent) {
    constexpr unsigned source_size = 120;
    constexpr unsigned max_size = 172;
    static uint8_t mask[max_size * ((max_size + 7) / 8)];
    static lv_img_dsc_t icon{};
    lv_img_cache_invalidate_src(&icon);
    const unsigned stride = (size + 7) / 8;
    std::fill_n(mask, size * stride, 0);
    const auto &source = glyphs[unsigned(maneuver)];
    const int left = 233 - int(size / 2), top = center_y - int(size / 2);
    maneuver_ink = {lv_coord_t(left + size), lv_coord_t(top + size), lv_coord_t(left), lv_coord_t(top)};
    for (unsigned y = 0; y < size; ++y) {
        const auto row = (y * source_size / size) * (source_size / 8);
        for (unsigned x = 0; x < size; ++x) {
            const unsigned sx = x * source_size / size;
            if (source[row + sx / 8] & (0x80 >> (sx % 8))) {
                mask[y * stride + x / 8] |= 0x80 >> (x % 8);
                maneuver_ink.x1 = std::min<lv_coord_t>(maneuver_ink.x1, left + x);
                maneuver_ink.x2 = std::max<lv_coord_t>(maneuver_ink.x2, left + x);
                maneuver_ink.y1 = std::min<lv_coord_t>(maneuver_ink.y1, top + y);
                maneuver_ink.y2 = std::max<lv_coord_t>(maneuver_ink.y2, top + y);
            }
        }
    }
    icon.header.cf = LV_IMG_CF_ALPHA_1BIT;
    icon.header.w = icon.header.h = size;
    icon.data_size = size * stride;
    icon.data = mask;
    auto *image = lv_img_create(lv_scr_act());
    lv_img_set_src(image, &icon);
    lv_obj_set_style_img_recolor(image, lv_color_hex(accent), 0);
    lv_obj_set_style_img_recolor_opa(image, LV_OPA_COVER, 0);
    lv_obj_set_pos(image, left, top);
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
        bool current=displayable(s.telemetry[i]) && s.preferences.mode==DisplayMode::Telemetry;
        for (int a=starts[i];a<ends[i];a+=4) {
            int length=!current && s.preferences.mode==DisplayMode::Telemetry ? 1:4;
            stroke(point(217,a),point(217,std::min(a+length,ends[i])),current?p.accent:p.line,3);
        }
        for (int a=starts[i]+5;a<ends[i];a+=8) stroke(point(203,a),point(209,a),p.line,2);
    }
    if (s.preferences.mode!=DisplayMode::Navigation) {
        int y=s.preferences.mode==DisplayMode::Telemetry?287:282;
        stroke({130,lv_coord_t(y)},{336,lv_coord_t(y)},p.line,2);
    }
}

void metric(const Settings &settings, int x, const char *title, const Reading &r, bool voltage, bool primary,
            const Palette &p, bool dial) {
    const auto formatted=display_value(r, voltage, settings.temperature);
    const char *value=formatted.c_str();
    const char *unit=voltage?"V":settings.temperature==TemperatureUnit::Celsius?"°C":"°F";
    const bool current=displayable(r);
    const char *status=current?name(r.source).data():name(r.quality).data();
    char detail[48];
    if (primary) {
        label(x,106,title,&lv_font_montserrat_26,p.secondary);
        label(x,dial?225:239,value,dial?&dial_101:&mfd_132,p.fg);
        std::snprintf(detail,sizeof(detail),"%s%s%s",current?unit:"",current?" / ":"",status);
        label(x,dial?266:280,detail,&lv_font_montserrat_28,p.secondary);
    } else {
        int y=dial?(settings.mode==DisplayMode::Hybrid?313:309):323;
        label(x,y,title,&lv_font_montserrat_20,p.secondary);
        std::snprintf(detail,sizeof(detail),"%s%s",value,current?unit:"");
        label(x,y+39,detail,dial?&dial_40:&mfd_43,p.fg);
        label(x,y+66,status,&lv_font_montserrat_20,p.secondary);
    }
}

}

void render_dashboard(const mfd::ApplicationSnapshot &s, unsigned design, const char *header) {
    const auto &p=design==0?cool:warm;
    bool dial=design==2, hybrid=s.preferences.mode==DisplayMode::Hybrid;
    lv_obj_clean(lv_scr_act());
    std::fill(std::begin(checked), std::end(checked), nullptr);
    lv_obj_set_style_bg_color(lv_scr_act(),lv_color_hex(p.bg),0);
    if (dial) ring(s,p);
    // Hours and minutes only; untrusted or unzoned time is a dimmed placeholder.
    const auto clock=display_clock(s.timestamp,s.clock);
    checked[0]=label(233,clock_baseline,clock_text(clock).c_str(),&lv_font_montserrat_28,
                     clock.availability==ClockAvailability::Shown?p.fg:p.secondary);
    if (s.preferences.mode==DisplayMode::Telemetry) {
        metric(s.preferences, 233,dial?"OIL TEMP":"Oil temp",s.telemetry[0],false,true,p,dial);
        metric(s.preferences, 147,"INTAKE",s.telemetry[1],false,false,p,dial);
        metric(s.preferences, 319,"VOLTAGE",s.telemetry[2],true,false,p,dial);
    } else {
        const auto &nav=s.navigation;
        if (nav.state==NavState::Active) {
            int y=hybrid?(dial?136:133):(dial?169:160);
            maneuver_icon(nav.maneuver, y, hybrid?(dial?109:113):(dial?152:172), p.accent);
            char value[48];
            if (nav.exit_number) {
                std::snprintf(value,sizeof(value),"%u",unsigned(*nav.exit_number));
                label(233,y+12,value,&lv_font_montserrat_26,p.fg);
            }
            if (nav.distance_m) {
                const auto distance=display_distance(*nav.distance_m,s.preferences.distance);
                label(233,hybrid?(dial?231:235):(dial?294:299),distance.c_str(),
                      hybrid?(dial?&dial_59:&mfd_67):(dial?&dial_66:&mfd_76),p.fg);
            }
            constexpr const char *turns[]{"Unknown","Straight ahead","Turn left","Turn right","U-turn","Roundabout","Slight left","Slight right","Keep left","Keep right","Sharp left","Sharp right","U-turn","U-turn","Roundabout","Roundabout","Merge left","Merge right","Exit left","Exit right"};
            std::string caption=turns[unsigned(nav.maneuver)];
            if (nav.exit_number) caption+=" / Exit "+std::to_string(*nav.exit_number);
            label(233,hybrid?(dial?262:266):(dial?335:343),caption.c_str(),&lv_font_montserrat_22,p.secondary);
        } else {
            constexpr const char *titles[]{"No route","","Rerouting","Arrived","No guidance","No guidance","No guidance"};
            constexpr const char *details[]{"Start on phone","","Waiting for new route","Destination reached","Route unavailable","Phone offline","Guidance expired"};
            int y=hybrid?(dial?179:183):235;
            label(233,y,titles[unsigned(nav.state)],&lv_font_montserrat_40,p.fg);
            label(233,y+34,details[unsigned(nav.state)],&lv_font_montserrat_22,p.secondary);
        }
        if (hybrid) {
            metric(s.preferences, 147,"OIL TEMP",s.telemetry[0],false,false,p,dial);
            metric(s.preferences, 319,"VOLTAGE",s.telemetry[2],true,false,p,dial);
        }
    }
    char footer[64];
    std::snprintf(footer,sizeof(footer),"ECU %s / PHONE %s",s.ecu_connected?"ON":"OFF",s.phone_connected?"ON":"OFF");
    label(233,415,footer,&lv_font_montserrat_16,p.secondary);
    if(s.recording.last_error!=StorageResult::Ok)
        checked[2]=label(233,storage_baseline,name(s.recording.last_error).data(),&lv_font_montserrat_16,p.accent);
    constexpr const char *headers[]{"MOCK / COOL","MOCK / WARM","MOCK / INSTRUMENT"};
    checked[1]=label(233,mock_baseline,header?header:headers[design],&lv_font_montserrat_16,p.accent);
}

// Count overlaps between the relocated elements and everything else, plus any corner of
// those elements outside a 226 px circular inset. Uses laid-out LVGL boxes (line height,
// not glyph ink), mask pixels for maneuver images and point extents for ring strokes.
unsigned dashboard_layout_conflicts() {
    auto *screen=lv_scr_act();
    lv_obj_update_layout(screen);
    auto bounds=[](lv_obj_t *obj) {
        if (lv_obj_check_type(obj,&lv_img_class)) return maneuver_ink;
        lv_area_t area;
        if (lv_obj_check_type(obj,&lv_line_class)) {
            const auto *line=reinterpret_cast<const lv_line_t *>(obj);
            const lv_coord_t half=lv_obj_get_style_line_width(obj,0)/2+1;
            area={LV_COORD_MAX,LV_COORD_MAX,LV_COORD_MIN,LV_COORD_MIN};
            for (uint16_t i=0;i<line->point_num;++i) {
                area.x1=std::min<lv_coord_t>(area.x1,line->point_array[i].x-half);
                area.x2=std::max<lv_coord_t>(area.x2,line->point_array[i].x+half);
                area.y1=std::min<lv_coord_t>(area.y1,line->point_array[i].y-half);
                area.y2=std::max<lv_coord_t>(area.y2,line->point_array[i].y+half);
            }
            return area;
        }
        lv_obj_get_coords(obj,&area);
        return area;
    };
    unsigned conflicts=0;
    for (auto *subject:checked) {
        if (!subject) continue;
        const auto box=bounds(subject);
        const lv_point_t corners[]{{box.x1,box.y1},{box.x2,box.y1},{box.x1,box.y2},{box.x2,box.y2}};
        for (const auto &corner:corners) conflicts+=std::hypot(corner.x-233.0,corner.y-233.0)>226.0;
        for (uint32_t i=0;i<lv_obj_get_child_cnt(screen);++i) {
            auto *other=lv_obj_get_child(screen,i);
            if (std::find(std::begin(checked),std::end(checked),other)!=std::end(checked)) continue;
            const auto area=bounds(other);
            conflicts+=box.x1<=area.x2 && area.x1<=box.x2 && box.y1<=area.y2 && area.y1<=box.y2;
        }
    }
    return conflicts;
}
