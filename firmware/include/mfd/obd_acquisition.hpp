#pragma once
// Read-only OBD telemetry acquisition state machine for an ELM327-style adapter (Vgate iCar Pro BLE).
//
// Pure logic. No BLE, RTOS, display, storage or threads. The caller owns every side effect and drives this
// class with explicit events and a monotonic millisecond clock:
//
//   inputs   start/stop, link_up/link_down(link id), notify(link id, bytes), write_failed, connect_failed, tick
//   outputs  next_action(): Connect, Write(wire bytes), Drop or None;   take_event(): TelemetryEvent
//
// Integration boundary (a transport adapter is not part of this header):
//   * On Action::Connect the transport connects to the adapter and calls link_up(id) or connect_failed().
//   * On Action::Write it writes `wire` to the adapter's write characteristic exactly as given, then returns to
//     its loop. A failed write is reported with write_failed(). The deadline runs from next_action().
//   * Notifications are passed to notify() with the id of the link they arrived on, in arrival order.
//   * On Action::Drop it disconnects the link and reports link_down(id), whether or not the drop was requested.
//   * Call tick() at least every 100 ms, then drain next_action() and take_event() after every call into this
//     class. Events are applied with Application::ingest(). Use the same id for Application::set_ecu().
//
// Sequence. link up -> init (ATE0, ATL0, ATS1, ATH1, each must return OK) -> discovery (0100, then the next
// range 0120, 0140, ... only while the previous bitmap's last bit is set) -> polling of 010C, 015C, 010F (only
// when a bitmap that was read advertises them) and ATRV, one request outstanding at a time.
//
// Read-only. Every command is taken from the constant table `wire_requests` in obd.hpp through request(),
// which is the exact allowlist shared with tools/ble/obd_discovery.py. No command comes from a caller string.
// Nothing here resets or stores adapter settings (ATZ, ATSP, ATWS, ATCV, ATPP) and no mode 03, 04, 07, 08, 0A
// or 09 request (including VIN 0902) is ever issued.
//
// Time. A request has a deadline: first_deadline_ms for 0100 until one has succeeded on the link, otherwise
// deadline_ms. After a missed deadline the reply is invalidated for good (never yields a value, even if it
// arrives later) and the machine waits up to grace_ms more for the prompt WITHOUT sending. No prompt in that
// window is a desync: the link is dropped. max_consecutive_timeouts missed deadlines in a row also drop it.
// A drop is an output action, followed by bounded exponential reconnect backoff.
//
// Stale data. Every link has an id. Bytes tagged with any other id are ignored, bitmaps and header mode are
// reset on each link, and a reply that was not in time is never evidence.
#include "mfd/obd_decision.hpp"

