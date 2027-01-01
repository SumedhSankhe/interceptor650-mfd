// Tests for mfd/maintenance.h (issue #116): the entry gate, the boot decision and counters, the slot plan, upload
// validation, and the web page's text rules.
#include "mfd/maintenance.h"
#include "mfd/obd.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <string>

namespace {
mfd_maint_entry_input good() { // adapter linked, stationary, warm idle, throttle closed (0111 about 16 %)
    mfd_maint_entry_input in{};
    in.speed_rpm_screen_shown = true;
    in.in_centre = true;
    in.held_ms = MFD_MAINT_HOLD_MS;
    in.adapter_linked_now = true;
    in.adapter_ever_linked = true;
    in.uptime_ms = 10 * 60 * 1000;
    in.speed_kmh = {true, 0.0};
    in.rpm = {true, 1100.0};
    in.throttle_pct = {true, 16.0};
    in.data_ok_throughout = true;
    return in;
}
mfd_maint_entry_input bench() { // adapter never linked since power-on, long after power-on, long press
    mfd_maint_entry_input in{};
    in.speed_rpm_screen_shown = true;
    in.in_centre = true;
    in.held_ms = MFD_MAINT_NO_ADAPTER_HOLD_MS;
    in.uptime_ms = MFD_MAINT_NO_ADAPTER_WAIT_MS;
    return in;
}

// Row 1: adapter linked.
void linked_allowed_for_zero_speed_and_closed_throttle() {
    auto in = good(); // warm idle
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    in.rpm.value = 1700.0; // cold fast idle with the throttle closed: no RPM limit
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    in.rpm.value = 0.0; // engine off is fine too
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    in.rpm.value = 9000.0; // RPM has no limit of its own; the throttle and speed rules are what count
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    in = good();
    in.throttle_pct.value = MFD_MAINT_CLOSED_THROTTLE_MAX_PCT; // the threshold itself is inside
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    in = good();
    in.held_ms = 60000;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
}

void throttle_open_refused_at_any_rpm() {
    for (double rpm : {0.0, 1100.0, 1700.0, 2000.0, 4000.0}) {
        auto in = good();
        in.rpm.value = rpm;
        in.throttle_pct.value = MFD_MAINT_CLOSED_THROTTLE_MAX_PCT + 0.1; // opened to raise the idle
        assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_OPEN);
        in.throttle_pct.value = 60.0;
        assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_OPEN);
    }
    auto in = good();
    in.throttle_pct.value = std::nan("");
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_OPEN);
    in.throttle_pct.value = -1.0; // not a physical value
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_OPEN);
}

// Row 3: linked but values unknown.
void closed_throttle_limit_is_16_5_percent() {
    static_assert(MFD_MAINT_CLOSED_THROTTLE_MAX_PCT == 16.5, "owner decision 2026-12-06: 16.5 % (not 20, not 17); see the record");
    auto in = good();
    // The boundary on the values the firmware really produces: raw 0x0111 bytes decoded by mfd::obd::decode.
    auto decoded = [](const char *raw) {
        const auto v = mfd::obd::decode(0x11, raw);
        assert(v && std::string(v->unit) == "%");
        return v->number;
    };
    assert(decoded("28") == 15.7 && decoded("29") == 16.1 && decoded("2A") == 16.5 && decoded("2B") == 16.9 &&
           decoded("2C") == 17.3 && decoded("2E") == 18.0); // what the bike logs showed
    for (const char *raw : {"00", "10", "28", "29", "2A"}) { // closed readings, and the last raw value inside
        in.throttle_pct.value = decoded(raw);
        assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    }
    for (const char *raw : {"2B", "2C", "2E", "2F", "30", "33", "80", "FF"}) { // 0x2B (16.9 %) is the first refused
        in.throttle_pct.value = decoded(raw);
        assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_OPEN);
        in.rpm.value = 2200.0;
        assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_OPEN);
        in.rpm.value = 1100.0;
    }
    for (double closed : {15.7, 16.1, 16.5}) { // the decimal literals too
        in.throttle_pct.value = closed;
        assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    }
    for (double open : {16.6, 16.9, 17.0, 17.3, 18.0, 19.6, 20.0, 25.0}) { // 17.0 and 20 were each the limit once
        in.throttle_pct.value = open;
        assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_OPEN);
        in.rpm.value = 2200.0; // held up to 2200 RPM with the throttle opened: refused, as the owner expected
        assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_OPEN);
        in.rpm.value = 1100.0;
    }
}

