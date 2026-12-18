#pragma once
// When the phone-side advertiser may run beside the adapter link on the one NimBLE host (issue #126).
//
// Measured (docs/verification/radio/adv-gate.md): with the phone linked and the pod advertiser running, the ESP32-S3
// controller refuses every LE Create Connection toward the adapter with HCI status 0x07 (NimBLE rc=519), on the
// real Vgate and on tools/obd/vgate_sim.py alike, until the phone leaves. With the advertiser stopped the same
// connect is accepted (rc=0; bench, with the simulator). With both links up the host has no connection slot left
// (CONFIG_BT_NIMBLE_MAX_CONNECTIONS=2), so advertising is refused there too (rc=6).
//
// The same refusal hits the advertiser when the phone links during a pending adapter connect: its restart failed
// with rc=519 (2026-12-06 bench, baseline image). Without a phone link the advertiser and the adapter connect run
// together, as measured at every adapter-first boot, so that case is left alone.
//
// The gate therefore holds the advertiser off while an adapter connect is pending and the phone is linked, and keeps
// it off while both links are up. A request refused by the gate is remembered (with its fast/slow phase) and
// released when the connect ends or the adapter link drops. The caller owns the radio calls; this file only decides.
//
// C and C++, no I/O, no allocation. All calls come from one task (the NimBLE host task).
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

enum mfd_adv_gate_block {
    MFD_ADV_ALLOWED = 0,
    MFD_ADV_HELD_ADAPTER_CONNECT, // phone linked and an adapter connect pending (the controller refuses all three)
    MFD_ADV_HELD_LINKS_FULL,      // phone and adapter both linked: no connection slot for another central
};

struct mfd_adv_gate {
    bool connecting;    // an adapter connect is pending
    bool deferred;      // an advertising request was refused or stopped by the gate
    bool deferred_fast; // its phase: true for the fast (first 30 s) interval
};

static inline enum mfd_adv_gate_block mfd_adv_gate_check(const struct mfd_adv_gate *g, bool phone_linked,
                                                         bool adapter_linked) {
    if (g->connecting && phone_linked)
        return MFD_ADV_HELD_ADAPTER_CONNECT;
    if (phone_linked && adapter_linked)
        return MFD_ADV_HELD_LINKS_FULL;
    return MFD_ADV_ALLOWED;
}

static inline const char *mfd_adv_gate_name(enum mfd_adv_gate_block block) {
    switch (block) {
    case MFD_ADV_HELD_ADAPTER_CONNECT:
        return "adapter-connect";
    case MFD_ADV_HELD_LINKS_FULL:
        return "links-full";
    default:
        return "allowed";
    }
}

// An advertising start was requested. Returns MFD_ADV_ALLOWED when it may start now; otherwise the request is
// remembered and the caller must leave (or put) the advertiser off.
static inline enum mfd_adv_gate_block mfd_adv_gate_request(struct mfd_adv_gate *g, bool fast, bool phone_linked,
                                                           bool adapter_linked) {
    const enum mfd_adv_gate_block block = mfd_adv_gate_check(g, phone_linked, adapter_linked);
    if (block == MFD_ADV_ALLOWED) {
        g->deferred = false;
    } else {
        g->deferred = true;
        g->deferred_fast = fast;
    }
    return block;
}

// Advertising was switched off on purpose (console "noadv", or a host reset): nothing is to be resumed.
static inline void mfd_adv_gate_forget(struct mfd_adv_gate *g) { g->deferred = false; }

// An adapter connect is about to start. Returns true when the running advertiser must be stopped first (the phone
// is linked); its slow phase is remembered, as the pod advertises slowly beside a linked phone.
static inline bool mfd_adv_gate_begin_connect(struct mfd_adv_gate *g, bool advertising, bool phone_linked) {
    g->connecting = true;
    if (!advertising || !phone_linked)
        return false;
    g->deferred = true;
    g->deferred_fast = false;
    return true;
}

// The adapter connect ended (linked or not; a no-op when none was pending). Returns true when a remembered
// request may start now, with its phase in *fast.
static inline bool mfd_adv_gate_end_connect(struct mfd_adv_gate *g, bool phone_linked, bool adapter_linked,
                                            bool *fast) {
    if (!g->connecting)
        return false;
    g->connecting = false;
    if (!g->deferred || mfd_adv_gate_check(g, phone_linked, adapter_linked) != MFD_ADV_ALLOWED)
        return false;
    g->deferred = false;
    *fast = g->deferred_fast;
    return true;
}

// The adapter link ended while no connect was pending. Returns true when a remembered request may start now.
static inline bool mfd_adv_gate_adapter_down(struct mfd_adv_gate *g, bool phone_linked, bool *fast) {
    if (g->connecting || !g->deferred || mfd_adv_gate_check(g, phone_linked, false) != MFD_ADV_ALLOWED)
        return false;
    g->deferred = false;
    *fast = g->deferred_fast;
    return true;
}

// A host reset ends every link and procedure; advertising restarts at the next sync.
static inline void mfd_adv_gate_reset(struct mfd_adv_gate *g) {
    g->connecting = false;
    g->deferred = false;
    g->deferred_fast = false;
}

#ifdef __cplusplus
}
#endif
