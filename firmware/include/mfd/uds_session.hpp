#pragma once
// The scanner's session state machine (#130), portable and driven by explicit events and a millisecond clock, like
// obd_acquisition.hpp. One request is outstanding at a time. Design: docs/research/did-scanner.md.
//
//   link_up -> Setup -> DtcStart (Mode 03) -> Probe -> Sweep -> DtcEnd (Mode 03) -> Poll
//                                       \-> Stopped (service 0x22 not available in the default session)
//   any phase -> Waiting when the ECU stops answering or the adapter voltage drops; the position is saved and the
//   log is closed, and the session resumes (with a fresh Mode 03 read) when the ECU answers again.
//
// Output is a queue of Events for the caller: log records, checkpoints (the caller flushes the log to the card, then
// writes the Progress to NVS), identifiers that answered, and log close/open requests. Only requests built by
// uds::make_wire() are ever offered for writing.
#include "mfd/uds_scan.hpp"
#include <array>
#include <cstdarg>
#include <cstdlib>
#include <iterator>

namespace mfd::uds {

struct Config {
    std::uint32_t deadline_ms = 3000;        // a request with no prompt by now is a Timeout
    std::uint32_t first_deadline_ms = 10000; // the first 0100 may include the adapter's protocol search
    std::uint32_t save_every = 32;           // checkpoint after this many identifiers
    std::uint32_t rescan = 32;               // power-up resume backs up this far
    std::uint32_t probe_count = 16;          // identifiers tried before judging whether 0x22 exists
    std::uint32_t nodata_check = 8;          // this many NO DATA in a row triggers a 0100 liveness check
    std::uint32_t max_failures = 3;          // adapter timeouts or errors in a row before the link is dropped
    std::uint32_t poll_period_ms = 1000;     // the polling phase, one pass over the answered identifiers
    std::uint32_t voltage_period_ms = 5000;  // ATRV in polling
    std::uint32_t waiting_ping_ms = 2000;    // 0100 and ATRV while waiting for the ECU
    double low_voltage_v = 9.0;              // below this the supply is treated as gone (not measured on the bike)
    std::uint32_t retries = 2;               // an erroring identifier is retried this often, then recorded and skipped
};

enum class Phase : std::uint8_t { Idle, Setup, DtcStart, Probe, Sweep, DtcEnd, Poll, Waiting, Stopped };
inline View name(Phase p) {
    constexpr View n[] = {"idle", "setup", "dtc-start", "probe", "sweep", "dtc-end", "poll", "waiting", "stopped"};
    return n[static_cast<unsigned>(p)];
}

struct Event {
    enum class Kind : std::uint8_t { Record, Checkpoint, Answered, CloseLog, OpenLog };
    Kind kind = Kind::Record;
    char tag = 0;                // Record: the record kind letter
    std::uint16_t did = 0;       // Answered
    Progress progress{};         // Checkpoint
    std::array<char, 300> body{};
    std::size_t length = 0;
    View text() const { return View(body.data(), length); }
};

class Session {
public:
    static constexpr std::size_t max_answered = 256;
    static constexpr std::size_t queue_size = 16;

    Session(const Config &config, const Progress &saved, const std::uint16_t *answered, std::size_t answered_count,
            bool resumed)
        : cfg_(config), progress_(saved), tuner_(saved.gap_level) {
        for (std::size_t i = 0; i < answered_count && i < max_answered; ++i) answered_[answered_count_++] = answered[i];
        progress_.answered = std::uint32_t(answered_count_);
        end_ = tier_end(progress_.flags & Progress::Full ? Tier::C : Tier::B);
        ordinal_ = resumed ? resume_ordinal(saved, cfg_.rescan) : saved.ordinal;
        if (saved.flags & Progress::SweepDone) {
            if (saved.ordinal >= end_) { sweep_done_ = true; ordinal_ = saved.ordinal; }  // nothing left to scan
            else progress_.flags &= std::uint8_t(~Progress::SweepDone);                    // a wider tier was enabled
        }
        if (progress_.flags & Progress::Unsupported) phase_ = Phase::Stopped;
        ++progress_.sessions;
    }

    Phase phase() const { return phase_; }
    const Progress &progress() const { return progress_; }
    const RateTuner &tuner() const { return tuner_; }
    std::uint32_t ordinal() const { return ordinal_; }
    std::size_t answered_count() const { return answered_count_; }
    double volts() const { return volts_; }  // last ATRV reading, 0 if none yet
    bool pending() const { return pending_; }
    bool want_drop() const { return drop_; }
    void clear_drop() { drop_ = false; }
    std::uint32_t reply_count() const { return replies_; }

