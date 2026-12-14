// Off-board render of the gen3 face (firmware/waveshare/main/gen3_face.cpp) with LVGL on the host: the face's own
// code, fonts and icons, drawn into a 466 x 466 RGB565 framebuffer, one raw file per scene. It is a mock-up tool, not
// the panel: no SH8601 driver, no rotation, no draw-buffer split, no PSRAM, and the clock text is fixed.
// Every value in the scenes below is SYNTHETIC (illustrative), except the 0101 and 0103 payloads 00446C00 and 2100,
// which are the bike's own replies at the start of the 2026-12-10 ride. The phone alert scenes use a scripted mock source
// (mfd/phone_alert.hpp) with SYNTHETIC names. Build and run: tools/render/render.sh.
#include "gen3_clock.hpp"
#include "gen3_face.hpp"
#include "mfd/gen2_format.hpp"
#include "lvgl.h"
LV_FONT_DECLARE(gen3_l16);
LV_FONT_DECLARE(gen3_l32);
#include "mfd/phone_alert.hpp"
#include "mfd/radar_state.hpp"
#include "radar_sim.hpp"
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>
#include <cstring>
extern "C" void maint_screen_create(void);
#ifdef MFD_RENDER_FILTER
#include "mfd/display_rotation.hpp"
#endif

using namespace mfd;

// The Royal Enfield app's extras (pod_nav.cpp on the board) are set by the roundabout scenes below.
#ifdef MFD_POD_LISTEN
#include "pod_nav.hpp"
PodNavExtras g_extras;
PodNavExtras pod_nav_extras() { return g_extras; }
#endif

// gen3_clock.cpp (the clock text and the day/night choice, which on the board can follow the Royal Enfield app's time) is not
// part of this render: the scenes set both.
std::string shown_clock = "10:42";  // one scene uses "00:00" (the digits are tabular: every HH:MM is as wide)
std::string gen3_clock_text(const ApplicationSnapshot &) { return shown_clock; }
bool render_day = false;  // the last scenes of the run use the day palette
bool gen3_is_day(const ApplicationSnapshot &) { return render_day; }

// The maintenance screen (firmware/waveshare/main/maint_screen.c, compiled in as it is) reads this text; the SSID and the
// password are SYNTHETIC. On the board maint_server.c builds it.
extern "C" void maint_status_text(char *out, size_t n) {
    std::snprintf(out, n, "%s",
                  "MAINTENANCE MODE\nNo bike data. Restarts in 2:58\nWi-Fi  MFD-MAINT\nPassword  k7Qp2mXa9Rt4VbNs\nhttp://192.168.4.1\nReady\n"
                  "Card 14.9 of 15.5 GB free\nslot ota_2  0 clients");
}

namespace {
constexpr int size = 466;
std::vector<lv_color_t> frame(size * size);

unsigned long flushed_pixels = 0;  // pixels the last flushes covered (the radar's partial-update measurement)
void flush(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px) {
    flushed_pixels += unsigned(a->x2 - a->x1 + 1) * unsigned(a->y2 - a->y1 + 1);
    for (int y = a->y1; y <= a->y2; ++y)
        for (int x = a->x1; x <= a->x2; ++x) frame[y * size + x] = *px++;
    lv_disp_flush_ready(drv);
}

Reading reading(double v, std::uint64_t at, Source src = Source::Ecu) {
    Reading r;
    r.value = v;
    r.source = src;
    r.quality = Quality::Valid;
    r.acquired_ms = at;
    return r;
}

// A running engine with fresh values, the light off, the loop closed and pending codes present (so the Codes page is
// in the rotation for the whole sequence).
ApplicationSnapshot base(std::uint64_t now) {
    ApplicationSnapshot s;
    s.ecu_connected = true;
    s.ecu_answered = true;
    s.engine = EngineState::Running;
    s.telemetry[unsigned(Metric::Oil)] = reading(96, now);
    s.telemetry[unsigned(Metric::Intake)] = reading(29, now);
    s.telemetry[unsigned(Metric::Voltage)] = reading(13.9, now, Source::AdapterCorrected);
    s.telemetry[unsigned(Metric::Rpm)] = reading(3150, now);
    const double values[param_slot_count] = {31, 22.4, 48, 24.5, 1.6, 0.8, 72, -2.3};
    for (std::size_t i = 0; i < param_slot_count; ++i) {
        s.obd.params[i].value = values[i];
        s.obd.params[i].quality = Quality::Valid;
        s.obd.params[i].acquired_ms = now;
    }
    s.obd.monitor = MonitorView{Quality::Valid, false, 0};
    s.obd.fuel = FuelSystemView{Quality::Valid, 0x02, 0x00};
    auto &c = s.obd.codes;
    c.status = CodesStatus::Present;
    const char *codes[] = {"P0133", "P0171", "P0300"};
    const obd::DtcMode modes[] = {obd::DtcMode::Stored, obd::DtcMode::Stored, obd::DtcMode::Pending};
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned k = 0; k < 5; ++k) c.entries[i].text[k] = codes[i][k];
        c.entries[i].mode = modes[i];
    }
    c.shown = 3;
    c.total = 4;
    s.navigation.state = NavState::Active;
    s.navigation.maneuver = Maneuver::Right;
    s.navigation.distance_m = 400;
    s.navigation.received_ms = now;
    return s;
}

ApplicationSnapshot light_on(std::uint64_t now) {
    auto s = base(now);
    s.obd.monitor = MonitorView{Quality::Valid, true, 2};
    return s;
}

// Writes the frame the rider would see. Without MFD_RENDER_FILTER that is the logical frame as drawn. With it
// (1 = Nearest, 2 = Bilinear, firmware/include/mfd/display_rotation.hpp) the frame goes through the board's path: rotated
// into the panel's physical frame by MFD_DISPLAY_ROTATION_DEG, then viewed through the module's fixed quarter turn
// (the module shows physical (H-1-y, x) at view position (x, y); see the header), so the file is what the rider sees.
void save(const char *name) {
    std::vector<lv_color_t> view;
    const std::vector<lv_color_t> *out = &frame;
#ifdef MFD_RENDER_FILTER
    namespace dr = mfd::display_rotation;
    std::vector<std::uint16_t> phys(size * size);
    const dr::Rect all{0, 0, size - 1, size - 1};
    const auto *src = reinterpret_cast<const std::uint16_t *>(frame.data());
    if (MFD_RENDER_FILTER == 2) dr::rotate_area<false, dr::Filter::Bilinear>(src, phys.data(), all);
    else dr::rotate_area<false, dr::Filter::Nearest>(src, phys.data(), all);
    view.resize(size * size);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) view[y * size + x].full = phys[x * size + (size - 1 - y)];
    out = &view;
#endif
    std::FILE *f = std::fopen((std::string("out/") + name + ".rgb565").c_str(), "wb");
    std::fwrite(out->data(), sizeof(lv_color_t), out->size(), f);
    std::fclose(f);
}

