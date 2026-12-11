#pragma once
// Runtime model of every Mode 01 parameter the firmware knows how to request and decode. This is the allowlist
// of PIDs (`param_defs`) plus a store with one entry per PID: raw payload bytes, decoded fields with explicit
// units, quality, source link and acquisition time. It is separate from the four-slot Telemetry and does not
// touch it: oil, intake, voltage and RPM keep flowing through TelemetryEvent exactly as before (ADR-016 included).
// Recording is unchanged. These values live in memory and in the serial log only.
//
// Read-only. A PID is requested only if a bitmap read on this link advertises it. The table below says which
// PIDs can be decoded; it never says which ones a given ECU supports.
//
// Formulas are the standard SAE J1979 Mode 01 definitions. Numeric PIDs reuse obd::decode() (obd.hpp), which the
// shared vectors in tools/obd/values.tsv pin down against tools/ble/obd_discovery.py. Bitfield and enumerated
// PIDs keep their raw bytes, and decoded fields follow the J1979 table as published in the public "OBD-II PIDs"
// summaries. Reserved or undefined values are exposed as raw (`known` false, empty label), never given a meaning.
//
// Quality. Missing: never reported on this link. Valid: decoded, fresh. Error: a failed poll (timeout, NO DATA,
// malformed, conflicting responders). Unsupported: the PID's bitmap range was read and its bit is clear. Stale:
// derived when read, never stored.
//
// Staleness rule. A Valid or Error entry becomes Stale once its age reaches
//   max(min_stale_ms, stale_factor x interval of its tier)
// with the defaults min_stale_ms 3000, stale_factor 3 and tier intervals 1 s, 3 s, 10 s, 60 s and 5 s (status). So
// priority parameters go stale after 3 s, medium ones after 9 s, slow ones after 30 s, the once-per-link group after
// 180 s and the status word 0101 (warning light and code count) after 15 s. The tier
// intervals are those the acquisition polls at (parameter_config() in obd_acquisition.hpp keeps them in step).
// Like Telemetry, a failed poll never erases a value that is still fresh. Unsupported never ages and is cleared
// by begin_link(). A stale entry keeps its raw bytes for diagnosis, but its values must not be used.
#include "mfd/obd_decision.hpp"
#include "mfd/record_format.hpp"  // name(Quality)
#include <cstdio>

