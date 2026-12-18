#pragma once
// Bike status for the gen3 face and the ride log: the warning light (MIL) and stored-code count from 0101, the fuel
// system loop from 0103 and the trouble-code list (Modes 03, 07, 0A). Pure logic: no LVGL, no I/O, no clock.
//
// Sources, all read-only standard OBD polling (obd_acquisition.hpp): 0101 every 5 s, 0103 in the medium tier, codes
// once per link, every 60 s and at once when 0101 changes. The view (obd_view.hpp) carries each with its quality.
//
// Warning light. One of three lamps:
//   On       a fresh, valid 0101 with bit 7 of byte A set; `count` is bits 0-6 (the stored-code count).
//   Off      a fresh, valid 0101 with bit 7 clear. The face draws nothing (a dark lamp).
//   Unknown  anything else, with the reason in `why`: no engine data (adapter down or ECU silent, hmi.hpp), not read
//            yet on this link (Missing), Stale (older than 15 s), Error (failed poll) or Unsupported. The face draws
//            the lamp dimmed with a dash, never as off. A stale value is never shown as valid.
//
// Fuel system loop (fuel system 1, byte A of 0103; byte B is logged only). SAE J1979 defines single-bit values:
//   00 motor off (in the public summaries; not in every decoder), 01 open loop, insufficient engine temperature,
//   02 closed loop, 04 open loop, engine load or fuel cut, 08 open loop, system failure, 10 closed loop, feedback
//   fault. Every other value is Undefined: shown as such with its raw byte, never mapped to the nearest meaning, EXCEPT
//   the three the bike sends, which have their own text as INFERENCES (nothing public defines them; a search found no
//   source). Measured on the 2026-12-12 night ride (docs/verification/rides/ride-2026-12-12.md; ride log LOG00074) and the
//   earlier rides, byte A of 0103:
//     44  throttle closed, engine braking (low bits 04 = decel/load, plus 40). Inferred.
//     21  the first 10 to 15 s after ANY start, hot or cold (oil 19 C and 105 C both seen), so not "cold". Inferred.
//     65  key on, engine off. Inferred.
//   20 and 40 appeared once or twice in transitions and stay undefined (raw byte shown).
//
// Trouble codes. The face shows codes only while CodesSummary says Present and the ECU data is trusted
// (hmi::Derived::codes_known); the Codes page lists up to three with their service. "No codes" (every service read
// and empty) is CodesStatus::None, which is not NotRead, NoData, Error or Timeout; those stay Unknown in the view
// and are told apart in the log line below.
#include "mfd/gen3_text.hpp"
#include "mfd/hmi.hpp"
#include "mfd/obd_view.hpp"
#include <cstdio>
#include <optional>
#include <string>

