#pragma once
// Compact, value-owned display view of the OBD parameter store and the trouble-code store (gen2 display port).
//
// The stores (obd_parameters.hpp, obd_dtc.hpp) are several KB and are owned by mfd::Application. The snapshot
// the LVGL task copies on every render must not embed them, so Application::publish() reduces them to this
// ObdView: the six parameters the telemetry list pages show and a summary of the trouble codes. Pure logic. No
// I/O, no allocation, no time source.
//
// Parameter slots (telemetry page 2, Engine, and page 3, Fuel and ignition; docs/research/mfd-hmi-gen2.md):
//   EngineLoad 0104, ThrottlePosition 0111, ManifoldPressure 010B, IgnitionAdvance 010E,
//   ShortTermFuelTrim 0106 (bank 1), LongTermFuelTrim 0107 (bank 1).
// Each slot has a value only while its quality is Valid. The quality is the store's, with Stale derived at read
// time: Missing (never reported on this link), Valid, Stale (aged out, value withheld), Error (failed poll) or
// Unsupported (the PID's bitmap range was read and its bit is clear). An unavailable slot never shows a number.
//
// Trouble codes. A mode (stored 03, pending 07, permanent 0A) is "known" when its latest read on this link has
// status Ok or None and is not older than DtcStore::default_stale_ms. A read with status NoData, Error, Timeout
// or NotRead is unknown, and so is a stale one: a partial list from a failed read is never counted. Then
//   Present: at least one known mode lists a code (or overflowed its 32-entry capacity);
//   None:    all three modes are known and every one is empty;
//   Unknown: anything else. In particular, one unknown mode keeps "no codes" from being claimed.
// "Present" holds even when another mode is unknown: a code that was read is not hidden by an unread mode.
// Entries are ordered stored, then pending, then permanent, in the order each mode's read listed them. An
// exact duplicate (same 5-character code in the same mode, for example reported by two responders) is removed.
// The same code in two modes is two entries. `total` counts the de-duplicated entries of every known mode plus
// the codes a mode's read dropped for capacity (DtcRead::overflow); it saturates at 65535. `entries` holds the
// first `display_capacity` of them. This view describes the stores only. Whether the link or the ECU is fresh
// enough to trust it is decided in hmi.hpp.
#include "mfd/obd_dtc.hpp"
#include "mfd/obd_parameters.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

namespace mfd {

enum class ParamSlotId : std::uint8_t {
    EngineLoad, ThrottlePosition, ManifoldPressure, IgnitionAdvance, ShortTermFuelTrim, LongTermFuelTrim,
    // Appended for gen3 (docs/research/mfd-hmi-gen3.md): road speed and the bank-2 short-term trim.
    VehicleSpeed, ShortTermFuelTrim2
};
inline constexpr std::size_t param_slot_count = 8;

enum class DisplayUnit : std::uint8_t { None, Percent, Kilopascal, DegreesBeforeTdc, KilometresPerHour };
// ASCII unit text, identical to the unit strings obd::decode() produces for these PIDs.
inline std::string_view name(DisplayUnit unit) {
    constexpr std::string_view names[] = {"", "%", "kPa", "deg before TDC", "km/h"};
    return names[static_cast<unsigned>(unit)];
}

struct ParamSlotInfo {
    unsigned pid;      // Mode 01 PID
    DisplayUnit unit;  // fixed by the PID's J1979 definition
};
inline constexpr ParamSlotInfo param_slot_info[param_slot_count] = {
    {0x04, DisplayUnit::Percent},          // calculated engine load
    {0x11, DisplayUnit::Percent},          // throttle position
    {0x0B, DisplayUnit::Kilopascal},       // intake manifold absolute pressure
    {0x0E, DisplayUnit::DegreesBeforeTdc}, // timing advance
    {0x06, DisplayUnit::Percent},          // short-term fuel trim, bank 1
    {0x07, DisplayUnit::Percent},          // long-term fuel trim, bank 1
    {0x0D, DisplayUnit::KilometresPerHour}, // vehicle speed
    {0x08, DisplayUnit::Percent},          // short-term fuel trim, bank 2
};

struct ParamView {
    std::optional<double> value;   // present only when quality is Valid
    std::uint64_t acquired_ms = 0; // monotonic acquisition time of the stored reading; 0 while Missing
    Quality quality = Quality::Missing;
    DisplayUnit unit = DisplayUnit::None;
};

enum class CodesStatus : std::uint8_t { Unknown, None, Present };

// The tag is the service that listed the code: Stored (03), Pending (07) or Permanent (0A).
struct CodeEntry {
    std::array<char, 6> text{};  // "P0133", NUL terminated
    obd::DtcMode mode = obd::DtcMode::Stored;
};

struct CodesSummary {
    static constexpr std::size_t display_capacity = 3;
    CodesStatus status = CodesStatus::Unknown;
    std::uint16_t total = 0;
    std::uint8_t shown = 0;  // valid leading entries, at most display_capacity
    std::array<CodeEntry, display_capacity> entries{};
};

struct ObdView {
    std::array<ParamView, param_slot_count> params;
    CodesSummary codes;