namespace mfd::obd {

// How often a parameter is polled by default. Priority: 1 s each. Medium: about 1 s each, served in turn after
// the priority group. Slow: every 10 s. Info: once per link, then every 60 s. Status: the monitor status word 0101
// (warning light and stored-code count), every 5 s, so a warning light that comes on while riding reaches the display
// within seconds rather than the info tier's 60 s (appended last so the earlier tiers keep their index).
enum class ParamTier : std::uint8_t { Priority, Medium, Slow, Info, Status };
inline constexpr unsigned param_tier_count = 5;

struct ParamDef {
    std::uint8_t pid;
    View name;
    std::uint8_t min_len, max_len;  // accepted payload bytes after the service and PID bytes
    ParamTier tier;
};
// Every Mode 01 PID the firmware can request and decode. Each also appears in wire_requests (obd.hpp).
inline constexpr ParamDef param_defs[] = {
    {0x01, "monitor_status", 4, 4, ParamTier::Status},
    {0x03, "fuel_system_status", 2, 2, ParamTier::Medium},
    {0x04, "calculated_engine_load", 1, 1, ParamTier::Medium},
    {0x05, "engine_coolant_temperature", 1, 1, ParamTier::Medium},
    {0x06, "short_term_fuel_trim_bank1", 1, 2, ParamTier::Medium},
    {0x07, "long_term_fuel_trim_bank1", 1, 2, ParamTier::Slow},
    {0x08, "short_term_fuel_trim_bank2", 1, 2, ParamTier::Medium},
    {0x09, "long_term_fuel_trim_bank2", 1, 2, ParamTier::Slow},
    {0x0B, "intake_manifold_absolute_pressure", 1, 1, ParamTier::Medium},
    {0x0C, "engine_rpm", 2, 2, ParamTier::Priority},
    {0x0D, "vehicle_speed", 1, 1, ParamTier::Medium},
    {0x0E, "timing_advance", 1, 1, ParamTier::Medium},
    {0x0F, "intake_air_temperature", 1, 1, ParamTier::Priority},
    {0x11, "throttle_position", 1, 1, ParamTier::Medium},
    {0x12, "commanded_secondary_air_status", 1, 1, ParamTier::Info},
    {0x1C, "obd_standard", 1, 1, ParamTier::Info},
    {0x1F, "run_time_since_engine_start", 2, 2, ParamTier::Slow},
    {0x21, "distance_traveled_with_mil_on", 2, 2, ParamTier::Info},
    {0x2F, "fuel_tank_level", 1, 1, ParamTier::Slow},
    {0x42, "control_module_voltage", 2, 2, ParamTier::Medium},
    {0x5C, "engine_oil_temperature", 1, 1, ParamTier::Priority},
};
inline constexpr std::size_t param_count = sizeof(param_defs) / sizeof(param_defs[0]);
inline const ParamDef *find_param(unsigned pid) {
    for (const auto &def : param_defs) if (def.pid == pid) return &def;
    return nullptr;
}

// One decoded field. `label` is the meaning of an enumerated value; empty when the value is not defined (then
// `known` is false and only `value` and the raw bytes are meaningful). Bitmask fields keep `value` as the mask.
struct Field {
    View name{};
    View unit{};
    double value = 0;
    View label{};
    bool known = true;
};
inline constexpr std::size_t max_fields = 8;
inline constexpr std::size_t max_raw = 8;
using Fields = std::array<Field, max_fields>;

namespace detail {
struct Label { unsigned value; View text; };
// 0x03: one-hot bits in J1979. 0 is "motor off".
inline constexpr Label fuel_system[] = {
    {0, "off"}, {1, "open loop, insufficient engine temperature"},
    {2, "closed loop, using oxygen sensor feedback"}, {4, "open loop, engine load or fuel cut"},
    {8, "open loop, system failure"}, {16, "closed loop, feedback system fault"}};
inline constexpr Label secondary_air[] = {
    {1, "upstream of catalytic converter"}, {2, "downstream of catalytic converter"},
    {4, "atmosphere or off"}, {8, "pump commanded on for diagnostics"}};
inline constexpr Label obd_standard[] = {
    {1, "OBD-II (California ARB)"}, {2, "OBD (Federal EPA)"}, {3, "OBD and OBD-II"}, {4, "OBD-I"},
    {5, "not OBD compliant"}, {6, "EOBD (Europe)"}, {7, "EOBD and OBD-II"}, {8, "EOBD and OBD"},
    {9, "EOBD, OBD and OBD II"}, {10, "JOBD (Japan)"}, {11, "JOBD and OBD II"}, {12, "JOBD and EOBD"},
    {13, "JOBD, EOBD and OBD II"}};
template<std::size_t N>
inline Field coded(View name, unsigned value, const Label (&table)[N]) {
    Field f{name, "code", double(value), {}, false};
    for (const auto &entry : table) if (entry.value == value) { f.label = entry.text; f.known = true; }
    return f;
}
inline Field flag(View name, bool on, View off_label, View on_label) {
    return Field{name, "flag", on ? 1.0 : 0.0, on ? on_label : off_label, true};
}
} // namespace detail

// Decode a payload into fields. Returns the number of fields, or 0 if the payload is not valid for the PID.
inline std::size_t decode_fields(unsigned pid, const std::uint8_t *raw, std::size_t n, Fields &out) {
    const ParamDef *def = find_param(pid);
    if (!def || n < def->min_len || n > def->max_len) return 0;
    switch (pid) {
    case 0x01: {
        const unsigned a = raw[0], b = raw[1];
        out[0] = detail::flag("mil", a & 0x80, "off", "on");
        out[1] = Field{"dtc_count", "count", double(a & 0x7F), {}, true};
        out[2] = Field{"ignition_type", "code", double((b >> 3) & 1), (b >> 3) & 1 ? "compression" : "spark", true};
        // Continuous monitors, bit 0 misfire, bit 1 fuel system, bit 2 components. A set bit in "supported" means
        // the ECU supports the monitor, a set bit in "incomplete" means its test is not complete.
        out[3] = Field{"continuous_monitors_supported", "bitmask", double(b & 7), {}, true};
        out[4] = Field{"continuous_monitors_incomplete", "bitmask", double((b >> 4) & 7), {}, true};
        // The meaning of each bit depends on the ignition type, so the two bytes stay raw.
        out[5] = Field{"noncontinuous_monitors_byte_c", "bitmask", double(raw[2]), {}, true};
        out[6] = Field{"noncontinuous_monitors_byte_d", "bitmask", double(raw[3]), {}, true};
        return 7;
    }
    case 0x03:
        out[0] = detail::coded("fuel_system_1_status", raw[0], detail::fuel_system);
        out[1] = detail::coded("fuel_system_2_status", raw[1], detail::fuel_system);
        return 2;
    case 0x12:
        out[0] = detail::coded("secondary_air_status", raw[0], detail::secondary_air);
        return 1;
    case 0x1C:
        out[0] = detail::coded("obd_standard", raw[0], detail::obd_standard);
        return 1;
    default: {
        char text[3 * max_raw] = {};
        constexpr char digits[] = "0123456789ABCDEF";
        std::size_t len = 0;
        for (std::size_t i = 0; i < n; ++i) {  // "AA BB", the form decode() takes
            if (i) text[len++] = ' ';
            text[len++] = digits[raw[i] >> 4];
            text[len++] = digits[raw[i] & 15];
        }
        const auto value = decode(static_cast<int>(pid), View(text, len));
        if (!value) return 0;
        out[0] = Field{def->name, value->unit, value->number, {}, true};
        return 1;
    }
    }
}

// What the state machine reports for one parameter poll. Fixed size: no decoded data travels in events.
struct ParameterEvent {
    std::uint8_t pid = 0;
    Quality quality = Quality::Missing;  // Valid, Error or Unsupported
    std::uint64_t link = 0;              // the acquisition link id
    std::uint64_t acquired_ms = 0;
    std::uint8_t raw_len = 0;            // Valid only
    std::array<std::uint8_t, max_raw> raw{};
};

struct ParameterEntry {
    const ParamDef *def = nullptr;
    Quality quality = Quality::Missing;  // as stored: never Stale
    std::uint64_t link = 0;
    std::uint64_t acquired_ms = 0;
    std::uint8_t raw_len = 0;
    std::array<std::uint8_t, max_raw> raw{};
    std::uint8_t field_count = 0;
    Fields fields{};
};

struct ParameterConfig {
    std::array<std::uint32_t, param_tier_count> interval_ms{1000, 3000, 10000, 60000, 5000};
    unsigned stale_factor = 3;
    std::uint32_t min_stale_ms = 3000;
};

class ParameterStore {
public:
    explicit ParameterStore(ParameterConfig config = {}) : cfg_(config) {
        for (std::size_t i = 0; i < param_count; ++i) entries_[i].def = &param_defs[i];
    }
    // Start a link (0: no link). Clears every entry. Events from any other link are rejected.
    void begin_link(std::uint64_t link) {
        link_ = link;
        for (auto &entry : entries_) { clear_values(entry); entry.quality = Quality::Missing; entry.link = 0; entry.acquired_ms = 0; }
    }
    std::uint64_t link() const { return link_; }