    // The adapter link became ready or went away.
    void link_up(std::uint64_t now) {
        pending_ = false;
        drop_ = false;
        failures_ = nodata_run_ = 0;
        setup_i_ = 0;
        setup_failures_ = 0;
        if (phase_ == Phase::Stopped) return;
        if (phase_ == Phase::Idle || phase_ == Phase::Waiting) {
            if (phase_ == Phase::Idle && had_phase_) emit_open();
        }
        resume_phase_ = (phase_ == Phase::Sweep || phase_ == Phase::Probe || phase_ == Phase::Poll) ? phase_ : resume_phase_;
        phase_ = Phase::Setup;
        not_before_ = now;
        note("link up");
    }
    void link_down(std::uint64_t now) {
        (void)now;
        pending_ = false;
        if (phase_ == Phase::Stopped || phase_ == Phase::Idle) return;
        enter_waiting("link down", true);
        phase_ = Phase::Idle;  // no link: nothing to ping until it is back
    }

    // A request to write now, or nothing. The caller writes it and then feeds replies to notify().
    std::optional<Wire> next_write(std::uint64_t now) {
        if (pending_ || phase_ == Phase::Idle || phase_ == Phase::Stopped || now < not_before_) return {};
        std::optional<Wire> wire;
        Kind kind = Kind::Did;
        switch (phase_) {
        case Phase::Setup: {
            constexpr View cmds[] = {"ATE0", "ATL0", "ATS1", "ATH1", "ATRV", "0100"};
            if (setup_i_ >= std::size(cmds)) return {};
            wire = make_wire(cmds[setup_i_]);
            kind = setup_i_ == 4 ? Kind::Voltage : setup_i_ == 5 ? Kind::Ping : Kind::Setup;
            break;
        }
        case Phase::DtcStart: case Phase::DtcEnd:
            wire = make_wire("03");
            kind = Kind::Dtc;
            break;
        case Phase::Waiting:
            if (now < ping_at_) return {};
            ping_voltage_ = !ping_voltage_;
            wire = make_wire(ping_voltage_ ? "ATRV" : "0100");
            kind = ping_voltage_ ? Kind::Voltage : Kind::Ping;
            break;
        case Phase::Probe: case Phase::Sweep:
            if (liveness_) { wire = make_wire("0100"); kind = Kind::Ping; break; }
            while (ordinal_ < end_) {
                const auto did = did_at(ordinal_);
                if (did && identifying(*did)) { ++ordinal_; continue; }
                break;
            }
            if (ordinal_ >= end_) { finish_sweep(now); return next_write(now); }
            current_did_ = *did_at(ordinal_);
            wire = did_wire(current_did_);
            break;
        case Phase::Poll: {
            if (liveness_) { wire = make_wire("0100"); kind = Kind::Ping; break; }
            if (poll_i_ == 0 && now < cycle_at_) return {};
            if (poll_i_ == 0) cycle_start_ = now;
            const std::size_t refs = 2;
            if (poll_i_ < answered_count_) {
                current_did_ = answered_[poll_i_];
                wire = did_wire(current_did_);
            } else if (poll_i_ < answered_count_ + refs) {
                wire = make_wire(poll_i_ == answered_count_ ? "0111" : "010C");
                kind = Kind::Ref;
            } else if (now >= voltage_at_) {
                wire = make_wire("ATRV");
                kind = Kind::Voltage;
            } else {
                end_poll_cycle(now);
                return {};
            }
            break;
        }
        default: return {};
        }
        if (!wire) return {};
        pending_ = true;
        pending_kind_ = kind;
        sent_ms_ = now;
        deadline_ms_ = now + (phase_ == Phase::Setup && setup_i_ == 5 ? cfg_.first_deadline_ms : cfg_.deadline_ms);
        return wire;
    }

    // The adapter's reply to the outstanding request (everything up to and including the prompt).
    void notify(View text, bool prompt, bool overflow, std::uint64_t now) {
        if (!pending_) return;
        reply(text, prompt, true, overflow, now);
    }
    // The adapter link refused the write of the request just offered: counts as an adapter failure.
    void write_failed(std::uint64_t now) {
        if (!pending_) return;
        pending_ = false;
        record('S', "write failed");
        fail(now);
    }
    // Call regularly. A request still unanswered at its deadline is a Timeout.
    void tick(std::uint64_t now) {
        if (pending_ && now >= deadline_ms_) reply({}, false, false, false, now);
    }

