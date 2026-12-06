// Tests for mfd/ble_adv_gate.h (issue #126): the pod advertiser is held off while an adapter connect is pending
// beside a linked phone and while both links are up, and every refused request comes back when the hold ends.
#include "mfd/ble_adv_gate.h"
#include <cassert>
#include <cstring>
#include <iostream>

namespace {
mfd_adv_gate fresh() { return mfd_adv_gate{false, false, false}; }

void boot_without_links_allows_fast() {
    auto g = fresh();
    assert(mfd_adv_gate_request(&g, true, false, false) == MFD_ADV_ALLOWED);
    assert(!g.deferred);
}

// The #126 order: the phone links first (the pod keeps advertising slowly), then the adapter is found.
void phone_first_then_adapter() {
    auto g = fresh();
    assert(mfd_adv_gate_request(&g, true, false, false) == MFD_ADV_ALLOWED);   // boot: fast
    assert(mfd_adv_gate_request(&g, false, true, false) == MFD_ADV_ALLOWED);   // phone linked: slow
    assert(mfd_adv_gate_begin_connect(&g, true, true));                        // stop it before the connect
    assert(g.connecting && g.deferred && !g.deferred_fast);
    assert(mfd_adv_gate_check(&g, true, false) == MFD_ADV_HELD_ADAPTER_CONNECT);
    bool fast = true;
    // Linked: both slots are used, so the advertiser stays off and the request is kept for later.
    assert(!mfd_adv_gate_end_connect(&g, true, true, &fast));
    assert(!g.connecting && g.deferred);
    assert(mfd_adv_gate_check(&g, true, true) == MFD_ADV_HELD_LINKS_FULL);
    // The adapter drops (ignition off) with the phone still linked: slow advertising comes back.
    fast = true;
    assert(mfd_adv_gate_adapter_down(&g, true, &fast));
    assert(!fast && !g.deferred);
}

void failed_connect_resumes_slow_advertising() {
    auto g = fresh();
    assert(mfd_adv_gate_begin_connect(&g, true, true));
    bool fast = true;
    assert(mfd_adv_gate_end_connect(&g, true, false, &fast));
    assert(!fast);
    assert(!g.connecting && !g.deferred);
}

// Without a phone link the advertiser and the adapter connect run together (measured at adapter-first boots).
void no_phone_keeps_advertising_during_connect() {
    auto g = fresh();
    assert(!mfd_adv_gate_begin_connect(&g, true, false));
    assert(g.connecting && !g.deferred);
    assert(mfd_adv_gate_check(&g, false, false) == MFD_ADV_ALLOWED);
    assert(mfd_adv_gate_request(&g, false, false, false) == MFD_ADV_ALLOWED); // fast phase ends, slow restarts
    bool fast = false;
    assert(!mfd_adv_gate_end_connect(&g, false, false, &fast));
    assert(!g.connecting);
}

void connect_without_advertiser_changes_nothing() {
    auto g = fresh();
    assert(!mfd_adv_gate_begin_connect(&g, false, false));
    assert(g.connecting && !g.deferred);
    bool fast = false;
    assert(!mfd_adv_gate_end_connect(&g, false, true, &fast));
    assert(!g.connecting && !g.deferred);
}

// The phone leaves while the adapter connect is pending: its fast restart waits for the connect to end.
void phone_drop_during_connect_restarts_fast_at_once() {
    auto g = fresh();
    assert(mfd_adv_gate_begin_connect(&g, true, true));
    assert(g.deferred && !g.deferred_fast);
    // No phone any more: the fast restart is allowed beside the pending connect and replaces the held request.
    assert(mfd_adv_gate_request(&g, true, false, false) == MFD_ADV_ALLOWED);
    assert(!g.deferred);
    bool fast = false;
    assert(!mfd_adv_gate_end_connect(&g, false, true, &fast));
    assert(!g.connecting);
}

// A phone that links during the pending connect asks for slow advertising (refused with rc=519 on the baseline
// image); once the adapter links too, the slots are full and the request waits for the adapter to drop.
void phone_link_during_connect_waits_for_slot() {
    auto g = fresh();
    assert(!mfd_adv_gate_begin_connect(&g, true, false));
    assert(mfd_adv_gate_request(&g, false, true, false) == MFD_ADV_HELD_ADAPTER_CONNECT);
    bool fast = true;
    assert(!mfd_adv_gate_end_connect(&g, true, true, &fast));
    assert(g.deferred && !g.deferred_fast);
    assert(mfd_adv_gate_adapter_down(&g, true, &fast));
    assert(!fast);

    // The same, but the connect fails: slow advertising resumes at once.
    g = fresh();
    assert(!mfd_adv_gate_begin_connect(&g, true, false));
    assert(mfd_adv_gate_request(&g, false, true, false) == MFD_ADV_HELD_ADAPTER_CONNECT);
    fast = true;
    assert(mfd_adv_gate_end_connect(&g, true, false, &fast));
    assert(!fast && !g.deferred);
}

// Adapter first, then the phone: re-advertising is refused by the gate instead of failing with rc=6.
void adapter_first_then_phone() {
    auto g = fresh();
    assert(mfd_adv_gate_request(&g, true, false, false) == MFD_ADV_ALLOWED);
    assert(!mfd_adv_gate_begin_connect(&g, true, false)); // no phone: the advertiser keeps running
    bool fast = false;
    assert(!mfd_adv_gate_end_connect(&g, false, true, &fast)); // nothing was held
    assert(mfd_adv_gate_request(&g, false, true, true) == MFD_ADV_HELD_LINKS_FULL);
    // The phone leaves: its disconnect asks for fast advertising, which the gate allows.
    assert(mfd_adv_gate_request(&g, true, false, true) == MFD_ADV_ALLOWED);
    assert(!g.deferred);
    // The adapter then drops: nothing was deferred, nothing to restart.
    assert(!mfd_adv_gate_adapter_down(&g, false, &fast));
}

void adapter_down_while_connecting_or_nothing_deferred_is_ignored() {
    auto g = fresh();
    bool fast = false;
    assert(!mfd_adv_gate_adapter_down(&g, true, &fast));
    assert(mfd_adv_gate_begin_connect(&g, true, true));
    assert(!mfd_adv_gate_adapter_down(&g, true, &fast)); // the connect's end decides
    assert(g.connecting && g.deferred);
}

void end_without_connect_is_a_no_op() {
    auto g = fresh();
    g.deferred = true;
    bool fast = false;
    assert(!mfd_adv_gate_end_connect(&g, false, false, &fast));
    assert(g.deferred);
}

void forget_and_reset() {
    auto g = fresh();
    assert(mfd_adv_gate_begin_connect(&g, true, true));
    mfd_adv_gate_forget(&g); // "noadv" during the connect: nothing comes back
    bool fast = false;
    assert(!mfd_adv_gate_end_connect(&g, true, false, &fast));
    assert(mfd_adv_gate_begin_connect(&g, true, true));
    mfd_adv_gate_reset(&g);
    assert(!g.connecting && !g.deferred && !g.deferred_fast);
    assert(mfd_adv_gate_check(&g, false, false) == MFD_ADV_ALLOWED);
}

void names() {
    assert(std::strcmp(mfd_adv_gate_name(MFD_ADV_ALLOWED), "allowed") == 0);
    assert(std::strcmp(mfd_adv_gate_name(MFD_ADV_HELD_ADAPTER_CONNECT), "adapter-connect") == 0);
    assert(std::strcmp(mfd_adv_gate_name(MFD_ADV_HELD_LINKS_FULL), "links-full") == 0);
}
} // namespace

int main() {
    boot_without_links_allows_fast();
    phone_first_then_adapter();
    failed_connect_resumes_slow_advertising();
    no_phone_keeps_advertising_during_connect();
    connect_without_advertiser_changes_nothing();
    phone_drop_during_connect_restarts_fast_at_once();
    phone_link_during_connect_waits_for_slot();
    adapter_first_then_phone();
    adapter_down_while_connecting_or_nothing_deferred_is_ignored();
    end_without_connect_is_a_no_op();
    forget_and_reset();
    names();
    std::cout << "ble_adv_gate tests passed\n";
    return 0;
}
