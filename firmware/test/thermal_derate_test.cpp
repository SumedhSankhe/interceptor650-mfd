// Tests for mfd/thermal_derate.hpp (owner decisions 2026-12-16): boot, climb to the trip, recovery through every step,
// hold on a rise, re-trip, the boundaries, the averaging window, sensor loss, and the 25 % to 100 % bounds.
#include "mfd/thermal_derate.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

using namespace mfd::thermal;

namespace {
int feed(Derate &d, int decic) { return d.update(decic).percent; }

void test_earned_table_and_boundaries() {
    assert(earned_percent(600) == 25);
    assert(earned_percent(1000) == 25);
    assert(earned_percent(599) == 25);
    assert(earned_percent(576) == 25);
    assert(earned_percent(575) == 33);
    assert(earned_percent(551) == 33);
    assert(earned_percent(550) == 41);
    assert(earned_percent(525) == 49);
    assert(earned_percent(500) == 56);
    assert(earned_percent(475) == 64);
    assert(earned_percent(450) == 72);
    assert(earned_percent(426) == 72);
    assert(earned_percent(425) == 80);
    assert(earned_percent(351) == 80);
    assert(earned_percent(350) == 80); // 35.0 C holds 80 %
    assert(earned_percent(349) == 100);
    assert(earned_percent(200) == 100);
    assert(earned_percent(-50) == 100);
}

void test_register_mapping() {
    assert(register_for_percent(25) == 0x40);
    assert(register_for_percent(100) == 0xFF);
    assert(register_for_percent(0) == 0x40);   // clamped, never blank
    assert(register_for_percent(150) == 0xFF); // clamped
    for (int p = 25; p < 100; ++p)
        assert(register_for_percent(p) <= register_for_percent(p + 1));
}

void test_boot_below_and_above() {
    Derate cool;
    Change c = cool.update(300);
    assert(c.reason == Reason::Boot && c.percent == 100 && cool.percent() == 100);
    Derate band; // recovery band at boot: stays at 100 %
    c = band.update(500);
    assert(c.reason == Reason::Boot && c.percent == 100);
    assert(feed(band, 500) == 100);
    Derate hot;
    c = hot.update(600);
    assert(c.reason == Reason::Boot && c.percent == 25 && hot.percent() == 25);
    Derate hotter;
    assert(feed(hotter, 800) == 25);
}

void test_climb_to_trip() {
    Derate d;
    feed(d, 300);
    for (int t = 300; t < 600; t += 5) {
        const Change c = d.update(t);
        assert(c.reason == Reason::None && d.percent() == 100);
    }
    const Change c = d.update(600);
    assert(c.reason == Reason::Trip && c.percent == 25);
    assert(d.update(650).reason == Reason::None && d.percent() == 25);
}

void test_trip_then_full_recovery() {
    Derate d;
    feed(d, 300);
    assert(d.update(600).reason == Reason::Trip);
    // Falling: every step in turn.
    const struct { int t; int pct; } path[] = {{599, 25}, {576, 25}, {575, 33}, {550, 41}, {525, 49}, {500, 56},
                                               {475, 64}, {450, 72}, {425, 80}, {400, 80}, {350, 80}, {349, 100}};
    for (const auto &s : path)
        assert(feed(d, s.t) == s.pct);
    assert(feed(d, 200) == 100);
}

void test_rise_holds_and_retrip() {
    Derate d;
    feed(d, 300);
    d.update(600);
    assert(feed(d, 500) == 56);
    // Rises again partway: hold.
    assert(feed(d, 520) == 56);
    assert(feed(d, 575) == 56);
    assert(feed(d, 599) == 56);
    assert(d.update(599).reason == Reason::None);
    // Falls further: climbs from the held level.
    assert(feed(d, 450) == 72);
    // Re-trip.
    const Change c = d.update(600);
    assert(c.reason == Reason::Trip && c.percent == 25);
    assert(feed(d, 590) == 25);
    assert(feed(d, 575) == 33);
}

void test_bounds() {
    Derate d;
    for (int t = -100; t <= 1200; t += 7) {
        const int p = feed(d, t);
        assert(p >= kMinPercent && p <= kMaxPercent);
    }
}

void test_averaging() {
    Averager a;
    assert(!a.average());
    a.push(500);
    assert(*a.average() == 500);
    a.push(600);
    assert(*a.average() == 550);
    for (int i = 0; i < 3; ++i)
        a.push(700);
    assert(a.average().has_value()); // 5 samples: 500 600 700 700 700 = 640
    assert(*a.average() == 640);
    a.push(700); // 500 dropped: 600 700 700 700 700 = 680
    assert(*a.average() == 680);
    for (int i = 0; i < 5; ++i)
        a.push(100);
    assert(*a.average() == 100); // the window holds exactly kWindowSamples
    // A single spike inside the window does not trip alone.
    Averager b;
    for (int i = 0; i < 4; ++i)
        b.push(550);
    b.push(650);
    assert(*b.average() == 570 && *b.average() < kTripDecic);
    // Rounding to nearest.
    Averager r;
    r.push(10);
    r.push(11);
    assert(*r.average() == 11); // 10.5 rounds up
}

void test_sensor_loss() {
    Averager a;
    a.push(500);
    a.push(std::nullopt);
    assert(!a.average());
    Derate d;
    feed(d, 300);
    d.update(600);
    feed(d, 500); // 56
    Change c = d.update(std::nullopt);
    assert(c.reason == Reason::SensorLost && c.percent == 56 && !c.avg_decic);
    assert(d.update(std::nullopt).reason == Reason::None); // logged once
    assert(d.percent() == 56);
    assert(feed(d, 450) == 72); // resumes
    // Sensor never available at boot: level stays 100.
    Derate e;
    assert(e.update(std::nullopt).reason == Reason::SensorLost && e.percent() == 100);
    assert(e.update(300).reason == Reason::Boot);
}

void test_fade_and_line() {
    assert(fade_value(0x40, 0xFF, 0, kFadeSteps) == 0x40);
    assert(fade_value(0x40, 0xFF, kFadeSteps, kFadeSteps) == 0xFF);
    assert(fade_value(0xFF, 0x40, kFadeSteps / 2, kFadeSteps) < 0xFF);
    assert(kFadeMs >= 1000 && kFadeMs <= 2000);
    char buf[80];
    Change c;
    c.reason = Reason::Recover;
    c.percent = 41;
    c.avg_decic = 550;
    const std::size_t n = format_line(buf, sizeof(buf), c);
    assert(n == std::strlen(buf));
    assert(std::string(buf) == "THERMAL level=41 temp_c=55.0 reason=recover");
    c.reason = Reason::SensorLost;
    c.avg_decic = std::nullopt;
    format_line(buf, sizeof(buf), c);
    assert(std::string(buf) == "THERMAL level=41 temp_c=- reason=sensor_lost");
}
void test_stage2_table() {
    const Table &t = kStage2;
    assert(earned_percent(480, t) == 25 && earned_percent(600, t) == 25);
    assert(earned_percent(479, t) == 25 && earned_percent(471, t) == 25);
    assert(earned_percent(470, t) == 33 && earned_percent(461, t) == 33);
    assert(earned_percent(460, t) == 41);
    assert(earned_percent(450, t) == 49);
    assert(earned_percent(440, t) == 56);
    assert(earned_percent(430, t) == 64);
    assert(earned_percent(420, t) == 72);
    assert(earned_percent(410, t) == 80 && earned_percent(381, t) == 80);
    assert(earned_percent(380, t) == 80); // 38.0 holds 80 %
    assert(earned_percent(379, t) == 100); // 37.9
    // The state machine with this table: trip at 48.0, a rise holds, re-trip, full recovery.
    Derate d(kStage2);
    assert(d.update(400).reason == Reason::Boot && d.percent() == 100);
    assert(feed(d, 479) == 100);
    assert(d.update(480).reason == Reason::Trip && d.percent() == 25);
    assert(feed(d, 470) == 33);
    assert(feed(d, 440) == 56);
    assert(feed(d, 475) == 56); // a rise holds
    assert(d.update(480).reason == Reason::Trip && d.percent() == 25);
    const int path[] = {470, 460, 450, 440, 430, 420, 410};
    const int want[] = {33, 41, 49, 56, 64, 72, 80};
    for (int i = 0; i < 7; ++i)
        assert(feed(d, path[i]) == want[i]);
    assert(feed(d, 380) == 80);
    assert(feed(d, 379) == 100);
    Derate hot(kStage2);
    assert(hot.update(500).percent == 25); // first reading above the trip
    // The production table is untouched.
    assert(kProduction.trip_decic == 600 && kProduction.full_below_decic == 350 && kProduction.rows[0].percent == 80);
    assert(earned_percent(425) == 80 && earned_percent(425, kProduction) == 80);
}

void test_parse_sim_temp() {
    assert(parse_sim_temp("0") == 0);
    assert(parse_sim_temp("0.0") == 0);
    assert(parse_sim_temp("35") == 350);
    assert(parse_sim_temp("34.9") == 349);
    assert(parse_sim_temp("57.5") == 575);
    assert(parse_sim_temp("60.0") == 600);
    assert(parse_sim_temp("120") == 1200);
    assert(parse_sim_temp("120.0") == 1200);
    assert(!parse_sim_temp("120.1"));
    assert(!parse_sim_temp("121"));
    assert(!parse_sim_temp("-1"));
    assert(!parse_sim_temp("55.55"));
    assert(!parse_sim_temp("55."));
    assert(!parse_sim_temp(".5"));
    assert(!parse_sim_temp("5e1"));
    assert(!parse_sim_temp("off"));
    assert(!parse_sim_temp(""));
    assert(!parse_sim_temp(nullptr));
    assert(!parse_sim_temp("12345"));
    assert(kSimExpiryS == 600);
}
} // namespace

int main() {
    test_stage2_table();
    test_parse_sim_temp();
    test_earned_table_and_boundaries();
    test_register_mapping();
    test_boot_below_and_above();
    test_climb_to_trip();
    test_trip_then_full_recovery();
    test_rise_holds_and_retrip();
    test_bounds();
    test_averaging();
    test_sensor_loss();
    test_fade_and_line();
    std::cout << "thermal_derate_test: ok\n";
    return 0;
}
