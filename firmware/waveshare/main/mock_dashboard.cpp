#include "gen3_face.hpp"
#ifdef MFD_IMU
#include "imu_task.hpp"
#endif
#ifdef MFD_PICTURES
#include "pictures.hpp"
#endif
#ifdef MFD_PHONE_ALERTS
#include "ancs_alerts.h"
#endif
#ifdef MFD_FILLUP
#include "fillup_board.hpp"
#include "fillup_panel.hpp"
#endif
#include "gen2_fixture.hpp"
#include "mfd/gen2_text.hpp"
#include "rtc.hpp"
#include "runtime_fixture.hpp"
#ifdef MFD_LEGACY_FACES
#include "dashboard.hpp"  // the three earlier faces: source only unless the build sets MFD_LEGACY_FACES
#endif
#include "lvgl.h"
#include <cmath>
LV_FONT_DECLARE(gen3_l16);  // the LVGL default font (root CMakeLists.txt)
LV_FONT_DECLARE(gen3_l22);  // the maintenance hint (tools/fonts/gen3_fonts.py)
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#ifdef MFD_VGATE_BENCH
#include <cstdio>
#include <cstring>
#include <memory>
#include "vgate_bench.h"
#endif
#ifdef MFD_OBD_BENCH
#include "obd_bench.hpp"
#ifdef MFD_SCANNER
extern "C" void scanner_screen_init(void);
#endif
#endif

extern "C" uint32_t dashboard_boot_ms(void);
#if defined(MFD_MAINTENANCE) && !defined(MFD_LEGACY_FACES) && !defined(MFD_ENDURANCE)
#define MFD_MAINT_LONG_PRESS 1
#include "maint_boot.h"
#include "vgate_bench.h"
#ifdef MFD_PAIR_GESTURE
#include "cts_bench.h"
#include "mfd/phone_pair.h"
LV_FONT_DECLARE(gen3_l32);  // the board name on the pairing panel (printable ASCII)
LV_FONT_DECLARE(gen3_l64);  // the passkey digits
LV_IMG_DECLARE(pair_bg);    // the panel's background photo (pair_bg.c, tools/icons/pair_background.py)
#endif
#endif