    bool apply(const ParameterEvent &event, std::uint64_t now) {
        auto *entry = mutable_entry(event.pid);
        if (!entry || !link_ || event.link != link_ || event.acquired_ms > now) return false;
        if (entry->quality != Quality::Missing && event.acquired_ms < entry->acquired_ms) return false;
        switch (event.quality) {
        case Quality::Valid: {
            // Decoded in place: a Fields array is too large for the bench task's stack.
            if (event.raw_len > max_raw || event.raw_len < entry->def->min_len || event.raw_len > entry->def->max_len)
                return false;
            const auto n = decode_fields(event.pid, event.raw.data(), event.raw_len, entry->fields);
            if (!n) { clear_values(*entry); return false; }
            entry->field_count = static_cast<std::uint8_t>(n);
            entry->raw = event.raw;
            entry->raw_len = event.raw_len;
            break;
        }
        case Quality::Error:
            if (entry->quality == Quality::Valid && !is_old(*entry, event.acquired_ms)) return true;  // keep fresh
            clear_values(*entry);
            break;
        case Quality::Unsupported:
            clear_values(*entry);
            break;
        default:
            return false;
        }
        entry->quality = event.quality;
        entry->link = event.link;
        entry->acquired_ms = event.acquired_ms;
        return true;
    }

