// Off-board check of the fill-up entry's touch handling (firmware/waveshare/main/fillup_panel.cpp) over the gen3 face,
// driven through LVGL's own input path by a scripted pointer: the 3 s hold, the two nudge wheels, Save, Skip, Cancel
// and the timeout. It is a mock pointer on a host build, not the panel's touch controller. Build and run: tools/render/render.sh.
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
int confirmed_fuel = -2;  // -1: skipped
lv_point_t finger{233, 233};
bool down = false;
unsigned failures = 0;
}

std::optional<std::uint32_t> fillup_distance_m() { return 220788; }  // 137.2 mi, SYNTHETIC
std::uint16_t fillup_fuel_start() { return 300; }  // SYNTHETIC: 3.00 US gal
mfd::fillup::Confirm fillup_confirm(const mfd::fillup::Entered &e, const mfd::Timestamp &, std::uint64_t) {
    ++confirms;
    confirmed = e.rider_tenths;
    confirmed_fuel = e.fuel_us_gal_x100 ? int(*e.fuel_us_gal_x100) : -1;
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
// The buttons: Cancel and Next on the distance step; Cancel, Skip and Save on the fuel step.
void next() { tap(294, 382); }
void cancel_distance() { tap(172, 382); }
void cancel_fuel() { tap(131, 382); }
void skip() { tap(233, 382); }
void save() { tap(335, 382); }
// Whatever is open, press where every button is.
void all_buttons() { next(); save(); skip(); }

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
    all_buttons();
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
    all_buttons();
    expect("early-lift-opens-nothing", confirms == 0);

    // 3 s opens the distance wheel; the lifting finger presses nothing; drag, tap, Next, fuel taps, Save. The page does
    // not turn meanwhile.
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
    next();
    expect("next-records-nothing-yet", confirms == 0);
    tap(158, 296);   // +1.00 gal
    tap(250, 150);   // -0.10
    tap(310, 296);   // +0.01
    save();
    expect("save-records-139.3-and-3.91-gal", confirms == 1 && confirmed == 1393 && confirmed_fuel == 391 && redraws == 1);
    all_buttons();
    expect("closed-after-save", confirms == 1);

    // Skip stores the fill-up without a fuel amount.
    to_tuning();
    hold(3200);
    next();
    skip();
    expect("skip-records-no-fuel", confirms == 2 && confirmed == 1372 && confirmed_fuel == -1);

    // Cancel, at either step.
    to_tuning();
    hold(3200);
    cancel_distance();
    all_buttons();
    expect("cancel-at-distance-saves-nothing", confirms == 2);
    to_tuning();
    hold(3200);
    next();
    cancel_fuel();
    all_buttons();
    expect("cancel-at-fuel-saves-nothing", confirms == 2);

    // No touch for 60 s, at either step.
    to_tuning();
    hold(3200);
    wait(61000);
    all_buttons();
    expect("timeout-at-distance-saves-nothing", confirms == 2);
    to_tuning();
    hold(3200);
    next();
    wait(61000);
    save();
    skip();
    expect("timeout-at-fuel-saves-nothing", confirms == 2);

    // A press that starts on Save or Skip and slides off does nothing.
    to_tuning();
    hold(3200);
    next();
    press(335, 382);
    move(335, 300);
    lift();
    press(233, 382);
    move(233, 300);
    lift();
    expect("slide-off-save-and-skip", confirms == 2);
    cancel_fuel();

    // A finger that leaves the centre during the hold abandons it.
    to_tuning();
    press(233, 233);
    wait(1000);
    move(233, 420);
    wait(3000);
    lift();
    all_buttons();
    expect("drifted-hold-ignored", confirms == 2);

    std::printf("fillup-touch failures=%u\n", failures);
    return failures ? 1 : 0;
}