void release_feedback() {
    mfd_maint_entry_result why = MFD_MAINT_ENTRY_ALLOWED;
    // Adapter linked, a real attempt released before 3 s: "Hold longer".
    auto in = good();
    in.held_ms = MFD_MAINT_FEEDBACK_MS;
    assert(mfd_maint_release_feedback(&in, true, &why) && why == MFD_MAINT_ENTRY_HOLD_TOO_SHORT);
    in.held_ms = MFD_MAINT_HOLD_MS - 1;
    assert(mfd_maint_release_feedback(&in, true, &why) && why == MFD_MAINT_ENTRY_HOLD_TOO_SHORT);
    assert(std::string(mfd_maint_entry_text(why)) == "Hold longer");
    // A tap under 0.7 s shows nothing.
    in.held_ms = MFD_MAINT_FEEDBACK_MS - 1;
    assert(!mfd_maint_release_feedback(&in, true, &why));
    in.held_ms = 0;
    assert(!mfd_maint_release_feedback(&in, true, &why));
    // Not a real attempt: started off-centre, ended off-centre, or another screen.
    in = good();
    in.held_ms = 1500;
    assert(!mfd_maint_release_feedback(&in, false, &why));
    in.in_centre = false;
    assert(!mfd_maint_release_feedback(&in, true, &why));
    in = good();
    in.held_ms = 1500;
    in.speed_rpm_screen_shown = false;
    assert(!mfd_maint_release_feedback(&in, true, &why));
    // A release never says "Starting maintenance", whatever the readings.
    for (uint32_t held : {0u, 700u, 2999u, 3000u, 8000u, 60000u}) {
        in = good();
        in.held_ms = held;
        if (mfd_maint_release_feedback(&in, true, &why)) assert(why != MFD_MAINT_ENTRY_ALLOWED);
    }
    // No adapter ever: inside the first 60 s the answer stays "Wait after power-on"; after it, "Hold longer".
    in = bench();
    in.held_ms = 2000;
    in.uptime_ms = 10 * 1000;
    assert(mfd_maint_release_feedback(&in, true, &why) && why == MFD_MAINT_ENTRY_NO_ADAPTER_WAIT);
    assert(std::string(mfd_maint_entry_text(why)) == "Wait after power-on");
    in.uptime_ms = MFD_MAINT_NO_ADAPTER_WAIT_MS;
    in.held_ms = MFD_MAINT_NO_ADAPTER_HOLD_MS - 1; // past the 3 s of the linked path, short of the 8 s here
    assert(mfd_maint_release_feedback(&in, true, &why) && why == MFD_MAINT_ENTRY_HOLD_TOO_SHORT);
    // The adapter lost after being linked: the gate's own answer.
    in = good();
    in.held_ms = 1000;
    in.adapter_linked_now = false;
    assert(mfd_maint_release_feedback(&in, true, &why) && why == MFD_MAINT_ENTRY_ADAPTER_LOST);
    // A release with the readings stale still answers "Hold longer" first (a short press never reveals data state).
    in = good();
    in.held_ms = 1000;
    in.throttle_pct.fresh_valid = false;
    assert(mfd_maint_release_feedback(&in, true, &why) && why == MFD_MAINT_ENTRY_HOLD_TOO_SHORT);
}

void unknown_is_not_zero() {
    auto in = good();
    in.speed_kmh = {false, 0.0}; // stale, missing, error or unsupported carry no value: never zero
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_SPEED_UNKNOWN);
    in = good();
    in.rpm = {false, 1000.0}; // a leftover value with fresh_valid false is ignored
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_RPM_UNKNOWN);
    in = good();
    in.throttle_pct = {false, 16.0}; // a stale throttle reading is refused, whatever its last value
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_UNKNOWN);
    in = good();
    in.throttle_pct = {false, 0.0};
    in.speed_kmh = {false, 0.0};
    in.rpm = {false, 0.0};
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_SPEED_UNKNOWN);
}

void freshness_must_hold_for_the_whole_press() {
    auto in = good();
    in.data_ok_throughout = false; // a sample in the middle of the press was stale, although the last one is fine
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_DATA_LOST_DURING_PRESS);
    in.throttle_pct = {false, 0.0}; // and a stale last sample is reported as such
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_THROTTLE_UNKNOWN);
    // The per-sample check used during the press is the same value check the gate makes.
    in = good();
    assert(mfd_maint_data_check(&in) == MFD_MAINT_ENTRY_ALLOWED);
    in.speed_kmh.value = 0.5;
    assert(mfd_maint_data_check(&in) == MFD_MAINT_ENTRY_SPEED_NOT_ZERO);
    in = good();
    in.speed_kmh.value = std::nan("");
    assert(mfd_maint_data_check(&in) == MFD_MAINT_ENTRY_SPEED_NOT_ZERO);
    in = good();
    in.speed_kmh.value = -0.0; // negative zero is zero
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    // The bench path does not use the flag.
    in = bench();
    in.data_ok_throughout = false;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
}

