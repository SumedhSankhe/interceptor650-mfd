#pragma once
// Read-only OBD telemetry acquisition state machine for an ELM327-style adapter (Vgate iCar Pro BLE).
//
// Pure logic. No BLE, RTOS, display, storage or threads. The caller owns every side effect and drives this
// class with explicit events and a monotonic millisecond clock:
//
//   inputs   start/stop, link_up/link_down(link id), notify(link id, bytes), write_failed, connect_failed, tick
//   outputs  next_action(): Connect, Write(wire bytes), Drop or None;   take_event(): TelemetryEvent;
//            take_parameter(): ParameterEvent (obd_parameters.hpp);   peek_dtc()/pop_dtc(): DtcRead (obd_dtc.hpp)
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
// range 0120, 0140, ... only while the previous bitmap's last bit is set) -> polling, one request outstanding at
// a time. A Mode 01 PID is polled only when a bitmap that was read on this link advertises it.
//
// Poll schedule (every interval is configurable in AcquisitionConfig). Items are due on their own interval and
// are served one at a time:
//   priority  010C, 015C, 010F, ATRV, 1000 ms each. They are always served before anything else that is due, so
//             their cadence does not depend on how many other PIDs the ECU advertises.
//   medium    0111 010B 0104 010E 010D 0105 0142 and, since #127, 0106 0108 (short-term trims) and 0103 (fuel
//             system status), 3000 ms each, in turn: earliest due first. Owner, 2026-12-02: 1 s did not fit the link
//             once replies averaged over about 110 ms. The #127 additions are three more requests per 3 s (the
//             trims were every 10 s and 0103 every 60 s) so loop status and trim can be binned against MAP and RPM.
//   slow      0107 0109 (long-term trims, constant in the 2026-12-03 ride) 011F 012F, every 10 s after the last read.
//   status    0101 (warning light and stored-code count), every 5 s on a fixed phase (poll_status_ms). It was in
//             the info tier (60 s); a warning light that comes on while riding now shows within about 5 s plus one
//             request. Cost: 0.2 requests a second, taken from the groups below the priority group, never from it.
//   info      0112 011C 0121, once per link, then every 60 s after the last read.
//   codes     Mode 03, 07, 0A, once per link after the first bitmap was read, then every 60 s after the last read.
//             Read trigger: when a valid 0101 reply differs in its first byte (warning light or stored-code count)
//             from the previous valid 0101 on the same link, all three are due at once and are served before every
//             item except the priority group, so the list on the display follows the lamp within a few requests.
//             The 60 s repeat stays: pending codes (07) are not counted by 0101, and a list older than 180 s is no
//             longer trusted (DtcStore::default_stale_ms). Three requests a minute is 0.05 requests a second.
// Everything below the priority group is served earliest-due-first, so a busy bus slows medium PIDs down evenly
// (their staleness limit is 3 x the interval, floor 3 s, see obd_parameters.hpp) and never starves slow ones.
// The four telemetry PIDs/ATRV feed TelemetryEvent exactly as before. Every PID is also reported as a
// ParameterEvent. 0142 is reported only that way, never to Telemetry. Trouble-code reads are reported as DtcRead.
//
// Read-only. Every command is taken from the constant table `wire_requests` in obd.hpp through request(),
// which is the exact allowlist shared with tools/ble/obd_discovery.py. No command comes from a caller string.
// Nothing here resets or stores adapter settings (ATZ, ATSP, ATWS, ATCV, ATPP). The only non-Mode-01 requests
// are the read-only trouble-code services 03, 07 and 0A and, once per boot, the Mode 09 reads 0900, 0904 (CALID)
// and 0906 (CVN) (obd_mode09.hpp). Mode 02, 04 (clear), 08 and every other Mode 09 PID (above all VIN 0902) are
// never issued.
//
// Mode 09, once per boot (per Acquisition object, so it survives a reconnect). After the first Mode 01 bitmap was
// read and polling began, 0900 is requested, then 0904 and 0906 only if 0900 advertises them. A request goes out
// only when no priority item is due, so RPM, oil, IAT and ATRV keep their rate. A definite answer (a reply, NO
// DATA or a negative response) ends a request; a timeout or a malformed reply is tried once more, then given up
// for this boot. If 0900 is not answered 0904 and 0906 are not requested. Replies are reported through
// take_mode09() and logged by the transport.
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
#include "mfd/obd_dtc.hpp"
#include "mfd/obd_mode09.hpp"
#include "mfd/obd_parameters.hpp"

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
    std::uint32_t poll_medium_ms = 3000;      // 0111 010B 0104 010E 010D 0105 0142 0106 0108 0103 (owner, 2026-12-02: fits the link at 60-250 ms replies; 0106 0108 0103 added for #127)
    std::uint32_t poll_slow_ms = 10000;       // 0107 0109 011F 012F
    std::uint32_t poll_info_ms = 60000;       // 0112 011C 0121; also once per link
    std::uint32_t poll_status_ms = 5000;      // 0101 (warning light, stored-code count); also once per link
    std::uint32_t dtc_ms = 60000;             // Modes 03, 07, 0A; also once per link after discovery
    bool favour_key = false;                  // fast profile: 010B, 0111, 0103 before the other medium items (see fast_profile)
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
    std::uint64_t dtc_triggers = 0;      // 0101 changed its first byte on a link: trouble codes re-read at once
};

