// Gen2 face helpers (mfd/gen2_format.hpp, mfd/gen2_text.hpp) and the display fixture (simulator/gen2_fixture.hpp):
// value formatting, glyph coverage of formatted text, layout arithmetic, and the fixture's path through the real
// Application ingest. Deterministic. The LVGL drawing itself is not host-testable and is not covered here.
#include "../../simulator/gen2_fixture.hpp"
#include "mfd/gen2_format.hpp"
#include "mfd/hmi.hpp"
#include <cassert>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <vector>

using namespace mfd;
using namespace mfd::gen2;

namespace {
// ---- Glyph coverage ----------------------------------------------------------------------------------------------
std::vector<std::string> utf8_chars(const std::string &text) {
    std::vector<std::string> chars;
    for (std::size_t i = 0; i < text.size();) {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        const std::size_t n = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        chars.push_back(text.substr(i, n));
        i += n;
    }
    return chars;
}

// The characters MFD_GEN2_DYNAMIC declares for a font size: the ones formatted values may use there.
std::set<std::string> dynamic_set(int size) {
    struct Entry { int size; const char *chars; };
#define MFD_GEN2_DYNAMIC_ENTRY(s, chars) {s, chars},
    static const Entry entries[] = {MFD_GEN2_DYNAMIC(MFD_GEN2_DYNAMIC_ENTRY)};
#undef MFD_GEN2_DYNAMIC_ENTRY
    std::set<std::string> set;
    for (const auto &entry : entries)
        if (entry.size == size)
            for (auto &c : utf8_chars(entry.chars)) set.insert(c);
    assert(!set.empty());
    return set;
}

// Every character of `text` is declared for `size`. A missing glyph would draw as nothing, silently.
bool covered(const std::string &text, int size) {
    const auto set = dynamic_set(size);
    for (const auto &c : utf8_chars(text))
        if (!set.count(c)) {
            std::cerr << "uncovered glyph '" << c << "' in \"" << text << "\" at " << size << " px\n";
            return false;
        }
    return true;
}

Reading valid(double v, Source s = Source::Ecu) { return {v, s, Quality::Valid, 0}; }
ParamView param(double v) {
    ParamView view;
    view.value = v;
    view.quality = Quality::Valid;
    return view;
}

void test_value_text() {
    for (const auto unit : {TemperatureUnit::Celsius, TemperatureUnit::Fahrenheit}) {
        for (const double oil : {-40.0, -5.0, 0.0, 17.0, 28.0, 96.0, 128.0, 150.0, 999.0}) {
            assert(covered(oil_value_text(valid(oil), unit), 132));
            assert(covered(temperature_text(valid(oil), unit), 44));
            assert(covered(temperature_text(valid(oil), unit), 24));  // the chip's numeric part
            assert(oil_hot_chip_text(valid(oil), unit).rfind("OIL HOT ", 0) == 0);
        }
        assert(oil_value_text(Reading{}, unit) == "—");
        assert(temperature_text(Reading{}, unit) == "—");
        assert(covered("—", 132) && covered("—", 44));
    }
    assert(oil_value_text(valid(96), TemperatureUnit::Celsius) == "96");
    assert(temperature_text(valid(24), TemperatureUnit::Celsius) == "24°C");
    assert(temperature_text(valid(24), TemperatureUnit::Fahrenheit) == "75°F");
    assert(oil_hot_chip_text(valid(128), TemperatureUnit::Celsius) == "OIL HOT 128°C");
    // Battery: the corrected value, one decimal, no tilde.
    assert(battery_text(valid(13.2, Source::AdapterCorrected)) == "13.2V");
    assert(battery_text(valid(13.2, Source::AdapterCorrected)).find('~') == std::string::npos);
    assert(battery_text(Reading{}) == "—");
    for (const double v : {0.0, 9.6, 10.8, 12.5, 13.2, 15.0, 15.3, 99.9}) assert(covered(battery_text(valid(v)), 44));
    // An unavailable reading is the dash even with a value attached (stale and error never show a number).
    Reading stale{42.0, Source::Ecu, Quality::Stale, 0};
    assert(temperature_text(stale, TemperatureUnit::Celsius) == "—");
    assert(battery_text(stale) == "—");
}

void test_parameter_text() {
    assert(param_text(param(22.352), ParamSlotId::EngineLoad) == "22.4%");
    assert(param_text(param(15.686), ParamSlotId::ThrottlePosition) == "15.7%");
    assert(param_text(param(63), ParamSlotId::ManifoldPressure) == "63 kPa");
    assert(param_text(param(20), ParamSlotId::IgnitionAdvance) == "20.0°");
    assert(param_text(param(-4.6875), ParamSlotId::ShortTermFuelTrim) == "−4.7%");
    assert(param_text(param(0.78125), ParamSlotId::LongTermFuelTrim) == "+0.8%");
    assert(param_text(param(0.0), ParamSlotId::LongTermFuelTrim) == "0.0%");
    assert(param_text(param(-0.04), ParamSlotId::LongTermFuelTrim) == "0.0%");
    assert(param_text(ParamView{}, ParamSlotId::EngineLoad) == "—");
    ParamView stale = param(30);
    stale.quality = Quality::Stale;
    assert(param_text(stale, ParamSlotId::EngineLoad) == "—");
    ParamView unsupported;
    unsupported.quality = Quality::Unsupported;
    assert(param_text(unsupported, ParamSlotId::ManifoldPressure) == "—");
    for (const double v : {0.0, 31.0, 100.0, 22.4, 255.0, -100.0, 99.9, 253.5}) {
        // The gen2 list screens draw only the first six slots; the gen3 slots (speed, bank-2 trim) are not on them.
        for (unsigned i = 0; i <= unsigned(ParamSlotId::LongTermFuelTrim); ++i)
            assert(covered(param_text(param(v), static_cast<ParamSlotId>(i)), 44));
    }
}

void test_codes_text() {
    assert(codes_pill_text(2) == "2 CODES");
    assert(codes_pill_text(1) == "1 CODE");
    assert(codes_more_text(3) == "AND 3 MORE");
    for (const unsigned n : {1u, 2u, 3u, 9u, 10u, 65535u}) {
        // The words are static (checked against the font symbol sets by tools/fonts/test_gen2_fonts.py); the count and
        // the spaces are dynamic.
        assert(covered(std::to_string(n) + ' ', 16));
        assert(covered(' ' + std::to_string(n) + ' ', 21));
        assert(codes_pill_text(n).find(std::to_string(n)) == 0 && codes_more_text(n).find(std::to_string(n)) == 4);
    }
    // Code text alphabet at 44 px: P, C, B, U and the digits and A to F of the remaining characters.
    for (const char *code : {"P0113", "C0123", "B1ABC", "U3DEF", "P0F00"}) assert(covered(code, 44));
    // Three rows fit. More than three: two listed, the rest counted.
    auto rows = code_rows(0, 0);
    assert(rows.listed == 0 && rows.remaining == 0);
    rows = code_rows(2, 2);
    assert(rows.listed == 2 && rows.remaining == 0);
    rows = code_rows(3, 3);
    assert(rows.listed == 3 && rows.remaining == 0);
    rows = code_rows(4, 3);
    assert(rows.listed == 2 && rows.remaining == 2);
    rows = code_rows(5, 3);
    assert(rows.listed == 2 && rows.remaining == 3);
    rows = code_rows(40, 3);
    assert(rows.listed == 2 && rows.remaining == 38);
}

void test_distance_and_caption_text() {
    for (const auto unit : {DistanceUnit::Metric, DistanceUnit::Imperial}) {
        for (const std::uint32_t m : {0u, 5u, 400u, 999u, 1000u, 1500u, 99999u, 100000u, 400000u, 4000000u}) {
            const auto text = display_distance(m, unit);
            assert(covered(text, 76));
            assert(covered(text, 62));
        }
    }
    assert(covered("—", 76) && covered("—", 62));
    assert(caption_text(Maneuver::Right, std::nullopt) == "Turn right");
    assert(caption_text(Maneuver::Roundabout, std::uint8_t{2}) == "Roundabout, exit 2");
    // Every maneuver value, the extended ones included (ADR-020), has a caption.
    for (unsigned i = 0; i <= unsigned(last_maneuver); ++i) assert(!caption_text(static_cast<Maneuver>(i), std::nullopt).empty());
    assert(caption_text(Maneuver::SharpLeft, std::nullopt) == "Sharp left");
    assert(caption_text(Maneuver::MergeRight, std::nullopt) == "Merge right");
    assert(caption_text(Maneuver::ExitRight, std::nullopt) == "Exit right");
    assert(caption_text(Maneuver::RoundaboutClockwise, std::uint8_t{3}) == "Roundabout, exit 3");
    // The exit number's digits and the separator come from the caption sizes' dynamic sets and word table.
    assert(covered("0123456789", 24) && covered("0123456789", 21));
}

// Clock text at 30 px: 24-hour, 12-hour with a suffix, and the placeholder.
void test_clock_text() {
    assert(covered("--:--", 30));
    assert(covered("10:42", 30));
    assert(covered("12:05 AM", 30));
    assert(covered("11:59 PM", 30));
}

void test_status_words() {
    // Every state's word exists, and "none" and the chip have no slot text.
    assert(std::strcmp(status_text(hmi::ExceptionState::NoAdapter), "NO ADAPTER") == 0);
    assert(std::strcmp(status_text(hmi::ExceptionState::EcuStale), "ECU STALE") == 0);
    assert(std::strcmp(status_text(hmi::ExceptionState::EngineOff), "ENGINE OFF") == 0);
    assert(std::strcmp(status_text(hmi::ExceptionState::Unsupported), "UNSUPPORTED") == 0);
    assert(status_text(hmi::ExceptionState::None)[0] == '\0');
    assert(status_text(hmi::ExceptionState::OilHotChip)[0] == '\0');
    // The navigation states each have a headline and a reason; Active draws an arrow instead.
    for (unsigned s = 0; s <= static_cast<unsigned>(NavState::Stale); ++s) {
        const auto state = static_cast<NavState>(s);
        assert(std::strlen(nav_headline(state)) > 0 || state == NavState::Active);
        assert(std::strlen(nav_reason(state)) > 0 || state == NavState::Active);
    }
    assert(std::strcmp(nav_headline(NavState::Disconnected), "Phone offline") == 0);
    assert(std::strcmp(nav_reason(NavState::Disconnected), "Navigation unavailable") == 0);
    assert(std::strcmp(nav_headline(NavState::Idle), "No guidance") == 0);
    assert(std::strcmp(nav_reason(NavState::Idle), "No active route") == 0);
    assert(std::strcmp(code_mode_text(obd::DtcMode::Permanent), "PERMANENT") == 0);
}

// ---- Layout arithmetic -------------------------------------------------------------------------------------------
void test_layout() {
    // The reference drawing's clock: line box 42..78, 30 px: baseline 42 + (36 - 33.5) / 2 + 27.2 = 70.4 -> 70.
    assert(css_baseline(42, 36, 30) == 70);
    // The 132 px hero: 112 + (144 - 147.5) / 2 + 119.5 = 229.7 -> 230.
    assert(css_baseline(112, 144, 132) == 230);
    // A 44 px value centred in a 62 px row: 124 + (62 - 49.2) / 2 + 39.8 = 170.2 -> 170.
    assert(css_baseline(124, 62, 44) == 170);
    // The label is placed so that line_height - base_line rows lie above the baseline.
    assert(label_top(124, 62, 44, 32, 0) == 170 - 32);
    assert(label_top(112, 144, 132, 94, 1) == 230 - 93);
    // The panel circle.
    assert(inside_content_circle({233, 90, 233, 120}));
    assert(!inside_content_circle({0, 0, 466, 466}));
    assert(inside_content_circle({61, 328, 405, 376}));  // the lower pair's widest columns stay inside
    assert(overlap({0, 0, 10, 10}, {10, 10, 20, 20}));
    assert(!overlap({0, 0, 10, 10}, {11, 0, 20, 10}));
}

// ---- The display fixture -----------------------------------------------------------------------------------------
using simulator::RuntimeFixture;
namespace fx = simulator::gen2_fixture;

ApplicationSnapshot fixture_snapshot(unsigned step, fx::CodeSet codes, bool params = true) {
    RuntimeFixture fixture(Settings{});
    fixture.timeline(step);
    fx::apply(fixture, params, codes);
    return fixture.snapshot();
}

void test_fixture_idle_values() {
    const auto s = fixture_snapshot(9, fx::CodeSet::None);
    assert(s.ecu_connected && s.ecu_answered);
    // The recorded idle reading of 2026-12-02 17:57:11Z, as the record's drawings show it.
    assert(param_text(s.obd.at(ParamSlotId::EngineLoad), ParamSlotId::EngineLoad) == "22.4%");
    assert(param_text(s.obd.at(ParamSlotId::ThrottlePosition), ParamSlotId::ThrottlePosition) == "15.7%");
    assert(param_text(s.obd.at(ParamSlotId::ManifoldPressure), ParamSlotId::ManifoldPressure) == "63 kPa");
    assert(param_text(s.obd.at(ParamSlotId::IgnitionAdvance), ParamSlotId::IgnitionAdvance) == "20.0°");
    assert(param_text(s.obd.at(ParamSlotId::ShortTermFuelTrim), ParamSlotId::ShortTermFuelTrim) == "−4.7%");
    assert(param_text(s.obd.at(ParamSlotId::LongTermFuelTrim), ParamSlotId::LongTermFuelTrim) == "+0.8%");
    // No codes by default: every mode read "none", and that is trusted while the link is up.
    assert(s.obd.codes.status == CodesStatus::None);
    assert(hmi::derive(s).codes_known);
    assert(!hmi::codes_display(s, hmi::derive(s), hmi::Mode::Telemetry).pill_visible);
}

void test_fixture_lost_link() {
    // Step 7 loses the ECU link: nothing is accepted, the slots are missing and the codes unknown (dashes).
    RuntimeFixture fixture(Settings{});
    fixture.timeline(7);
    assert(!fx::apply(fixture, true, fx::CodeSet::Two));
    const auto s = fixture.snapshot();
    assert(!s.ecu_connected);
    assert(param_text(s.obd.at(ParamSlotId::EngineLoad), ParamSlotId::EngineLoad) == "—");
    assert(s.obd.codes.status == CodesStatus::Unknown);
    assert(!hmi::derive(s).codes_known);
    // A step without parameters shows dashes with the link up.
    const auto bare = fixture_snapshot(9, fx::CodeSet::None, false);
    assert(param_text(bare.obd.at(ParamSlotId::EngineLoad), ParamSlotId::EngineLoad) == "—");
}

void test_fixture_codes_windows() {
    for (unsigned step = 0; step < 18; ++step) {
        const auto set = fx::codes_for_timeline_step(step);
        assert((set == fx::CodeSet::Two) == (step >= 8 && step <= 10));
        assert((set == fx::CodeSet::Five) == (step == 11 || step == 12));
    }
    const auto two = fixture_snapshot(9, fx::CodeSet::Two);
    assert(two.obd.codes.status == CodesStatus::Present && two.obd.codes.total == 2);
    assert(std::string(two.obd.codes.entries[0].text.data()) == "P0113");
    assert(two.obd.codes.entries[0].mode == obd::DtcMode::Stored);
    assert(std::string(two.obd.codes.entries[1].text.data()) == "P0135");
    assert(two.obd.codes.entries[1].mode == obd::DtcMode::Pending);
    const auto d = hmi::derive(two);
    const auto display = hmi::codes_display(two, d, hmi::Mode::Telemetry);
    assert(display.pill_visible && display.count == 2);
    assert(!hmi::codes_display(two, d, hmi::Mode::Codes).pill_visible);
    const auto five = fixture_snapshot(11, fx::CodeSet::Five);
    assert(five.obd.codes.total == 5 && five.obd.codes.shown == 3);
    const auto rows = code_rows(five.obd.codes.total, five.obd.codes.shown);
    assert(rows.listed == 2 && rows.remaining == 3);
    // The navigator reaches Codes only while codes exist.
    hmi::Navigator navigator(0);
    navigator.set_conditions(hmi::navigator_conditions(hmi::derive(two)), 0);
    navigator.swipe(hmi::SwipeDirection::Down, 1);
    assert(navigator.mode() == hmi::Mode::Codes);
    navigator.set_conditions(hmi::navigator_conditions(hmi::derive(fixture_snapshot(13, fx::CodeSet::None))), 2);
    assert(navigator.mode() == hmi::Mode::Telemetry);
}

void test_fixture_oil_comes_from_the_timeline() {
    // The oil value and battery on the Oil page still come from RuntimeFixture::timeline, not from this fixture.
    const auto s = fixture_snapshot(9, fx::CodeSet::None);
    assert(s.telemetry[static_cast<unsigned>(Metric::Oil)].value == 95 + 9);
    assert(s.telemetry[static_cast<unsigned>(Metric::Voltage)].value == 14.1);
}
} // namespace

int main() {
    test_value_text();
    test_parameter_text();
    test_codes_text();
    test_distance_and_caption_text();
    test_clock_text();
    test_status_words();
    test_layout();
    test_fixture_idle_values();
    test_fixture_lost_link();
    test_fixture_codes_windows();
    test_fixture_oil_comes_from_the_timeline();
    std::cout << "Gen2 face helper and fixture assertions passed\n";
}