// Row 2: adapter never linked since power-on.
void no_adapter_path() {
    auto in = bench();
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
    in.uptime_ms = MFD_MAINT_NO_ADAPTER_WAIT_MS - 1;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_NO_ADAPTER_WAIT);
    in = bench();
    in.held_ms = MFD_MAINT_NO_ADAPTER_HOLD_MS - 1;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_HOLD_TOO_SHORT);
    // The on-bike hold is not enough here.
    in.held_ms = MFD_MAINT_HOLD_MS;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_HOLD_TOO_SHORT);
    assert(MFD_MAINT_NO_ADAPTER_HOLD_MS > MFD_MAINT_HOLD_MS);
    // Telemetry values play no part: with no adapter there are none, and stray ones are not trusted either way.
    in = bench();
    in.speed_kmh = {true, 50.0};
    in.rpm = {true, 5000.0};
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
}

// Row 4: linked earlier in this power cycle, then lost.
void adapter_lost_is_refused() {
    auto in = bench();
    in.adapter_ever_linked = true;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ADAPTER_LOST);
    in.uptime_ms = 24ull * 3600 * 1000;
    in.held_ms = 60000;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ADAPTER_LOST);
    // Linked now implies linked before: the first row applies instead.
    in = good();
    in.adapter_ever_linked = true;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_ALLOWED);
}

void gesture_conditions() {
    auto in = good();
    in.speed_rpm_screen_shown = false;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_WRONG_SCREEN);
    in = bench();
    in.speed_rpm_screen_shown = false;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_WRONG_SCREEN);
    in = good();
    in.in_centre = false;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_OFF_CENTRE);
    in = good();
    in.held_ms = MFD_MAINT_HOLD_MS - 1;
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_HOLD_TOO_SHORT);
    in = good();
    in.held_ms = 0;
    in.speed_kmh = {false, 0.0};
    assert(mfd_maint_entry_gate(&in) == MFD_MAINT_ENTRY_HOLD_TOO_SHORT); // a short press never reveals data state
}

void centre_circle() {
    assert(mfd_maint_in_centre(233, 233, 466, 466, MFD_MAINT_CENTRE_RADIUS_PX));
    assert(mfd_maint_in_centre(233 + 90, 233, 466, 466, MFD_MAINT_CENTRE_RADIUS_PX));
    assert(!mfd_maint_in_centre(233 + 91, 233, 466, 466, MFD_MAINT_CENTRE_RADIUS_PX));
    assert(!mfd_maint_in_centre(0, 0, 466, 466, MFD_MAINT_CENTRE_RADIUS_PX));
    assert(!mfd_maint_in_centre(233 + 70, 233 + 70, 466, 466, MFD_MAINT_CENTRE_RADIUS_PX)); // 99 px away
}

mfd_boot_input boot_in(bool request, bool pending, uint32_t total, uint32_t crash = 0, uint32_t power = 0) {
    mfd_boot_input in{};
    in.request = request;
    in.pending_verify = pending;
    in.counts = {total, crash, power};
    return in;
}

void boot_decision() {
    auto in = boot_in(false, false, 0);
    assert(mfd_boot_decide(&in) == MFD_BOOT_NORMAL);
    in = boot_in(true, false, 0);
    assert(mfd_boot_decide(&in) == MFD_BOOT_MAINT_REQUESTED);
    in = boot_in(false, false, 3, MFD_MAINT_CRASH_LIMIT - 1, 0);
    assert(mfd_boot_decide(&in) == MFD_BOOT_NORMAL);
    in = boot_in(false, false, 3, MFD_MAINT_CRASH_LIMIT, 0);
    assert(mfd_boot_decide(&in) == MFD_BOOT_MAINT_FAILED_BOOTS);
    in = boot_in(false, false, 4, 0, MFD_MAINT_POWER_CYCLE_LIMIT - 1);
    assert(mfd_boot_decide(&in) == MFD_BOOT_NORMAL);
    in = boot_in(false, false, 5, 0, MFD_MAINT_POWER_CYCLE_LIMIT);
    assert(mfd_boot_decide(&in) == MFD_BOOT_MAINT_POWER_CYCLES);
    // The total is off: any number of "other" resets (software, USB, external) never decides.
    in = boot_in(false, false, 255, 0, 0);
    assert(mfd_boot_decide(&in) == MFD_BOOT_NORMAL);
    // A freshly installed image always goes to maintenance, whatever else is set.
    in = boot_in(false, true, 0);
    assert(mfd_boot_decide(&in) == MFD_BOOT_MAINT_UPDATED);
    in = boot_in(true, true, 9, 9, 9);
    assert(mfd_boot_decide(&in) == MFD_BOOT_MAINT_UPDATED);
    // No display, touch or OBD input appears anywhere in the decision: it needs only the stored counts.
}