namespace mfd::obd {

enum class AcquisitionState : std::uint8_t {
    Idle,        // not started or stopped, no link
    Waiting,     // no link, reconnect backoff running
    Connecting,  // Connect issued, waiting for link_up or connect_failed
    Init,        // ATE0, ATL0, ATS1, ATH1
    Discovery,   // first pass over the supported-PID bitmaps
    Polling,     // serialized polling; ready() is true while nothing is overdue
    Recovering,  // missed a deadline; waiting for the prompt without sending
    Dropping,    // Drop issued, waiting for link_down
};
inline View name(AcquisitionState state) {
    constexpr View names[] = {"idle","waiting","connecting","init","discovery","polling","recovering","dropping"};
    return names[static_cast<unsigned>(state)];
}

struct AcquisitionConfig {
    std::uint32_t first_deadline_ms = 8000;   // first 0100 on a link: the adapter searches for the protocol
    std::uint32_t deadline_ms = 2000;         // every other request
    std::uint32_t grace_ms = 2000;            // wait for the prompt after a missed deadline, sending nothing
    std::uint32_t poll_rpm_ms = 1000;         // per-metric cadence
    std::uint32_t poll_oil_ms = 1000;
    std::uint32_t poll_intake_ms = 1000;
    std::uint32_t poll_voltage_ms = 1000;     // ATRV
    unsigned max_consecutive_timeouts = 3;    // then drop the link and reconnect
    std::uint32_t discovery_retry_ms = 5000;  // retry of a failed bitmap read (for example key off)
    unsigned range_attempts = 3;              // for ranges after 0100; 0100 retries until the link ends
    std::uint32_t backoff_initial_ms = 1000;  // reconnect delay after a healthy link; doubles per failed link
    std::uint32_t backoff_max_ms = 30000;
    std::uint32_t stable_ms = 10000;          // a link must poll this long to count as healthy
    std::uint32_t connect_timeout_ms = 20000; // Connect issued, no link_up
    std::uint32_t drop_retry_ms = 5000;       // Drop issued, no link_down: issue it again
};

enum class ActionKind : std::uint8_t { None, Connect, Write, Drop };
struct Action {
    ActionKind kind = ActionKind::None;
    std::uint64_t link = 0;  // Write and Drop: the link the action applies to
    View command{};          // Write: the command without CR, for logs
    View wire{};             // Write: the bytes to send, CR included. Points into wire_requests.
};

struct AcquisitionStats {
    std::uint64_t timeouts = 0;          // missed deadlines
    std::uint64_t desyncs = 0;           // no prompt within the grace period
    std::uint64_t drops_requested = 0;
    std::uint64_t old_link_input = 0;    // notify or link_down tagged with a link that is not current
    std::uint64_t unsolicited_bytes = 0; // notifications while no request was outstanding
    std::uint64_t late_replies = 0;      // prompt after a missed deadline, discarded
    std::uint64_t write_failures = 0;
    std::uint64_t clock_regressions = 0;
    std::uint64_t events_dropped = 0;
    std::uint64_t internal_errors = 0;   // a command missing from the allowlist table; nothing was sent
};

class Acquisition {
public:
    explicit Acquisition(AcquisitionConfig config = {}) : cfg_(config) {}

    // Enable connecting. The first Connect is due immediately.
    void start(std::uint64_t now) {
        if (!advance(now)) return;
        enabled_ = true;
        if (state_ == AcquisitionState::Idle) { state_ = AcquisitionState::Waiting; connect_at_ = now; }
    }
    // Disable. Drops the link if one is up. No further Connect is issued.
    void stop(std::uint64_t now) {
        if (!advance(now)) return;
        enabled_ = false;
        if (link_) request_drop();
        else state_ = AcquisitionState::Idle;
    }

    // The adapter link is up. A new link id invalidates everything from the previous link.
    bool link_up(std::uint64_t link, std::uint64_t now) {
        if (!advance(now) || !enabled_ || !link || link == link_) return false;
        if (link_) end_link(now);
        link_ = link;
        reset_link();
        state_ = AcquisitionState::Init;
        return true;
    }
    void link_down(std::uint64_t link, std::uint64_t now) {
        if (!advance(now)) return;
        if (!link_ || link != link_) { ++stats_.old_link_input; return; }
        end_link(now);
    }
    void connect_failed(std::uint64_t now) {
        if (!advance(now) || state_ != AcquisitionState::Connecting) return;
        ++failures_;
        schedule_connect(now);
    }
    void write_failed(std::uint64_t link, std::uint64_t now) {
        if (!advance(now)) return;
        if (!link_ || link != link_) { ++stats_.old_link_input; return; }
        ++stats_.write_failures;
        request_drop();
    }

    void tick(std::uint64_t now) { advance(now); }

    // Bytes received on `link`. Bytes from any other link, bytes while nothing is outstanding, and the reply
    // to a request that missed its deadline never produce a value.
    void notify(std::uint64_t link, View bytes, std::uint64_t now) {
        if (!advance(now)) return;
        if (!link_ || link != link_) { ++stats_.old_link_input; return; }
        const bool awaiting = state_ == AcquisitionState::Init || state_ == AcquisitionState::Discovery ||
                              state_ == AcquisitionState::Polling || state_ == AcquisitionState::Recovering;
        if (!awaiting || !pending_) { ++stats_.unsolicited_bytes; return; }
        if (!req_.assembler.feed(bytes)) return;
        req_.prompt_ms = now;
        if (state_ == AcquisitionState::Recovering) finish_late();
        else process_reply();
    }