namespace {
using namespace mfd;
unsigned step;
unsigned design;  // earlier-face index; always 0 (and only logged) unless MFD_LEGACY_FACES
Settings settings;

// Unused only in a MFD_LEGACY_FACES image without a bench.
[[maybe_unused]] std::uint64_t now_ms() { return std::uint64_t(esp_timer_get_time() / 1000); }

#ifndef MFD_LEGACY_FACES
// Bench labels come from the gen2 text table; gen3_l14 (tools/fonts/gen3_fonts.py) carries every glyph they need.
#ifdef MFD_VGATE_CTS_BENCH
constexpr const char *bench_label = mfd::gen2::text::bench_vgate_cts;
#elif defined(MFD_VGATE_BENCH)
constexpr const char *bench_label = mfd::gen2::text::bench_vgate;
#elif defined(MFD_OBD_BENCH) && !defined(MFD_OBD_PHONE)
// The live image (MFD_OBD_PHONE) also defines MFD_OBD_BENCH for its acquisition supervisor, but it is the everyday
// image, not a bench: it draws no footer label (owner, 2026-12-06).
constexpr const char *bench_label = mfd::gen2::text::bench_obd;
#else
constexpr const char *bench_label = nullptr;
#endif
#endif
// Bench presentation: US Pacific rules. Stored RTC time is UTC; no zone persistence yet.
ClockSettings clock_settings{HourFormat::H24, zones::us_pacific};
// The RTC is read at boot (and after a bench set); the monotonic timer advances it between reads.
RtcSample rtc;

Timestamp clock_now() {
    const auto anchor = rtc.reading.timestamp();
    if (!anchor.unix_ms) return {};
    return {*anchor.unix_ms + (esp_timer_get_time() - rtc.monotonic_us) / 1000, anchor.quality};
}

#ifdef MFD_VGATE_BENCH
// Live data, no mock: the real application receives the adapter's ATRV voltage (source Adapter, no ECU
// link). Oil, intake and RPM stay missing. The application marks the voltage stale 3 s after the last value.
std::unique_ptr<Application> app;
uint32_t voltage_seq;

ApplicationSnapshot make_snapshot() {
    double volts;
    int64_t acquired_us;
    uint32_t seq;
    const bool have = vgate_voltage(&volts, &acquired_us, &seq); // before `now`: never newer than now
    const auto now = now_ms();
    if (have && seq != voltage_seq) {
        voltage_seq = seq;
        const Reading reading{volts, Source::Adapter, Quality::Valid, std::uint64_t(acquired_us / 1000)};
        if (!app->ingest(TelemetryEvent{Metric::Voltage, reading, 0}, now))
            ESP_LOGW("bench", "voltage rejected seq=%u", unsigned(seq));
    }
    app->set_clock(clock_now(), now);
    app->tick(now);
    app->publish();
    return app->latest();
}
#elif defined(MFD_OBD_BENCH)
// Live data from the acquisition state machine (obd_bench.cpp); no mock. The application owns staleness.
ApplicationSnapshot make_snapshot() { return obd_bench_snapshot(clock_now()); }
#else
ApplicationSnapshot make_snapshot() {
    simulator::RuntimeFixture fixture(settings);
#ifdef MFD_ENDURANCE
    const unsigned scene=step%22;
    if (scene<18) {
        fixture.timeline(scene);
#ifndef MFD_LEGACY_FACES
        simulator::gen2_fixture::apply(fixture,true,simulator::gen2_fixture::codes_for_timeline_step(scene));
#endif
    } else {
        constexpr const char *fixtures[]{"stale","unsupported","disconnected","normal"};
        fixture.replay("running");
        const auto nav=scene==21?NavState::Stale:NavState::Active;
        fixture.apply_fixtures(fixtures[scene-18], {unsigned(nav),5,2400,2,0,0},false);
#ifndef MFD_LEGACY_FACES
        // The stale scene has no fresh ECU data, so no OBD parameters either; a lost link rejects them by itself.
        if (scene!=18) simulator::gen2_fixture::apply(fixture,true,simulator::gen2_fixture::CodeSet::None);
#endif
    }
#else
    fixture.timeline(step);
#ifndef MFD_LEGACY_FACES
    simulator::gen2_fixture::apply(fixture,true,simulator::gen2_fixture::codes_for_timeline_step(step));
#endif
#endif
    fixture.set_clock(clock_now(), clock_settings);
    return fixture.snapshot();
}
#endif

// The mode the face is showing, for the diagnostic log line.
unsigned logged_mode() {
#ifdef MFD_LEGACY_FACES
    return unsigned(settings.mode);
#else
    return unsigned(gen3_face_mode());
#endif
}

#ifdef MFD_ENDURANCE
unsigned layout_conflicts() {
#ifdef MFD_LEGACY_FACES
    return dashboard_layout_conflicts();
#else
    return gen3_face_layout_conflicts();
#endif
}
#endif

#ifdef MFD_MAINT_LONG_PRESS
// Entry to Wi-Fi maintenance mode (issue #116): a long press in the centre of the Speed and RPM screen, judged by
// mfd_maint_entry_gate (host-tested): with the adapter linked, speed a fresh zero, throttle closed and RPM fresh, all for
// the whole press; with the adapter never linked since power-on, a longer press after a wait. A refused press prints
// the reason on the console and shows it on the panel. No other touch gesture is added.
struct MaintPress {
    bool active = false, started_in_centre = false, decided = false, data_ok = true;
    std::int64_t start_ms = 0, last_sample_ms = 0;
} maint_press;

mfd_maint_signal maint_signal(const std::optional<double> &value, Quality quality) {
    const bool ok = value && quality == Quality::Valid && std::isfinite(*value);
    return {ok, ok ? *value : 0.0};
}

// The readings the gate needs, from one application snapshot (freshness is the application's own: a reading that has
// aged out of its tier's staleness limit arrives as Quality::Stale and is not "fresh_valid").
void maint_fill_readings(mfd_maint_entry_input &in) {
    const auto s = make_snapshot();
    const auto speed = s.obd.at(ParamSlotId::VehicleSpeed);
    const auto throttle = s.obd.at(ParamSlotId::ThrottlePosition);
    const auto &rpm = s.telemetry[unsigned(Metric::Rpm)];
    in.speed_kmh = maint_signal(speed.value, speed.quality);
    in.throttle_pct = maint_signal(throttle.value, throttle.quality);
    in.rpm = maint_signal(rpm.value, rpm.quality);
}

// Feedback on the panel (the issue asks for it): after 0.7 s of a still press in the centre of the Speed and RPM screen a
// line shows how long to hold; the verdict, and the reason when refused, stays for three seconds. LVGL objects live in PSRAM.
lv_obj_t *maint_hint = nullptr;
lv_timer_t *maint_hint_timer = nullptr;

void maint_hint_hide() {
    if (maint_hint) lv_obj_add_flag(maint_hint, LV_OBJ_FLAG_HIDDEN);
    if (maint_hint_timer) { lv_timer_del(maint_hint_timer); maint_hint_timer = nullptr; }
}

void maint_hint_show(const char *text, bool for_a_while) {
    if (!maint_hint) {
        maint_hint = lv_label_create(lv_layer_top());
        lv_obj_set_style_text_font(maint_hint, &gen3_l22, 0);
        lv_obj_set_style_text_color(maint_hint, lv_color_black(), 0);
        lv_obj_set_style_bg_color(maint_hint, lv_color_hex(0xff9500), 0);
        lv_obj_set_style_bg_opa(maint_hint, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(maint_hint, 8, 0);
        lv_obj_set_style_radius(maint_hint, 8, 0);
        lv_obj_align(maint_hint, LV_ALIGN_BOTTOM_MID, 0, -70);
    }
    lv_label_set_text(maint_hint, text);
    lv_obj_align(maint_hint, LV_ALIGN_BOTTOM_MID, 0, -70);
    lv_obj_clear_flag(maint_hint, LV_OBJ_FLAG_HIDDEN);
    if (maint_hint_timer) { lv_timer_del(maint_hint_timer); maint_hint_timer = nullptr; }
    if (for_a_while) {
        maint_hint_timer = lv_timer_create([](lv_timer_t *) { maint_hint_hide(); }, 3000, nullptr);
        lv_timer_set_repeat_count(maint_hint_timer, 1);
    }
}

void maintenance_press_event(lv_event_t *event) {
    const auto code = lv_event_get_code(event);
    lv_point_t point{};
    lv_indev_get_point(lv_indev_get_act(), &point);
    const bool centre = mfd_maint_in_centre(point.x, point.y, 466, 466, MFD_MAINT_CENTRE_RADIUS_PX);
    const auto now = std::int64_t(now_ms());
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (maint_press.active && !maint_press.decided) {
            // Lifted before the hold was met: a real attempt (started and ended in the centre, reached the point where
            // the counter shows) is answered, e.g. "Hold longer"; a short tap shows nothing (mfd_maint_release_feedback).
            mfd_maint_entry_input in{};
            maint_fill_readings(in);
            in.speed_rpm_screen_shown = gen3_face_mode() == gen3::Mode::SpeedRpm;
            in.in_centre = centre;
            in.held_ms = std::uint32_t(now - maint_press.start_ms);
            in.adapter_linked_now = vgate_link_connected();
            in.adapter_ever_linked = vgate_link_ever_connected();
            in.uptime_ms = std::uint64_t(esp_timer_get_time() / 1000);
            in.data_ok_throughout = maint_press.data_ok;
            mfd_maint_entry_result why{};
            if (mfd_maint_release_feedback(&in, maint_press.started_in_centre, &why)) {
                printf("MAINT entry gate=%s (released) linked=%d held_ms=%u\n", mfd_maint_entry_name(why),
                       in.adapter_linked_now, unsigned(in.held_ms));
                maint_hint_show(mfd_maint_entry_text(why), true);
            } else {
                maint_hint_hide();
            }
        }
        maint_press.active = false;
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    if (code == LV_EVENT_PRESSED) {
        maint_press = {true, centre, false, true, now, 0};
#ifdef MFD_FILLUP
        // A hold on the Telemetry fuel-trim page is the fill-up entry (fillup_panel.cpp).
        if (gen3_face_mode() == gen3::Mode::Telemetry && gen3_face_page() == gen3::Page::Tuning) maint_press.active = false;
#endif
#ifdef MFD_PAIR_GESTURE
        // A hold on the Radar screen is the pairing gesture (pair_press_event), not a refused maintenance attempt.
        if (gen3_face_mode() == gen3::Mode::Radar) maint_press.active = false;
#endif
        return;
    }
    if (!maint_press.active || maint_press.decided) return;
    const auto held = now - maint_press.start_ms;
    const bool linked = vgate_link_connected();
    // With the adapter linked, the readings are sampled about every 250 ms during the press: one stale, missing or
    // out-of-range sample spoils the press (the gate then refuses it with data-lost-during-press).
    if (linked && now - maint_press.last_sample_ms >= 250) {
        maint_press.last_sample_ms = now;
        mfd_maint_entry_input sample{};
        maint_fill_readings(sample);
        if (mfd_maint_data_check(&sample) != MFD_MAINT_ENTRY_ALLOWED) maint_press.data_ok = false;
    }
    if (held >= std::int64_t(MFD_MAINT_FEEDBACK_MS) && maint_press.started_in_centre && centre && gen3_face_mode() == gen3::Mode::SpeedRpm) {
        const bool never = !linked && !vgate_link_ever_connected();
        const double need = double(never ? MFD_MAINT_NO_ADAPTER_HOLD_MS : MFD_MAINT_HOLD_MS) / 1000.0;
        char hint[48];
        std::snprintf(hint, sizeof(hint), "Maintenance: hold %.1f of %.0f s", double(held) / 1000.0, need);
        if (held < std::int64_t(need * 1000.0)) maint_hint_show(hint, false);
    }
    if (held < std::int64_t(MFD_MAINT_HOLD_MS)) return;
    // The gate judges the longer no-adapter hold; keep the press open until it could be met, then decide once.
    if (!linked && !vgate_link_ever_connected() && held < std::int64_t(MFD_MAINT_NO_ADAPTER_HOLD_MS)) return;
    maint_press.decided = true; // one decision per press
    mfd_maint_entry_input in{};
    maint_fill_readings(in);
    in.speed_rpm_screen_shown = gen3_face_mode() == gen3::Mode::SpeedRpm;
    in.in_centre = maint_press.started_in_centre && centre;
    in.held_ms = std::uint32_t(held);
    in.adapter_linked_now = linked; // the real link state, not telemetry
    in.adapter_ever_linked = vgate_link_ever_connected();
    in.uptime_ms = std::uint64_t(esp_timer_get_time() / 1000);
    in.data_ok_throughout = maint_press.data_ok;
    const auto verdict = mfd_maint_entry_gate(&in);
    printf("MAINT entry gate=%s linked=%d speed_known=%d throttle_known=%d rpm_known=%d held_ms=%u\n",
           mfd_maint_entry_name(verdict), in.adapter_linked_now, in.speed_kmh.fresh_valid, in.throttle_pct.fresh_valid,
           in.rpm.fresh_valid, unsigned(in.held_ms));
    maint_hint_show(mfd_maint_entry_text(verdict), true);
    if (verdict == MFD_MAINT_ENTRY_ALLOWED) maint_request_restart();
}
#endif

#if defined(MFD_PAIR_GESTURE) && defined(MFD_MAINT_LONG_PRESS)
// Phone pairing started at the board (issue #123; owner decisions 2026-12-18, mfd/phone_pair.h): a 5 s hold in the centre
// of the Radar screen, judged by mfd_pair_entry_gate (host-tested) on readings sampled through the whole hold: adapter
// linked, speed a fresh zero, RPM fresh and above zero. An accepted hold opens the pairing window (cts_bench.c), and a
// panel shows the board's name, the passkey and the window's state until it closes. The passkey is drawn, never logged.
struct PairPress {
    bool active = false, started_in_centre = false, decided = false, data_ok = true;
    std::int64_t start_ms = 0, last_sample_ms = 0;
} pair_press;

void pair_fill_readings(mfd_pair_entry_input &in) {
    const auto s = make_snapshot();
    const auto speed = s.obd.at(ParamSlotId::VehicleSpeed);
    const auto &rpm = s.telemetry[unsigned(Metric::Rpm)];
    const auto sp = maint_signal(speed.value, speed.quality);
    const auto rp = maint_signal(rpm.value, rpm.quality);
    in.speed_kmh = {sp.fresh_valid, sp.value};
    in.rpm = {rp.fresh_valid, rp.value};
    in.adapter_linked_now = vgate_link_connected();
}

lv_obj_t *pair_panel = nullptr, *pair_name = nullptr, *pair_code = nullptr, *pair_line = nullptr, *pair_left = nullptr;
lv_timer_t *pair_timer = nullptr;
std::int64_t pair_closed_ms = 0; // when the window reached a final state, for the short hold of the result

// The photo is stored at 233 x 233, 8-bit indexed, to save flash; LVGL does not zoom indexed images, so the first time the
// panel opens it is expanded once to a 466 x 466 true-colour copy in PSRAM (bilinear 2x, about 425 KiB of the 5 MiB free).
lv_img_dsc_t pair_bg_full{};

bool pair_bg_expand() {
    if (pair_bg_full.data) return true;
    const int s = int(pair_bg.header.w), d = 466;
    auto *px = static_cast<lv_color_t *>(heap_caps_malloc(std::size_t(d) * d * sizeof(lv_color_t), MALLOC_CAP_SPIRAM));
    if (!px) return false;
    const std::uint8_t *palette = pair_bg.data;          // 256 entries of B, G, R, A
    const std::uint8_t *index = pair_bg.data + 256 * 4;  // one byte a pixel
    auto channel = [&](int x, int y, int c) {
        x = x < 0 ? 0 : (x >= s ? s - 1 : x);
        y = y < 0 ? 0 : (y >= s ? s - 1 : y);
        return float(palette[4 * index[y * s + x] + c]);
    };
    const float scale = float(s) / float(d);
    for (int y = 0; y < d; ++y) {
        const float fy = (float(y) + 0.5f) * scale - 0.5f;
        const int y0 = int(std::floor(fy));
        const float wy = fy - float(y0);
        for (int x = 0; x < d; ++x) {
            const float fx = (float(x) + 0.5f) * scale - 0.5f;
            const int x0 = int(std::floor(fx));
            const float wx = fx - float(x0);
            float v[3];
            for (int c = 0; c < 3; ++c)
                v[c] = (channel(x0, y0, c) * (1 - wx) + channel(x0 + 1, y0, c) * wx) * (1 - wy) +
                       (channel(x0, y0 + 1, c) * (1 - wx) + channel(x0 + 1, y0 + 1, c) * wx) * wy;
            px[y * d + x] = lv_color_make(std::uint8_t(v[2] + 0.5f), std::uint8_t(v[1] + 0.5f), std::uint8_t(v[0] + 0.5f));
        }
    }
    pair_bg_full.header.cf = LV_IMG_CF_TRUE_COLOR;
    pair_bg_full.header.w = d;
    pair_bg_full.header.h = d;
    pair_bg_full.data_size = std::uint32_t(d) * d * sizeof(lv_color_t);
    pair_bg_full.data = reinterpret_cast<const std::uint8_t *>(px);
    return true;
}

lv_obj_t *pair_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, int y) {
    auto *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, y);
    return label;
}