void counters() {
    // A loop of unhealthy boots: each start stores its counts before running; nothing ever calls "healthy".
    // Owner's limits (2026-12-06): 3 crashes, 5 power-ons, total off.
    static_assert(MFD_MAINT_TOTAL_LIMIT == 0 && MFD_MAINT_CRASH_LIMIT == 3 && MFD_MAINT_POWER_CYCLE_LIMIT == 5,
                  "owner's limits: crash 3, power-on 5, total off");
    struct { mfd_reset_class why; int expect_boots; } cases[] = {
        {MFD_RESET_CRASH, 3},    // the fourth boot goes to maintenance
        {MFD_RESET_POWER_ON, 5}, // the sixth
        {MFD_RESET_OTHER, -1},   // never: software and USB resets cannot enter maintenance by themselves
    };
    for (auto &k : cases) {
        mfd_boot_counts c = mfd_boot_counts_cleared();
        int boots = 0;
        bool entered = false;
        for (; boots < 300; ++boots) {
            mfd_boot_input in{};
            in.counts = c;
            if (mfd_boot_decide(&in) != MFD_BOOT_NORMAL) { entered = true; break; }
            c = mfd_boot_counts_on_normal_start(c, k.why);
        }
        if (k.expect_boots < 0) assert(!entered);
        else assert(entered && boots == k.expect_boots);
    }
    // Four quick power cycles do not enter, the fifth boot counted does; two crashes do not, the third does.
    mfd_boot_counts q = mfd_boot_counts_cleared();
    for (int i = 0; i < 4; ++i) q = mfd_boot_counts_on_normal_start(q, MFD_RESET_POWER_ON);
    { mfd_boot_input in{}; in.counts = q; assert(mfd_boot_decide(&in) == MFD_BOOT_NORMAL); }
    q = mfd_boot_counts_on_normal_start(q, MFD_RESET_POWER_ON);
    { mfd_boot_input in{}; in.counts = q; assert(mfd_boot_decide(&in) == MFD_BOOT_MAINT_POWER_CYCLES); }
    // A mix does not add up: two crashes, four power cycles and many others stay below every limit.
    q = mfd_boot_counts_cleared();
    for (int i = 0; i < 2; ++i) q = mfd_boot_counts_on_normal_start(q, MFD_RESET_CRASH);
    for (int i = 0; i < 4; ++i) q = mfd_boot_counts_on_normal_start(q, MFD_RESET_POWER_ON);
    for (int i = 0; i < 50; ++i) q = mfd_boot_counts_on_normal_start(q, MFD_RESET_OTHER);
    { mfd_boot_input in{}; in.counts = q; assert(mfd_boot_decide(&in) == MFD_BOOT_NORMAL); }
    // Classes are counted apart: power-on starts raise the power count, crashes the crash count, others neither.
    mfd_boot_counts c = mfd_boot_counts_cleared();
    c = mfd_boot_counts_on_normal_start(c, MFD_RESET_POWER_ON);
    c = mfd_boot_counts_on_normal_start(c, MFD_RESET_CRASH);
    c = mfd_boot_counts_on_normal_start(c, MFD_RESET_CRASH);
    c = mfd_boot_counts_on_normal_start(c, MFD_RESET_OTHER);
    assert(c.total == 4 && c.crash == 2 && c.power == 1);
    for (int i = 0; i < 400; ++i) c = mfd_boot_counts_on_normal_start(c, MFD_RESET_CRASH);
    assert(c.total == 255 && c.crash == 255); // saturates, never wraps
    c = mfd_boot_counts_cleared();
    assert(c.total == 0 && c.crash == 0 && c.power == 0);
    // A healthy normal boot clears them, so isolated resets (ignition off) never accumulate.
    assert(!mfd_boot_is_healthy(MFD_MAINT_HEALTHY_MS - 1));
    assert(mfd_boot_is_healthy(MFD_MAINT_HEALTHY_MS));
    assert(mfd_boot_counter_on_normal_start(255) == 255);
}

