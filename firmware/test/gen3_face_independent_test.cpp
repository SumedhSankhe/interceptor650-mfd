// Independent black-box tests for the gen3 tile formatters and the two appended OBD slots. Derived from the
// design record (docs/research/mfd-hmi-gen3.md) and the header comments, not from the author's tests.
#include "mfd/gen3.hpp"
#include "mfd/gen3_text.hpp"
#include "mfd/obd_view.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <string>

using namespace mfd;
using gen3::param_value;
using gen3::ride_time_text;

static const std::string DASH = "\xE2\x80\x94";   // U+2014
static const std::string MINUS = "\xE2\x88\x92";  // U+2212

static Reading reading(double v, Quality q = Quality::Valid) {
    Reading r;
    r.value = v;
    r.quality = q;
    return r;
}
static ParamView pv(double v, Quality q = Quality::Valid) {
    ParamView p;
    p.value = v;
    p.quality = q;
    return p;
}
static ParamView missing() { return ParamView{}; }

int main() {
    // ---- OBD slots: appended after the six gen2 slots, so existing indices are unchanged.
    static_assert(param_slot_count == 8, "eight slots");
    assert(int(ParamSlotId::EngineLoad) == 0 && int(ParamSlotId::LongTermFuelTrim) == 5);
    assert(int(ParamSlotId::VehicleSpeed) == 6 && int(ParamSlotId::ShortTermFuelTrim2) == 7);
    assert(param_slot_info[int(ParamSlotId::VehicleSpeed)].pid == 0x0D);
    assert(param_slot_info[int(ParamSlotId::ShortTermFuelTrim2)].pid == 0x08);
    assert(param_slot_info[int(ParamSlotId::ShortTermFuelTrim)].pid == 0x06);
    assert(param_slot_info[int(ParamSlotId::VehicleSpeed)].unit == DisplayUnit::KilometresPerHour);
    assert(param_slot_info[int(ParamSlotId::ShortTermFuelTrim2)].unit == DisplayUnit::Percent);
    assert(name(DisplayUnit::KilometresPerHour) == "km/h");
    assert(name(DisplayUnit::DegreesBeforeTdc) == "deg before TDC");
    {
        ObdView v;  // every slot starts Missing with its unit set
        assert(v.at(ParamSlotId::VehicleSpeed).unit == DisplayUnit::KilometresPerHour);
        assert(v.at(ParamSlotId::ShortTermFuelTrim2).quality == Quality::Missing);
        assert(make_obd_view(nullptr, nullptr, 0).at(ParamSlotId::VehicleSpeed).quality == Quality::Missing);
    }
    // gen2 text for the new slots
    assert(gen2::param_text(pv(-10.9), ParamSlotId::ShortTermFuelTrim2) == MINUS + "10.9%");
    assert(gen2::param_text(pv(102), ParamSlotId::VehicleSpeed) == "102 km/h");
    assert(gen2::param_text(missing(), ParamSlotId::VehicleSpeed) == DASH);

    // ---- temperature_value: number alone, unit in header.
    assert(gen3::temperature_value(reading(99.4), TemperatureUnit::Celsius) == "99");
    assert(gen3::temperature_value(reading(100.0), TemperatureUnit::Fahrenheit) == "212");
    assert(gen3::temperature_value(reading(122.0), TemperatureUnit::Celsius) == "122");
    assert(gen3::temperature_value(Reading{}, TemperatureUnit::Celsius) == DASH);
    assert(gen3::temperature_value(reading(50, Quality::Stale), TemperatureUnit::Celsius) == DASH);
    // The tile font (gen3_l56) has digits . : + h U+2014 U+2212 and no ASCII hyphen, so a hyphen draws blank.
    // Found by this suite and fixed: negatives use U+2212 (the tile font has no ASCII hyphen), and -0 shows as 0.
    assert(gen3::temperature_value(reading(-5.0), TemperatureUnit::Celsius).find('-') == std::string::npos);
    assert(gen3::temperature_value(reading(-5.0), TemperatureUnit::Celsius) == "−5");
    assert(gen3::temperature_value(reading(-0.4), TemperatureUnit::Celsius) == "0");

    // ---- battery_value: one decimal, never converted to F.
    assert(gen3::battery_value(reading(13.44)) == "13.4");
    assert(gen3::battery_value(reading(12.0)) == "12.0");
    assert(gen3::battery_value(Reading{}) == DASH);

    // ---- rpm_value: whole number; dash when unavailable or invalid.
    assert(gen3::rpm_value(reading(5074.4)) == "5074");
    assert(gen3::rpm_value(reading(0)) == "0");
    assert(gen3::rpm_value(reading(9000)) == "9000");
    assert(gen3::rpm_value(reading(12000)) == "12000");
    assert(gen3::rpm_value(Reading{}) == DASH);
    assert(gen3::rpm_value(reading(1000, Quality::Stale)) == DASH);
    assert(gen3::rpm_value(reading(-1)) == DASH);
    assert(gen3::rpm_value(reading(std::numeric_limits<double>::quiet_NaN())) == DASH);
    assert(gen3::rpm_value(reading(std::numeric_limits<double>::infinity())) == DASH);

    // ---- speed_value: km/h whole number, or mph (1 mile = 1.609344 km).
    assert(gen3::speed_value(pv(102), DistanceUnit::Metric) == "102");
    assert(gen3::speed_value(pv(0), DistanceUnit::Metric) == "0");
    assert(gen3::speed_value(pv(160.9344), DistanceUnit::Imperial) == "100");
    assert(gen3::speed_value(pv(100), DistanceUnit::Imperial) == "62");
    assert(gen3::speed_value(pv(102), DistanceUnit::Imperial) == "63");
    assert(gen3::speed_value(pv(255), DistanceUnit::Metric) == "255");
    assert(gen3::speed_value(missing(), DistanceUnit::Metric) == DASH);
    assert(gen3::speed_value(pv(50, Quality::Stale), DistanceUnit::Metric) == DASH);
    assert(gen3::speed_value(pv(50, Quality::Error), DistanceUnit::Imperial) == DASH);
    assert(gen3::speed_value(pv(-1), DistanceUnit::Metric) == DASH);
    assert(gen3::speed_value(pv(std::numeric_limits<double>::quiet_NaN()), DistanceUnit::Metric) == DASH);

    // ---- param_value: numbers without units or percent sign.
    assert(param_value(pv(31.4), ParamSlotId::EngineLoad) == "31");
    assert(param_value(pv(15.7), ParamSlotId::ThrottlePosition) == "16");
    assert(param_value(pv(101), ParamSlotId::ManifoldPressure) == "101");
    assert(param_value(pv(43.5), ParamSlotId::IgnitionAdvance) == "43.5");
    assert(param_value(pv(0), ParamSlotId::IgnitionAdvance) == "0.0");
    assert(param_value(pv(5.5), ParamSlotId::ShortTermFuelTrim) == "+5.5");
    assert(param_value(pv(-10.2), ParamSlotId::ShortTermFuelTrim) == MINUS + "10.2");
    assert(param_value(pv(-10.9), ParamSlotId::ShortTermFuelTrim2) == MINUS + "10.9");
    assert(param_value(pv(8.6), ParamSlotId::ShortTermFuelTrim2) == "+8.6");
    assert(param_value(pv(0.0), ParamSlotId::ShortTermFuelTrim) == "0.0");   // rounds to zero: no sign
    assert(param_value(pv(-0.04), ParamSlotId::ShortTermFuelTrim2) == "0.0");
    assert(param_value(pv(0.8), ParamSlotId::LongTermFuelTrim) == "+0.8");
    for (unsigned i = 0; i < param_slot_count; ++i) {
        const auto slot = ParamSlotId(i);
        assert(param_value(missing(), slot) == DASH);
        assert(param_value(pv(1, Quality::Stale), slot) == DASH);
        assert(param_value(pv(1, Quality::Error), slot) == DASH);
        assert(param_value(pv(std::numeric_limits<double>::infinity()), slot) == DASH);
        assert(param_value(pv(1), slot).find('%') == std::string::npos);
    }
    // Found by this suite and fixed: retarded timing is drawn with U+2212.
    assert(param_value(pv(-5.0), ParamSlotId::IgnitionAdvance) == "−5.0");

    // ---- ride_time_text: m:ss under an hour, 1h04 from an hour, dash for none.
    assert(ride_time_text(std::nullopt) == DASH);
    assert(ride_time_text(0) == "0:00");
    assert(ride_time_text(59999) == "0:59");
    assert(ride_time_text(34 * 60000 + 12000) == "34:12");
    assert(ride_time_text(3599999) == "59:59");
    assert(ride_time_text(3600000) == "1h00");
    assert(ride_time_text(3600000 + 4 * 60000 + 59000) == "1h04");
    assert(ride_time_text(10ull * 3600000 + 5 * 60000) == "10h05");
    assert(ride_time_text(123ull * 3600000 + 59 * 60000) == "123h59");

    // ---- text tables: units and headers named by the record.
    assert(std::strcmp(gen3::text::unit_c, "\xC2\xB0" "C") == 0);
    assert(std::strcmp(gen3::text::unit_f, "\xC2\xB0" "F") == 0);
    assert(std::strcmp(gen3::text::head_stft1, "STFT 1 %") == 0);
    assert(std::strcmp(gen3::text::head_stft2, "STFT 2 %") == 0);
    assert(std::strcmp(gen3::text::head_map, "MAP kPa") == 0);
    assert(std::strcmp(gen3::text::head_load, "LOAD %") == 0);
    assert(std::strcmp(gen3::text::head_tps, "TPS %") == 0);
    assert(std::strcmp(gen3::text::head_adv, "ADV \xC2\xB0") == 0);

    std::puts("Gen3 face independent assertions passed");
    return 0;
}
