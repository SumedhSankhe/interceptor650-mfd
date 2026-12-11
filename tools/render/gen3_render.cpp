// Off-board render of the gen3 face (firmware/waveshare/main/gen3_face.cpp) with LVGL on the host: the face's own
// code, fonts and icons, drawn into a 466 x 466 RGB565 framebuffer, one raw file per scene. It is a mock-up tool, not
// the panel: no SH8601 driver, no rotation, no draw-buffer split, no PSRAM, and the clock text is fixed.
// Every value in the scenes below is SYNTHETIC (illustrative), except the 0101 and 0103 payloads 00446C00 and 2100,
// which are the bike's own replies at the start of the 2026-12-10 ride. Build and run: tools/render/render.sh.
#include "gen3_face.hpp"
#include "lvgl.h"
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
    return 0;
}