// The class limits are compile-time constants, so the tests of their effect use a local copy of the decision with
// other limits: the same rule written out, to show what an owner's choice of numbers would do.
mfd_boot_mode decide_with(uint32_t total_limit, uint32_t crash_limit, uint32_t power_limit, mfd_boot_counts c) {
    if (mfd_limit_hit(c.power, power_limit)) return MFD_BOOT_MAINT_POWER_CYCLES;
    if (mfd_limit_hit(c.crash, crash_limit)) return MFD_BOOT_MAINT_FAILED_BOOTS;
    if (mfd_limit_hit(c.total, total_limit)) return MFD_BOOT_MAINT_FAILED_BOOTS;
    return MFD_BOOT_NORMAL;
}

void separate_limits_behave_as_documented() {
    // power-on limit 4, crash limit 2, total off: two crashes enter maintenance, three short power cycles do not.
    mfd_boot_counts c{3, 0, 3};
    assert(decide_with(0, 2, 4, c) == MFD_BOOT_NORMAL);
    c = {4, 0, 4};
    assert(decide_with(0, 2, 4, c) == MFD_BOOT_MAINT_POWER_CYCLES);
    c = {2, 2, 0};
    assert(decide_with(0, 2, 4, c) == MFD_BOOT_MAINT_FAILED_BOOTS);
    // a mixed run no longer adds up when the total is off
    c = {3, 1, 2};
    assert(decide_with(0, 2, 4, c) == MFD_BOOT_NORMAL);
    assert(decide_with(3, 0, 0, c) == MFD_BOOT_MAINT_FAILED_BOOTS); // the default rule: the total counts them all
}

void refusal_text_fits_the_panel() {
    for (int r = MFD_MAINT_ENTRY_ALLOWED; r <= MFD_MAINT_ENTRY_NO_ADAPTER_WAIT; ++r) {
        const char *t = mfd_maint_entry_text(static_cast<mfd_maint_entry_result>(r));
        assert(t && std::strlen(t) > 0 && std::strlen(t) <= 32);
        assert(std::strcmp(mfd_maint_entry_name(static_cast<mfd_maint_entry_result>(r)), "?") != 0);
    }
    assert(std::strcmp(mfd_maint_entry_text(MFD_MAINT_ENTRY_THROTTLE_OPEN), "Close the throttle") == 0);
}

void action_and_host_headers() {
    assert(mfd_action_header_ok("maintenance"));
    assert(!mfd_action_header_ok(nullptr));
    assert(!mfd_action_header_ok(""));
    assert(!mfd_action_header_ok("Maintenance"));
    assert(!mfd_action_header_ok("maintenance "));
    assert(mfd_host_header_ok("192.168.4.1", "192.168.4.1"));
    assert(mfd_host_header_ok("192.168.4.1:80", "192.168.4.1"));
    assert(!mfd_host_header_ok("192.168.4.1:8080", "192.168.4.1"));
    assert(!mfd_host_header_ok("192.168.4.10", "192.168.4.1"));
    assert(!mfd_host_header_ok("192.168.4", "192.168.4.1"));
    assert(!mfd_host_header_ok("evil.example", "192.168.4.1"));
    assert(!mfd_host_header_ok("192.168.4.1.evil.example", "192.168.4.1"));
    assert(!mfd_host_header_ok("", "192.168.4.1"));
    assert(!mfd_host_header_ok(nullptr, "192.168.4.1"));
    assert(!mfd_host_header_ok("192.168.4.1", ""));
}

void exit_rules() {
    assert(mfd_maint_should_exit(true, 0, 0));
    assert(!mfd_maint_should_exit(false, 1000, 0));
    assert(!mfd_maint_should_exit(false, MFD_MAINT_IDLE_EXIT_MS - 1, 0));
    assert(mfd_maint_should_exit(false, MFD_MAINT_IDLE_EXIT_MS, 0));
    assert(!mfd_maint_should_exit(false, 100, 200)); // clock before the last activity never exits
    assert(!mfd_maint_should_exit(false, MFD_MAINT_IDLE_EXIT_MS + 50, 100));
    assert(mfd_maint_should_exit(false, MFD_MAINT_IDLE_EXIT_MS + 100, 100));
}

