// Off-board check of the fill-up entry's touch handling (firmware/waveshare/main/fillup_panel.cpp) over the gen3 face,
// driven through LVGL's own input path by a scripted pointer: the 3 s hold, the nudge wheel, Save, Cancel and the
// timeout. It is a mock pointer on a host build, not the panel's touch controller. Build and run: tools/render/render.sh.
#include "fillup_board.hpp"
#include "fillup_panel.hpp"
#include "gen3_clock.hpp"
#include "gen3_face.hpp"
#include "lvgl.h"
#include <cstdio>
#include <string>
#include <vector>

using namespace mfd;

std::string gen3_clock_text(const ApplicationSnapshot &) { return "10:42"; }
extern "C" void maint_status_text(char *out, size_t n) { if (n) *out = 0; }  // maint_screen.c is linked, not used
bool gen3_is_day(const ApplicationSnapshot &) { return false; }
#ifdef MFD_POD_LISTEN
#include "pod_nav.hpp"
PodNavExtras pod_nav_extras() { return {}; }
#endif

namespace {
std::uint64_t now = 0;
unsigned confirms = 0, confirmed = 0, redraws = 0;
lv_point_t finger{233, 233};
bool down = false;
unsigned failures = 0;
}

std::optional<std::uint32_t> fillup_distance_m() { return 220788; }  // 137.2 mi, SYNTHETIC
mfd::fillup::Confirm fillup_confirm(std::uint16_t tenths, const mfd::Timestamp &, std::uint64_t) {
    ++confirms;
    confirmed = tenths;
    return mfd::fillup::Confirm::Saved;
}

namespace {
ApplicationSnapshot snapshot() {
    ApplicationSnapshot s;
    s.ecu_connected = true;
    s.ecu_answered = true;
    s.engine = EngineState::Running;
    return s;
}
void render() { gen3_face_render(snapshot(), now, Gen3FaceOptions{}); }

// Let `ms` pass: LVGL reads the pointer, runs its timers, and the face renders twice a second as on the board.
void wait(unsigned ms) {
    for (unsigned t = 0; t < ms; t += 10) {
        now += 10;
        lv_tick_inc(10);
        lv_timer_handler();
        if (now % 500 == 0) render();
    }
}
void press(int x, int y) { finger = {lv_coord_t(x), lv_coord_t(y)}; down = true; wait(60); }
void move(int x, int y) { finger = {lv_coord_t(x), lv_coord_t(y)}; wait(60); }
void lift() { down = false; wait(60); }
void tap(int x, int y) { press(x, y); lift(); }
void hold(unsigned ms) { press(233, 233); wait(ms); lift(); }
void save() { tap(294, 382); }
void cancel() { tap(172, 382); }

void expect(const char *what, bool ok) {
    std::printf("fillup-touch %s: %s\n", what, ok ? "ok" : "FAILED");
    failures += !ok;
}
} // namespace

int main() {
    lv_init();
    static std::vector<lv_color_t> buf(466 * 466);
    static lv_disp_draw_buf_t draw;
    lv_disp_draw_buf_init(&draw, buf.data(), nullptr, 466 * 466);
    static lv_disp_drv_t drv;
    lv_disp_drv_init(&drv);
    drv.hor_res = drv.ver_res = 466;
    drv.flush_cb = [](lv_disp_drv_t *d, const lv_area_t *, lv_color_t *) { lv_disp_flush_ready(d); };
    drv.draw_buf = &draw;
    lv_disp_drv_register(&drv);
    static lv_indev_drv_t indev;
    lv_indev_drv_init(&indev);
    indev.type = LV_INDEV_TYPE_POINTER;
    indev.read_cb = [](lv_indev_drv_t *, lv_indev_data_t *data) {
        data->point = finger;
        data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    };
    lv_indev_drv_register(&indev);
    lv_obj_clear_flag(lv_scr_act(), LV_OBJ_FLAG_SCROLLABLE);
    fillup_panel_attach(lv_scr_act(), {[] { return now; }, [] { return Timestamp{}; }, [] { ++redraws; render(); }});
    render();

    // On another page the hold does nothing.
    hold(3500);
    save();
    expect("hold-on-health-page-ignored", confirms == 0);
    gen3_face_swipe(mfd::gen3::SwipeDirection::Right, now);  // Health -> Tuning
    render();
    wait(40000);  // past the manual-paging pause: the pages rotate again, starting from Tuning
    auto to_tuning = [] {
        while (gen3_face_page() == mfd::gen3::Page::Tuning) wait(500);  // a freshly started page, not the end of one
        while (gen3_face_page() != mfd::gen3::Page::Tuning) wait(500);
    };

    // A hold that starts just before the page would turn keeps the page.
    to_tuning();
    wait(8500);
    expect("still-tuning-before-hold", gen3_face_page() == mfd::gen3::Page::Tuning);
    hold(2000);
    expect("early-lift-page-kept", gen3_face_page() == mfd::gen3::Page::Tuning);
    save();
    expect("early-lift-opens-nothing", confirms == 0);

    // 3 s opens the wheel; the lifting finger presses nothing; drag, tap and Save. The page does not turn meanwhile.
    to_tuning();
    hold(3200);
    wait(25000);
    expect("page-kept-while-open", gen3_face_page() == mfd::gen3::Page::Tuning);
    press(172, 260);
    move(172, 236);
    move(172, 212);  // up 48 px: +2.0
    lift();
    tap(306, 296);   // below the selected tenth: +0.1
    tap(306, 150);   // above it: -0.1
    tap(306, 296);
    save();
    expect("save-records-137.2+2.0+0.1", confirms == 1 && confirmed == 1393 && redraws == 1);
    save();
    expect("closed-after-save", confirms == 1);

    // Cancel.
    to_tuning();
    hold(3200);
    cancel();
    save();
    expect("cancel-saves-nothing", confirms == 1);

    // No touch for 60 s.
    to_tuning();
    hold(3200);
    wait(61000);
    save();
    expect("timeout-saves-nothing", confirms == 1);

    // A press that starts on Save and slides off does not save.
    to_tuning();
    hold(3200);
    press(294, 382);
    move(294, 300);
    lift();
    expect("slide-off-save", confirms == 1);
    cancel();

    // A finger that leaves the centre during the hold abandons it.
    to_tuning();
    press(233, 233);
    wait(1000);
    move(233, 420);
    wait(3000);
    lift();
    save();
    expect("drifted-hold-ignored", confirms == 1);

    std::printf("fillup-touch failures=%u\n", failures);
    return failures ? 1 : 0;
}
