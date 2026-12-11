// Off-board render of the gen3 face (firmware/waveshare/main/gen3_face.cpp) with LVGL on the host: the face's own
// code, fonts and icons, drawn into a 466 x 466 RGB565 framebuffer, one raw file per scene. It is a mock-up tool, not
// the panel: no SH8601 driver, no rotation, no draw-buffer split, no PSRAM, and the clock text is fixed.
// Every value in the scenes below is SYNTHETIC (illustrative), except the 0101 and 0103 payloads 00446C00 and 2100,
// which are the bike's own replies at the start of the 2026-12-10 ride. The phone alert scenes use a scripted mock source
// (mfd/phone_alert.hpp) with SYNTHETIC names. Build and run: tools/render/render.sh.
#include "gen3_face.hpp"
#include "lvgl.h"
#include "mfd/phone_alert.hpp"
#include <cstdio>
#include <string>
#include <vector>

using namespace mfd;

// The gen2 face is not part of this render: the gen3 face uses it for the clock text, the theme and the Codes mode.
std::string gen2_face_clock_text(const ApplicationSnapshot &) { return "10:42"; }
bool gen2_face_is_day(const ApplicationSnapshot &) { return false; }
void gen2_face_render_screen(const ApplicationSnapshot &, hmi::Screen, hmi::Mode, const Gen2FaceOptions &) {}
unsigned gen2_face_layout_conflicts() { return 0; }

namespace {
constexpr int size = 466;
std::vector<lv_color_t> frame(size * size);

void flush(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px) {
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

void shot(const char *name, const ApplicationSnapshot &s, std::uint64_t now) {
    gen3_face_render(s, now, Gen2FaceOptions{});
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(nullptr);
    const unsigned conflicts = gen3_face_layout_conflicts();
    std::FILE *f = std::fopen((std::string("out/") + name + ".rgb565").c_str(), "wb");
    std::fwrite(frame.data(), sizeof(lv_color_t), frame.size(), f);
    std::fclose(f);
    std::printf("%s mode=%u page=%u layout_conflicts=%u\n", name, unsigned(gen3_face_mode()), unsigned(gen3_face_page()),
                conflicts);
}

// The face owns the alert model; the mock source feeds it through the same two calls the board's render task uses.
struct FaceSink {
    void on_message(alerts::App app, std::string_view sender, std::uint32_t uid, std::uint64_t at) {
        gen3_face_alert_message(app, sender, uid, at);
    }
    void on_removed(std::uint32_t uid) { gen3_face_alert_removed(uid); }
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

    using gen3::SwipeDirection;
    // Telemetry rotation: Health, Riding, Tuning, then Codes, 5 s each.
    shot("telemetry-health-light-on", light_on(1000), 1000);
    {
        auto s = base(6000);
        s.obd.monitor = MonitorView{};  // 0101 not read yet on this link
        shot("telemetry-riding-light-unknown", s, 6000);
    }
    {
        auto s = base(11000);
        s.obd.fuel = FuelSystemView{Quality::Valid, 0x21, 0x00};  // the bike's 2026-12-10 reply
        shot("telemetry-tuning-loop-undefined", s, 11000);
    }
    shot("telemetry-codes-light-on", light_on(16000), 16000);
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
    FaceSink face;
    alerts::MockAlertSource source({
        {20000, false, App::WhatsApp, "Alex Rider", 1},
        {22000, false, App::IMessage, "Priya Nair", 2},
        {30000, false, App::Teams, "Christopher Montgomery-Featherstonehaugh", 3},
        {40000, false, App::IMessage, "Sam Doe", 4},
        {50000, false, App::WhatsApp, "Alex Rider", 5},
        {52000, false, App::Teams, "Priya Nair", 6},
        {61000, false, App::Teams, "Priya Nair", 7},
        {62500, false, App::WhatsApp, "Lee", 8},
        {80000, false, App::IMessage, "", 9},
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
        {100000, false, App::WhatsApp, "Alex Rider", 11},
        {111000, false, App::IMessage, "Sam Doe", 12},
        {121000, false, App::Teams, "Priya Nair", 13},
        {131000, false, App::WhatsApp, "Lee", 14},
        {141000, false, App::IMessage, "Sam Doe", 15},
        {151000, false, App::IMessage, "Sam Doe", 16},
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
    return 0;
}