void return_slot_after_the_scanner() {
    assert(mfd_slot_to_stored(MFD_SLOT_OTA1) == 1 && mfd_slot_to_stored(MFD_SLOT_OTA2) == 2);
    assert(mfd_slot_to_stored(MFD_SLOT_FACTORY) == 0 && mfd_slot_to_stored(MFD_SLOT_OTA0) == 0);
    assert(mfd_return_slot(1, true, false) == MFD_SLOT_OTA1);
    assert(mfd_return_slot(2, false, true) == MFD_SLOT_OTA2);
    assert(mfd_return_slot(2, true, true) == MFD_SLOT_OTA2); // the remembered slot, not the other one
    assert(mfd_return_slot(1, false, true) == MFD_SLOT_FACTORY); // remembered slot no longer confirmed: factory
    assert(mfd_return_slot(2, true, false) == MFD_SLOT_FACTORY);
    assert(mfd_return_slot(0, true, true) == MFD_SLOT_FACTORY);  // the scanner was entered from factory
    assert(mfd_return_slot(3, true, true) == MFD_SLOT_FACTORY);  // garbage in NVS
    assert(mfd_return_slot(255, true, true) == MFD_SLOT_FACTORY);
}

void slot_plan() {
    // Never the running slot, never factory (recovery), never ota_0 (scanner).
    assert(mfd_update_target(MFD_SLOT_FACTORY) == MFD_SLOT_OTA1);
    assert(mfd_update_target(MFD_SLOT_OTA0) == MFD_SLOT_OTA1);
    assert(mfd_update_target(MFD_SLOT_OTA1) == MFD_SLOT_OTA2);
    assert(mfd_update_target(MFD_SLOT_OTA2) == MFD_SLOT_OTA1);
    for (int s = 0; s < 4; ++s) {
        const auto t = mfd_update_target(static_cast<mfd_slot>(s));
        assert(t != static_cast<mfd_slot>(s) && t != MFD_SLOT_FACTORY && t != MFD_SLOT_OTA0);
    }
    assert(!std::strcmp(mfd_slot_name(MFD_SLOT_OTA2), "ota_2"));
}

void header_bytes(uint8_t *h, uint8_t chip_lo = 0x09, uint8_t chip_hi = 0x00) {
    std::memset(h, 0, 24);
    h[0] = 0xE9;
    h[1] = 6;
    h[12] = chip_lo;
    h[13] = chip_hi;
}

void upload_checks() {
    const size_t slot = 4u * 1024 * 1024; // ota_1 and ota_2 (owner, 2026-12-06)
    assert(mfd_upload_check_size(3LL * 1024 * 1024 + 1, slot) == MFD_UPLOAD_OK); // larger than the old 3 MiB slot
    assert(mfd_upload_check_size(-1, slot) == MFD_UPLOAD_UNKNOWN_SIZE);
    assert(mfd_upload_check_size(0, slot) == MFD_UPLOAD_TOO_SMALL);
    assert(mfd_upload_check_size(MFD_IMAGE_MIN_BYTES - 1, slot) == MFD_UPLOAD_TOO_SMALL);
    assert(mfd_upload_check_size(MFD_IMAGE_MIN_BYTES, slot) == MFD_UPLOAD_OK);
    assert(mfd_upload_check_size((long long)slot, slot) == MFD_UPLOAD_OK);
    assert(mfd_upload_check_size((long long)slot + 1, slot) == MFD_UPLOAD_TOO_LARGE);
    assert(mfd_upload_check_size(1LL << 40, slot) == MFD_UPLOAD_TOO_LARGE);

    uint8_t h[24];
    header_bytes(h);
    assert(mfd_upload_check_header(h, 24) == MFD_UPLOAD_OK);
    assert(mfd_upload_check_header(h, 23) == MFD_UPLOAD_SHORT_HEADER);
    h[0] = 0x7f; // an ELF file or text
    assert(mfd_upload_check_header(h, 24) == MFD_UPLOAD_BAD_MAGIC);
    header_bytes(h, 0x00, 0x00); // ESP32
    assert(mfd_upload_check_header(h, 24) == MFD_UPLOAD_BAD_CHIP);
    header_bytes(h, 0x09, 0x01);
    assert(mfd_upload_check_header(h, 24) == MFD_UPLOAD_BAD_CHIP);
    header_bytes(h);
    h[1] = 0;
    assert(mfd_upload_check_header(h, 24) == MFD_UPLOAD_BAD_SEGMENTS);
    h[1] = 17;
    assert(mfd_upload_check_header(h, 24) == MFD_UPLOAD_BAD_SEGMENTS);
}