void shot(const char *name, const ApplicationSnapshot &s, std::uint64_t now) {
    gen3_face_render(s, now, Gen3FaceOptions{});
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(nullptr);
    const unsigned conflicts = gen3_face_layout_conflicts();
    save(name);
    std::printf("%s mode=%u page=%u layout_conflicts=%u\n", name, unsigned(gen3_face_mode()), unsigned(gen3_face_page()),
                conflicts);
}

// The face owns the alert model; the mock source feeds it through the same two calls the board's render task uses.
struct FaceSink {
    void on_message(alerts::App app, std::string_view sender, std::uint32_t uid, std::uint64_t at) {
        gen3_face_alert_message(app, sender, uid, at);
    }
    void on_call(alerts::App app, std::string_view caller, std::uint32_t uid, std::uint64_t at) {
        gen3_face_alert_call(app, caller, uid, at);
    }
    void on_removed(std::uint32_t uid, std::uint64_t at) { gen3_face_alert_removed(uid, at); }
    void on_link_lost(std::uint64_t at) { gen3_face_alert_link_lost(at); }
};

} // namespace

int main() {
    lv_init();
    static std::vector<lv_color_t> buf(size * size);
    static lv_disp_draw_buf_t draw;
    lv_disp_draw_buf_init(&draw, buf.data(), nullptr, size * size);
    static lv_disp_drv_t drv;
    lv_disp_drv_init(&drv);
    drv.hor_res = size;
    drv.ver_res = size;
    drv.flush_cb = flush;
    drv.draw_buf = &draw;
    drv.full_refresh = 1;
    lv_disp_drv_register(&drv);
#ifdef MFD_MAPNAV
    gen3_face_enable_map(false);  // the scenes before the Nav++ block keep the vertical cycle of the image without Nav++
#endif

    // Direction and angle check (not a face): an UP arrow, a horizon line, ring marks and small text, drawn on a screen
    // of their own so the face's screen is untouched. Upright means the rider sees UP at the top and the line level.
    {
        lv_obj_t *old_scr = lv_scr_act();
        lv_obj_t *scr = lv_obj_create(nullptr);
        lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
        lv_scr_load(scr);
        static lv_point_t horizon[] = {{20, 233}, {446, 233}};
        static lv_point_t shaft[] = {{233, 400}, {233, 110}};
        static lv_point_t head[] = {{183, 160}, {233, 100}, {283, 160}};
        static lv_point_t tick_n[] = {{233, 8}, {233, 40}};
        auto line = [&](lv_point_t *pts, int n, int w, lv_color_t c) {
            lv_obj_t *l = lv_line_create(scr);
            lv_line_set_points(l, pts, n);
            lv_obj_set_style_line_width(l, w, 0);
            lv_obj_set_style_line_color(l, c, 0);
            lv_obj_set_style_line_rounded(l, true, 0);
        };
        auto text = [&](const char *t, const lv_font_t *font, int x, int y, lv_color_t c) {
            lv_obj_t *l = lv_label_create(scr);
            lv_label_set_text(l, t);
            lv_obj_set_style_text_font(l, font, 0);
            lv_obj_set_style_text_color(l, c, 0);
            lv_obj_align(l, LV_ALIGN_TOP_LEFT, x, y);
        };
        line(horizon, 2, 3, lv_color_make(255, 255, 255));
        line(shaft, 2, 10, lv_color_make(255, 160, 0));
        line(head, 3, 10, lv_color_make(255, 160, 0));
        line(tick_n, 2, 4, lv_color_make(0, 200, 255));
        lv_obj_t *ring = lv_obj_create(scr);
        lv_obj_remove_style_all(ring);
        lv_obj_set_size(ring, 440, 440);
        lv_obj_align(ring, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(ring, 2, 0);
        lv_obj_set_style_border_color(ring, lv_color_make(0, 200, 255), 0);
        text("UP", &gen3_l32, 205, 52, lv_color_make(255, 160, 0));
        text("12", &gen3_l16, 214, 40, lv_color_make(0, 200, 255));
        text("3", &gen3_l16, 420, 224, lv_color_make(0, 200, 255));
        text("6", &gen3_l16, 227, 420, lv_color_make(0, 200, 255));
        text("9", &gen3_l16, 30, 224, lv_color_make(0, 200, 255));
        text("62 km/h  Oil 96 C", &gen3_l16, 160, 250, lv_color_make(255, 255, 255));
        text("Alex Rider  WhatsApp", &gen3_l16, 140, 275, lv_color_make(180, 180, 180));
        text("88", &gen3_l32, 205, 300, lv_color_make(255, 255, 255));
        lv_obj_invalidate(scr);
        lv_refr_now(nullptr);
        save("pattern");
        lv_scr_load(old_scr);
        lv_obj_del(scr);
    }

    using gen3::SwipeDirection;
    // The route in base() is already running. A route that starts while the face is on Telemetry jumps to Navigation (route
    // switch, docs/research/mfd-hmi-gen3.md), so the start is staged where it changes nothing: with no route first, then Navigation,
    // then the route (a start on Navigation stays), then back to Telemetry. The scenes below are as they were before the switch.
    {
        auto idle = base(0);
        idle.navigation.state = NavState::Idle;
        gen3_face_render(idle, 0, Gen3FaceOptions{});
        for (std::uint64_t t = 100; t <= 300; t += 100) gen3_face_swipe(SwipeDirection::Up, t);  // Speed and RPM, Hybrid, Navigation
        gen3_face_render(base(350), 350, Gen3FaceOptions{});
        gen3_face_swipe(SwipeDirection::Up, 360);  // Codes
        gen3_face_swipe(SwipeDirection::Up, 370);  // Telemetry
    }
    // The Telemetry pages are drawn at the end of the run (telemetry-*), where the rotation can be walked through at 10 s
    // a page. This first frame stays here so the ride timer starts at the same time as in earlier renders.
    shot("telemetry-health-light-on", light_on(1000), 1000);
    gen3_face_swipe(SwipeDirection::Up, 17000);
    shot("speed-light-on", light_on(17000), 17000);
    {
        auto s = base(17500);
        s.obd.monitor.quality = Quality::Stale;
        shot("speed-light-unknown", s, 17500);
    }
    gen3_face_swipe(SwipeDirection::Up, 18000);
    shot("hybrid-light-on", light_on(18000), 18000);
    {
        auto s = base(18500);
        s.obd.monitor.quality = Quality::Stale;
        shot("hybrid-light-unknown", s, 18500);
    }
    gen3_face_swipe(SwipeDirection::Up, 19000);
    shot("navigation-light-on", light_on(19000), 19000);
    {
        auto s = base(19500);
        s.obd.monitor.quality = Quality::Error;
        shot("navigation-light-unknown", s, 19500);
    }

    // Phone alerts, every layout, in the order the modes come up: Navigation, then Telemetry (through Codes), Speed and
    // RPM, Hybrid. Each message arrives when its alert is meant to show; the previous alert has run out by then.
    using alerts::App;
    using T = alerts::ScriptedEvent::Type;
    FaceSink face;
    alerts::MockAlertSource source({
        {20000, T::Message, App::WhatsApp, "Alex Rider", 1},
        {22000, T::Message, App::IMessage, "Priya Nair", 2},
        {30000, T::Message, App::Teams, "Christopher Montgomery-Featherstonehaugh", 3},
        {40000, T::Message, App::IMessage, "Sam Doe", 4},
        {50000, T::Message, App::WhatsApp, "Alex Rider", 5},
        {52000, T::Message, App::Teams, "Priya Nair", 6},
        {61000, T::Message, App::Teams, "Priya Nair", 7},
        {62500, T::Message, App::WhatsApp, "Lee", 8},
        {80000, T::Message, App::IMessage, "", 9},
    });
    source.poll(face, 20000);
    shot("alert-navigation", base(20500), 20500);
    source.poll(face, 22000);
    shot("alert-navigation-more", base(22500), 22500);
    source.poll(face, 30000);
    shot("alert-navigation-long-name", base(30500), 30500);
    gen3_face_swipe(SwipeDirection::Up, 31000);  // Codes (codes are present)
    gen3_face_swipe(SwipeDirection::Up, 31100);  // Telemetry
    source.poll(face, 40000);
    shot("alert-telemetry", base(40500), 40500);
    gen3_face_swipe(SwipeDirection::Up, 47000);  // Speed and RPM
    source.poll(face, 50000);
    shot("alert-speed", base(50500), 50500);
    source.poll(face, 52000);
    shot("alert-speed-more", base(52500), 52500);
    gen3_face_swipe(SwipeDirection::Up, 60000);  // Hybrid
    source.poll(face, 61000);
    shot("alert-hybrid", base(61500), 61500);
    source.poll(face, 62500);
    shot("alert-hybrid-more", base(63000), 63000);
    shot("hybrid-after-alert", base(70000), 70000);  // the alert has run out: the ordinary Hybrid face is back
    gen3_face_swipe(SwipeDirection::Down, 75000);    // Speed and RPM
    source.poll(face, 80000);
    shot("alert-speed-no-name", base(80500), 80500);
    shot("speed-after-alert", base(90000), 90000);

    // The warning lamp stays visible under an alert in every mode (owner, 2026-12-11): the light is on in these.
    alerts::MockAlertSource lamp_source({
        {100000, T::Message, App::WhatsApp, "Alex Rider", 11},
        {111000, T::Message, App::IMessage, "Sam Doe", 12},
        {121000, T::Message, App::Teams, "Priya Nair", 13},
        {131000, T::Message, App::WhatsApp, "Lee", 14},
        {141000, T::Message, App::IMessage, "Sam Doe", 15},
        {151000, T::Message, App::IMessage, "Sam Doe", 16},
    });
    lamp_source.poll(face, 100000);
    shot("alert-speed-lamp-on", light_on(100500), 100500);
    gen3_face_swipe(SwipeDirection::Up, 110000);  // Hybrid
    lamp_source.poll(face, 111000);
    shot("alert-hybrid-lamp-on", light_on(111500), 111500);
    gen3_face_swipe(SwipeDirection::Up, 120000);  // Navigation
    lamp_source.poll(face, 121000);
    shot("alert-navigation-lamp-on", light_on(121500), 121500);
    gen3_face_swipe(SwipeDirection::Up, 130000);  // Codes
    lamp_source.poll(face, 131000);
    shot("alert-codes-lamp-on", light_on(131500), 131500);
    gen3_face_swipe(SwipeDirection::Up, 140000);  // Telemetry
    lamp_source.poll(face, 141000);
    shot("alert-telemetry-lamp-on", light_on(141500), 141500);
    {
        auto s = light_on(151000);  // the ECU chip stands in for the lamp when engine data is lost
        s.ecu_connected = false;
        lamp_source.poll(face, 151000);
        shot("alert-telemetry-ecu-lost", s, 151500);
    }

    // Incoming calls (Stage 2): full screen in every mode, caller and icon, the status row (lamp or ECU chip) under it.
    // A call stays until its removal arrives; each scene is shot while the call is on, then the removal is polled in.
    // The mode is Telemetry here; the order of the swipes is Telemetry, Speed and RPM, Hybrid, Navigation, Codes, Telemetry.
    alerts::MockAlertSource call_source({
        {160000, T::Call, App::Phone, "Alex Rider", 21},
        {162000, T::Removed, App::Phone, "", 21},
        {171000, T::Call, App::Phone, "Alex Rider", 22},
        {172000, T::Removed, App::Phone, "", 22},
        {173000, T::Call, App::WhatsApp, "Priya Nair", 23},
        {174000, T::Removed, App::Phone, "", 23},
        {175000, T::Call, App::Teams, "Christopher Montgomery-Featherstonehaugh Wolfeschlegelstein", 24},
        {176000, T::Removed, App::Phone, "", 24},
        {177000, T::Call, App::Phone, "+1 408 555 0100", 25},
        {178000, T::Removed, App::Phone, "", 25},
        {179000, T::Call, App::Phone, "", 26},
        {179500, T::Message, App::Teams, "Sam Doe", 27},  // arrives during the call: drawn after it clears, with a fresh 6 s
        {180000, T::Removed, App::Phone, "", 26},
        {201000, T::Call, App::Phone, "Alex Rider", 28},
        {202000, T::Removed, App::Phone, "", 28},
        {211000, T::Call, App::Phone, "Alex Rider", 29},
        {212000, T::Removed, App::Phone, "", 29},
        {221000, T::Call, App::Phone, "Alex Rider", 30},
        {222000, T::Removed, App::Phone, "", 30},
        {231000, T::Call, App::Phone, "Alex Rider", 31},
    });
    call_source.poll(face, 160000);
    shot("call-telemetry-lamp-on", light_on(160500), 160500);
    gen3_face_swipe(SwipeDirection::Up, 170000);  // Speed and RPM
    call_source.poll(face, 171000);
    shot("call-speed-lamp-on", light_on(171500), 171500);
    call_source.poll(face, 173000);
    shot("call-speed-whatsapp", base(173500), 173500);
    call_source.poll(face, 175000);
    shot("call-speed-long-name", base(175500), 175500);
    call_source.poll(face, 177000);
    shot("call-speed-number-only", base(177500), 177500);
    call_source.poll(face, 179000);
    shot("call-speed-no-title", base(179800), 179800);
    call_source.poll(face, 180000);
    shot("message-after-call", base(181000), 181000);  // the message that came during the call, 1 s after it cleared
    shot("speed-after-call", base(190000), 190000);    // 10 s later: the ordinary face
    gen3_face_swipe(SwipeDirection::Up, 200000);  // Hybrid
    call_source.poll(face, 201000);
    shot("call-hybrid-lamp-on", light_on(201500), 201500);
    gen3_face_swipe(SwipeDirection::Up, 210000);  // Navigation
    call_source.poll(face, 211000);
    shot("call-navigation-lamp-on", light_on(211500), 211500);
    gen3_face_swipe(SwipeDirection::Up, 220000);  // Codes
    call_source.poll(face, 221000);
    shot("call-codes-lamp-on", light_on(221500), 221500);
    gen3_face_swipe(SwipeDirection::Up, 230000);  // Telemetry
    {
        auto s = light_on(231500);  // engine data lost: the ECU chip stands in for the lamp
        s.ecu_connected = false;
        call_source.poll(face, 231000);
        shot("call-telemetry-ecu-lost", s, 231500);
    }

    // Missed-call badge (Stage 3): a handset and the count beside the clock on every screen, in the accent colour. The
    // count comes from the ANCS client; here it is set directly. The mode is Telemetry again after the swipes above.
    gen3_face_alert_removed(31, 299000);  // the last call above ended
    gen3_face_set_missed(1);
    shot("badge-telemetry-1", base(300000), 300000);
    gen3_face_set_missed(2);
    shot("badge-telemetry-2", light_on(300500), 300500);  // with the warning light on
    gen3_face_set_missed(12);
    shot("badge-telemetry-9plus", base(301000), 301000);
    gen3_face_swipe(SwipeDirection::Up, 310000);  // Speed and RPM
    gen3_face_set_missed(1);
    shot("badge-speed-1", base(310500), 310500);
    gen3_face_set_missed(2);
    shot("badge-speed-2", light_on(311000), 311000);
    gen3_face_set_missed(10);
    shot("badge-speed-9plus", base(311500), 311500);
    gen3_face_swipe(SwipeDirection::Up, 320000);  // Hybrid
    gen3_face_set_missed(1);
    shot("badge-hybrid-1", base(320500), 320500);
    gen3_face_set_missed(2);
    shot("badge-hybrid-2", light_on(321000), 321000);
    gen3_face_set_missed(10);
    shot("badge-hybrid-9plus", base(321500), 321500);
    gen3_face_swipe(SwipeDirection::Up, 330000);  // Navigation
    gen3_face_set_missed(1);
    shot("badge-navigation-1", base(330500), 330500);
    gen3_face_set_missed(2);
    shot("badge-navigation-2", light_on(331000), 331000);
    gen3_face_set_missed(10);
    shot("badge-navigation-9plus", base(331500), 331500);
    gen3_face_swipe(SwipeDirection::Up, 340000);  // Codes (the gen3 Codes page, as in the Telemetry rotation)
    gen3_face_set_missed(1);
    shot("badge-codes-1", light_on(340500), 340500);
    gen3_face_set_missed(2);
    shot("badge-codes-2", light_on(341000), 341000);
    gen3_face_set_missed(10);
    shot("badge-codes-9plus", light_on(341500), 341500);
    gen3_face_swipe(SwipeDirection::Up, 350000);  // Telemetry
    // 00:00 with 9+, the widest badge: it must stay clear of the clock and inside the RPM ring.
    gen3_face_swipe(SwipeDirection::Up, 360000);  // Speed and RPM
    shown_clock = "00:00";
    gen3_face_set_missed(10);
    shot("badge-speed-0000-9plus", base(360500), 360500);
    shown_clock = "10:42";
    // During a message takeover and during a call takeover, with the clock showing.
    gen3_face_set_missed(2);
    alerts::MockAlertSource badge_source({
        {370000, T::Message, App::WhatsApp, "Alex Rider", 41},
        {376500, T::Message, App::IMessage, "Sam Doe", 42},
        {385000, T::Call, App::Phone, "Alex Rider", 43},
        {386000, T::Removed, App::Phone, "", 43},
        {395000, T::Call, App::WhatsApp, "Priya Nair", 44},
    });
    badge_source.poll(face, 370000);
    shot("badge-message-speed", base(370500), 370500);
    gen3_face_swipe(SwipeDirection::Down, 375000);  // back to Telemetry
    badge_source.poll(face, 376500);
    shot("badge-message-telemetry", base(377000), 377000);
    badge_source.poll(face, 385000);
    shot("badge-call-telemetry", light_on(385500), 385500);
    badge_source.poll(face, 395000);
    gen3_face_set_missed(10);
    shot("badge-call-telemetry-9plus", base(395500), 395500);
    gen3_face_set_missed(0);
    badge_source.poll(face, 396000);
    shot("badge-none-after-call", base(396500), 396500);

    // Day palette (Stage 4): a WhatsApp message in every mode, one swipe at a time (the file name carries the mode
    // number the face reports), then a WhatsApp call.
    render_day = true;
    {
        std::vector<alerts::ScriptedEvent> evs;
        for (unsigned i = 0; i < 5; ++i) evs.push_back({500000 + 10000 * i, T::Message, App::WhatsApp, "Alex Rider", 900 + i});
        evs.push_back({560000, T::Call, App::WhatsApp, "Priya Nair", 950});
        alerts::MockAlertSource day_source(evs);
        for (unsigned i = 0; i < 5; ++i) {
            const std::uint64_t t = 500000 + 10000 * i;
            gen3_face_swipe(SwipeDirection::Up, t - 500);
            day_source.poll(face, t);
            std::string name = "day-alert-" + std::to_string(i);
            shot(name.c_str(), base(t + 500), t + 500);
        }
        day_source.poll(face, 560000);
        shot("day-call-whatsapp", base(560500), 560500);
    }
#ifdef MFD_POD_LISTEN
    // The roundabout frames of the 2026-12-12 night ride (LOG00074, unit 4 = feet, remaining distance in tenths of a mile,
    // bottom bytes 11-13), in Hybrid and then Navigation, as the face draws them. Rider state is SYNTHETIC (RPM 1800, oil
    // 96, battery 13.9). `a` is exit 2 at 262 ft then right; `b` exit 2 at 32 ft; `c` exit 1 at 196 ft then right; `d` exit 1
    // at 32 ft; `e` exit 2 at 295 ft then left; `f` exit 2 at 32 ft then left. Names: round-<mode>-<frame>.
    {
        struct F { const char *name; std::uint8_t icon; std::uint16_t dist; std::uint8_t b6, next; std::array<std::uint8_t, 3> bottom; };
        const F frames[] = {
            {"a-exit2-262ft", 0x33, 262, 0x01, 0x15, {0x00, 0x05, 0x03}}, {"b-exit2-32ft", 0x33, 32, 0x41, 0x15, {0x00, 0x04, 0x03}},
            {"c-exit1-196ft", 0x32, 196, 0x11, 0x15, {0x00, 0x04, 0x03}}, {"d-exit1-32ft", 0x32, 32, 0x41, 0x15, {0x00, 0x04, 0x03}},
            {"e-exit2-295ft", 0x33, 295, 0x01, 0x14, {0x00, 0x2a, 0x03}}, {"f-exit2-32ft", 0x33, 32, 0x41, 0x14, {0x00, 0x29, 0x03}},
            // Not seen on the ride: exit 3, an exit with no number (the base icon) and exit 4, and the clockwise (left-hand
            // traffic) icons, to check the guessed directions and the fallback.
            {"g-exit3-262ft", 0x34, 262, 0x01, 0x15, {0x00, 0x05, 0x03}}, {"h-noexit-262ft", 0x31, 262, 0x01, 0x15, {0x00, 0x05, 0x03}},
            {"i-exit4-262ft", 0x35, 262, 0x01, 0x15, {0x00, 0x05, 0x03}}, {"j-cw-exit1-262ft", 0x0B, 262, 0x01, 0x15, {0x00, 0x05, 0x03}},
            {"k-cw-exit2-262ft", 0x0C, 262, 0x01, 0x15, {0x00, 0x05, 0x03}}, {"l-cw-exit3-262ft", 0x0D, 262, 0x01, 0x15, {0x00, 0x05, 0x03}},
            // Wide distances (the longest text the roundabout row has to hold).
            {"m-exit1-0.4mi", 0x32, 4, 0x01, 0x15, {0x00, 0x2a, 0x03}},
        };
        render_day = false;  // after the day palette scenes
        std::uint64_t t = 1000000;  // later than every alert above, so none is on show
        for (int pass = 0; pass < 2; ++pass) {
            const gen3::Mode want = pass == 0 ? gen3::Mode::Hybrid : gen3::Mode::Navigation;
            for (int i = 0; i < 6 && gen3_face_mode() != want; ++i) gen3_face_swipe(SwipeDirection::Up, t += 500);
            for (const auto &f : frames) {
                t += 2000;
                pod::PodNavFields pf;
                pf.b1 = 0x45, pf.icon = f.icon, pf.distance = f.dist, pf.unit = f.name[0] == 'm' ? 3 : 4, pf.b6 = f.b6,
                pf.next_icon = f.next, pf.bottom = f.bottom;
                g_extras.valid = true, g_extras.extras = pod::extras_from(pf), g_extras.received_ms = t;
                auto s = base(t);
                const auto *ic = pod::community_interpretation.icon(f.icon);
                s.navigation.maneuver = ic->maneuver;
                s.navigation.exit_number = ic->exit_number ? std::optional<std::uint8_t>(ic->exit_number) : std::nullopt;
                const auto *unit = pod::community_interpretation.unit(pf.unit);
                s.navigation.distance_m = std::uint32_t((std::uint64_t(f.dist) * unit->millimetres_num / unit->millimetres_den + 500) / 1000);
                s.telemetry[unsigned(Metric::Rpm)] = reading(1800, t);
                const std::string name = std::string("round-") + (pass == 0 ? "hybrid-" : "navigation-") + f.name;
                shot(name.c_str(), s, t);
            }
        }
        g_extras = PodNavExtras{};
    }
#endif

    // Route switch and the call banner (2026-12-13). Rider state is SYNTHETIC. A route is a Right turn at the given distance;
    // the cruise view shows while it is far (5000 m), the turn arrow from 1609 m. Calls here are full screen while the turn is
    // far and a banner on Navigation and Hybrid once its arrow shows; with no route they are full screen.
    {
        render_day = false;
        std::uint64_t t = 2000000;
        auto route = [&](std::uint32_t dist_m, Maneuver m = Maneuver::Right) {
            auto s = base(t);
            s.navigation.maneuver = m;
            s.navigation.distance_m = dist_m;
            return s;
        };
        auto idle = [&]() {
            auto s = base(t);
            s.navigation.state = NavState::Idle;
            return s;
        };
        auto go_to = [&](gen3::Mode want) {
            for (int i = 0; i < 6 && gen3_face_mode() != want; ++i) gen3_face_swipe(SwipeDirection::Up, t += 100);
        };
        std::uint32_t uid = 5000;
        auto call = [&](alerts::App app, const char *who) {
            gen3_face_alert_call(app, who, ++uid, t);
            return uid;
        };
        auto end_call = [&](std::uint32_t id) { gen3_face_alert_removed(id, t += 100); };

        // Route start from Telemetry: no route, then the route far away.
        go_to(gen3::Mode::Telemetry);
        t += 1000;
        shot("route-before-start-telemetry", idle(), t);
        t += 1000;
        shot("route-start-lands-on-navigation", route(5000), t);  // mode=3 (Navigation), cruise view
        // Calls while the turn is far: full screen.
        t += 1000;
        auto id = call(alerts::App::Phone, "Alex Rider");
        t += 100;
        shot("route-call-cruise-navigation", route(5000), t);
        end_call(id);
        go_to(gen3::Mode::Hybrid);
        t += 1000;
        id = call(alerts::App::Phone, "Alex Rider");
        t += 100;
        shot("route-call-cruise-hybrid", route(5000), t);
        end_call(id);
        // The same calls with the turn arrow showing: the banner.
        t += 1000;
        id = call(alerts::App::Phone, "Alex Rider");
        t += 100;
        shot("route-call-turn-hybrid", route(1500), t);
        end_call(id);
        t += 1000;
        id = call(alerts::App::WhatsApp, "Priya Nair");
        t += 100;
        shot("route-call-turn-hybrid-whatsapp", route(1500), t);
        end_call(id);
        t += 1000;
        id = call(alerts::App::Phone, "");
        t += 100;
        shot("route-call-turn-hybrid-no-name", route(1500), t);
        end_call(id);
        go_to(gen3::Mode::Navigation);
        t += 1000;
        id = call(alerts::App::Phone, "Alex Rider");
        t += 100;
        shot("route-call-turn-navigation", route(1500), t);
        end_call(id);
        t += 1000;
        id = call(alerts::App::WhatsApp, "Priya Nair");
        t += 100;
        shot("route-call-turn-navigation-whatsapp", route(1500), t);
        end_call(id);
        t += 1000;
        id = call(alerts::App::Teams, "Christopher Montgomery-Featherstonehaugh Wolfeschlegelstein");
        t += 100;
        shot("route-call-turn-navigation-long-name", route(1500), t);
        end_call(id);
        t += 1000;
        id = call(alerts::App::Phone, "");
        t += 100;
        shot("route-call-turn-navigation-no-name", route(1500), t);
        end_call(id);
        t += 1000;
        id = call(alerts::App::Phone, "+1 408 555 0100");
        t += 100;
        shot("route-call-turn-navigation-number", light_on(t), t);  // light_on keeps the 400 m route
        end_call(id);
        // A call on Telemetry while the turn is far; the handover comes due during the call: the screen underneath goes to
        // Navigation and the call becomes a banner there.
        go_to(gen3::Mode::Telemetry);
        t += 1000;
        shot("route-rider-away-far", route(3000, Maneuver::Left), t);  // another step, far: stays on Telemetry
        id = call(alerts::App::Phone, "Alex Rider");
        t += 100;
        shot("route-call-far-telemetry", route(2500, Maneuver::Left), t);  // full screen
        t += 1000;
        shot("route-call-handover-pulls-to-navigation", route(1500, Maneuver::Left), t);  // banner on Navigation
        end_call(id);
        // No route: a call is full screen on Navigation and Hybrid.
        t += 1000;
        shot("route-ended", idle(), t);
        id = call(alerts::App::Phone, "Alex Rider");
        t += 100;
        shot("route-call-no-route-navigation", idle(), t);
        end_call(id);
        go_to(gen3::Mode::Hybrid);
        t += 1000;
        id = call(alerts::App::Phone, "Alex Rider");
        t += 100;
        shot("route-call-no-route-hybrid", idle(), t);
        end_call(id);
    }

    // Telemetry (owner 2026-12-13): every page with the page timer on the upper rim, the rotation at 10 s a page. Entering
    // Telemetry starts Health with a full dwell at `t0`; the timer is drawn in whole seconds left.
    {
        render_day = false;
        std::uint64_t t0 = 3000000;
        {   // The route in base() must already be running: a route that starts on Telemetry would jump to Navigation.
            auto idle = base(t0);
            idle.navigation.state = NavState::Idle;
            gen3_face_render(idle, t0, Gen3FaceOptions{});
            for (int i = 0; i < 6 && gen3_face_mode() != gen3::Mode::Navigation; ++i) gen3_face_swipe(SwipeDirection::Up, t0 += 100);
            gen3_face_render(base(t0 += 100), t0, Gen3FaceOptions{});  // the start, on Navigation: it stays
        }
        for (int i = 0; i < 6 && gen3_face_mode() != gen3::Mode::Telemetry; ++i) gen3_face_swipe(SwipeDirection::Up, t0 += 500);
        t0 += 500;
        gen3_face_swipe(SwipeDirection::Down, t0);  // out and back in, so the dwell starts at t0 whatever came before
        gen3_face_swipe(SwipeDirection::Up, t0);
        auto fuel = [](std::uint8_t raw) { return FuelSystemView{Quality::Valid, raw, 0x00}; };
        // Health: full, half, and the last second.
        shot("telemetry-health-0s", light_on(t0), t0);
        {   // The page timer changes in place: a second later the same objects are on the screen, and only the arc moved.
            auto children = [] {
                std::vector<lv_obj_t *> v;
                for (uint32_t i = 0; i < lv_obj_get_child_cnt(lv_scr_act()); ++i) v.push_back(lv_obj_get_child(lv_scr_act(), i));
                return v;
            };
            gen3_face_render(light_on(t0 + 3000), t0 + 3000, Gen3FaceOptions{});
            const auto before = children();
            gen3_face_render(light_on(t0 + 4000), t0 + 4000, Gen3FaceOptions{});
            std::printf("telemetry-timer-in-place objects=%zu same=%d\n", before.size(), int(before == children()));
        }
        shot("telemetry-health-5s", light_on(t0 + 5000), t0 + 5000);
        shot("telemetry-health-9s", base(t0 + 9000), t0 + 9000);
        {
            auto s = base(t0 + 10000);
            s.obd.monitor = MonitorView{};  // 0101 not read yet on this link
            shot("telemetry-riding-light-unknown", s, t0 + 10000);
        }
        shot("telemetry-riding-light-on", light_on(t0 + 15000), t0 + 15000);
        // Tuning: the fuel system loop text beside the lamp when the lamp is off (and above it when the lamp is on). 21, 44
        // and 65 are the bike's own values; their texts are INFERRED meanings (mfd/bike_status.hpp,
        // docs/verification-ride-2026-12-12.md); 20 stays undefined with its raw byte; 08 and 10 are the J1979 faults.
        {
            const std::uint64_t tt = t0 + 20000;
            for (const std::uint8_t raw : {0x21, 0x44, 0x65, 0x20, 0x02, 0x00, 0x01, 0x04}) {
                auto s = base(tt);
                s.obd.fuel = fuel(raw);
                char name[48];
                std::snprintf(name, sizeof name, "telemetry-tuning-loop-%02x", unsigned(raw));
                shot(name, s, tt);
            }
            // The lamp and a loop fault together: the stacked bottom (the longest loop text, in the alert colour).
            for (const std::uint8_t raw : {0x10, 0x08, 0x21, 0x02}) {
                auto s = light_on(tt + 5000);
                s.obd.fuel = fuel(raw);
                char name[48];
                std::snprintf(name, sizeof name, "telemetry-tuning-lamp-loop-%02x", unsigned(raw));
                shot(name, s, tt + 5000);
            }
            auto s = base(tt + 6000);
            s.obd.monitor = MonitorView{};  // lamp state unknown: a dash beside the lamp
            s.obd.fuel = fuel(0x10);
            shot("telemetry-tuning-lamp-unknown-loop-10", s, tt + 6000);
            auto q = light_on(tt + 7000);
            q.obd.fuel = fuel(0x20);  // undefined byte: "LOOP ? 20"
            shot("telemetry-tuning-lamp-loop-20", q, tt + 7000);
        }
        shot("telemetry-codes-light-on", light_on(t0 + 30000), t0 + 30000);
        shot("telemetry-codes-5s", light_on(t0 + 35000), t0 + 35000);
        // Engine data lost (adapter down): the ECU chip alone on every page. The trouble codes are unknown then, so the Codes
        // page leaves the rotation; each scene starts a fresh dwell on a live frame first, then loses the adapter.
        for (int page = 0; page < 3; ++page) {
            const std::uint64_t t1 = t0 + 50000 + std::uint64_t(page) * 100000;
            gen3_face_render(base(t1), t1, Gen3FaceOptions{});  // live again: codes present
            gen3_face_swipe(SwipeDirection::Down, t1);
            gen3_face_swipe(SwipeDirection::Up, t1);
            auto e = base(t1 + std::uint64_t(page) * 10000 + 1000);
            e.ecu_connected = false;
            const char *names[] = {"telemetry-health-ecu-lost", "telemetry-riding-ecu-lost", "telemetry-tuning-ecu-lost"};
            shot(names[page], e, t1 + std::uint64_t(page) * 10000 + 1000);
        }
        // Manual paging pauses the rotation: the timer shows the track alone.
        {
            const std::uint64_t t2 = t0 + 400000;
            gen3_face_render(base(t2), t2, Gen3FaceOptions{});
            gen3_face_swipe(SwipeDirection::Down, t2);
            gen3_face_swipe(SwipeDirection::Up, t2);
            gen3_face_swipe(SwipeDirection::Left, t2 + 1000);
            shot("telemetry-paused-riding", light_on(t2 + 2000), t2 + 2000);
        }
    }


    // IMU radar (owner decision 2026-12-13; docs/research/mfd-hmi-gen3.md "IMU radar"). Every motion below is a SYNTHETIC stream from
    // firmware/test/radar_sim.hpp (a rigid body with a coordinated turn, the measured gyro bias and noise) put through the real chain
    // (raw counts, axis rotation of MFD_DISPLAY_ROTATION_DEG, tilt calibration, fusion, peaks), not a measurement of a bike. Names:
    // radar-<scene>. The wall time of each full draw and of one 100 ms tick (a partial update) is printed as RADAR_COST: x86 under
    // Docker, not the board.
    {
        render_day = false;
        std::uint64_t t = 4000000;
        auto idle = [&]() {  // no route: nothing pulls the face off the radar
            auto s = base(t);
            s.navigation.state = NavState::Idle;
            return s;
        };
        gen3_face_render(idle(), t, Gen3FaceOptions{});
        for (int i = 0; i < 8 && gen3_face_mode() != gen3::Mode::SpeedRpm; ++i) gen3_face_swipe(SwipeDirection::Up, t += 100);
        gen3_face_swipe(SwipeDirection::Left, t += 100);  // the sideways page of Speed and RPM
        t += 1000;

        struct Ride {
            radar::Radar radar;
            radar_sim::Body body;
            std::int64_t us = 100000000;
            std::uint32_t n = 0;
            bool engine = true;
            explicit Ride(bool calibrate) : radar(radar::Config{}, MFD_DISPLAY_ROTATION_DEG) {
                if (calibrate) radar.start_calibration();
            }
            // Roll rate (deg/s, right positive), forward acceleration (g) and speed (m/s) held for `seconds`.
            void run(double seconds, double roll, double long_g, double speed = 15, bool coordinated = true) {
                const double dt = radar_sim::sample_period_us * 1e-6;
                for (double x = 0; x < seconds; x += dt) {
                    const auto s = body.step(dt, roll, 0, coordinated, 0, long_g, speed);
                    radar.set_engine(engine, std::uint64_t(us / 1000));
                    radar.on_sample(radar_sim::raw_sample(s, MFD_DISPLAY_ROTATION_DEG, us, ++n));
                    us += radar_sim::sample_period_us;
                }
            }
            radar::RadarView view() const { return radar.view(std::uint64_t(us / 1000)); }
        };
        using Clock = std::chrono::steady_clock;
        auto micros = [](Clock::time_point a, Clock::time_point b) { return (long long)std::chrono::duration_cast<std::chrono::microseconds>(b - a).count(); };
        // One radar scene: the full draw, then one more 100 ms of riding applied through the tick (a partial update).
        auto radar_shot = [&](const char *name, Ride &ride, double next_roll, double next_long) {
            auto view = ride.view();
            gen3_face_set_radar(view);
            const auto t0 = Clock::now();
            gen3_face_render(idle(), t, Gen3FaceOptions{});
            lv_obj_invalidate(lv_scr_act());
            lv_refr_now(nullptr);
            const auto t1 = Clock::now();
            const unsigned conflicts = gen3_face_layout_conflicts();
            save(name);
            std::printf("%s mode=%u page=%u layout_conflicts=%u\n", name, unsigned(gen3_face_mode()), unsigned(gen3_face_page()), conflicts);
            ride.run(0.1, next_roll, next_long);
            gen3_face_set_radar(ride.view());
            lv_disp_get_default()->driver->full_refresh = 0;  // a partial update, as on the board
            flushed_pixels = 0;
            const auto t2 = Clock::now();
            const bool applied = gen3_face_radar_tick(t + 100);
            lv_refr_now(nullptr);
            const auto t3 = Clock::now();
            lv_disp_get_default()->driver->full_refresh = 1;
            std::printf("RADAR_COST %s full_draw_us=%lld tick_applied=%d tick_draw_us=%lld tick_pixels=%lu (%.1f%% of the screen)\n", name,
                        micros(t0, t1), int(applied), micros(t2, t3), flushed_pixels, 100.0 * double(flushed_pixels) / (size * size));
            // The frame now holds the tick's partial result over the full one; draw it whole again so later scenes start clean.
            gen3_face_render(idle(), t, Gen3FaceOptions{});
            lv_obj_invalidate(lv_scr_act());
            lv_refr_now(nullptr);
            t += 2000;
        };

        {   // The view before any sample: no IMU.
            Ride none(false);
            gen3_face_set_radar(none.view());
            shot("radar-no-imu", idle(), t);
            t += 1000;
        }
        {   // Straight and upright, calibrated: the dot at the middle, the peaks near zero.
            Ride r(true);
            r.run(0.9, 0, 0);       // the calibration stretch
            r.run(8, 0, 0, 15, false);
            radar_shot("radar-upright", r, 0, 0);
        }
        {   // A steady 30 degree right-hand corner, 1.8 s after rolling in: the trail from upright is still on screen.
            Ride r(true);
            r.run(0.9, 0, 0);
            r.run(10, 0, 0, 15, false);
            r.run(1.0, 30, 0);
            r.run(1.8, 0, 0);
            radar_shot("radar-lean-right-30", r, 0, 0);
        }
        {   // Hard braking past the threshold (0.8 of the 0.75 g ring is 0.6 g): the dot and the braking peak are the alert colour.
            Ride r(true);
            r.run(0.9, 0, 0);
            r.run(8, 0, 0, 15, false);
            r.run(1.0, 22, 0);  r.run(1.5, 0, 0);       // a ride so far: right 22
            r.run(1.0, -22, 0); r.run(0.6, 0, 0);
            r.run(1.0, -30, 0); r.run(1.0, 0, 0);       // and left 30
            r.run(1.0, 30, 0);  r.run(3.0, 0, 0, 15, false);
            r.run(1.2, 0, -0.72, 15, false);
            radar_shot("radar-hard-braking", r, 0, -0.72);
        }
        {   // Acceleration out of a corner: 0.45 g with a few degrees of lean left.
            Ride r(true);
            r.run(0.9, 0, 0);
            r.run(8, 0, 0, 15, false);
            r.run(0.5, -14, 0);
            r.run(1.2, 0, 0.45);
            radar_shot("radar-acceleration", r, 0, 0.45);
        }
        Ride envelope(true);  // the long ride the next scenes share
        {   // A full ride: leans both ways with braking and acceleration mixed in, so the envelope has a body.
            Ride &r = envelope;
            r.run(0.9, 0, 0);
            r.run(8, 0, 0, 15, false);
            const double w = 2 * 3.14159265358979 / 9.0, dt = 0.02;
            for (double x = 0; x < 60; x += dt) r.run(dt, 31 * w * std::cos(w * x), 0.5 * std::sin(2.3 * w * x) - 0.08 * std::sin(0.7 * w * x));
            r.run(1.5, -31 * w * std::cos(w * 60), 0);
            radar_shot("radar-full-envelope", r, 0, 0);
        }
        {   // The same ride in the day palette.
            render_day = true;
            radar_shot("radar-day-palette", envelope, 0, 0);
            render_day = false;
        }
        {   // A phone message over the radar: the takeover, as on Telemetry (the radar has no alert layout of its own).
            gen3_face_alert_message(alerts::App::WhatsApp, "Alex Rider", 7000, t);
            gen3_face_set_radar(envelope.view());
            t += 500;
            shot("radar-alert-message", idle(), t);
            t += 8000;
            gen3_face_set_radar(envelope.view());
            shot("radar-after-alert", idle(), t);  // the alert has run out: the radar scene is rebuilt
            t += 1000;
        }
        {   // Not calibrated: the radar works with no tilt correction and says so.
            Ride r(false);
            r.run(8, 0, 0, 15, false);
            r.run(1.0, 18, 0);
            r.run(1.5, 0, 0.2);
            radar_shot("radar-uncalibrated", r, 0, 0);
        }
        {   // The data stops: the last view reads Stale after 500 ms.
            Ride r(true);
            r.run(0.9, 0, 0);
            r.run(6, 0, 0, 15, false);
            auto view = r.radar.view(std::uint64_t(r.us / 1000) + 2000);
            gen3_face_set_radar(view);
            shot("radar-stale", idle(), t);
            t += 1000;
        }
    }

#ifdef MFD_MAPNAV
    // Nav++ (the phone's map video, MFD_MAPNAV, mfd/map_view.hpp): every explicit state. The picture is SYNTHETIC (drawn here: grey roads,
    // a blue route and a magenta marker on a dark ground), not a TripperDash++ frame; the route text and distances are the base()
    // scene's. The face is told the state and the picture the way the board's feed does (gen3_face_set_map).
    {
        render_day = false;
        gen3_face_enable_map(true);
        std::uint64_t t = 9000000;  // later than every scene above, so no alert is on show
        constexpr int mw = 528, mh = 304;
        static std::vector<lv_color_t> picture[2];
        for (int k = 0; k < 2; ++k) {
            picture[k].assign(std::size_t(mw) * mh, lv_color_make(10, 10, 14));
            auto dot = [&](int x, int y, int r, lv_color_t c) {
                for (int dy = -r; dy <= r; ++dy)
                    for (int dx = -r; dx <= r; ++dx)
                        if (dx * dx + dy * dy <= r * r && x + dx >= 0 && x + dx < mw && y + dy >= 0 && y + dy < mh) picture[k][std::size_t(y + dy) * mw + (x + dx)] = c;
            };
            auto seg = [&](int x0, int y0, int x1, int y1, int r, lv_color_t c) {
                const int n = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
                for (int i = 0; i <= n; ++i) dot(x0 + (x1 - x0) * i / std::max(n, 1), y0 + (y1 - y0) * i / std::max(n, 1), r, c);
            };
            const lv_color_t road = lv_color_make(96, 100, 108), route = lv_color_make(70, 130, 255), rider = lv_color_make(255, 60, 180);
            for (int x : {60, 190, 330, 470}) seg(x, 0, x + 40, mh, 3, road);
            for (int y : {50, 150, 250}) seg(0, y, mw, y - 30, 3, road);
            seg(264, mh, 264, 170 - 20 * k, 7, route);
            seg(264, 170 - 20 * k, 420, 110 - 20 * k, 7, route);  // the second picture is the first, moved up by 20 px
            seg(250, 168, 278, 168, 6, rider);
            dot(264, 160, 9, rider);
        }
        gen3_face_render(base(t), t, Gen3FaceOptions{});  // the cycle is decided at a render: Nav++ is in it from here
        for (int i = 0; i < 8 && gen3_face_mode() != gen3::Mode::MapNav; ++i) gen3_face_swipe(SwipeDirection::Up, t += 100);
        auto set = [&](mapnav::MapState st, int pic, std::uint32_t serial) {
            Gen3MapView v;
            v.state = st;
            if (pic >= 0) {
                v.pixels = reinterpret_cast<const std::uint16_t *>(picture[pic].data());
                v.width = mw;
                v.height = mh;
                v.serial = serial;
            }
            gen3_face_set_map(v);
        };
        set(mapnav::MapState::NoPhone, -1, 0);
        shot("mapnav-no-phone", base(t), t);
        set(mapnav::MapState::Connecting, -1, 0);
        t += 1000;
        shot("mapnav-connecting", base(t), t);
        set(mapnav::MapState::LinkLost, -1, 0);
        t += 1000;
        shot("mapnav-link-lost", base(t), t);
        set(mapnav::MapState::NoRoute, -1, 0);
        t += 1000;
        shot("mapnav-no-route", base(t), t);
        set(mapnav::MapState::TextArrow, -1, 0);
        t += 1000;
        shot("mapnav-text-arrow", base(t), t);
        set(mapnav::MapState::Live, 0, 1);
        t += 1000;
        shot("mapnav-live", base(t), t);
        // A new picture arrives between renders: the tick points the canvas at it and redraws only that area.
        set(mapnav::MapState::Live, 1, 2);
        lv_disp_get_default()->driver->full_refresh = 0;
        flushed_pixels = 0;
        const bool needs_render = gen3_face_map_tick(t + 100);
        lv_refr_now(nullptr);
        lv_disp_get_default()->driver->full_refresh = 1;
        std::printf("MAPNAV_TICK needs_render=%d tick_pixels=%lu (%.1f%% of the screen)\n", int(needs_render), flushed_pixels,
                    100.0 * double(flushed_pixels) / (size * size));
        save("mapnav-live-next-picture");
        // The state changes: the tick asks for a full render.
        set(mapnav::MapState::Stalled, 1, 2);
        std::printf("MAPNAV_TICK state change needs_render=%d\n", int(gen3_face_map_tick(t + 200)));
        t += 2000;
        shot("mapnav-stalled", base(t), t);
        gen3_face_enable_map(false);
        for (int i = 0; i < 8 && gen3_face_mode() != gen3::Mode::Telemetry; ++i) gen3_face_swipe(SwipeDirection::Up, t += 100);
    }
#endif

    // Maintenance mode status screen with its Wi-Fi QR code (last, so its refresh timer outlives nothing else).
    {
        lv_obj_t *scr = lv_obj_create(nullptr);
        lv_scr_load(scr);
        maint_screen_create();
        lv_obj_invalidate(scr);
        lv_refr_now(nullptr);
        lv_obj_update_layout(scr);
        // The same check the face scenes get, over the screen's own objects: the QR box, the title and the info text. A label
        // is measured by its text (the info label is a 300 px wide box with centred lines), not by its box.
        auto bounds = [](lv_obj_t *obj) {
            lv_area_t area;
            lv_obj_get_coords(obj, &area);
            if (lv_obj_check_type(obj, &lv_label_class)) {
                lv_point_t text_size;
                lv_txt_get_size(&text_size, lv_label_get_text(obj), lv_obj_get_style_text_font(obj, 0), 0, 0, lv_obj_get_width(obj),
                                LV_TEXT_FLAG_NONE);
                const int mid = (area.x1 + area.x2) / 2;
                area.x1 = lv_coord_t(mid - text_size.x / 2);
                area.x2 = lv_coord_t(mid + (text_size.x + 1) / 2 - 1);
                area.y2 = lv_coord_t(area.y1 + text_size.y - 1);
            }
            return area;
        };
        unsigned conflicts = 0;
        for (uint32_t i = 0; i < lv_obj_get_child_cnt(scr); ++i) {
            lv_obj_t *a = lv_obj_get_child(scr, i);
            if (lv_obj_has_flag(a, LV_OBJ_FLAG_HIDDEN)) continue;
            const lv_area_t ar = bounds(a);
            if (!gen2::inside_content_circle({ar.x1, ar.y1, ar.x2, ar.y2})) {
                std::printf("  maintenance object %u outside the circle: x %d..%d y %d..%d\n", unsigned(i), int(ar.x1), int(ar.x2),
                            int(ar.y1), int(ar.y2));
                ++conflicts;
            }
            for (uint32_t j = i + 1; j < lv_obj_get_child_cnt(scr); ++j) {
                lv_obj_t *b = lv_obj_get_child(scr, j);
                if (lv_obj_has_flag(b, LV_OBJ_FLAG_HIDDEN)) continue;
                const lv_area_t br = bounds(b);
                conflicts += gen2::overlap({ar.x1, ar.y1, ar.x2, ar.y2}, {br.x1, br.y1, br.x2, br.y2});
            }
        }
        std::printf("maintenance-qr layout_conflicts=%u\n", conflicts);
        save("maintenance-qr");
    }
    return 0;
}
