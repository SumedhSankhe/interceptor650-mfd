// Phone link speed, NimBLE side (see link_speed.h and include/mfd/link_speed.hpp for the states and the rules). Built only
// with -DMFD_LINK_SPEED=ON.
//
// Everything runs in the NimBLE host task: a 1 s timer builds the inputs, asks the portable decision for a request and
// sends it with ble_gap_update_params(); the connection update event reports the result, which is checked against the
// parameters the link now uses (an iPhone may answer "success" and keep its own values). The engine flag and the guidance
// time come from other tasks through atomics. Every request and every result is logged:
//   LINK src=phone ev=speed_req  to=<state> attempt=<n> itvl_ms=<min>-<max> latency=<n> timeout_ms=<n> rc=<n>
//   LINK src=phone ev=speed_res  to=<state> ok=<0|1> status=<n> itvl_ms=<n> latency=<n> timeout_ms=<n>
//   LINK src=phone ev=speed_phone status=<n> ... credited=<state> (a late answer or an update the phone started)
//   LINK src=phone ev=speed_peer_req itvl_ms=<min>-<max> ...   (the phone asked for new parameters; accepted by default)
// Memory: static, under 100 bytes. No task, no heap.
#include "link_speed.h"
#include <atomic>
#include <cstdint>
#include "esp_timer.h"
#include "link_log.h"
#include "mfd/link_speed.hpp"
#include "host/ble_l2cap.h"
#include "nimble/nimble_port.h"

namespace {
using namespace mfd::link;
constexpr std::uint64_t engine_note_stale_ms = 20000;  // the supervisor notes every 5 s; older than this counts as not running

LinkSpeed core;
std::uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
std::atomic<bool> engine_running{false};
std::atomic<bool> ecu_answering{false};
std::atomic<std::int64_t> engine_note_ms{-1};
std::atomic<std::int64_t> guidance_ms{-1};
std::atomic<bool> pairing{false};
struct ble_npl_callout timer;

std::uint64_t now_ms() { return std::uint64_t(esp_timer_get_time() / 1000); }

// The answer to an L2CAP connection parameter update request. Accepted: the phone then changes the link itself and the
// connection update event reports it (link_speed_on_update). Rejected or no answer: a refusal.
void on_l2cap_answer(std::uint16_t conn_handle, int status, void *) {
    link_event(LINK_PHONE, "speed_l2cap", "status=%d", status);
    if (status != 0 && conn_handle == conn && core.pending()) core.on_send_failed(now_ms());
}

bool read_actual(Actual &a) {
    struct ble_gap_conn_desc desc;
    if (conn == BLE_HS_CONN_HANDLE_NONE || ble_gap_conn_find(conn, &desc) != 0) return false;
    a.itvl_ms = std::uint32_t(desc.conn_itvl) * 5u / 4u;
    a.latency = desc.conn_latency;
    a.timeout_ms = std::uint32_t(desc.supervision_timeout) * 10u;
    return true;
}

void on_timer(struct ble_npl_event *) {
    const std::uint64_t now = now_ms();
    Inputs in;
    in.connected = conn != BLE_HS_CONN_HANDLE_NONE;
    const std::int64_t noted = engine_note_ms.load(std::memory_order_relaxed);
    in.engine_running = engine_running.load(std::memory_order_relaxed) && noted >= 0 && now - std::uint64_t(noted) < engine_note_stale_ms;
    if (const std::int64_t g = guidance_ms.load(std::memory_order_relaxed); g >= 0) in.last_guidance_ms = std::uint64_t(g);
    in.ecu_answering = ecu_answering.load(std::memory_order_relaxed) && noted >= 0 && now - std::uint64_t(noted) < engine_note_stale_ms;
    if (Actual a; read_actual(a)) in.itvl_ms = a.itvl_ms;
    in.pairing = pairing.load(std::memory_order_relaxed);
    if (const auto req = core.tick(now, in)) {
        struct ble_gap_upd_params params = {};
        params.itvl_min = req->params.itvl_min_units();
        params.itvl_max = req->params.itvl_max_units();
        params.latency = req->params.latency;
        params.supervision_timeout = req->params.timeout_units();
        int rc;
        if (req->via_l2cap) {
            struct ble_l2cap_sig_update_params sig = {};
            sig.itvl_min = params.itvl_min;
            sig.itvl_max = params.itvl_max;
            sig.slave_latency = params.latency;
            sig.timeout_multiplier = params.supervision_timeout;
            rc = ble_l2cap_sig_update(conn, &sig, on_l2cap_answer, nullptr);
        } else {
            rc = ble_gap_update_params(conn, &params);
        }
        link_event(LINK_PHONE, "speed_req", "to=%s attempt=%u itvl_ms=%u-%u latency=%u timeout_ms=%u via=%s rc=%d", name(req->speed),
                   req->attempt, unsigned(req->params.itvl_min_ms), unsigned(req->params.itvl_max_ms), unsigned(req->params.latency),
                   unsigned(req->params.timeout_ms), req->via_l2cap ? "l2cap" : "ll", rc);
        if (rc != 0) core.on_send_failed(now);
    }
    ble_npl_callout_reset(&timer, ble_npl_time_ms_to_ticks32(1000));
}
} // namespace