void digest_checks() {
    uint8_t d[32];
    for (int i = 0; i < 32; ++i) d[i] = (uint8_t)(i * 7 + 3);
    char hex[65];
    static const char *digits = "0123456789abcdef";
    for (int i = 0; i < 32; ++i) {
        hex[2 * i] = digits[d[i] >> 4];
        hex[2 * i + 1] = digits[d[i] & 15];
    }
    hex[64] = 0;
    assert(mfd_upload_check_digest(d, hex) == MFD_UPLOAD_OK);
    char upper[65];
    for (int i = 0; i < 65; ++i) upper[i] = (hex[i] >= 'a' && hex[i] <= 'f') ? char(hex[i] - 32) : hex[i];
    assert(mfd_upload_check_digest(d, upper) == MFD_UPLOAD_OK);
    char bad[65];
    std::memcpy(bad, hex, 65);
    bad[63] = bad[63] == '0' ? '1' : '0';
    assert(mfd_upload_check_digest(d, bad) == MFD_UPLOAD_DIGEST_MISMATCH);
    assert(mfd_upload_check_digest(d, "abc") == MFD_UPLOAD_BAD_DIGEST_FORMAT);
    assert(mfd_upload_check_digest(d, nullptr) == MFD_UPLOAD_BAD_DIGEST_FORMAT);
    char longer[80];
    std::memcpy(longer, hex, 65);
    longer[64] = 'a';
    longer[65] = 0;
    assert(mfd_upload_check_digest(d, longer) == MFD_UPLOAD_BAD_DIGEST_FORMAT);
    bad[10] = 'g';
    assert(mfd_upload_check_digest(d, bad) == MFD_UPLOAD_BAD_DIGEST_FORMAT);
}

void log_names_strict() {
    for (const char *name : {"PIC01.565", "A.565", "12345678.565"}) assert(mfd_picture_name_valid(name));
    for (const char *name : {"", ".565", "123456789.565", "pic01.565", "PIC01.56", "PIC01.5655", "PIC01", "../A.565", "A/B.565", "UPLOAD.TMP", "A.B.565"})
        assert(!mfd_picture_name_valid(name));
    assert(!mfd_picture_name_valid(nullptr));
    assert(mfd_log_name_valid("LOG00001.TXT"));
    assert(mfd_log_name_valid("LOG1.TXT"));
    assert(mfd_log_name_valid("LOG00234.TXT"));
    assert(!mfd_log_name_valid(nullptr));
    assert(!mfd_log_name_valid(""));
    assert(!mfd_log_name_valid("../LOG0001.TXT"));
    assert(!mfd_log_name_valid("LOG/0001.TXT"));
    assert(!mfd_log_name_valid("LOG0001.TXT/"));
    assert(!mfd_log_name_valid("log00001.txt")); // lower case is never written by the logger
    assert(!mfd_log_name_valid("LOG00001.TXT.TXT")); // two dots (and too long)
    assert(!mfd_log_name_valid("LOG%2e1.TXT"));
    assert(!mfd_log_name_valid("MFDTEST.TXT"));
    assert(!mfd_log_name_valid("LOG000000001.TXT")); // 16 characters
    assert(mfd_crash_name_valid("CD00428.BIN"));
    assert(mfd_crash_name_valid("CD00001.TXT"));
    for (const char *name : {"", "CD", "CD00428", "CD0428.BIN", "CD000428.BIN", "cd00428.bin", "CD00428.ELF", "CD00428.BIN.", "CD0042A.BIN", "../CD00428.BIN", "CD/0428.BIN", "LOG00428.TXT"})
        assert(!mfd_crash_name_valid(name));
    assert(!mfd_crash_name_valid(nullptr));
    assert(!mfd_log_name_valid("CD00428.BIN")); // "Clear all logs" and the log tar leave crash dumps alone
}

void ranges() {
    uint64_t a = 0, b = 0;
    assert(mfd_parse_range("bytes=0-99", 1000, &a, &b) && a == 0 && b == 99);
    assert(mfd_parse_range("bytes=500-", 1000, &a, &b) && a == 500 && b == 999);
    assert(mfd_parse_range("bytes=500-5000", 1000, &a, &b) && a == 500 && b == 999);
    assert(mfd_parse_range("bytes=-100", 1000, &a, &b) && a == 900 && b == 999);
    assert(mfd_parse_range("bytes=-5000", 1000, &a, &b) && a == 0 && b == 999);
    assert(!mfd_parse_range("bytes=1000-", 1000, &a, &b));      // unsatisfiable
    assert(!mfd_parse_range("bytes=5-4", 1000, &a, &b));
    assert(!mfd_parse_range("bytes=0-1,5-9", 1000, &a, &b));    // one range only
    assert(!mfd_parse_range("bytes=-", 1000, &a, &b));
    assert(!mfd_parse_range("bytes=-0", 1000, &a, &b));
    assert(!mfd_parse_range("items=0-1", 1000, &a, &b));
    assert(!mfd_parse_range("bytes=0-1", 0, &a, &b));           // empty file
    assert(!mfd_parse_range(nullptr, 1000, &a, &b));
    assert(!mfd_parse_range("bytes=99999999999999999999999-", 1000, &a, &b)); // overflow
    assert(!mfd_parse_range("bytes= 0-1", 1000, &a, &b));
}

