#include "mfd/telemetry.hpp"
#include <cassert>
#include <limits>
#include <iostream>
using namespace mfd;
namespace {
Reading ecu(double value, std::uint64_t time) { return {value, Source::Ecu, Quality::Valid, time}; }
Reading failure(Source source, std::uint64_t time) { return {std::nullopt, source, Quality::Error, time}; }

// A failed poll never erases a fresh valid value. It ages out on its own, and Error ages too.
void test_failed_poll_keeps_value() {
    Telemetry t;
    assert(t.ingest(Metric::Rpm, ecu(1500, 100), 100));
    assert(t.ingest(Metric::Rpm, failure(Source::Ecu, 1100), 1100));
    auto r = t.get(Metric::Rpm, 1100);
    assert(r.quality == Quality::Valid && r.value == 1500 && r.acquired_ms == 100);
    assert(t.ingest(Metric::Rpm, failure(Source::Ecu, 3000), 3000));  // still the 100 ms value, 2900 ms old
    assert(t.get(Metric::Rpm, 3099).value == 1500);
    r = t.get(Metric::Rpm, 3100);
    assert(r.quality == Quality::Stale && !r.value);
    // A fresh valid value replaces it, as always.
    assert(t.ingest(Metric::Rpm, ecu(1600, 3000), 3000));
    assert(t.get(Metric::Rpm, 3000).value == 1600);
    // With no fresh value the failure is stored. The Error itself expires to Stale.
    assert(t.ingest(Metric::Oil, failure(Source::Ecu, 200), 200));
    assert(t.get(Metric::Oil, 3199).quality == Quality::Error && !t.get(Metric::Oil, 3199).value);
    assert(t.get(Metric::Oil, 3200).quality == Quality::Stale);
    assert(t.ingest(Metric::Intake, ecu(20, 0), 3500));  // the old value is 3500 ms old: no longer fresh
    assert(t.ingest(Metric::Intake, failure(Source::Ecu, 3500), 3500));
    assert(t.get(Metric::Intake, 3500).quality == Quality::Error);
    // An older failure cannot overwrite anything.
    assert(!t.ingest(Metric::Rpm, failure(Source::Ecu, 2999), 3500));
    // Mock errors keep replacing, so the mock provider can still simulate a lost sensor.
    assert(t.ingest(Metric::Oil, {90, Source::Mock, Quality::Simulated, 3600}, 3600));
    assert(t.ingest(Metric::Oil, {std::nullopt, Source::Mock, Quality::Error, 3700}, 3700));
    assert(t.get(Metric::Oil, 3700).quality == Quality::Error);
}

// Unsupported is a capability fact for one ECU link: it does not age and is cleared with the link.
void test_unsupported_lifetime() {
    Telemetry t;
    assert(t.ingest(Metric::Oil, {std::nullopt, Source::Ecu, Quality::Unsupported, 10}, 10));
    assert(t.get(Metric::Oil, 100000).quality == Quality::Unsupported);
    t.disconnect_ecu();
    assert(t.get(Metric::Oil, 100000).quality == Quality::Missing);
}

// ECU 0142 and adapter ATRV are separate sources. Neither overwrites the other.
void test_voltage_sources() {
    static_assert(Telemetry::adapter_voltage_correction_v == 1.0, "ADR-016");
    Telemetry t;
    const Reading adapter{12.4, Source::Adapter, Quality::Valid, 100};
    assert(t.ingest(Metric::Voltage, adapter, 100));
    auto shown = t.get(Metric::Voltage, 100);
    assert(shown.source == Source::AdapterCorrected && shown.quality == Quality::Valid && shown.acquired_ms == 100);
    assert(shown.value == 12.4 + Telemetry::adapter_voltage_correction_v);
    auto raw = t.adapter_voltage_raw(100);
    assert(raw.source == Source::Adapter && raw.value == 12.4 && raw.acquired_ms == 100);
    // A valid ECU reading is shown in preference, and the adapter's raw reading is untouched.
    assert(t.ingest(Metric::Voltage, ecu(14.2, 150), 150));
    shown = t.get(Metric::Voltage, 150);
    assert(shown.source == Source::Ecu && shown.value == 14.2);
    assert(t.adapter_voltage_raw(150).value == 12.4);
    assert(t.snapshot(150)[2].source == Source::Ecu);
    // The ECU value ages out and the adapter shows again, still corrected. Raw ages the same way.
    assert(t.ingest(Metric::Voltage, {12.6, Source::Adapter, Quality::Valid, 3000}, 3000));
    shown = t.get(Metric::Voltage, 3200);
    assert(shown.source == Source::AdapterCorrected && shown.value == 12.6 + Telemetry::adapter_voltage_correction_v);
    // An ECU disconnect drops ECU voltage only. The adapter may still be linked.
    assert(t.ingest(Metric::Voltage, ecu(14.1, 3100), 3200));
    assert(t.get(Metric::Voltage, 3200).source == Source::Ecu);
    t.disconnect_ecu();
    shown = t.get(Metric::Voltage, 3200);
    assert(shown.source == Source::AdapterCorrected && shown.quality == Quality::Valid);
    assert(t.adapter_voltage_raw(3200).value == 12.6);
    // The adapter value ages to Stale.
    shown = t.get(Metric::Voltage, 6000);
    assert(shown.quality == Quality::Stale && !shown.value && t.adapter_voltage_raw(6000).quality == Quality::Stale);
    // A direct battery measurement is independent of the ECU link.
    assert(t.ingest(Metric::Voltage, {12.8, Source::Battery, Quality::Valid, 6100}, 6100));
    t.disconnect_ecu();
    assert(t.get(Metric::Voltage, 6100).source == Source::Battery);
    // Rules for the raw source. Nothing may carry the corrected source in, and the raw value cannot be negative.
    assert(!t.ingest(Metric::Voltage, {13.4, Source::AdapterCorrected, Quality::Valid, 6200}, 6200));
    assert(!t.ingest(Metric::Voltage, {-0.1, Source::Adapter, Quality::Valid, 6200}, 6200));
    assert(!t.ingest(Metric::Voltage, {12.0, Source::Adapter, Quality::Valid, 2999}, 6200));  // older than its slot
    t.disconnect();
    assert(t.get(Metric::Voltage, 6200).quality == Quality::Missing && !t.adapter_voltage_raw(6200).value);
}

// Non-numeric voltage states: ECU 0142 unsupported must not hide an adapter reading, and a failed ATRV is visible.
void test_voltage_non_numeric() {
    Telemetry t;
    assert(t.ingest(Metric::Voltage, {std::nullopt, Source::Ecu, Quality::Unsupported, 10}, 10));
    assert(t.get(Metric::Voltage, 10).quality == Quality::Unsupported && t.get(Metric::Voltage, 10).source == Source::Ecu);
    assert(t.ingest(Metric::Voltage, failure(Source::Adapter, 20), 20));
    assert(t.get(Metric::Voltage, 20).quality == Quality::Error && t.get(Metric::Voltage, 20).source == Source::AdapterCorrected);
    assert(t.ingest(Metric::Voltage, {12.0, Source::Adapter, Quality::Valid, 30}, 30));
    assert(t.get(Metric::Voltage, 30).quality == Quality::Valid && t.get(Metric::Voltage, 30).value == 13.0);
    assert(t.ingest(Metric::Voltage, failure(Source::Adapter, 40), 40));  // kept: the value is fresh
    assert(t.get(Metric::Voltage, 40).value == 13.0);
    assert(t.get(Metric::Voltage, 3030).quality == Quality::Stale);
}
} // namespace