    bool take_event(Event &out) {
        if (!queued_) return false;
        out = queue_[head_];
        head_ = (head_ + 1) % queue_size;
        --queued_;
        return true;
    }
    std::uint32_t events_dropped() const { return dropped_; }

private:
    enum class Kind : std::uint8_t { Setup, Ping, Voltage, Dtc, Did, Ref };

    void push(const Event &e) {
        if (queued_ == queue_size) { ++dropped_; return; }
        queue_[(head_ + queued_) % queue_size] = e;
        ++queued_;
    }
    void record(char tag, const char *fmt, ...) __attribute__((format(printf, 3, 4))) {
        Event e;
        e.kind = Event::Kind::Record;
        e.tag = tag;
        va_list args;
        va_start(args, fmt);
        const int n = std::vsnprintf(e.body.data(), e.body.size(), fmt, args);
        va_end(args);
        e.length = n < 0 ? 0 : std::min<std::size_t>(std::size_t(n), e.body.size() - 1);
        push(e);
    }
    void note(const char *text) { record('S', "%s phase=%.*s ordinal=%u", text, int(name(phase_).size()), name(phase_).data(), unsigned(ordinal_)); }
    void emit_checkpoint(const char *why) {
        Event e;
        e.kind = Event::Kind::Checkpoint;
        progress_.ordinal = ordinal_;
        progress_.answered = std::uint32_t(answered_count_);
        progress_.gap_level = std::uint8_t(tuner_.level());
        e.progress = progress_;
        push(e);
        record('R', "%s ordinal=%u answered=%u gap_ms=%u level=%u cap=%u replies=%u", why, unsigned(ordinal_),
               unsigned(answered_count_), unsigned(tuner_.gap_ms()), tuner_.level(), tuner_.cap(), unsigned(replies_));
    }
    void emit_open() { Event e; e.kind = Event::Kind::OpenLog; push(e); }
    void enter_waiting(const char *why, bool close) {
        if (phase_ != Phase::Waiting) {
            if (phase_ == Phase::Sweep || phase_ == Phase::Probe || phase_ == Phase::Poll) resume_phase_ = phase_;
            had_phase_ = true;
        }
        note(why);
        emit_checkpoint(why);
        if (close) { Event e; e.kind = Event::Kind::CloseLog; push(e); }
        phase_ = Phase::Waiting;
        ping_at_ = 0;
        ping_voltage_ = false;
        liveness_ = false;
        failures_ = nodata_run_ = 0;
    }
    void finish_sweep(std::uint64_t now) {
        sweep_done_ = true;
        progress_.flags |= Progress::SweepDone;
        ordinal_ = end_;
        emit_checkpoint("sweep complete");
        phase_ = Phase::DtcEnd;
        not_before_ = now;
    }
    void end_poll_cycle(std::uint64_t now) {
        poll_i_ = 0;
        cycle_at_ = cycle_start_ + cfg_.poll_period_ms;
        if (cycle_at_ < now) cycle_at_ = now;
    }
    bool answered_has(std::uint16_t did) const {
        for (std::size_t i = 0; i < answered_count_; ++i) if (answered_[i] == did) return true;
        return false;
    }
    static void hex(char *out, const std::uint8_t *data, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) std::snprintf(out + 2 * i, 3, "%02X", unsigned(data[i]));
        out[2 * n] = '\0';
    }
    void paced(std::uint64_t now) { not_before_ = now + tuner_.gap_ms(); }

    // One adapter-level failure (timeout, bus error, bad frames) or success.
    void fail(std::uint64_t now) {
        tuner_.unclean();
        if (++failures_ >= cfg_.max_failures) {
            drop_ = true;
            failures_ = 0;
            enter_waiting("adapter not answering", true);
            phase_ = Phase::Idle;  // the caller drops the link; link_up restarts at Setup
        } else {
            paced(now);
        }
    }