void pair_panel_hide() {
    if (pair_panel) lv_obj_add_flag(pair_panel, LV_OBJ_FLAG_HIDDEN);
    if (pair_timer) { lv_timer_del(pair_timer); pair_timer = nullptr; }
}

// Redraws the panel from the window's state; hides it 4 s after the window closed.
void pair_panel_update() {
    phone_pair_status st{};
    phone_pair_get(&st);
    const auto state = mfd_pair_state(st.state);
    const auto now = std::int64_t(now_ms());
    const bool closed = state == MFD_PAIR_PAIRED || state == MFD_PAIR_EXPIRED || state == MFD_PAIR_IDLE;
    if (closed) {
        if (!pair_closed_ms) pair_closed_ms = now;
        if (now - pair_closed_ms >= 4000) { pair_panel_hide(); return; }
    } else {
        pair_closed_ms = 0;
    }
    lv_label_set_text(pair_name, st.name);
    char code[8] = "";
    if (mfd_pair_shows_passkey(state)) mfd_pair_passkey_text(st.passkey, code);
    lv_label_set_text(pair_code, code);
    lv_label_set_text(pair_line, mfd_pair_state_text(state));
    char left[24] = "";
    if (!closed) std::snprintf(left, sizeof(left), "%u s", unsigned(mfd_pair_seconds_left(st.opened_ms, std::uint64_t(now))));
    lv_label_set_text(pair_left, left);
    // Re-centre after the text changed width (as the maintenance hint does).
    lv_obj_align(pair_name, LV_ALIGN_CENTER, 0, -95);
    lv_obj_align(pair_code, LV_ALIGN_CENTER, 0, -10);
    lv_obj_align(pair_line, LV_ALIGN_CENTER, 0, 60);
    lv_obj_align(pair_left, LV_ALIGN_CENTER, 0, 105);
}