// The fast profile (#127, for a high-RPM highway run): the whole medium group (0111 010B 0104 010E 010D and the
// short-term trims 0106 0108 and the loop status 0103) is read every second instead of every three. The priority
// group is unchanged and always served first, the long-term trims stay at 10 s. At about 12 requests a second it needs
// replies of roughly 60 ms each. With slower replies the link saturates: MAP (010B), throttle (0111) and the loop
// status (0103) keep their 1 s, the status word 0101 its 5 s and the code reads their 60 s (bike status), the other
// medium items stretch (an item three intervals overdue is served like a key
// item, so none starves), and the priority group is never affected. Measured rates:
// docs/verification/obd/fast-profile.md. `live` selects it with MFD_OBD_FAST_PROFILE.
inline AcquisitionConfig fast_profile(AcquisitionConfig c = {}) {
    c.poll_medium_ms = 1000;
    c.favour_key = true;
    return c;
}

// The store settings that match an acquisition config: each tier's staleness follows its poll interval.
inline ParameterConfig parameter_config(const AcquisitionConfig &c) {
    ParameterConfig p;
    p.interval_ms = {std::max({c.poll_rpm_ms, c.poll_oil_ms, c.poll_intake_ms}), c.poll_medium_ms, c.poll_slow_ms,
                     c.poll_info_ms, c.poll_status_ms};
    return p;
}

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

    std::optional<ParameterEvent> take_parameter() {
        if (!params_used_) return {};
        const auto event = params_[params_head_];
        params_head_ = (params_head_ + 1) % params_.size();
        --params_used_;
        return event;
    }
    // The next undelivered trouble-code read, or nullptr. It stays valid until pop_dtc(). A newer read of the same
    // mode replaces an undelivered one (counted in events_dropped).
    const DtcRead *peek_dtc() const {
        for (std::size_t i = 0; i < dtc_.size(); ++i) if (dtc_ready_[i]) return &dtc_[i];
        return nullptr;
    }
    // The same read, writable, so a transport adapter can re-tag its `link` with the application's ECU
    // generation in place instead of copying the read (about 1 KB) onto a task stack.
    DtcRead *peek_dtc() {
        for (std::size_t i = 0; i < dtc_.size(); ++i) if (dtc_ready_[i]) return &dtc_[i];
        return nullptr;
    }
    void pop_dtc() {
        for (std::size_t i = 0; i < dtc_.size(); ++i) if (dtc_ready_[i]) { dtc_ready_[i] = false; return; }
    }

    // The next undelivered Mode 09 read (0900, 0904 or 0906), oldest first. Its `link` is the acquisition link id.
    std::optional<Mode09Read> take_mode09() {
        if (!m09_used_) return {};
        const auto read = m09_[m09_head_];
        m09_head_ = (m09_head_ + 1) % m09_.size();
        --m09_used_;
        return read;
    }
    // True once the Mode 09 sequence is finished for this boot, whatever it found.
    bool mode09_done() const { return m09_stage_ >= mode09_count; }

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
    enum class Req : std::uint8_t { Setup, Bitmap, Pid, Voltage, Dtc, Mode09 };
    enum class PollKind : std::uint8_t { Pid, Voltage, Dtc };
    struct PollItem { View command; unsigned pid; PollKind kind; DtcMode mode; };
    struct Request {
        Req kind = Req::Setup;
        View name{};
        unsigned slot = 0;             // Setup: step. Bitmap: base. Pid: PID. Dtc: DtcMode.
        std::uint64_t deadline_at = 0;
        std::uint64_t grace_until = 0;
        std::uint64_t prompt_ms = 0;
        AcquisitionState resume = AcquisitionState::Polling;
        Assembler assembler{};
    };
    static constexpr View setup_commands[] = {"ATE0", "ATL0", "ATS1", "ATH1"};
    // The poll table. Index order breaks ties. The first `priority_items` entries are the priority group.
    static constexpr PollItem polls[] = {
        {"010C", 0x0C, PollKind::Pid, DtcMode::Stored}, {"015C", 0x5C, PollKind::Pid, DtcMode::Stored},
        {"010F", 0x0F, PollKind::Pid, DtcMode::Stored}, {"ATRV", 0, PollKind::Voltage, DtcMode::Stored},
        {"0111", 0x11, PollKind::Pid, DtcMode::Stored}, {"010B", 0x0B, PollKind::Pid, DtcMode::Stored},
        {"0104", 0x04, PollKind::Pid, DtcMode::Stored}, {"010E", 0x0E, PollKind::Pid, DtcMode::Stored},
        {"010D", 0x0D, PollKind::Pid, DtcMode::Stored}, {"0105", 0x05, PollKind::Pid, DtcMode::Stored},
        {"0142", 0x42, PollKind::Pid, DtcMode::Stored},
        {"0106", 0x06, PollKind::Pid, DtcMode::Stored}, {"0107", 0x07, PollKind::Pid, DtcMode::Stored},
        {"0108", 0x08, PollKind::Pid, DtcMode::Stored}, {"0109", 0x09, PollKind::Pid, DtcMode::Stored},
        {"011F", 0x1F, PollKind::Pid, DtcMode::Stored}, {"012F", 0x2F, PollKind::Pid, DtcMode::Stored},
        {"0101", 0x01, PollKind::Pid, DtcMode::Stored}, {"0103", 0x03, PollKind::Pid, DtcMode::Stored},
        {"0112", 0x12, PollKind::Pid, DtcMode::Stored}, {"011C", 0x1C, PollKind::Pid, DtcMode::Stored},
        {"0121", 0x21, PollKind::Pid, DtcMode::Stored},
        {"03", 0, PollKind::Dtc, DtcMode::Stored}, {"07", 0, PollKind::Dtc, DtcMode::Pending},
        {"0A", 0, PollKind::Dtc, DtcMode::Permanent}};
    static constexpr unsigned poll_count = sizeof(polls) / sizeof(polls[0]);
    static constexpr unsigned priority_items = 4;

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
        if (r.kind == Req::Pid) {
            if (r.slot != 0x42) emit(event(static_cast<int>(r.slot), support_.supports(r.slot), {}, at, link_));
            emit_parameter(r.slot, Quality::Error, nullptr, at);
        } else if (r.kind == Req::Voltage) {
            emit(adapter_voltage(View{}, at));
        } else if (r.kind == Req::Dtc) {
            DtcRead &out = dtc_slot(static_cast<DtcMode>(r.slot), at);
            out.status = DtcStatus::Timeout;
        } else if (r.kind == Req::Mode09) {
            Mode09Read &out = m09_push(static_cast<Mode09Pid>(r.slot), at);
            out.status = Mode09Status::Timeout;
            m09_finished(out);
        }
    }
    // The next free slot of the Mode 09 queue, reset for a read that happened at `at`. The oldest undelivered read is
    // dropped (and counted) if the queue is full.
    Mode09Read &m09_push(Mode09Pid pid, std::uint64_t at) {
        if (m09_used_ == m09_.size()) {
            m09_head_ = (m09_head_ + 1) % m09_.size();
            --m09_used_;
            ++stats_.events_dropped;
        }
        Mode09Read &read = m09_[(m09_head_ + m09_used_) % m09_.size()];
        ++m09_used_;
        read.reset(pid, link_, at);
        return read;
    }
    // Moves the once-per-boot sequence on after a request ended. 0904 and 0906 follow only a 0900 reply that
    // advertises them.
    void m09_finished(const Mode09Read &read) {
        const bool definite = read.status == Mode09Status::Ok || read.status == Mode09Status::NoData ||
                              read.status == Mode09Status::Negative;
        if (!definite && ++m09_tries_ < 2) return;  // one more try on the next opportunity
        m09_tries_ = 0;
        if (read.pid == Mode09Pid::Supported) {
            if (read.status == Mode09Status::Ok) m09_bitmap_ = read;
            else { m09_stage_ = mode09_count; return; }  // 0900 unanswered: nothing is known to be supported
        }
        do { ++m09_stage_; } while (m09_stage_ < mode09_count &&
                                    mode09_advertises(m09_bitmap_, mode09_pid(static_cast<Mode09Pid>(m09_stage_))) != true);
    }
    void emit_parameter(unsigned pid, Quality quality, const ParameterReply *reply, std::uint64_t at) {
        if (params_used_ == params_.size()) { ++stats_.events_dropped; return; }
        ParameterEvent &event = params_[(params_head_ + params_used_) % params_.size()];
        event = ParameterEvent{};
        event.pid = static_cast<std::uint8_t>(pid);
        event.quality = quality;
        event.link = link_;
        event.acquired_ms = at;
        if (reply) { event.raw_len = reply->raw_len; event.raw = reply->raw; }
        ++params_used_;
    }
    // The result slot of a mode, reset for a read that happened at `at`. No copy of a DtcRead is ever made.
    DtcRead &dtc_slot(DtcMode mode, std::uint64_t at) {
        const auto index = static_cast<std::size_t>(mode);
        if (dtc_ready_[index]) ++stats_.events_dropped;
        dtc_ready_[index] = true;
        dtc_[index].reset(mode, link_, at);
        return dtc_[index];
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
        params_head_ = params_used_ = 0;
        dtc_ready_ = {};
        dtc_urgent_ = {};
        have_status_ = false;
        status_a_ = 0;
        m09_head_ = m09_used_ = 0;  // undelivered reads belong to the old link. The once-per-boot stage is kept.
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
            // Priority group first, then earliest due; ties go to the table order. With favour_key (fast profile) the
            // key items 010B, 0111, 0103, 0101 and the code reads come before the rest of the medium group, and any other item that is
            // already three intervals overdue is treated like a key item, so a saturated link stretches the others but
            // never starves them.
            auto rank = [&](unsigned i) {
                if (i < priority_items) return 0;
                if (polls[i].kind == PollKind::Dtc && dtc_urgent_[static_cast<unsigned>(polls[i].mode)]) return 1;
                if (!cfg_.favour_key) return 2;
                // Key items. 0101 (bike status, 0.2 requests a second) and the code reads (0.05) join them, so a
                // saturated link still reads the warning light every 5 s and the codes every 60 s.
                const bool key = (polls[i].kind == PollKind::Pid &&
                                  (polls[i].pid == 0x0B || polls[i].pid == 0x11 || polls[i].pid == 0x03 ||
                                   polls[i].pid == 0x01)) ||
                                 polls[i].kind == PollKind::Dtc;
                return key || now - poll_due_[i] >= 3ull * interval(i) ? 1 : 2;
            };
            for (unsigned i = 0; i < poll_count; ++i) {
                if (poll_due_[i] > now) continue;
                if (polls[i].kind == PollKind::Pid && support_.supports(polls[i].pid) != true) continue;
                if (polls[i].kind == PollKind::Dtc && !ecu_seen_) continue;  // only after a bitmap was read
                if (pick >= 0) {
                    const auto p = static_cast<unsigned>(pick);
                    if (rank(i) > rank(p)) continue;
                    if (rank(i) == rank(p) && poll_due_[i] >= poll_due_[p]) continue;
                }
                pick = static_cast<int>(i);
            }
            // The once-per-boot Mode 09 reads go in front of everything except a due priority item.
            if (ecu_seen_ && m09_stage_ < mode09_count && (pick < 0 || static_cast<unsigned>(pick) >= priority_items)) {
                kind = Req::Mode09;
                slot = m09_stage_;
                name = mode09_command(static_cast<Mode09Pid>(m09_stage_));
                pick = -1;
            } else {
                if (pick < 0) return {};
                const auto i = static_cast<unsigned>(pick);
                kind = polls[i].kind == PollKind::Pid ? Req::Pid : polls[i].kind == PollKind::Voltage ? Req::Voltage : Req::Dtc;
                name = polls[i].command;
                slot = kind == Req::Dtc ? static_cast<unsigned>(polls[i].mode) : polls[i].pid;
            }
        } else {
            return {};
        }
        // Allowlist: the bytes come from the constant table or nothing is sent.
        const auto wire = request(name);
        if (!wire) { ++stats_.internal_errors; return {}; }
        if (pick >= 0) {
            const auto i = static_cast<unsigned>(pick);
            // Priority, medium and status items keep their phase (previous due time plus interval), so their rate
            // holds. Slow, once-per-link and code reads repeat one interval after they were last sent. They start
            // together at the link start, and this spreads them out instead of letting them arrive in one burst.
            const auto *def = polls[i].kind == PollKind::Pid ? find_param(polls[i].pid) : nullptr;
            const bool phase = i < priority_items || (def && (def->tier == ParamTier::Medium || def->tier == ParamTier::Status));
            poll_due_[i] = phase ? std::max(poll_due_[i] + interval(i), now) : now + interval(i);
            if (polls[i].kind == PollKind::Dtc) dtc_urgent_[static_cast<unsigned>(polls[i].mode)] = false;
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
        std::uint32_t ms = cfg_.dtc_ms;
        if (i < priority_items) {
            const std::uint32_t intervals[priority_items] = {cfg_.poll_rpm_ms, cfg_.poll_oil_ms, cfg_.poll_intake_ms,
                                                             cfg_.poll_voltage_ms};
            ms = intervals[i];
        } else if (polls[i].kind == PollKind::Pid) {
            const auto *def = find_param(polls[i].pid);
            const auto tier = def ? def->tier : ParamTier::Info;
            ms = tier == ParamTier::Medium ? cfg_.poll_medium_ms : tier == ParamTier::Slow ? cfg_.poll_slow_ms :
                 tier == ParamTier::Status ? cfg_.poll_status_ms : cfg_.poll_info_ms;
        }
        return std::max<std::uint32_t>(ms, 100);  // never faster than 10 Hz per item
    }

    // A prompt arrived in time.
    void process_reply() {
        pending_ = false;
        consecutive_ = 0;
        const auto at = req_.prompt_ms;
        if (req_.kind == Req::Dtc) {
            const auto mode = static_cast<DtcMode>(req_.slot);
            DtcRead &out = dtc_slot(mode, at);
            dtc_reader_.parse(mode, req_.assembler.text(), headers_, {true, true, req_.assembler.overflow}, out);
            return;
        }
        if (req_.kind == Req::Mode09) {
            const auto pid = static_cast<Mode09Pid>(req_.slot);
            Mode09Read &out = m09_push(pid, at);
            m09_reader_.parse(pid, req_.assembler.text(), headers_, {true, true, req_.assembler.overflow}, out);
            m09_finished(out);
            return;
        }
        const auto e = evaluate(req_.name, req_.assembler.text(), headers_,
                                {true, true, req_.assembler.overflow}, support_);
        switch (req_.kind) {
        case Req::Setup:
            if (!e.valid || !e.acknowledged) { request_drop(); return; }
            if (req_.slot == 3) headers_ = true;
            if (++init_step_ == 4) { state_ = AcquisitionState::Discovery; discovery_due_ = at; }
            break;
        case Req::Bitmap: bitmap_reply(e, at); break;
        case Req::Pid: {
            // Telemetry exactly as before, except 0142, which only the parameter store receives.
            if (req_.slot != 0x42)
                emit(event(static_cast<int>(req_.slot), support_.supports(req_.slot),
                           e.outcome == Outcome::Ok ? e.value : std::nullopt, at, link_));
            const auto reply = evaluate_parameter(req_.name, req_.assembler.text(), headers_,
                                                  {true, true, req_.assembler.overflow}, support_);
            const bool good = reply.outcome == Outcome::Ok && reply.have;
            emit_parameter(req_.slot, good ? Quality::Valid : Quality::Error, good ? &reply : nullptr, at);
            if (good && req_.slot == 0x01 && reply.raw_len >= 1) status_changed(reply.raw[0], at);
            break;
        }
        case Req::Voltage:
            emit(adapter_voltage(e.outcome == Outcome::Ok ? e.answer : View{}, at));
            break;
        case Req::Dtc: case Req::Mode09: break;  // handled above
        }
    }

    // A valid 0101 on this link. A different first byte (warning light bit 7, stored-code count bits 0-6) than the
    // previous valid 0101 of the same link makes the three trouble-code reads due now, ahead of everything below the
    // priority group. The first 0101 of a link only records the byte: the once-per-link read covers it.
    void status_changed(std::uint8_t byte_a, std::uint64_t at) {
        if (have_status_ && byte_a != status_a_) {
            ++stats_.dtc_triggers;
            for (unsigned i = 0; i < poll_count; ++i) {
                if (polls[i].kind != PollKind::Dtc) continue;
                poll_due_[i] = std::min(poll_due_[i], at);
                dtc_urgent_[static_cast<unsigned>(polls[i].mode)] = true;
            }
        }
        have_status_ = true;
        status_a_ = byte_a;
    }

    void bitmap_reply(const Evaluation &e, std::uint64_t at) {
        const int base = next_base_;
        if (e.bitmap_ok) {
            if (!base) ecu_seen_ = true;
            for (int pid : {0x0C, 0x5C, 0x0F, 0x42}) {
                if (support_.supports(static_cast<unsigned>(pid)) == false) emit(event(pid, false, {}, at, link_));
            }
            // Every known PID in the range just read whose bit is clear is Unsupported for the parameter store.
            for (const auto &def : param_defs) {
                if (def.pid > static_cast<unsigned>(base) && def.pid <= static_cast<unsigned>(base) + 32 &&
                    support_.supports(def.pid) == false) emit_parameter(def.pid, Quality::Unsupported, nullptr, at);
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
    std::array<ParameterEvent, 32> params_{};
    std::size_t params_head_ = 0, params_used_ = 0;
    // Trouble-code work areas live here, in the caller's (static) storage, never on a task stack.
    DtcReader dtc_reader_{};
    std::array<DtcRead, dtc_mode_count> dtc_{};
    std::array<bool, dtc_mode_count> dtc_ready_{};
    std::array<bool, dtc_mode_count> dtc_urgent_{};  // re-read requested by a change of 0101 (status_changed)
    bool have_status_ = false;                       // a valid 0101 was seen on this link
    std::uint8_t status_a_ = 0;                      // its first byte
    // Mode 09 (once per boot): the queue of reads, the reassembly workspace, the next request (0 0900, 1 0904,
    // 2 0906, 3 finished), failed tries of the current request and the 0900 reply once it arrived.
    std::array<Mode09Read, 4> m09_{};
    std::size_t m09_head_ = 0, m09_used_ = 0;
    Mode09Reader m09_reader_{};
    unsigned m09_stage_ = 0, m09_tries_ = 0;
    Mode09Read m09_bitmap_{};
    AcquisitionStats stats_{};
};
} // namespace mfd::obd
