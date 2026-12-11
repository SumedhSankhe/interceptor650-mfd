#pragma once
// The phone alert shown on the gen3 face (docs/research/phone-alerts.md): the active message alert or incoming-call alert,
// their timers, the "+N more" count and the clear. Portable and deterministic: no I/O, no clock of its own (the caller
// passes the monotonic time), no allocation. Host-tested by firmware/test/phone_alert_test.cpp.
//
// A message alert shows the app (as an icon) and the sender, never the message text. The newest message is shown. A new
// message while an alert is showing restarts the timer, replaces app and sender, and counts the message it replaced:
// `more` is the number of earlier messages of this run, shown as "+N more". After the timer runs out the alert is gone
// and the next message starts a new run with no count. The count stops at `more_max`.
//
// A call alert (stage 2) shows the caller (the title the phone sends: a name, or the number when the caller is not a
// contact; empty shows nothing) and the app's icon, full screen. It has no timer of its own: it clears when the phone
// removes the call's notification, when the phone link is lost, or, in case a removal never arrives, after the safety cap
// `call_max_ms`. A call beats a message: a message that arrives during a call is kept and drawn after the call clears,
// with a fresh `message_duration_ms` starting then; a message on show when a call starts is dropped. A second call
// replaces the first (the first one's removal, which carries another UID, changes nothing).
//
// A removed notification (read or dismissed on the phone) clears the alert when it is the one on show. An earlier
// message of the run being removed changes nothing: only the newest uid is known.
//
// The missed-call badge (stage 3) is not an alert: it is a count beside the clock on every screen. The count is kept by
// the ANCS client (mfd_missed_* in phone_alert_text.h, which needs the event times to the millisecond) and reaches the
// face as a number; `missed_badge()` turns it into what the face draws.
#include "mfd/phone_alert_text.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mfd::alerts {

enum class Kind : std::uint8_t { Message, Call };
enum class App : std::uint8_t {
    WhatsApp = MFD_ALERT_APP_WHATSAPP,
    IMessage = MFD_ALERT_APP_IMESSAGE,
    Teams = MFD_ALERT_APP_TEAMS,
    Phone = MFD_ALERT_APP_PHONE,  // calls: the regular phone app, and any app without an icon of its own (a plain handset)
};

inline std::optional<App> app_from_code(unsigned code) {
    switch (code) {
    case MFD_ALERT_APP_WHATSAPP: return App::WhatsApp;
    case MFD_ALERT_APP_IMESSAGE: return App::IMessage;
    case MFD_ALERT_APP_TEAMS: return App::Teams;
    case MFD_ALERT_APP_PHONE: return App::Phone;
    default: return std::nullopt;
    }
}

// PLACEHOLDER (owner, 2026-12-11): tuned after a ride.
inline constexpr std::uint64_t message_duration_ms = 6000;
// PLACEHOLDER: safety cap for a call whose removal never arrives (the owner's brief, 2026-12-11).
inline constexpr std::uint64_t call_max_ms = 90000;
inline constexpr unsigned more_max = 99;
inline constexpr std::size_t sender_capacity = MFD_ALERT_SENDER_MAX;  // bytes including the NUL

// What the face draws. `sender` is valid until the next call that changes the model.
struct AlertView {
    Kind kind = Kind::Message;
    App app = App::WhatsApp;
    std::string_view sender;  // cleaned printable ASCII (the caller of a call); may be empty
    unsigned more = 0;        // earlier messages of this run, for "+N more" (messages only)
    std::uint64_t remaining_ms = 0;  // to the end of the timer (the safety cap for a call)
};

// The missed-call badge: the count shown with the handset, capped at `badge_cap` ("9+").
struct MissedBadge {
    unsigned shown = 0;  // 0: no badge
    bool plus = false;   // the count is above the cap
    std::string text() const { return shown == 0 ? std::string() : std::to_string(shown) + (plus ? "+" : ""); }
};

inline MissedBadge missed_badge(unsigned count) {
    MissedBadge b;
    b.shown = count > MFD_MISSED_BADGE_CAP ? MFD_MISSED_BADGE_CAP : count;
    b.plus = count > MFD_MISSED_BADGE_CAP;
    return b;
}

class AlertModel {
public:
    // A message arrived at `now_ms`. `sender` is the cleaned name (mfd_alert_clean_title); it is cut to the capacity.
    // During a call it is kept and shown after the call clears.
    void on_message(App app, std::string_view sender, std::uint32_t uid, std::uint64_t now_ms) {
        settle(now_ms);
        const bool running = msg_active_ && (msg_deferred_ || elapsed(msg_started_, now_ms) < message_duration_ms);
        more_ = running ? (more_ < more_max ? more_ + 1 : more_max) : 0;
        msg_app_ = app;
        msg_uid_ = uid;
        msg_started_ = now_ms;
        msg_active_ = true;
        msg_deferred_ = call_active_;
        msg_len_ = copy(sender, msg_sender_);
    }

    // An incoming call arrived at `now_ms`; `caller` is the cleaned title (empty: nothing is shown for it).
    void on_call(App app, std::string_view caller, std::uint32_t uid, std::uint64_t now_ms) {
        settle(now_ms);
        if (msg_active_ && !msg_deferred_) {  // the call beats the message on show; a message waiting out an earlier call stays
            msg_active_ = false;
            more_ = 0;
            msg_len_ = 0;
        }
        call_active_ = true;
        call_app_ = app;
        call_uid_ = uid;
        call_started_ = now_ms;
        call_len_ = copy(caller, call_caller_);
    }