    // The next thing the transport must do, or None. Write marks a request outstanding.
    Action next_action(std::uint64_t now) {
        if (!advance(now)) return {};
        switch (state_) {
        case AcquisitionState::Waiting:
            if (!enabled_ || now < connect_at_) return {};
            state_ = AcquisitionState::Connecting;
            connect_issued_ = now;
            return {ActionKind::Connect, 0, {}, {}};
        case AcquisitionState::Dropping:
            if (!drop_pending_) return {};
            drop_pending_ = false;
            drop_issued_ = now;
            return {ActionKind::Drop, link_, {}, {}};
        case AcquisitionState::Init:
        case AcquisitionState::Discovery:
        case AcquisitionState::Polling:
            return pending_ ? Action{} : send_next(now);
        default:
            return {};
        }
    }

    std::optional<TelemetryEvent> take_event() {
        if (!events_used_) return {};
        const auto event = events_[events_head_];
        events_head_ = (events_head_ + 1) % events_.size();
        --events_used_;
        return event;
    }

    AcquisitionState state() const { return state_; }
    // True only while polling with nothing overdue. A silent link is never ready.
    bool ready(std::uint64_t now) const {
        return state_ == AcquisitionState::Polling && (!pending_ || now < req_.deadline_at);
    }
    std::uint64_t link() const { return link_; }
    bool ecu_discovered() const { return ecu_seen_; }
    const Support &support() const { return support_; }
    const AcquisitionStats &stats() const { return stats_; }
    unsigned consecutive_timeouts() const { return consecutive_; }
    // Delay before the next Connect, and when it is due (state Waiting).
    std::uint64_t connect_due() const { return connect_at_; }
    unsigned failed_links() const { return failures_; }

private:
    enum class Req : std::uint8_t { Setup, Bitmap, Pid, Voltage };
    struct Request {
        Req kind = Req::Setup;
        View name{};
        unsigned slot = 0;             // Setup: step. Bitmap: base. Pid: PID.
        std::uint64_t deadline_at = 0;
        std::uint64_t grace_until = 0;
        std::uint64_t prompt_ms = 0;
        AcquisitionState resume = AcquisitionState::Polling;
        Assembler assembler{};
    };
    static constexpr View setup_commands[] = {"ATE0", "ATL0", "ATS1", "ATH1"};
    static constexpr unsigned poll_count = 4;  // 010C, 015C, 010F, ATRV
    static constexpr View poll_commands[poll_count] = {"010C", "015C", "010F", "ATRV"};
    static constexpr unsigned poll_pids[poll_count] = {0x0C, 0x5C, 0x0F, 0};

    bool advance(std::uint64_t now) {
        if (now < now_) { ++stats_.clock_regressions; return false; }
        now_ = now;
        if (state_ == AcquisitionState::Connecting && now - connect_issued_ >= cfg_.connect_timeout_ms) {
            ++failures_;
            schedule_connect(now);
        }
        if (state_ == AcquisitionState::Dropping && !drop_pending_ && now - drop_issued_ >= cfg_.drop_retry_ms)
            drop_pending_ = true;
        if (pending_ && state_ != AcquisitionState::Recovering && now >= req_.deadline_at) missed();
        if (pending_ && state_ == AcquisitionState::Recovering && now >= req_.grace_until) {
            ++stats_.desyncs;
            request_drop();
        }
        return true;
    }

    void emit(std::optional<TelemetryEvent> event) {
        if (!event) return;
        if (events_used_ == events_.size()) { ++stats_.events_dropped; return; }
        events_[(events_head_ + events_used_) % events_.size()] = *event;
        ++events_used_;
    }
    void emit_failure(const Request &r, std::uint64_t at) {
        if (r.kind == Req::Pid) emit(event(static_cast<int>(r.slot), support_.supports(r.slot), {}, at, link_));
        else if (r.kind == Req::Voltage) emit(adapter_voltage(View{}, at));
    }