int main() {
    test_failed_poll_keeps_value();
    test_unsupported_lifetime();
    test_voltage_sources();
    test_voltage_non_numeric();
    Telemetry t;
    assert(t.get(Metric::Oil, 0).quality == Quality::Missing);
    assert(t.ingest(Metric::Oil, {108, Source::Mock, Quality::Simulated, 100}, 100));
    assert(t.get(Metric::Oil, 3099).value == 108);
    assert(t.get(Metric::Oil, 3099).quality == Quality::Simulated);
    assert(t.get(Metric::Oil, 3100).quality == Quality::Stale);
    assert(!t.get(Metric::Oil, 3100).value);
    assert(!t.get(Metric::Oil, 99).value);
    assert(!t.ingest(Metric::Oil, {99, Source::Mock, Quality::Valid, 200}, 200));
    assert(!t.ingest(Metric::Oil, {99, Source::Mock, Quality::Simulated, 99}, 200));
    assert(!t.ingest(Metric::Oil, {99, Source::Mock, Quality::Simulated, 201}, 200));
    assert(!t.ingest(Metric::Oil, {std::numeric_limits<double>::quiet_NaN(), Source::Mock, Quality::Simulated, 200}, 200));
    assert(!t.ingest(Metric::Oil, {99, Source::Adapter, Quality::Valid, 200}, 200));
    assert(!t.ingest(Metric::Voltage, {-1, Source::Mock, Quality::Simulated, 200}, 200));
    assert(!t.ingest(Metric::Oil, {-274, Source::Mock, Quality::Simulated, 200}, 200));
    assert(!t.ingest(Metric::Oil, {99, Source::Mock, Quality::Unsupported, 200}, 200));
    assert(!t.ingest(Metric::Oil, {std::nullopt, Source::Mock, Quality::Simulated, 200}, 200));
    assert(t.get(Metric::Oil, 200).value == 108);
    assert(t.ingest(Metric::Voltage, {14.2, Source::Ecu, Quality::Valid, 200}, 200));
    assert(t.get(Metric::Voltage, 200).source == Source::Ecu);
    assert(t.ingest(Metric::Intake, {std::nullopt, Source::Ecu, Quality::Unsupported, 200}, 200));
    assert(t.get(Metric::Intake, 3200).quality == Quality::Unsupported);
    assert(t.ingest(Metric::Oil, {std::nullopt, Source::Mock, Quality::Error, 200}, 200));
    assert(t.get(Metric::Oil, 200).quality == Quality::Error);
    assert(!t.get(Metric::Oil, 200).value);
    assert(fahrenheit(0) == 32 && fahrenheit(100) == 212);
    t.disconnect();
    assert(t.get(Metric::Voltage, 200).quality == Quality::Missing);
    assert(t.ingest(Metric::Voltage, {14, Source::Mock, Quality::Simulated, 201}, 201));
    assert(t.get(Metric::Voltage, 201).value == 14);
    std::cout << "telemetry assertions passed\n";
}