    ObdView() {
        for (std::size_t i = 0; i < param_slot_count; ++i) params[i].unit = param_slot_info[i].unit;
    }
    const ParamView &at(ParamSlotId id) const { return params[static_cast<std::size_t>(id)]; }
};

namespace detail {
inline bool same_code(const obd::DtcCode &a, const obd::DtcCode &b) { return a.text == b.text; }

// The number of de-duplicated codes of one read, and (while `out` has room) appends them to the summary.
inline unsigned add_codes(const obd::DtcRead &read, CodesSummary &out) {
    unsigned unique = 0;
    for (unsigned i = 0; i < read.count && i < read.codes.size(); ++i) {
        bool duplicate = false;
        for (unsigned j = 0; j < i && !duplicate; ++j) duplicate = same_code(read.codes[j], read.codes[i]);
        if (duplicate) continue;
        ++unique;
        if (out.shown < out.entries.size()) {
            auto &entry = out.entries[out.shown++];
            entry.text = read.codes[i].text;
            entry.text.back() = '\0';
            entry.mode = read.mode;
        }
    }
    return unique;
}
} // namespace detail

inline CodesSummary make_codes_summary(const obd::DtcStore &store, std::uint64_t now) {
    CodesSummary out;
    unsigned total = 0;
    bool present = false, all_known_none = true;
    for (unsigned m = 0; m < obd::dtc_mode_count; ++m) {
        const auto mode = static_cast<obd::DtcMode>(m);
        const auto &read = store.list(mode);
        const bool fresh = !store.stale(mode, now, obd::DtcStore::default_stale_ms);
        const bool ok = fresh && read.status == obd::DtcStatus::Ok;
        const bool none = fresh && read.status == obd::DtcStatus::None;
        if (!ok) {
            all_known_none = all_known_none && none;
            continue;
        }
        all_known_none = false;
        present = present || read.count > 0 || read.overflow > 0;
        total += detail::add_codes(read, out) + read.overflow;
    }
    out.status = present ? CodesStatus::Present : all_known_none ? CodesStatus::None : CodesStatus::Unknown;
    out.total = static_cast<std::uint16_t>(total > 65535u ? 65535u : total);
    return out;
}

// Either store may be null (OBD not enabled): every slot is then Missing and the codes are Unknown.
inline ObdView make_obd_view(const obd::ParameterStore *params, const obd::DtcStore *dtcs, std::uint64_t now) {
    ObdView view;
    if (params) {
        for (std::size_t i = 0; i < param_slot_count; ++i) {
            const auto *entry = params->find(param_slot_info[i].pid);
            if (!entry) continue;
            auto &slot = view.params[i];
            slot.quality = params->quality(*entry, now);
            if (slot.quality != Quality::Missing) slot.acquired_ms = entry->acquired_ms;
            if (slot.quality == Quality::Valid && entry->field_count >= 1 && std::isfinite(entry->fields[0].value))
                slot.value = entry->fields[0].value;
            else if (slot.quality == Quality::Valid)
                slot.quality = Quality::Error;  // a decode that left no usable number is not a valid reading
        }
    }
    if (dtcs) view.codes = make_codes_summary(*dtcs, now);
    return view;
}
} // namespace mfd