    void missed() {
        ++stats_.timeouts;
        ++consecutive_;
        emit_failure(req_, req_.deadline_at);
        if (consecutive_ >= cfg_.max_consecutive_timeouts) { request_drop(); return; }
        req_.resume = state_;
        req_.grace_until = req_.deadline_at + cfg_.grace_ms;
        state_ = AcquisitionState::Recovering;
    }
    void finish_late() {
        ++stats_.late_replies;
        pending_ = false;
        if (req_.resume == AcquisitionState::Init) { request_drop(); return; }
        state_ = req_.resume;
        // The reply is discarded. A bitmap that missed its deadline counts as a failed read.
        if (req_.kind == Req::Bitmap) bitmap_reply({}, req_.prompt_ms);
    }
    void request_drop() {
        if (state_ != AcquisitionState::Dropping) {
            ++stats_.drops_requested;
            state_ = AcquisitionState::Dropping;
            drop_pending_ = true;
        }
        pending_ = false;
    }

    // The link is gone, by request or not. Reset everything tied to it and schedule the reconnect.
    void end_link(std::uint64_t now) {
        const bool healthy = polled_ && now - polling_since_ >= cfg_.stable_ms;
        failures_ = healthy ? 0 : failures_ + 1;
        link_ = 0;
        reset_link();
        schedule_connect(now);
    }
    void schedule_connect(std::uint64_t now) {
        std::uint64_t delay = cfg_.backoff_initial_ms;
        for (unsigned i = 0; i < failures_ && delay < cfg_.backoff_max_ms; ++i) delay *= 2;
        delay = std::min<std::uint64_t>(delay, cfg_.backoff_max_ms);
        connect_at_ = now + delay;
        state_ = enabled_ ? AcquisitionState::Waiting : AcquisitionState::Idle;
    }
    void reset_link() {
        support_.reset();
        headers_ = false;
        pending_ = false;
        consecutive_ = 0;
        ecu_seen_ = false;
        polled_ = false;
        init_step_ = 0;
        next_base_ = 0;
        discovery_due_ = now_;
        range_tries_ = 0;
        poll_due_ = {};
        events_head_ = events_used_ = 0;
        drop_pending_ = false;
    }

    // Builds the outstanding request in place. A Request holds a 4 KB reply assembler, so it is never copied
    // through a temporary: on the board that would put 4 KB on the caller's task stack for every command.
    Action send_next(std::uint64_t now) {
        Req kind = Req::Setup;
        View name{};
        unsigned slot = 0;
        std::uint32_t deadline = cfg_.deadline_ms;
        int pick = -1;
        if (state_ == AcquisitionState::Init) {
            slot = init_step_;
            name = setup_commands[init_step_];
        } else if (next_base_ >= 0 && now >= discovery_due_) {
            static constexpr View bitmaps[] = {"0100", "0120", "0140", "0160", "0180", "01A0", "01C0"};
            kind = Req::Bitmap;
            slot = static_cast<unsigned>(next_base_);
            name = bitmaps[next_base_ / 32];
            if (!next_base_ && !ecu_seen_) deadline = cfg_.first_deadline_ms;
        } else if (state_ == AcquisitionState::Polling) {
            for (unsigned i = 0; i < poll_count; ++i) {
                if (poll_due_[i] > now) continue;
                if (poll_pids[i] && support_.supports(poll_pids[i]) != true) continue;
                if (pick < 0 || poll_due_[i] < poll_due_[static_cast<unsigned>(pick)]) pick = static_cast<int>(i);
            }
            if (pick < 0) return {};
            const auto i = static_cast<unsigned>(pick);
            kind = poll_pids[i] ? Req::Pid : Req::Voltage;
            name = poll_commands[i];
            slot = poll_pids[i];
        } else {
            return {};
        }
        // Allowlist: the bytes come from the constant table or nothing is sent.
        const auto wire = request(name);
        if (!wire) { ++stats_.internal_errors; return {}; }
        if (pick >= 0) {
            const auto i = static_cast<unsigned>(pick);
            poll_due_[i] = std::max(poll_due_[i] + interval(i), now);
        }
        req_.kind = kind;
        req_.name = name;
        req_.slot = slot;
        req_.deadline_at = now + deadline;
        req_.grace_until = 0;
        req_.prompt_ms = 0;
        req_.resume = AcquisitionState::Polling;
        req_.assembler.used = 0;
        req_.assembler.prompt = false;
        req_.assembler.overflow = false;
        pending_ = true;
        return {ActionKind::Write, link_, name, *wire};
    }
    std::uint32_t interval(unsigned i) const {
        const std::uint32_t intervals[poll_count] = {cfg_.poll_rpm_ms, cfg_.poll_oil_ms, cfg_.poll_intake_ms,
                                                     cfg_.poll_voltage_ms};
        return std::max<std::uint32_t>(intervals[i], 100);  // never faster than 10 Hz per metric
    }

