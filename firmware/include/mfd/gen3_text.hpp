#pragma once
// Gen3 face wording and glyph coverage (docs/research/mfd-hmi-gen3.md). Portable: no LVGL.
//
// Every string the gen3 telemetry and Speed and RPM screens can draw is here, so the fonts can be generated with
// exactly the glyphs they need (tools/fonts/gen3_fonts.py reads the two X-macro tables below; keep each entry on
// one line). A glyph missing from a font draws as a blank with no error, so after editing a string rerun that
// script and its test (tools/fonts/test_gen3_fonts.py).
//
// Families: L = Liberation Sans Bold, O = Orbitron Black (the Speed and RPM digits, owner 2026-12-03). Every screen
// uses these two families and no stock LVGL font is in the image (owner, 2026-12-13). Fonts are named
// gen3_<family><size>, e.g. gen3_l56, gen3_o121.
//
// Table formats:
//   MFD_GEN3_TEXT(X)     X(identifier, family, size in px, "text")     static text
//   MFD_GEN3_DYNAMIC(X)  X(family, size in px, "characters")           characters of values formatted at run time

// Bike status (warning light, fuel system loop, trouble codes; mfd/bike_status.hpp): every word it can draw is the
// loop_* and codes_* entries below. PLACEHOLDER wording: the owner will redo all labels, so change them here only.
// The loop line is 19 px; an undefined fuel system value is drawn as loop_undefined, a space and the raw byte in hex.
// The Codes page draws each code at 56 px with its service (codes_*) at 19 px under it, and "+N MORE" at 23 px.
//
// Static text. Tile headers are 23 px; the Speed and RPM labels 19 px; the meter letters 23 px Orbitron.
// Navigation and Hybrid: EXIT, THEN and NEXT (the cruise view's corner label) 19 px, the bottom line's route distance 30 px (its phone states are icons only, owner 2026-12-06). Their distance numbers use the 76 px font (the units
// 30 px) and the Hybrid tile values the 44 px font, both below.
#define MFD_GEN3_TEXT(X) \
    X(nav_exit, L, 19, "EXIT") \
    X(nav_then, L, 19, "THEN") \
    X(nav_next, L, 19, "NEXT") \
    X(nav_call, L, 23, "Incoming call") \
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
    X(meter_c, O, 23, "C") \
    X(loop_off, L, 19, "LOOP OFF") \
    X(loop_open_cold, L, 19, "OPEN LOOP COLD") \
    X(loop_closed, L, 19, "CLOSED LOOP") \
    X(loop_open_load, L, 19, "OPEN LOOP LOAD") \
    X(loop_open_fault, L, 19, "OPEN LOOP FAULT") \
    X(loop_closed_fault, L, 19, "CLOSED LOOP FAULT") \
    X(loop_decel, L, 19, "LOOP DECEL") \
    X(loop_start, L, 19, "LOOP START") \
    X(loop_key_on, L, 19, "LOOP STOPPED") \
    X(loop_undefined, L, 19, "LOOP ?") \
    X(loop_unavailable, L, 19, "LOOP —") \
    X(codes_stored, L, 19, "STORED") \
    X(codes_pending, L, 19, "PENDING") \
    X(codes_permanent, L, 19, "PERMANENT") \
    X(codes_more, L, 23, "MORE")

// Characters of values formatted at run time, by family and size: the clock and the navigation route distance
// remaining (30, owner 2026-12-06: the bottom line's distance moved up from 23 px), tile values (64, owner
// 2026-12-13: digits and the dash U+2014, the minus U+2212 of the trims and the "h" of ride time; tiles never show
// trouble-code letters, so the 56 px font had them for nothing), the trouble codes
// on the Codes page (56: digits, P, U and hex A-F, so C and B), the 23 px status texts (the warning-light count and
// "+N" of more codes), the 19 px loop line's undefined byte in hex (the "?" is in the static text), the meter voltage (19), and the Orbitron
// speed (121) and RPM (40) digits.
//
// Sizes that were gen2 fonts before gen2 was dropped (2026-12-13), at the same pixel sizes and with the glyph sets they
// had: 76 (the Navigation and Hybrid distance, the roundabout exit number), 44 (the Hybrid oil and battery values and the
// Hybrid roundabout exit), 42 (the no-route headline), 14 (the bench label) and, merged into 23 below, the no-route
// reason text (the letters of nav_reason in gen2_text.hpp, a space included).
#define MFD_GEN3_DYNAMIC(X) \
    X(L, 14, " +ABCDEGHKMNOSTV") \
    X(L, 30, "0123456789:-. AMPmikft") \
    X(L, 42, " ANPRacdefghilnortuv") \
    X(L, 44, " %+-.0123456789ABCDEFPUVak°—−") \
    X(L, 76, " .0123456789fikmt—") \
    X(L, 23, " ACDEFGILNOPRSTUWabcdefghilnoprstuvwx") \
    X(L, 23, "0123456789. mikft—+") \
    X(L, 64, "0123456789.:+h—−") \
    X(L, 28, "°") \
    X(L, 56, "0123456789ABCDEFPU") \
    X(L, 19, "0123456789. V—°CFABCDEF") \
    X(O, 121, "0123456789—") \
    X(O, 40, "0123456789—")

// The IMU radar's peak numbers (mfd/radar_state.hpp, owner 2026-12-13) are drawn at 28 px: digits, the point and "g" are ASCII,
// and the degree sign of the lean peaks is the one glyph added to that size above.
//
// Sizes that draw printable ASCII (U+0020..U+007E) whole: the maintenance screen and its hint (22 and 16 px; its text is
// built at run time and is ASCII), the phone alert sender names (28 and 32 px; the ANCS client cleans them to printable
// ASCII, phone_alert_text.h) and, at 16 px, the missed-call badge count. The 16 px font is also the LVGL default font.
//
// 40 px is the identifier scanner's banner (scanner.cpp, local-only `scanner` variant): gen3_l40.c is compiled only into that image.
#define MFD_GEN3_ASCII(X) \
    X(L, 16) \
    X(L, 22) \
    X(L, 28) \
    X(L, 32) \
    X(L, 40)

namespace mfd::gen3::text {
#define MFD_GEN3_DEFINE_TEXT(id, family, size, s) inline constexpr char id[] = s;
MFD_GEN3_TEXT(MFD_GEN3_DEFINE_TEXT)
#undef MFD_GEN3_DEFINE_TEXT
} // namespace mfd::gen3::text
