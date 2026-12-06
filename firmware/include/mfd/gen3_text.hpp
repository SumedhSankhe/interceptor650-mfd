#pragma once
// Gen3 face wording and glyph coverage (docs/research/mfd-hmi-gen3.md). Portable: no LVGL.
//
// Every string the gen3 telemetry and Speed and RPM screens can draw is here, so the fonts can be generated with
// exactly the glyphs they need (tools/fonts/gen3_fonts.py reads the two X-macro tables below; keep each entry on
// one line). A glyph missing from a font draws as a blank with no error, so after editing a string rerun that
// script and its test (tools/fonts/test_gen3_fonts.py).
//
// Families: L = Liberation Sans Bold (as gen2), O = Orbitron Black (the Speed and RPM digits, owner 2026-12-03).
// Fonts are named gen3_<family><size>, e.g. gen3_l56, gen3_o121.
//
// Table formats:
//   MFD_GEN3_TEXT(X)     X(identifier, family, size in px, "text")     static text
//   MFD_GEN3_DYNAMIC(X)  X(family, size in px, "characters")           characters of values formatted at run time

// Static text. Tile headers are 23 px; the Speed and RPM labels 19 px; the meter letters 23 px Orbitron.
// Navigation and Hybrid: EXIT, THEN and NEXT (the cruise view's corner label) 19 px, the bottom line's warnings 23 px and its route distance 30 px. Their distance numbers use gen2_76, the units
// 30 px, and the Hybrid tile values gen2_44 (gen2 fonts already in the image).
#define MFD_GEN3_TEXT(X) \
    X(nav_exit, L, 19, "EXIT") \
    X(nav_then, L, 19, "THEN") \
    X(nav_next, L, 19, "NEXT") \
    X(nav_call, L, 23, "Incoming call") \
    X(nav_lowbat, L, 23, "Phone battery low") \
    X(nav_nodata, L, 23, "No mobile data") \
    X(nav_reconnecting, L, 23, "Reconnecting") \
    X(nav_offline, L, 23, "Phone offline") \
    X(unit_c, L, 23, "°C") \
    X(unit_f, L, 23, "°F") \
    X(unit_v, L, 23, "V") \
    X(head_rpm, L, 23, "rpm") \
    X(head_kmh, L, 23, "km/h") \
    X(head_mph, L, 23, "mph") \
    X(head_load, L, 23, "LOAD %") \
    X(head_tps, L, 23, "TPS %") \
    X(head_map, L, 23, "MAP kPa") \
    X(head_adv, L, 23, "ADV °") \
    X(head_stft1, L, 23, "STFT 1 %") \
    X(head_stft2, L, 23, "STFT 2 %") \
    X(speed_kmh, L, 19, "KM/H") \
    X(speed_mph, L, 19, "MPH") \
    X(speed_rpm, L, 19, "RPM") \
    X(meter_d, O, 23, "D") \
    X(meter_c, O, 23, "C")

// Characters of values formatted at run time, by family and size: the clock and the navigation route distance
// remaining (30, owner 2026-12-06: the bottom line's distance moved up from 23 px), tile values (56, including the
// dash U+2014, the minus U+2212 of the trims, and the "h" of ride time), the meter voltage (19), and the Orbitron
// speed (121) and RPM (40) digits.
#define MFD_GEN3_DYNAMIC(X) \
    X(L, 30, "0123456789:-. AMPmikft") \
    X(L, 23, "0123456789. mikft—") \
    X(L, 56, "0123456789.:+h—−") \
    X(L, 19, "0123456789. V—°CF") \
    X(O, 121, "0123456789—") \
    X(O, 40, "0123456789—")

namespace mfd::gen3::text {
#define MFD_GEN3_DEFINE_TEXT(id, family, size, s) inline constexpr char id[] = s;
MFD_GEN3_TEXT(MFD_GEN3_DEFINE_TEXT)
#undef MFD_GEN3_DEFINE_TEXT
} // namespace mfd::gen3::text
