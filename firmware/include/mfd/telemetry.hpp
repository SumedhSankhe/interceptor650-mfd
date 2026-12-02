#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace mfd {
enum class Metric { Oil, Intake, Voltage, Rpm };
// AdapterCorrected is the displayed adapter voltage (ADR-016): raw ATRV plus a fixed offset. The raw reading
// keeps Source::Adapter. Values are appended so existing numeric values do not change.
enum class Source { None, Mock, Ecu, Adapter, Battery, AdapterCorrected };
enum class Quality { Missing, Valid, Simulated, Unsupported, Error, Stale };
struct Reading {
    std::optional<double> value;
    Source source = Source::None;
    Quality quality = Quality::Missing;
    std::uint64_t acquired_ms = 0;
};
using TelemetryReadings = std::array<Reading, 4>;

// One reading handed to the application. It lives here, not in application.hpp, so that obd.hpp (which the
// OBD stores include) needs no application types and application.hpp can own those stores without a cycle.
struct TelemetryEvent {
    Metric metric;
    Reading reading;
    std::uint64_t ecu_link;
};

// Reading rules.
//  Age: a numeric reading becomes Stale (no value) once stale_ms have passed since acquisition.
//  Failed polls: an Error reading from a live source (Ecu, Adapter, Battery) never erases a numeric reading
//    that is still fresh. The value ages out on its own at stale_ms unless a fresh Valid reading arrives. With
//    no fresh value the Error is stored, and it also ages to Stale after stale_ms, so a source that stops
//    reporting cannot show Error forever. Mock Error readings replace the slot, as before.
//  Unsupported: a capability fact for one ECU link. It does not age, because nothing polls an unsupported PID
//    and no later reading would replace it. It is cleared by disconnect_ecu() and disconnect(), and a new link
//    rediscovers support.
//  Voltage has independent sources that never overwrite each other: the main slot (Ecu 0142, Battery, Mock)
//    and the adapter slot (raw ATRV). The displayed Voltage reading is the fresh numeric main slot, else the
//    adapter reading corrected by adapter_voltage_correction_v (Source::AdapterCorrected), else the more
//    informative non-numeric state (the adapter's if it ever reported, otherwise the main slot's).
//    The raw adapter reading stays available from adapter_voltage_raw(), and recorded() stores it.
class Telemetry {
public:
    static constexpr std::uint64_t stale_ms = 3000;
    // ADR-016 (owner decision, 2026-12-02): displayed adapter voltage = raw ATRV + this offset.
    // This is the only place the correction is applied.
    static constexpr double adapter_voltage_correction_v = 1.0;

    bool ingest(Metric metric, Reading reading, std::uint64_t now) {
        auto &slot = slot_for(metric, reading.source);
        if (reading.acquired_ms > now || reading.acquired_ms < slot.acquired_ms ||
            reading.quality == Quality::Stale || reading.quality == Quality::Missing) return false;
        const bool numeric = reading.quality == Quality::Valid || reading.quality == Quality::Simulated;
        if (numeric != reading.value.has_value()) return false;
        if (numeric && (!std::isfinite(*reading.value) || reading.source == Source::None ||
            reading.source == Source::AdapterCorrected ||
            ((reading.source == Source::Mock) != (reading.quality == Quality::Simulated)))) return false;
        if (metric != Metric::Voltage && numeric && reading.source != Source::Mock && reading.source != Source::Ecu) return false;
        if (numeric && *reading.value < ((metric == Metric::Voltage || metric == Metric::Rpm) ? 0.0 : -273.15)) return false;
        if (reading.quality == Quality::Error && live(reading.source) && slot.value &&
            now - slot.acquired_ms < stale_ms) return true;
        slot = reading;
        return true;
    }
    Reading get(Metric metric, std::uint64_t now) const {
        const auto main = aged(readings_.at(static_cast<unsigned>(metric)), now);
        if (metric != Metric::Voltage) return main;
        auto adapter = aged(adapter_, now);
        if (adapter.source != Source::None) adapter.source = Source::AdapterCorrected;
        if (adapter.value) *adapter.value += adapter_voltage_correction_v;
        if (main.value) return main;
        if (adapter.value) return adapter;
        return adapter.quality != Quality::Missing ? adapter : main;
    }
    // Raw ATRV as received (Source::Adapter), aged like any other reading.
    Reading adapter_voltage_raw(std::uint64_t now) const { return aged(adapter_, now); }
    TelemetryReadings snapshot(std::uint64_t now) const {
        return {get(Metric::Oil, now), get(Metric::Intake, now), get(Metric::Voltage, now), get(Metric::Rpm, now)};
    }
    // What a recording stores: the snapshot, except that a corrected adapter voltage is replaced by the raw
    // ATRV reading (Source::Adapter). The ADR-016 correction is display-only, so recordings keep the measurement
    // and the ride format is unchanged.
    TelemetryReadings recorded(std::uint64_t now) const {
        auto readings = snapshot(now);
        auto &voltage = readings[static_cast<unsigned>(Metric::Voltage)];
        if (voltage.source == Source::AdapterCorrected) voltage = adapter_voltage_raw(now);
        return readings;
    }

    // The ECU link ended. The adapter may still be linked, so its voltage stays. A direct battery measurement
    // is independent of the ECU and stays. Everything else, including Unsupported, is cleared.
    void disconnect_ecu() {
        const auto voltage = readings_[static_cast<unsigned>(Metric::Voltage)];
        readings_ = {};
        if (voltage.source == Source::Battery) readings_[static_cast<unsigned>(Metric::Voltage)] = voltage;
    }
    void disconnect() { readings_ = {}; adapter_ = {}; }
private:
    static bool live(Source source) {
        return source == Source::Ecu || source == Source::Adapter || source == Source::Battery;
    }
    static Reading aged(Reading r, std::uint64_t now) {
        const bool old = now < r.acquired_ms || now - r.acquired_ms >= stale_ms;
        if (old && r.value) {
            r.value.reset();
            r.quality = Quality::Stale;
        } else if (old && r.quality == Quality::Error) {
            r.quality = Quality::Stale;
        }
        return r;
    }
    Reading &slot_for(Metric metric, Source source) {
        return metric == Metric::Voltage && source == Source::Adapter ? adapter_
                                                                        : readings_.at(static_cast<unsigned>(metric));
    }
    TelemetryReadings readings_{};
    Reading adapter_{};
};
inline double fahrenheit(double celsius) { return celsius * 1.8 + 32.0; }
} // namespace mfd