    void reply(View text, bool prompt, bool timely, bool overflow, std::uint64_t now) {
        pending_ = false;
        ++replies_;
        const Kind kind = pending_kind_;
        switch (kind) {
        case Kind::Setup: {
            const bool ok = prompt && timely && !overflow && text.find("OK") != View::npos;
            record('S', "setup idx=%u ok=%d", unsigned(setup_i_), ok ? 1 : 0);
            if (ok) { ++setup_i_; setup_failures_ = 0; paced(now); }
            else if (++setup_failures_ >= cfg_.max_failures) fail(now);
            else paced(now);
            return;
        }
        case Kind::Voltage: {
            const auto v = parse_volts(text);
            if (v) volts_ = *v;
            record('V', "volts=%s", v ? fmt_volts(*v) : "none");
            if (phase_ == Phase::Setup) ++setup_i_;  // ATRV is informational: carry on after one try
            if (phase_ == Phase::Poll) { voltage_at_ = now + cfg_.voltage_period_ms; ++poll_i_; }
            if (v && *v < cfg_.low_voltage_v && phase_ != Phase::Waiting) { enter_waiting("supply voltage low", true); return; }
            paced(now);
            return;
        }
        case Kind::Ping: {
            const auto m = assemble("0100", text, prompt, timely, overflow);
            const bool alive = m.result == Result::Positive && m.size >= 2 && m.bytes[0] == 0x41 && m.bytes[1] == 0x00;
            record('S', "ping 0100 alive=%d result=%.*s", alive ? 1 : 0, int(name(m.result).size()), name(m.result).data());
            liveness_ = false;
            if (alive) {
                failures_ = nodata_run_ = unverified_ = 0;
                if (phase_ == Phase::Setup) { ++setup_i_; phase_ = Phase::DtcStart; }
                else if (phase_ == Phase::Waiting) {
                    emit_open();
                    note("ecu answering again");
                    phase_ = Phase::DtcStart;
                }
                paced(now);
            } else if (phase_ == Phase::Waiting) {
                ping_at_ = now + cfg_.waiting_ping_ms;
            } else if (phase_ == Phase::Setup) {
                if (++setup_failures_ >= cfg_.max_failures) enter_waiting("ecu not answering at start", false);
                else paced(now);
            } else {
                // The NO DATA replies since the last proof of life may have been the ECU going quiet, not answers:
                // take those positions back so they are scanned again.
                ordinal_ -= std::min(unverified_, ordinal_);
                unverified_ = 0;
                enter_waiting("ecu stopped answering", true);
            }
            return;
        }
        case Kind::Dtc: {
            obd::DtcRead read;
            read.reset(obd::DtcMode::Stored, 1, now);
            dtc_.parse(obd::DtcMode::Stored, text, true, {prompt, timely, overflow}, read);
            char line[200];
            obd::format_dtc(read, line, sizeof line);
            record('C', "%s window=%s", line, phase_ == Phase::DtcStart ? "start" : "end");
            if (phase_ == Phase::DtcStart) phase_ = resume_phase_ == Phase::Poll || sweep_done_ ? Phase::Poll : next_scan_phase();
            else phase_ = Phase::Poll;
            note("dtc read");
            paced(now);
            return;
        }
        case Kind::Ref: {
            const std::uint16_t pid = poll_i_ == answered_count_ ? 0x0111 : 0x010C;
            const auto m = assemble(pid == 0x0111 ? "0111" : "010C", text, prompt, timely, overflow);
            char data[2 * 8 + 1] = "";
            if (m.result == Result::Positive && m.size > 2) hex(data, m.bytes.data() + 2, std::min<std::size_t>(m.size - 2, 8));
            record('M', "%04X,%c,%s", unsigned(pid), letter(m.result), data);
            ++poll_i_;
            if (!conclusive(m.result) && m.result != Result::Positive) { fail(now); return; }
            failures_ = 0;
            paced(now);
            return;
        }
        case Kind::Did: break;
        }

        // A service 0x22 identifier, in Probe, Sweep or Poll.
        const Reply r = parse_reply(current_did_, text, prompt, timely, overflow);
        char data[2 * Reply::max_data + 1] = "";
        char tail[2 * Reply::max_data + 24];
        const bool polling = phase_ == Phase::Poll;
        if (r.result == Result::Positive) {
            hex(data, r.data.data(), std::min<std::size_t>(r.length, r.data.size()));
            std::snprintf(tail, sizeof tail, "%04X,P,%u,%s", unsigned(current_did_), unsigned(r.length), data);
        } else if (r.result == Result::Negative) {
            std::snprintf(tail, sizeof tail, "%04X,N,%02X,", unsigned(current_did_), unsigned(r.nrc));
        } else {
            std::snprintf(tail, sizeof tail, "%04X,%c,,", unsigned(current_did_), letter(r.result));
        }
        record(polling ? 'K' : 'Q', "%s", tail);

        if (conclusive(r.result) || r.result == Result::Unexpected) { tuner_.clean(); failures_ = 0; }
        if (r.result == Result::NoData && !polling) ++unverified_;
        else if (conclusive(r.result)) unverified_ = 0;
        if (r.result == Result::NoData) {
            if (++nodata_run_ >= cfg_.nodata_check) { liveness_ = true; nodata_run_ = 0; }
        } else if (conclusive(r.result)) {
            nodata_run_ = 0;
        }
        if (r.result == Result::Positive && !answered_has(current_did_) && answered_count_ < max_answered) {
            answered_[answered_count_++] = current_did_;
            Event e;
            e.kind = Event::Kind::Answered;
            e.did = current_did_;
            e.length = std::size_t(std::snprintf(e.body.data(), e.body.size(), "%04X,%u,%s", unsigned(current_did_),
                                                 unsigned(r.length), data));
            push(e);
        }
        if (!conclusive(r.result) && r.result != Result::Unexpected) {
            // An error, bad frames, overflow or a timeout. Retry the same identifier, then record it and move on.
            if (!polling && ++retried_ > cfg_.retries) { retried_ = 0; advance(now); }
            fail(now);
            return;
        }
        retried_ = 0;
        if (polling) ++poll_i_;
        else advance(now);
        if (phase_ == Phase::Probe || phase_ == Phase::Sweep) judge(r);
        paced(now);
    }