    std::uint64_t stale_after_ms(const ParamDef &def) const {
        return std::max<std::uint64_t>(cfg_.min_stale_ms,
            std::uint64_t(cfg_.stale_factor) * cfg_.interval_ms[static_cast<unsigned>(def.tier)]);
    }
    // The quality to show now: the stored one, or Stale once the entry has aged out.
    Quality quality(const ParameterEntry &entry, std::uint64_t now) const {
        if ((entry.quality == Quality::Valid || entry.quality == Quality::Error) && is_old(entry, now))
            return Quality::Stale;
        return entry.quality;
    }
    const ParameterEntry *find(unsigned pid) const {
        for (const auto &entry : entries_) if (entry.def->pid == pid) return &entry;
        return nullptr;
    }
    std::size_t size() const { return entries_.size(); }
    const ParameterEntry &at(std::size_t i) const { return entries_.at(i); }
    const ParameterConfig &config() const { return cfg_; }

private:
    ParameterEntry *mutable_entry(unsigned pid) {
        for (auto &entry : entries_) if (entry.def->pid == pid) return &entry;
        return nullptr;
    }
    bool is_old(const ParameterEntry &entry, std::uint64_t now) const {
        return now < entry.acquired_ms || now - entry.acquired_ms >= stale_after_ms(*entry.def);
    }
    static void clear_values(ParameterEntry &entry) {
        entry.raw_len = 0;
        entry.raw = {};
        entry.field_count = 0;
    }
    ParameterConfig cfg_;
    std::array<ParameterEntry, param_count> entries_{};
    std::uint64_t link_ = 0;
};

// Grading of one reply to a Mode 01 PID request, for the store. The payload is taken only from responders whose
// bitmap on this link advertises the PID. Responders that advertise it and disagree make the poll an error.
struct ParameterReply {
    Outcome outcome = Outcome::Empty;
    bool valid = false;  // prompt, in time, no overflow
    bool have = false;   // raw holds the selected payload
    std::uint8_t raw_len = 0;
    std::array<std::uint8_t, max_raw> raw{};
};
inline ParameterReply evaluate_parameter(View cmd, View text, bool headers, ReplyFacts facts, const Support &support) {
    ParameterReply r;
    r.valid = facts.prompt && facts.timely && !facts.overflow;
    const int pid = request_pid(cmd);
    const ParamDef *def = pid >= 0 ? find_param(static_cast<unsigned>(pid)) : nullptr;
    bool positive = false, error = false, no_data = false, malformed = !def, conflict = false;
    parse_reply(cmd, text, headers, [&](Line line) {
        if (line.kind == Kind::Error) { error = true; no_data |= line.raw == "NO DATA"; return; }
        if (line.kind != Kind::Ok) {
            malformed |= line.kind == Kind::Malformed || line.kind == Kind::Negative || line.kind == Kind::Unrecognized;
            return;
        }
        positive = true;
        if (!r.valid || !def) return;
        if (support.supports(Header::from(line.header), static_cast<unsigned>(pid)) != true) return;
        std::array<std::uint8_t, max_raw> bytes{};
        std::size_t n = 0;
        View rest = line.payload;
        while (!rest.empty()) {
            const auto token = pop(rest);
            if (token.size() != 2 || n == bytes.size() || hex(token) < 0) { malformed = true; return; }
            bytes[n++] = static_cast<std::uint8_t>(hex(token));
        }
        if (n < def->min_len || n > def->max_len) { malformed = true; return; }
        if (r.have && (n != r.raw_len || bytes != r.raw)) { conflict = true; return; }
        r.have = true;
        r.raw_len = static_cast<std::uint8_t>(n);
        r.raw = bytes;
    });
    if (conflict) r.have = false;
    r.outcome = !facts.timely ? Outcome::Timeout : facts.overflow ? Outcome::Malformed : conflict ? Outcome::Malformed :
        r.have ? Outcome::Ok : positive ? Outcome::Malformed : no_data ? Outcome::NoData : error ? Outcome::Error :
        malformed ? Outcome::Malformed : Outcome::Empty;
    return r;
}

// ---- compact text for the serial log. Never allocates, always NUL terminated. ---------------------------------
namespace detail {
struct Text {
    char *p;
    std::size_t cap, n = 0;
    char *at() { return p + n; }
    std::size_t room() const { return cap > n ? cap - n : 0; }
    void done(int written) { if (written > 0) n = std::min<std::size_t>(n + std::size_t(written), cap ? cap - 1 : 0); }
};
} // namespace detail

// "pid=010C name=engine_rpm q=valid link=1 t=1234 age=120 raw=1958 engine_rpm=1622.000rpm". Returns the length.
inline std::size_t format_parameter(const ParameterStore &store, const ParameterEntry &e, std::uint64_t now,
                                    char *out, std::size_t size) {
    if (!size) return 0;
    detail::Text t{out, size};
    const Quality q = store.quality(e, now);
    t.done(std::snprintf(t.at(), t.room(), "pid=01%02X name=%.*s q=%.*s link=%llu t=%llu age=%llu raw=", unsigned(e.def->pid),
                         int(e.def->name.size()), e.def->name.data(), int(name(q).size()), name(q).data(),
                         static_cast<unsigned long long>(e.link), static_cast<unsigned long long>(e.acquired_ms),
                         static_cast<unsigned long long>(now >= e.acquired_ms ? now - e.acquired_ms : 0)));
    if (!e.raw_len) t.done(std::snprintf(t.at(), t.room(), "-"));
    for (unsigned i = 0; i < e.raw_len; ++i) t.done(std::snprintf(t.at(), t.room(), "%02X", unsigned(e.raw[i])));
    if (q == Quality::Valid) {
        for (unsigned i = 0; i < e.field_count; ++i) {
            const Field &f = e.fields[i];
            t.done(std::snprintf(t.at(), t.room(), " %.*s=%.10g%.*s", int(f.name.size()), f.name.data(), f.value,
                                 int(f.unit.size()), f.unit.data()));
            if (!f.label.empty()) t.done(std::snprintf(t.at(), t.room(), "(%.*s)", int(f.label.size()), f.label.data()));
            else if (!f.known) t.done(std::snprintf(t.at(), t.room(), "(unknown)"));
        }
    }
    if (t.cap) out[t.n < t.cap ? t.n : t.cap - 1] = '\0';
    return t.n;
}
} // namespace mfd::obd