namespace mfd::status {

enum class Why : std::uint8_t { None, NoEngineData, NotRead, Stale, Error, Unsupported };
inline std::string_view name(Why why) {
    constexpr std::string_view names[] = {"none", "no_engine_data", "not_read", "stale", "error", "unsupported"};
    return names[static_cast<unsigned>(why)];
}
inline Why why_from(Quality q) {
    switch (q) {
    case Quality::Missing: return Why::NotRead;
    case Quality::Stale: return Why::Stale;
    case Quality::Unsupported: return Why::Unsupported;
    case Quality::Valid: case Quality::Simulated: return Why::None;
    case Quality::Error: break;
    }
    return Why::Error;
}

// The inputs that decide whether ECU-sourced status can be trusted at all (hmi::Derived carries both).
struct Link {
    bool adapter_linked = false;
    bool ecu_stale = false;
};
inline Link link_of(const hmi::Derived &d) { return Link{d.adapter_linked, d.ecu_stale}; }
inline bool engine_data_lost(const Link &l) { return !l.adapter_linked || l.ecu_stale; }

// ---- Warning light --------------------------------------------------------------------------------------------
enum class Lamp : std::uint8_t { Off, On, Unknown };
inline std::string_view name(Lamp lamp) {
    constexpr std::string_view names[] = {"off", "on", "unknown"};
    return names[static_cast<unsigned>(lamp)];
}
struct LampView {
    Lamp lamp = Lamp::Unknown;
    Why why = Why::NotRead;
    std::optional<unsigned> count;  // the stored-code count of 0101, only with On or Off
};
inline LampView lamp_view(const MonitorView &m, const Link &link) {
    LampView v;
    if (engine_data_lost(link)) { v.why = Why::NoEngineData; return v; }
    v.why = why_from(m.quality);
    if (m.quality != Quality::Valid) return v;
    v.lamp = m.mil ? Lamp::On : Lamp::Off;
    v.count = m.dtc_count;
    return v;
}

// ---- Fuel system loop -------------------------------------------------------------------------------------------
// Decel, Start and KeyOn are the bike's own undefined values 44, 21 and 65, named by INFERENCE from the 2026-12-12 ride.
enum class Loop : std::uint8_t { Unavailable, MotorOff, OpenCold, Closed, OpenLoad, OpenFault, ClosedFault, Undefined, Decel, Start, KeyOn };
inline std::string_view name(Loop loop) {
    constexpr std::string_view names[] = {"unavailable", "motor_off", "open_cold", "closed", "open_load",
                                          "open_fault", "closed_fault", "undefined", "decel", "start", "key_on"};
    return names[static_cast<unsigned>(loop)];
}
inline Loop classify_fuel_system(std::uint8_t raw) {
    switch (raw) {
    case 0x00: return Loop::MotorOff;
    case 0x01: return Loop::OpenCold;
    case 0x02: return Loop::Closed;
    case 0x04: return Loop::OpenLoad;
    case 0x08: return Loop::OpenFault;
    case 0x10: return Loop::ClosedFault;
    case 0x44: return Loop::Decel;   // inferred: throttle closed, engine braking
    case 0x21: return Loop::Start;   // inferred: the first 10 to 15 s after any start
    case 0x65: return Loop::KeyOn;   // inferred: key on, engine off
    default: return Loop::Undefined;
    }
}
struct LoopView {
    Loop loop = Loop::Unavailable;
    Why why = Why::NotRead;
    std::uint8_t raw = 0;  // fuel system 1, meaningful unless Unavailable
};
inline LoopView loop_view(const FuelSystemView &f, const Link &link) {
    LoopView v;
    if (engine_data_lost(link)) { v.why = Why::NoEngineData; return v; }
    v.why = why_from(f.quality);
    if (f.quality != Quality::Valid) return v;
    v.raw = f.system1;
    v.loop = classify_fuel_system(f.system1);
    return v;
}
// The two J1979 fault values: drawn in the alert colour.
inline bool loop_fault(Loop loop) { return loop == Loop::OpenFault || loop == Loop::ClosedFault; }

// The loop line of the face, from the label table in gen3_text.hpp.
inline std::string loop_text(const LoopView &v) {
    namespace t = gen3::text;
    switch (v.loop) {
    case Loop::Unavailable: return t::loop_unavailable;
    case Loop::MotorOff: return t::loop_off;
    case Loop::OpenCold: return t::loop_open_cold;
    case Loop::Closed: return t::loop_closed;
    case Loop::OpenLoad: return t::loop_open_load;
    case Loop::OpenFault: return t::loop_open_fault;
    case Loop::ClosedFault: return t::loop_closed_fault;
    case Loop::Decel: return t::loop_decel;
    case Loop::Start: return t::loop_start;
    case Loop::KeyOn: return t::loop_key_on;
    case Loop::Undefined: break;
    }
    char hex[4];
    std::snprintf(hex, sizeof hex, "%02X", unsigned(v.raw));
    return std::string(t::loop_undefined) + " " + hex;
}

// The text after the lamp icon: the stored-code count when the lamp is on and the count is not zero, a dash when the
// lamp is unknown, nothing otherwise.
inline std::string lamp_text(const LampView &v) {
    if (v.lamp == Lamp::Unknown) return "—";
    if (v.lamp == Lamp::On && v.count && *v.count) return std::to_string(*v.count);
    return {};
}

// ---- Codes page -----------------------------------------------------------------------------------------------------
struct CodesPage {
    bool show = false;          // codes are present and trusted
    unsigned rows = 0;          // entries to list, at most CodesSummary::display_capacity
    std::array<std::string, CodesSummary::display_capacity> code{};
    std::array<const char *, CodesSummary::display_capacity> service{};
    unsigned more = 0;          // codes not listed ("+N MORE"), zero for none
};
inline const char *service_text(obd::DtcMode mode) {
    switch (mode) {
    case obd::DtcMode::Stored: return gen3::text::codes_stored;
    case obd::DtcMode::Pending: return gen3::text::codes_pending;
    case obd::DtcMode::Permanent: break;
    }
    return gen3::text::codes_permanent;
}
inline CodesPage codes_page(const CodesSummary &c, bool codes_known) {
    CodesPage p;
    p.show = codes_known && c.status == CodesStatus::Present;
    if (!p.show) return p;
    p.rows = std::min<unsigned>(c.shown, CodesSummary::display_capacity);
    for (unsigned i = 0; i < p.rows; ++i) {
        p.code[i] = c.entries[i].text.data();
        p.service[i] = service_text(c.entries[i].mode);
    }
    p.more = c.total > p.rows ? c.total - p.rows : 0;
    return p;
}
inline std::string more_text(unsigned more) { return "+" + std::to_string(more) + " " + gen3::text::codes_more; }

// ---- Ride log line --------------------------------------------------------------------------------------------
// "mil=on why=none count=2 mil_q=valid loop=undefined loop_why=none loop_raw=2100 loop_q=valid codes=present
//  total=2 list=P0133/stored,P0171/pending". The SD log carries it whenever it changes (obd_bench.cpp). Raw bytes and
// both qualities are kept so a reader can tell "not read" from "stale" from "error" from "no codes".
inline std::size_t format_status(const ObdView &v, const Link &link, char *out, std::size_t size) {
    if (!size) return 0;
    const auto lamp = lamp_view(v.monitor, link);
    const auto loop = loop_view(v.fuel, link);
    const auto codes = v.codes.status == CodesStatus::Present ? "present" : v.codes.status == CodesStatus::None ? "none" : "unknown";
    int n = std::snprintf(out, size,
                          "mil=%.*s why=%.*s count=%s mil_q=%.*s loop=%.*s loop_why=%.*s loop_raw=%02X%02X loop_q=%.*s "
                          "codes=%s total=%u list=",
                          int(name(lamp.lamp).size()), name(lamp.lamp).data(), int(name(lamp.why).size()), name(lamp.why).data(),
                          lamp.count ? std::to_string(*lamp.count).c_str() : "-",
                          int(name(v.monitor.quality).size()), name(v.monitor.quality).data(),
                          int(name(loop.loop).size()), name(loop.loop).data(), int(name(loop.why).size()), name(loop.why).data(),
                          unsigned(v.fuel.system1), unsigned(v.fuel.system2),
                          int(name(v.fuel.quality).size()), name(v.fuel.quality).data(), codes, unsigned(v.codes.total));
    std::size_t used = n < 0 ? 0 : std::min<std::size_t>(std::size_t(n), size - 1);
    auto put = [&](const char *s) { for (; *s && used + 1 < size; ++s) out[used++] = *s; };
    if (!v.codes.shown) put("-");
    for (unsigned i = 0; i < v.codes.shown; ++i) {
        if (i) put(",");
        put(v.codes.entries[i].text.data());
        put("/");
        put(obd::name(v.codes.entries[i].mode).data());
    }
    out[used] = '\0';
    return used;
}
} // namespace mfd::status