    Phase next_scan_phase() const { return (progress_.flags & Progress::ProbeDone) ? Phase::Sweep : Phase::Probe; }

    void advance(std::uint64_t now) {
        (void)now;
        ++ordinal_;
        ++scanned_;
        if (phase_ == Phase::Sweep && ordinal_ % cfg_.save_every == 0) emit_checkpoint("checkpoint");
    }

    // After each identifier: the probe verdict.
    void judge(const Reply &r) {
        if (phase_ != Phase::Probe) return;
        if (proves_service(r)) proved_ = true;
        if (denies_service(r)) ++denied_;
        if (scanned_probe() >= cfg_.probe_count) {
            if (proved_ || !denied_) {
                // Either proven, or nothing was denied (all silent): carry on; silence is not a refusal.
                progress_.flags |= Progress::ProbeDone;
                record('S', "probe done proved=%d denied=%u", proved_ ? 1 : 0, unsigned(denied_));
                phase_ = Phase::Sweep;
            } else {
                progress_.flags |= Progress::Unsupported;
                record('S', "service 0x22 not available in the default session: denied=%u of %u; stopping, no escalation",
                       unsigned(denied_), unsigned(cfg_.probe_count));
                emit_checkpoint("unsupported");
                phase_ = Phase::Stopped;
            }
        }
    }
    std::uint32_t scanned_probe() const { return scanned_; }

    static std::optional<double> parse_volts(View text) {
        const auto v = text.find('V');
        if (v == View::npos) return {};
        double whole = 0, scale = 1;
        bool digit = false, dot = false;
        std::size_t i = text.rfind(' ', v);
        i = i == View::npos ? 0 : i + 1;
        const auto cr = text.find_last_of("\r\n", v);
        if (cr != View::npos && cr + 1 > i) i = cr + 1;
        for (; i < v; ++i) {
            const char c = text[i];
            if (c == '.' && !dot) { dot = true; continue; }
            if (c < '0' || c > '9') return {};
            digit = true;
            if (dot) { scale *= 0.1; whole += (c - '0') * scale; } else whole = whole * 10 + (c - '0');
        }
        if (!digit) return {};
        return whole;
    }
    const char *fmt_volts(double v) { std::snprintf(volts_text_, sizeof volts_text_, "%.1f", v); return volts_text_; }

    Config cfg_;
    Progress progress_;
    RateTuner tuner_;
    Phase phase_ = Phase::Idle, resume_phase_ = Phase::Idle;
    std::array<std::uint16_t, max_answered> answered_{};
    std::size_t answered_count_ = 0;
    std::uint32_t ordinal_ = 0, end_ = 0, scanned_ = 0, retried_ = 0, replies_ = 0, dropped_ = 0;
    std::uint32_t failures_ = 0, nodata_run_ = 0, unverified_ = 0, denied_ = 0, setup_failures_ = 0;
    std::size_t setup_i_ = 0, poll_i_ = 0;
    std::uint16_t current_did_ = 0;
    std::uint64_t not_before_ = 0, sent_ms_ = 0, deadline_ms_ = 0, ping_at_ = 0, cycle_at_ = 0, cycle_start_ = 0,
                  voltage_at_ = 0;
    bool pending_ = false, drop_ = false, liveness_ = false, proved_ = false, sweep_done_ = false, had_phase_ = false,
         ping_voltage_ = false;
    Kind pending_kind_ = Kind::Setup;
    std::array<Event, queue_size> queue_{};
    std::size_t head_ = 0, queued_ = 0;
    obd::DtcReader dtc_;
    char volts_text_[12] = "";
    double volts_ = 0;
};
} // namespace mfd::uds
