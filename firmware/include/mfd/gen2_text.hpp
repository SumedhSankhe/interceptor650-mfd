#pragma once
// Gen2 face wording and glyph coverage (docs/research/mfd-hmi-gen2.md). Portable: no LVGL.
//
// ALL WORDING HERE IS PLACEHOLDER. The owner intends to redo every label (record, "Proposals awaiting a
// decision"), so every string the face can draw is in this one file. The embedded fonts carry only the glyphs
// these strings and the formatted values need (tools/fonts/gen2_fonts.py reads the four X-macro tables below),
// so editing a string may need new glyphs: rerun that script, which prints the commands, and check coverage
// with tools/fonts/test_gen2_fonts.py. A glyph missing from a font draws as a blank, with no error.
//
// Table formats (the script parses them with a regular expression, so keep each entry on one line):
//   MFD_GEN2_TEXT(X)       X(identifier, font size in px, "text")            one font size
//   MFD_GEN2_STATUS(X)     X(identifier, "text")                             sizes 23 (exception slot) and 17 (note)
//   MFD_GEN2_CAPTIONS(X)   X(identifier, "text")                             sizes 24 (Navigation) and 21 (Hybrid)
//   MFD_GEN2_NAV_STATES(X) X(identifier, "headline", "reason")               headline 42 and 38, reason 23 and 21
//   MFD_GEN2_DYNAMIC(X)    X(font size in px, "characters")                  characters of values formatted at run time
#include "mfd/hmi.hpp"
#include "mfd/navigation.hpp"
#include "mfd/obd_dtc.hpp"
#include <cstddef>

