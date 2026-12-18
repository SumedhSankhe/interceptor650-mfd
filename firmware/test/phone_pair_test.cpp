// Tests for mfd/phone_pair.h (issue #123): the Radar-hold gate, the board name rule, the passkey text and the window.
#include "mfd/phone_pair.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>

namespace {
mfd_pair_entry_input good() { // adapter linked, stopped, engine idling, a full hold in the centre of Radar
    mfd_pair_entry_input in{};
    in.radar_screen_shown = true;
    in.in_centre = true;
    in.held_ms = MFD_PAIR_HOLD_MS;
    in.adapter_linked_now = true;
    in.speed_kmh = {true, 0.0};
    in.rpm = {true, 1100.0};
    in.data_ok_throughout = true;
    return in;
}

void gate() {
    auto in = good();
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_ALLOWED);

    in = good(); in.radar_screen_shown = false;
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_NOT_RADAR);
    in = good(); in.in_centre = false;
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_NOT_CENTRE);
    in = good(); in.held_ms = MFD_PAIR_HOLD_MS - 1;
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_HOLD_SHORT);
    assert(MFD_PAIR_HOLD_MS == 5000u); // owner, 2026-12-18

    // No path without the adapter, however long the hold.
    in = good(); in.adapter_linked_now = false; in.held_ms = 60000;
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_NO_ADAPTER);

    in = good(); in.speed_kmh = {false, 0.0};
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_SPEED_UNKNOWN);
    in = good(); in.speed_kmh = {true, 1.0};
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_SPEED_NOT_ZERO);
    in = good(); in.speed_kmh = {true, NAN};
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_SPEED_NOT_ZERO);

    in = good(); in.rpm = {false, 1100.0};
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_RPM_UNKNOWN);
    in = good(); in.rpm = {true, 0.0};
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_ENGINE_OFF);
    in = good(); in.rpm = {true, NAN};
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_ENGINE_OFF);
    in = good(); in.rpm = {true, 1.0}; // any RPM above zero is "running"
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_ALLOWED);

    // Good at the end but one sample during the hold was not: refused.
    in = good(); in.data_ok_throughout = false;
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_DATA_LOST);

    // Every verdict has a name and a line.
    for (int r = MFD_PAIR_ENTRY_ALLOWED; r <= MFD_PAIR_ENTRY_DATA_LOST; ++r) {
        assert(std::strcmp(mfd_pair_entry_name(mfd_pair_entry_result(r)), "?") != 0);
        assert(std::strcmp(mfd_pair_entry_text(mfd_pair_entry_result(r)), "?") != 0);
    }
}

void samples() {
    auto in = good();
    assert(!mfd_pair_sample_spoils(&in));
    in = good(); in.speed_kmh = {false, 0.0};  // briefly stale between polls: tolerated
    assert(!mfd_pair_sample_spoils(&in));
    in = good(); in.rpm = {false, 0.0};
    assert(!mfd_pair_sample_spoils(&in));
    in = good(); in.speed_kmh = {true, 3.0};   // fresh and moving: spoiled
    assert(mfd_pair_sample_spoils(&in));
    in = good(); in.speed_kmh = {true, NAN};
    assert(mfd_pair_sample_spoils(&in));
    in = good(); in.rpm = {true, 0.0};         // fresh and stopped engine: spoiled
    assert(mfd_pair_sample_spoils(&in));
    in = good(); in.adapter_linked_now = false; // link lost: spoiled
    assert(mfd_pair_sample_spoils(&in));
    // A stale reading at the end is still refused by the gate.
    in = good(); in.speed_kmh = {false, 0.0};
    assert(mfd_pair_entry_gate(&in) == MFD_PAIR_ENTRY_SPEED_UNKNOWN);
}

void names() {
    assert(mfd_pair_name_valid(MFD_PAIR_DEFAULT_NAME));
    assert(std::strcmp(MFD_PAIR_DEFAULT_NAME, "I650") == 0);
    assert(mfd_pair_name_valid("I650 Dev"));
    assert(mfd_pair_name_valid("0123456789abcdef"));    // 16, the limit
    assert(!mfd_pair_name_valid("0123456789abcdefg"));  // 17
    assert(!mfd_pair_name_valid(""));
    assert(!mfd_pair_name_valid(nullptr));
    assert(!mfd_pair_name_valid(" I650"));
    assert(!mfd_pair_name_valid("I650 "));
    assert(!mfd_pair_name_valid("I650\tDev"));
    assert(!mfd_pair_name_valid("I650\xc3\xa9"));       // not ASCII
}

void passkeys() {
    char text[7];
    mfd_pair_passkey_text(0, text);
    assert(std::strcmp(text, "000000") == 0);
    mfd_pair_passkey_text(42, text);
    assert(std::strcmp(text, "000042") == 0);
    mfd_pair_passkey_text(999999, text);
    assert(std::strcmp(text, "999999") == 0);
    assert(mfd_pair_passkey_from(0xffffffffu) < 1000000u);
    assert(mfd_pair_passkey_from(1234567u) == 234567u);
}

void window() {
    assert(mfd_pair_seconds_left(1000, 1000) == 60);
    assert(mfd_pair_seconds_left(1000, 1001) == 60);
    assert(mfd_pair_seconds_left(1000, 2000) == 59);
    assert(mfd_pair_seconds_left(1000, 60999) == 1);
    assert(mfd_pair_seconds_left(1000, 61000) == 0);
    assert(mfd_pair_seconds_left(1000, 500) == 60); // clock before the opening: full window

    // The passkey shows only while a new pairing can still complete.
    assert(mfd_pair_shows_passkey(MFD_PAIR_WAITING));
    assert(mfd_pair_shows_passkey(MFD_PAIR_PROMPTED));
    assert(mfd_pair_shows_passkey(MFD_PAIR_FAILED));
    assert(mfd_pair_shows_passkey(MFD_PAIR_ALREADY));
    assert(!mfd_pair_shows_passkey(MFD_PAIR_PAIRED));
    assert(!mfd_pair_shows_passkey(MFD_PAIR_EXPIRED));
    assert(!mfd_pair_shows_passkey(MFD_PAIR_IDLE));
    for (int s = MFD_PAIR_IDLE; s <= MFD_PAIR_EXPIRED; ++s)
        assert(std::strcmp(mfd_pair_state_name(mfd_pair_state(s)), "?") != 0);
}
} // namespace

int main() {
    gate();
    samples();
    names();
    passkeys();
    window();
    std::cout << "phone_pair tests passed\n";
}