extern "C" void link_speed_init(void) {
    ble_npl_callout_init(&timer, nimble_port_get_dflt_eventq(), on_timer, nullptr);
    ble_npl_callout_reset(&timer, ble_npl_time_ms_to_ticks32(1000));
}

extern "C" void link_speed_on_connect(std::uint16_t conn_handle) {
    conn = conn_handle;
    core.on_connect(now_ms());
}

extern "C" void link_speed_on_disconnect(void) {
    conn = BLE_HS_CONN_HANDLE_NONE;
    core.on_disconnect();
}

extern "C" void link_speed_on_update(std::uint16_t conn_handle, int status) {
    if (conn_handle != conn) return;
    Actual a;
    if (!read_actual(a)) return;
    if (!core.pending()) {  // a late answer, or the phone changed the link on its own
        const Speed credited = core.on_phone_update(now_ms(), status == 0, a);
        link_event(LINK_PHONE, "speed_phone", "status=%d itvl_ms=%u latency=%u timeout_ms=%u credited=%s", status,
                   unsigned(a.itvl_ms), unsigned(a.latency), unsigned(a.timeout_ms), name(credited));
        return;
    }
    const Speed to = core.target();
    // A collision (the phone was running another link procedure) is retried, not counted as a refusal.
    const bool collision = status == BLE_HS_HCI_ERR(BLE_ERR_DIFF_TRANS_COLL) || status == BLE_HS_HCI_ERR(BLE_ERR_LMP_COLLISION);
    bool ok = false;
    if (collision) core.on_collision(now_ms());
    else ok = core.on_result(now_ms(), status == 0, a);
    link_event(LINK_PHONE, "speed_res", "to=%s ok=%d status=%d itvl_ms=%u latency=%u timeout_ms=%u%s", name(to), ok ? 1 : 0, status,
               unsigned(a.itvl_ms), unsigned(a.latency), unsigned(a.timeout_ms), collision ? " collision=retry" : "");
}

extern "C" void link_speed_on_update_req(const struct ble_gap_upd_params *peer) {
    link_event(LINK_PHONE, "speed_peer_req", "itvl_ms=%u-%u latency=%u timeout_ms=%u", unsigned(peer->itvl_min) * 5u / 4u,
               unsigned(peer->itvl_max) * 5u / 4u, unsigned(peer->latency), unsigned(peer->supervision_timeout) * 10u);
}

extern "C" void link_speed_note_engine(bool running, bool ecu) {
    engine_running.store(running, std::memory_order_relaxed);
    ecu_answering.store(ecu, std::memory_order_relaxed);
    engine_note_ms.store(std::int64_t(now_ms()), std::memory_order_relaxed);
}

extern "C" void link_speed_note_key_on(void) {  // the adapter link is ready: it is powered, so the ignition is on
    ecu_answering.store(true, std::memory_order_relaxed);
    engine_note_ms.store(std::int64_t(now_ms()), std::memory_order_relaxed);
}

extern "C" void link_speed_note_pairing(bool open) { pairing.store(open, std::memory_order_relaxed); }
extern "C" void link_speed_note_guidance(void) { guidance_ms.store(std::int64_t(now_ms()), std::memory_order_relaxed); }