    // A prompt arrived in time.
    void process_reply() {
        pending_ = false;
        consecutive_ = 0;
        const auto at = req_.prompt_ms;
        const auto e = evaluate(req_.name, req_.assembler.text(), headers_,
                                {true, true, req_.assembler.overflow}, support_);
        switch (req_.kind) {
        case Req::Setup:
            if (!e.valid || !e.acknowledged) { request_drop(); return; }
            if (req_.slot == 3) headers_ = true;
            if (++init_step_ == 4) { state_ = AcquisitionState::Discovery; discovery_due_ = at; }
            break;
        case Req::Bitmap: bitmap_reply(e, at); break;
        case Req::Pid:
            emit(event(static_cast<int>(req_.slot), support_.supports(req_.slot),
                       e.outcome == Outcome::Ok ? e.value : std::nullopt, at, link_));
            break;
        case Req::Voltage:
            emit(adapter_voltage(e.outcome == Outcome::Ok ? e.answer : View{}, at));
            break;
        }
    }

    void bitmap_reply(const Evaluation &e, std::uint64_t at) {
        const int base = next_base_;
        if (e.bitmap_ok) {
            if (!base) ecu_seen_ = true;
            for (int pid : {0x0C, 0x5C, 0x0F, 0x42}) {
                if (support_.supports(static_cast<unsigned>(pid)) == false) emit(event(pid, false, {}, at, link_));
            }
            range_tries_ = 0;
            const int next = base + 32;
            // The last bit of this range says whether the next range exists.
            next_base_ = next <= 0xC0 && support_.supports(static_cast<unsigned>(next)) == true ? next : -1;
            discovery_due_ = at;
        } else if (!base || ++range_tries_ < cfg_.range_attempts) {
            discovery_due_ = at + cfg_.discovery_retry_ms;  // not evidence of anything: try again later
        } else {
            next_base_ = -1;  // give up on this range until the link is renewed; its PIDs stay unknown
        }
        if (state_ == AcquisitionState::Discovery && (next_base_ < 0 || discovery_due_ > at)) {
            state_ = AcquisitionState::Polling;
            polled_ = true;
            polling_since_ = at;
            poll_due_ = {};
            for (auto &due : poll_due_) due = at;
        }
    }

    AcquisitionConfig cfg_;
    AcquisitionState state_ = AcquisitionState::Idle;
    bool enabled_ = false;
    std::uint64_t now_ = 0;
    std::uint64_t link_ = 0;
    std::uint64_t connect_at_ = 0, connect_issued_ = 0, drop_issued_ = 0, polling_since_ = 0;
    bool drop_pending_ = false, headers_ = false, ecu_seen_ = false, polled_ = false, pending_ = false;
    unsigned failures_ = 0, consecutive_ = 0, init_step_ = 0, range_tries_ = 0;
    int next_base_ = 0;
    std::uint64_t discovery_due_ = 0;
    std::array<std::uint64_t, poll_count> poll_due_{};
    Request req_{};
    Support support_{};
    std::array<TelemetryEvent, 8> events_{};
    std::size_t events_head_ = 0, events_used_ = 0;
    AcquisitionStats stats_{};
};
} // namespace mfd::obd