void passwords() {
    assert(mfd_ap_password_valid("abcdefgh"));
    assert(mfd_ap_password_valid("a b c d e f"));
    assert(!mfd_ap_password_valid("short"));
    assert(!mfd_ap_password_valid("1234567"));
    assert(!mfd_ap_password_valid(nullptr));
    assert(!mfd_ap_password_valid("tab\there1234"));
    assert(!mfd_ap_password_valid("caf\xc3\xa9password"));
    char long64[65];
    std::memset(long64, 'x', 64);
    long64[64] = 0;
    assert(!mfd_ap_password_valid(long64));
    long64[63] = 0;
    assert(mfd_ap_password_valid(long64));
    // Generated characters are in the look-alike-free alphabet, all 32 reachable, none ambiguous.
    bool seen[256] = {};
    for (int i = 0; i < 256; ++i) seen[(unsigned char)mfd_ap_password_char((uint8_t)i)] = true;
    int distinct = 0;
    for (int c = 0; c < 256; ++c) distinct += seen[c];
    assert(distinct == 32);
    for (const char bad : {'0', 'O', '1', 'l', 'I'}) assert(!seen[(unsigned char)bad]);
    char gen[11];
    for (int i = 0; i < 10; ++i) gen[i] = mfd_ap_password_char((uint8_t)(i * 37));
    gen[10] = 0;
    assert(mfd_ap_password_valid(gen));
}
void wifi_qr_payload() {
    char out[96];
    // The plain form: a generated password and the access point name.
    assert(mfd_wifi_qr_payload("MFD-MAINT", "ABCD2345EFGH", out, sizeof out) == 39);
    assert(std::string(out) == "WIFI:T:WPA;S:MFD-MAINT;P:ABCD2345EFGH;;");
    // Reserved characters are escaped; nothing else is changed.
    assert(mfd_wifi_qr_payload("a;b", "p:w,d\\\"x", out, sizeof out) > 0);
    assert(std::string(out) == "WIFI:T:WPA;S:a\\;b;P:p\\:w\\,d\\\\\\\"x;;");
    // The longest legal password (63 characters) fits a 160-byte buffer, the size the screen uses.
    char big[64], wide[160];
    for (int i = 0; i < 63; ++i) big[i] = 'x';
    big[63] = 0;
    assert(mfd_wifi_qr_payload("MFD-MAINT", big, wide, sizeof wide) == 13 + 9 + 3 + 63 + 2);
    // Too small: empty output, length 0, at every size short of the text.
    const std::size_t need = std::string("WIFI:T:WPA;S:MFD-MAINT;P:ABCD2345EFGH;;").size() + 1;
    for (std::size_t size = 1; size < need; ++size) {
        char small[64];
        std::memset(small, 'z', sizeof small);
        assert(mfd_wifi_qr_payload("MFD-MAINT", "ABCD2345EFGH", small, size) == 0);
        assert(small[0] == '\0');
    }
    assert(mfd_wifi_qr_payload("MFD-MAINT", "ABCD2345EFGH", out, need) == need - 1);
    // Missing arguments.
    assert(mfd_wifi_qr_payload(nullptr, "pw", out, sizeof out) == 0 && out[0] == '\0');
    assert(mfd_wifi_qr_payload("s", nullptr, out, sizeof out) == 0 && out[0] == '\0');
    assert(mfd_wifi_qr_payload("s", "pw", nullptr, 10) == 0);
    assert(mfd_wifi_qr_payload("s", "pw", out, 0) == 0);
}

} // namespace

int main() {
    linked_allowed_for_zero_speed_and_closed_throttle();
    throttle_open_refused_at_any_rpm();
    closed_throttle_limit_is_16_5_percent();
    release_feedback();
    unknown_is_not_zero();
    freshness_must_hold_for_the_whole_press();
    no_adapter_path();
    adapter_lost_is_refused();
    gesture_conditions();
    centre_circle();
    boot_decision();
    counters();
    separate_limits_behave_as_documented();
    refusal_text_fits_the_panel();
    action_and_host_headers();
    exit_rules();
    slot_plan();
    return_slot_after_the_scanner();
    upload_checks();
    digest_checks();
    log_names_strict();
    ranges();
    passwords();
    wifi_qr_payload();
    std::cout << "maintenance tests passed\n";
}