namespace mfd::gen2 {

// Static labels. Sizes follow the record's Layout table.
#define MFD_GEN2_TEXT(X) \
    X(oil_label_c, 22, "OIL °C") \
    X(oil_label_f, 22, "OIL °F") \
    X(title_engine, 22, "ENGINE") \
    X(title_fuel, 22, "FUEL · IGNITION") \
    X(title_codes, 22, "TROUBLE CODES") \
    X(col_intake, 19, "INTAKE") \
    X(col_oil, 19, "OIL") \
    X(col_battery, 19, "BATTERY") \
    X(row_load, 21, "LOAD") \
    X(row_throttle, 21, "THROTTLE") \
    X(row_map, 21, "MAP") \
    X(row_ign_adv, 21, "IGN ADV") \
    X(row_trim_short, 21, "TRIM SHORT") \
    X(row_trim_long, 21, "TRIM LONG") \
    X(code_stored, 21, "STORED") \
    X(code_pending, 21, "PENDING") \
    X(code_permanent, 21, "PERMANENT") \
    X(codes_more_before, 21, "AND") \
    X(codes_more_after, 21, "MORE") \
    X(note_no_link, 17, "NO LINK") \
    X(note_stale, 17, "STALE") \
    X(chip_oil_hot, 24, "OIL HOT") \
    X(pill_one, 16, "CODE") \
    X(pill_many, 16, "CODES") \
    X(mock_nav, 14, "MOCK NAV") \
    X(bench_vgate, 14, "VGATE BENCH") \
    X(bench_vgate_cts, 14, "VGATE+CTS BENCH") \
    X(bench_obd, 14, "OBD BENCH")

// Exception-slot words (hmi.hpp ExceptionState). Drawn at 23 px in a slot and at 17 px as a note.
#define MFD_GEN2_STATUS(X) \
    X(status_no_adapter, "NO ADAPTER") \
    X(status_ecu_stale, "ECU STALE") \
    X(status_engine_off, "ENGINE OFF") \
    X(status_unsupported, "UNSUPPORTED")

// Maneuver captions, one per navigation.hpp Maneuver in enum order. The roundabout exit is appended as
// "<caption>, exit N".
#define MFD_GEN2_CAPTIONS(X) \
    X(cap_unknown, "Unknown") \
    X(cap_straight, "Straight ahead") \
    X(cap_left, "Turn left") \
    X(cap_right, "Turn right") \
    X(cap_uturn, "U-turn") \
    X(cap_roundabout, "Roundabout") \
    X(cap_slight_left, "Slight left") \
    X(cap_slight_right, "Slight right") \
    X(cap_keep_left, "Keep left") \
    X(cap_keep_right, "Keep right") \
    X(cap_sharp_left, "Sharp left") \
    X(cap_sharp_right, "Sharp right") \
    X(cap_uturn_cw, "U-turn") \
    X(cap_uturn_ccw, "U-turn") \
    X(cap_roundabout_cw, "Roundabout") \
    X(cap_roundabout_ccw, "Roundabout") \
    X(cap_merge_left, "Merge left") \
    X(cap_merge_right, "Merge right") \
    X(cap_exit_left, "Exit left") \
    X(cap_exit_right, "Exit right")
#define MFD_GEN2_EXIT_WORD "exit"

// When there is no active guidance: headline and reason, one pair per navigation.hpp NavState in enum order
// (Idle, Active, Rerouting, Arrived, Unavailable, Disconnected, Stale). Active draws an arrow instead.
#define MFD_GEN2_NAV_STATES(X) \
    X(nav_idle, "No guidance", "No active route") \
    X(nav_active, "", "") \
    X(nav_rerouting, "Rerouting", "Waiting for new route") \
    X(nav_arrived, "Arrived", "Destination reached") \
    X(nav_unavailable, "No guidance", "Route unavailable") \
    X(nav_disconnected, "Phone offline", "Navigation unavailable") \
    X(nav_stale, "No guidance", "Guidance expired")

// Characters of values the face formats at run time, by font size. Digits and punctuation of numbers, units,
// the dash for an unavailable reading (U+2014, as display_value() returns), the minus (U+2212) the trims use, and
// the trouble-code alphabet at 44 px.
#define MFD_GEN2_DYNAMIC(X) \
    X(132, "0123456789-—") \
    X(76, "0123456789. mkfti—") \
    X(62, "0123456789. mkfti—") \
    X(44, "0123456789.-−+%°—  CFVkPa PCBU ABCDEF") \
    X(30, "0123456789:- AMP") \
    X(24, "0123456789-°CF ") \
    X(21, " 0123456789") \
    X(16, " 0123456789")

namespace text {
#define MFD_GEN2_DEFINE_TEXT(id, size, s) inline constexpr char id[] = s;
MFD_GEN2_TEXT(MFD_GEN2_DEFINE_TEXT)
#undef MFD_GEN2_DEFINE_TEXT
#define MFD_GEN2_DEFINE_STATUS(id, s) inline constexpr char id[] = s;
MFD_GEN2_STATUS(MFD_GEN2_DEFINE_STATUS)
MFD_GEN2_CAPTIONS(MFD_GEN2_DEFINE_STATUS)
#undef MFD_GEN2_DEFINE_STATUS
#define MFD_GEN2_DEFINE_NAV(id, headline, reason) inline constexpr char id##_headline[] = headline; inline constexpr char id##_reason[] = reason;
MFD_GEN2_NAV_STATES(MFD_GEN2_DEFINE_NAV)
#undef MFD_GEN2_DEFINE_NAV
inline constexpr char exit_word[] = MFD_GEN2_EXIT_WORD;
} // namespace text

// The placeholder word for one exception-slot state; empty for ExceptionState::None and OilHotChip (the chip is
// drawn with its own text).
inline const char *status_text(hmi::ExceptionState state) {
    switch (state) {
    case hmi::ExceptionState::NoAdapter: return text::status_no_adapter;
    case hmi::ExceptionState::EcuStale: return text::status_ecu_stale;
    case hmi::ExceptionState::EngineOff: return text::status_engine_off;
    case hmi::ExceptionState::Unsupported: return text::status_unsupported;
    case hmi::ExceptionState::None:
    case hmi::ExceptionState::OilHotChip: break;
    }
    return "";
}

inline const char *maneuver_caption(Maneuver maneuver) {
    static constexpr const char *captions[] = {
#define MFD_GEN2_CAPTION_ENTRY(id, s) text::id,
        MFD_GEN2_CAPTIONS(MFD_GEN2_CAPTION_ENTRY)
#undef MFD_GEN2_CAPTION_ENTRY
    };
    const auto index = static_cast<std::size_t>(maneuver);
    return index < sizeof(captions) / sizeof(captions[0]) ? captions[index] : captions[0];
}

inline const char *nav_headline(NavState state) {
    static constexpr const char *headlines[] = {
#define MFD_GEN2_NAV_ENTRY(id, headline, reason) text::id##_headline,
        MFD_GEN2_NAV_STATES(MFD_GEN2_NAV_ENTRY)
#undef MFD_GEN2_NAV_ENTRY
    };
    const auto index = static_cast<std::size_t>(state);
    return index < sizeof(headlines) / sizeof(headlines[0]) ? headlines[index] : headlines[0];
}

inline const char *nav_reason(NavState state) {
    static constexpr const char *reasons[] = {
#define MFD_GEN2_NAV_ENTRY(id, headline, reason) text::id##_reason,
        MFD_GEN2_NAV_STATES(MFD_GEN2_NAV_ENTRY)
#undef MFD_GEN2_NAV_ENTRY
    };
    const auto index = static_cast<std::size_t>(state);
    return index < sizeof(reasons) / sizeof(reasons[0]) ? reasons[index] : reasons[0];
}

// The placeholder label of a trouble code's mode (the service that listed it).
inline const char *code_mode_text(obd::DtcMode mode) {
    switch (mode) {
    case obd::DtcMode::Stored: return text::code_stored;
    case obd::DtcMode::Pending: return text::code_pending;
    case obd::DtcMode::Permanent: return text::code_permanent;
    }
    return text::code_stored;
}
} // namespace mfd::gen2