void pair_panel_show() {
    if (!pair_panel) {
        // A black disc over everything on the top layer; not clickable, so it never takes a touch.
        pair_panel = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(pair_panel);
        lv_obj_set_size(pair_panel, 466, 466);
        lv_obj_center(pair_panel);
        lv_obj_set_style_radius(pair_panel, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(pair_panel, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(pair_panel, LV_OPA_COVER, 0);
        lv_obj_clear_flag(pair_panel, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(pair_panel, LV_OBJ_FLAG_SCROLLABLE);
        // The photo behind the text, already darkened to 60 % so the white text reads (owner, 2026-12-18).
        if (pair_bg_expand()) {
            auto *photo = lv_img_create(pair_panel);
            lv_img_set_src(photo, &pair_bg_full);
            lv_obj_center(photo);
            lv_obj_clear_flag(photo, LV_OBJ_FLAG_CLICKABLE);
        } else {
            printf("PAIR background=none reason=no-psram\n");
        }
        pair_name = pair_label(pair_panel, &gen3_l32, lv_color_white(), -95);
        pair_code = pair_label(pair_panel, &gen3_l64, lv_color_white(), -10);
        pair_line = pair_label(pair_panel, &gen3_l22, lv_color_hex(0xc8c8c8), 60);
        pair_left = pair_label(pair_panel, &gen3_l22, lv_color_hex(0x8a8a8a), 105);
    }
    pair_closed_ms = 0;
    lv_obj_clear_flag(pair_panel, LV_OBJ_FLAG_HIDDEN);
    pair_panel_update();
    if (!pair_timer) pair_timer = lv_timer_create([](lv_timer_t *) { pair_panel_update(); }, 250, nullptr);
}

void pair_press_event(lv_event_t *event) {
    const auto code = lv_event_get_code(event);
    lv_point_t point{};
    lv_indev_get_point(lv_indev_get_act(), &point);
    const bool centre = mfd_maint_in_centre(point.x, point.y, 466, 466, MFD_MAINT_CENTRE_RADIUS_PX);
    const bool radar = gen3_face_mode() == gen3::Mode::Radar;
    const auto now = std::int64_t(now_ms());
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        // Lifted early after the counter showed: say so; a short tap or a swipe shows nothing.
        if (pair_press.active && !pair_press.decided && pair_press.started_in_centre && radar &&
            now - pair_press.start_ms >= std::int64_t(MFD_PAIR_FEEDBACK_MS)) {
            printf("PAIR entry gate=hold-short (released) held_ms=%u\n", unsigned(now - pair_press.start_ms));
            maint_hint_show(mfd_pair_entry_text(MFD_PAIR_ENTRY_HOLD_SHORT), true);
        }
        pair_press.active = false;
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    if (code == LV_EVENT_PRESSED) {
        if (radar) pair_press = {true, centre, false, true, now, 0};
        else pair_press.active = false;
        return;
    }
    if (!pair_press.active || pair_press.decided) return;
    const auto held = now - pair_press.start_ms;
    if (now - pair_press.last_sample_ms >= 250) { // a lost link or a fresh wrong reading during the hold spoils it
        pair_press.last_sample_ms = now;
        mfd_pair_entry_input sample{};
        pair_fill_readings(sample);
        if (pair_press.data_ok && mfd_pair_sample_spoils(&sample)) {
            pair_press.data_ok = false;
            printf("PAIR sample spoiled held_ms=%u linked=%d speed_known=%d speed=%.0f rpm_known=%d rpm=%.0f\n",
                   unsigned(now - pair_press.start_ms), sample.adapter_linked_now, sample.speed_kmh.fresh_valid,
                   sample.speed_kmh.value, sample.rpm.fresh_valid, sample.rpm.value);
        }
    }
    if (held >= std::int64_t(MFD_PAIR_FEEDBACK_MS) && pair_press.started_in_centre && centre && radar &&
        held < std::int64_t(MFD_PAIR_HOLD_MS)) {
        char hint[40];
        std::snprintf(hint, sizeof(hint), "Pair phone: hold %.1f of %.0f s", double(held) / 1000.0,
                      double(MFD_PAIR_HOLD_MS) / 1000.0);
        maint_hint_show(hint, false);
    }
    if (held < std::int64_t(MFD_PAIR_HOLD_MS)) return;
    pair_press.decided = true; // one decision per hold
    mfd_pair_entry_input in{};
    pair_fill_readings(in);
    in.radar_screen_shown = radar;
    in.in_centre = pair_press.started_in_centre && centre;
    in.held_ms = std::uint32_t(held);
    in.data_ok_throughout = pair_press.data_ok;
    const auto verdict = mfd_pair_entry_gate(&in);
    printf("PAIR entry gate=%s linked=%d speed_known=%d rpm_known=%d held_ms=%u\n", mfd_pair_entry_name(verdict),
           in.adapter_linked_now, in.speed_kmh.fresh_valid, in.rpm.fresh_valid, unsigned(in.held_ms));
    if (verdict != MFD_PAIR_ENTRY_ALLOWED) {
        maint_hint_show(mfd_pair_entry_text(verdict), true);
        return;
    }
    maint_hint_hide();
    if (phone_pair_open()) pair_panel_show();
    else maint_hint_show("Bluetooth not ready", true);
}
#endif

#ifdef MFD_IMU
// The newest radar view to the face (the sampler publishes about every 50 ms); a view in state Missing when there is none.
void feed_radar() {
    mfd::radar::RadarView view;
    imu_radar_view(now_ms(),view);
    gen3_face_set_radar(view);
}
#endif

void render() {
#ifdef MFD_LEGACY_FACES
#ifdef MFD_VGATE_BENCH
#ifdef MFD_VGATE_CTS_BENCH
    render_dashboard(make_snapshot(),0,"VGATE+CTS BENCH");
#else
    render_dashboard(make_snapshot(),0,"VGATE BENCH");
#endif
#elif defined(MFD_OBD_BENCH)
    render_dashboard(make_snapshot(),0,"OBD BENCH");
#else
    render_dashboard(make_snapshot(),design);
#endif
#else
    // Live bench images carry their label on every screen.
    Gen3FaceOptions options;
    options.bench_label=bench_label;
#ifdef MFD_PHONE_ALERTS
    // Finished alerts from the ANCS client (host task) go to the face here, in the LVGL task. The arrival time is the
    // time of this render, so an alert shows for its full duration whatever the render period.
    for (ancs_alert_event event; ancs_alerts_pop(&event);) {
        if (event.type==ANCS_ALERT_REMOVED) gen3_face_alert_removed(event.uid,now_ms());
        else if (event.type==ANCS_ALERT_LINK_LOST) gen3_face_alert_link_lost(now_ms());
        else if (const auto app=alerts::app_from_code(event.app)) {
            if (event.type==ANCS_ALERT_CALL) gen3_face_alert_call(*app,event.sender,event.uid,now_ms());
            else gen3_face_alert_message(*app,event.sender,event.uid,now_ms());
        }
    }
    gen3_face_set_missed(ancs_alerts_missed_count());
#endif
    const auto snapshot=make_snapshot();
#ifdef MFD_IMU
    // IMU radar: the engine state for the ride rule (imu_task.cpp) and the latest view for the face. No-ops until the sampler
    // runs; the face then shows "no IMU" on its radar screen.
    imu_radar_set_engine(snapshot.engine==EngineState::Running);
    feed_radar();
#endif
#ifdef MFD_FILLUP
    gen3_face_set_trip(fillup_distance_m());
#endif
    gen3_face_render(snapshot,now_ms(),options);
#endif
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
    const unsigned layout=layout_conflicts();
    ESP_LOGI("bench","tick=%u design=%u mode=%u us=%lld rtc=%u layout=%u free=%u min=%u largest=%u psram=%u psmin=%u pslargest=%u reset=%u labels=%s",
             step,design,logged_mode(),(long long)esp_timer_get_time(),unsigned(rtc.reading.state),layout,
             unsigned(internal.total_free_bytes),unsigned(internal.minimum_free_bytes),unsigned(internal.largest_free_block),
             unsigned(external.total_free_bytes),unsigned(external.minimum_free_bytes),unsigned(external.largest_free_block),
             unsigned(esp_reset_reason()),labels.c_str());
#else
    ESP_LOGI("memory","psram_free=%u psram_min=%u",
             unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
             unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM)));
    ESP_LOGI("mfd","step=%u mode=%u uptime_us=%lld free=%u min=%u largest=%u design=%u first_dashboard_ms=%lu reset_reason=%u",
             step,logged_mode(),(long long)esp_timer_get_time(),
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
#ifdef MFD_VGATE_BENCH
    app = std::make_unique<Application>(now_ms(), settings);
    app->apply_clock_settings(clock_settings, now_ms());
#endif
#ifdef MFD_OBD_BENCH
    obd_bench_init(settings, clock_settings);
#endif
#ifdef MFD_SCANNER
    scanner_screen_init();  // the #130 scanner's status page over the face (scanner.cpp)
#endif
    lv_obj_set_style_bg_color(lv_scr_act(),lv_color_hex(0x090d12),0);
    lv_obj_clear_flag(lv_scr_act(),LV_OBJ_FLAG_SCROLLABLE);
    // gen3_l16 is LVGL's default font (LV_FONT_DEFAULT, root CMakeLists.txt). Naming it here keeps its object file in every
    // image: liblvgl refers to it, and the link order does not let a library pull a member from libmain on its own.
    lv_obj_set_style_text_font(lv_scr_act(),&gen3_l16,0);
#ifndef MFD_ENDURANCE
    lv_obj_add_event_cb(lv_scr_act(),[](lv_event_t *) {
        auto direction=lv_indev_get_gesture_dir(lv_indev_get_act());
#ifdef MFD_LEGACY_FACES
        if (direction == LV_DIR_TOP || direction == LV_DIR_BOTTOM) {
            design=(design+(direction==LV_DIR_TOP?1:2))%3;
        } else if (direction == LV_DIR_LEFT || direction == LV_DIR_RIGHT) {
            settings.mode=DisplayMode((unsigned(settings.mode)+(direction==LV_DIR_LEFT?1:2))%3);
        } else return;
#else
        // Gen3: vertical swipes change mode, horizontal swipes page Telemetry (gen3_navigator.hpp). Taps are not handled.
        using gen3::SwipeDirection;
        if (direction == LV_DIR_TOP) gen3_face_swipe(SwipeDirection::Up,now_ms());
        else if (direction == LV_DIR_BOTTOM) gen3_face_swipe(SwipeDirection::Down,now_ms());
        else if (direction == LV_DIR_LEFT) gen3_face_swipe(SwipeDirection::Left,now_ms());
        else if (direction == LV_DIR_RIGHT) gen3_face_swipe(SwipeDirection::Right,now_ms());
        else return;
#endif
        render();
    },LV_EVENT_GESTURE,nullptr);
#ifdef MFD_MAINT_LONG_PRESS
    for (auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(lv_scr_act(), maintenance_press_event, code, nullptr);
#endif
#if defined(MFD_PAIR_GESTURE) && defined(MFD_MAINT_LONG_PRESS)
    for (auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(lv_scr_act(), pair_press_event, code, nullptr);
#endif
#ifdef MFD_FILLUP
    fillup_panel_attach(lv_scr_act(), {now_ms, clock_now, render});
#endif
#endif
    render();
    lv_timer_create([](lv_timer_t *) {
#if defined(MFD_VGATE_BENCH) || defined(MFD_OBD_BENCH)
        ++step; // fixed design and mode; 500 ms so a stale value shows within 3.5 s of the last reading
#elif defined(MFD_ENDURANCE)
        ++step;
#ifdef MFD_LEGACY_FACES
        design=(step/22)%3;
        settings.mode=DisplayMode((step/66)%3);
#else
        // No touch in the endurance image, so the gen3 modes are stepped by synthetic vertical swipes: up at the
        // start of each 22-step block, and (Telemetry only) down at scene 10, inside the fixture's codes window
        // (steps 8 to 12), which reaches the Codes mode. The navigator's own 5 s rotation runs as usual.
        if (step%22==0) gen3_face_swipe(gen3::SwipeDirection::Up,now_ms());
        else if (step%22==10 && gen3_face_mode()==gen3::Mode::Telemetry) gen3_face_swipe(gen3::SwipeDirection::Down,now_ms());
        // Horizontal paging (and its pause) is exercised too: a left swipe at scene 4 while in Telemetry.
        else if (step%22==4 && gen3_face_mode()==gen3::Mode::Telemetry) gen3_face_swipe(gen3::SwipeDirection::Left,now_ms());
#endif
        settings.temperature=TemperatureUnit((step/22)%2);
        settings.distance=DistanceUnit((step/22)%2);
        clock_settings.format=HourFormat((step/22)%2);
#else
        step=(step+1)%18;
#endif
        render();
#if defined(MFD_VGATE_BENCH) || defined(MFD_OBD_BENCH)
    },500,nullptr);
#else
    },1000,nullptr);
#endif
#ifdef MFD_IMU
    // The radar's dot and trail move faster than the 1 s render: while the mode is Radar, a 100 ms tick gives the face the newest
    // view and redraws only the area that changed (gen3_face_radar_tick). It does nothing on any other mode or under an alert.
    lv_timer_create([](lv_timer_t *) {
        if (gen3_face_mode()!=gen3::Mode::Radar) return;
        feed_radar();
        gen3_face_radar_tick(now_ms());
    },100,nullptr);
#endif
#ifdef MFD_PICTURES
    // The slideshow draws its own frames between renders; Radar is the neighbour from which the first picture is loaded ahead.
    pictures_start();
    lv_timer_create([](lv_timer_t *) {
        const auto mode=gen3_face_mode();
        pictures_tick(mode==gen3::Mode::Pictures,mode==gen3::Mode::Radar);
    },10,nullptr);
#endif
}

#ifdef MFD_REFRESH_TIMING
// Console command `swipe up|down|left|right` (cts_bench.c): the same step as a touch gesture (the face swipe and an
// immediate render), so that the time of a mode-change redraw can be logged without touching the panel. The redraw's
// own time is the next "refresh_big" line (panel.c).
extern "C" bool mfd_lvgl_lock(int timeout_ms);
extern "C" void mfd_lvgl_unlock(void);
static gen3::SwipeDirection pending_swipe;
static const char *pending_name = "";
static void swipe_on_lvgl_task(void *) {  // runs in the LVGL task, whose stack is large enough for a render
    gen3_face_swipe(pending_swipe, now_ms());
    render();
    printf("SWIPE dir=%s\n", pending_name);
}
extern "C" bool mfd_dashboard_swipe(const char *direction) {
    using gen3::SwipeDirection;
    if (!direction) return false;
    if (!strcmp(direction, "up")) pending_swipe = SwipeDirection::Up;
    else if (!strcmp(direction, "down")) pending_swipe = SwipeDirection::Down;
    else if (!strcmp(direction, "left")) pending_swipe = SwipeDirection::Left;
    else if (!strcmp(direction, "right")) pending_swipe = SwipeDirection::Right;
    else return false;
    pending_name = direction;
    if (!mfd_lvgl_lock(2000)) return false;
    lv_async_call(swipe_on_lvgl_task, nullptr);
    mfd_lvgl_unlock();
    return true;
}
#endif