    // The phone removed notification `uid` at `now_ms`: the call ends if it is the one on show, else a message of that
    // uid is cleared.
    void on_removed(std::uint32_t uid, std::uint64_t now_ms) {
        settle(now_ms);
        if (call_active_ && uid == call_uid_) {
            end_call(now_ms);
        } else if (msg_active_ && uid == msg_uid_) {
            msg_active_ = false;
            more_ = 0;
            msg_len_ = 0;
        }
    }

    // The phone link was lost: a call can no longer be tracked, so it clears. A message alert runs out on its own.
    void on_link_lost(std::uint64_t now_ms) {
        settle(now_ms);
        if (call_active_) end_call(now_ms);
    }

    void clear() {
        msg_active_ = msg_deferred_ = call_active_ = false;
        more_ = 0;
        msg_len_ = call_len_ = 0;
    }

    // The alert to draw at `now_ms`, or nothing. A time before the start counts as the start.
    std::optional<AlertView> view(std::uint64_t now_ms) const {
        AlertView v;
        if (call_showing(now_ms)) {
            v.kind = Kind::Call;
            v.app = call_app_;
            v.sender = std::string_view(call_caller_.data(), call_len_);
            v.remaining_ms = call_max_ms - elapsed(call_started_, now_ms);
            return v;
        }
        if (!msg_active_) return std::nullopt;
        const std::uint64_t start = msg_deferred_ ? call_end_time() : msg_started_;
        if (elapsed(start, now_ms) >= message_duration_ms) return std::nullopt;
        v.app = msg_app_;
        v.sender = std::string_view(msg_sender_.data(), msg_len_);
        v.more = more_;
        v.remaining_ms = message_duration_ms - elapsed(start, now_ms);
        return v;
    }

    bool showing(std::uint64_t now_ms) const { return view(now_ms).has_value(); }

private:
    static std::uint64_t elapsed(std::uint64_t start, std::uint64_t now_ms) { return now_ms > start ? now_ms - start : 0; }

    static std::size_t copy(std::string_view in, std::array<char, sender_capacity> &out) {
        const auto n = in.size() < out.size() - 1 ? in.size() : out.size() - 1;
        std::memcpy(out.data(), in.data(), n);
        out[n] = '\0';
        return n;
    }

    bool call_showing(std::uint64_t now_ms) const { return call_active_ && elapsed(call_started_, now_ms) < call_max_ms; }
    // When the call ended: the explicit end, or the cap when it was never removed.
    std::uint64_t call_end_time() const { return call_active_ ? call_started_ + call_max_ms : call_end_; }

    void end_call(std::uint64_t now_ms) {
        call_active_ = false;
        call_end_ = now_ms;
        call_len_ = 0;
    }

    // Bring the stored state up to `now_ms` before a change: a call past its cap is over, and a message that waited out a
    // call starts its timer when the call ended.
    void settle(std::uint64_t now_ms) {
        if (call_active_ && !call_showing(now_ms)) end_call(call_started_ + call_max_ms);
        if (msg_deferred_ && !call_active_) {
            msg_started_ = call_end_;
            msg_deferred_ = false;
        }
    }

    bool msg_active_ = false, msg_deferred_ = false;  // deferred: arrived during a call, timer starts when it clears
    App msg_app_ = App::WhatsApp;
    std::uint32_t msg_uid_ = 0;
    std::uint64_t msg_started_ = 0;
    unsigned more_ = 0;
    std::array<char, sender_capacity> msg_sender_{};
    std::size_t msg_len_ = 0;

    bool call_active_ = false;
    App call_app_ = App::Phone;
    std::uint32_t call_uid_ = 0;
    std::uint64_t call_started_ = 0, call_end_ = 0;
    std::array<char, sender_capacity> call_caller_{};
    std::size_t call_len_ = 0;
};

// A scripted source for the host renderer and the tests: events with the time they arrive. `poll` hands every event
// that is due to the model, in order, once.
struct ScriptedEvent {
    enum class Type : std::uint8_t { Message, Call, Removed, LinkLost };
    std::uint64_t at_ms = 0;
    Type type = Type::Message;
    App app = App::WhatsApp;
    std::string sender;  // already clean
    std::uint32_t uid = 0;
};

class MockAlertSource {
public:
    explicit MockAlertSource(std::vector<ScriptedEvent> script) : script_(std::move(script)) {}

    // Returns the number of events delivered. `model` is an AlertModel or anything with its on_message, on_call,
    // on_removed and on_link_lost (the host renderer passes the gen3 face, which owns the model it draws).
    template <class Model>
    unsigned poll(Model &model, std::uint64_t now_ms) {
        unsigned n = 0;
        while (next_ < script_.size() && script_[next_].at_ms <= now_ms) {
            const auto &e = script_[next_++];
            switch (e.type) {
            case ScriptedEvent::Type::Message: model.on_message(e.app, e.sender, e.uid, e.at_ms); break;
            case ScriptedEvent::Type::Call: model.on_call(e.app, e.sender, e.uid, e.at_ms); break;
            case ScriptedEvent::Type::Removed: model.on_removed(e.uid, e.at_ms); break;
            case ScriptedEvent::Type::LinkLost: model.on_link_lost(e.at_ms); break;
            }
            ++n;
        }
        return n;
    }

    bool done() const { return next_ >= script_.size(); }

private:
    std::vector<ScriptedEvent> script_;
    std::size_t next_ = 0;
};

}  // namespace mfd::alerts
