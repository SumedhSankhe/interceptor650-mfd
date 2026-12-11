#pragma once
// The phone alert shown on the gen3 face (docs/research/phone-alerts.md): the active message alert, its timer, the
// "+N more" count and the clear. Portable and deterministic: no I/O, no clock of its own (the caller passes the
// monotonic time), no allocation. Host-tested by firmware/test/phone_alert_test.cpp.
//
// A message alert shows the app (as an icon) and the sender, never the message text. The newest message is shown. A new
// message while an alert is showing restarts the timer, replaces app and sender, and counts the message it replaced:
// `more` is the number of earlier messages of this run, shown as "+N more". After the timer runs out the alert is gone
// and the next message starts a new run with no count. The count stops at `more_max`.
//
// A removed notification (read or dismissed on the phone) clears the alert when it is the one on show. An earlier
// message of the run being removed changes nothing: only the newest uid is known.
//
// Calls (stage 2) and the missed-call badge (stage 3) are not drawn yet. The model is shaped for them: `Kind` names the
// type of the alert and the view carries it, so a call can add its own kind and timing without touching the message
// path.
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

enum class Kind : std::uint8_t { Message };
enum class App : std::uint8_t { WhatsApp = MFD_ALERT_APP_WHATSAPP, IMessage = MFD_ALERT_APP_IMESSAGE, Teams = MFD_ALERT_APP_TEAMS };

inline std::optional<App> app_from_code(unsigned code) {
    switch (code) {
    case MFD_ALERT_APP_WHATSAPP: return App::WhatsApp;
    case MFD_ALERT_APP_IMESSAGE: return App::IMessage;
    case MFD_ALERT_APP_TEAMS: return App::Teams;
    default: return std::nullopt;
    }
}

// PLACEHOLDER (owner, 2026-12-11): tuned after a ride.
inline constexpr std::uint64_t message_duration_ms = 6000;
inline constexpr unsigned more_max = 99;
inline constexpr std::size_t sender_capacity = MFD_ALERT_SENDER_MAX;  // bytes including the NUL

// What the face draws. `sender` is valid until the next call that changes the model.
struct AlertView {
    Kind kind = Kind::Message;
    App app = App::WhatsApp;
    std::string_view sender;  // cleaned printable ASCII; may be empty (the face shows a generic line)
    unsigned more = 0;        // earlier messages of this run, for "+N more"
    std::uint64_t remaining_ms = 0;
};

class AlertModel {
public:
    // A message arrived at `now_ms`. `sender` is the cleaned name (mfd_alert_clean_title); it is cut to the capacity.
    void on_message(App app, std::string_view sender, std::uint32_t uid, std::uint64_t now_ms) {
        const bool running = showing(now_ms);
        more_ = running ? (more_ < more_max ? more_ + 1 : more_max) : 0;
        app_ = app;
        uid_ = uid;
        started_ = now_ms;
        active_ = true;
        const auto n = sender.size() < sender_.size() - 1 ? sender.size() : sender_.size() - 1;
        std::memcpy(sender_.data(), sender.data(), n);
        sender_[n] = '\0';
        length_ = n;
    }

    // The phone removed notification `uid`.
    void on_removed(std::uint32_t uid) {
        if (active_ && uid == uid_) clear();
    }

    void clear() {
        active_ = false;
        more_ = 0;
        length_ = 0;
    }

    // The alert to draw at `now_ms`, or nothing. A time before the start counts as the start.
    std::optional<AlertView> view(std::uint64_t now_ms) const {
        if (!showing(now_ms)) return std::nullopt;
        AlertView v;
        v.app = app_;
        v.sender = std::string_view(sender_.data(), length_);
        v.more = more_;
        v.remaining_ms = message_duration_ms - elapsed(now_ms);
        return v;
    }

    bool showing(std::uint64_t now_ms) const { return active_ && elapsed(now_ms) < message_duration_ms; }

private:
    std::uint64_t elapsed(std::uint64_t now_ms) const { return now_ms > started_ ? now_ms - started_ : 0; }

    bool active_ = false;
    App app_ = App::WhatsApp;
    std::uint32_t uid_ = 0;
    std::uint64_t started_ = 0;
    unsigned more_ = 0;
    std::array<char, sender_capacity> sender_{};
    std::size_t length_ = 0;
};

// A scripted source for the host renderer and the tests: events with the time they arrive. `poll` hands every event
// that is due to the model, in order, once.
struct ScriptedEvent {
    std::uint64_t at_ms = 0;
    bool removed = false;  // true: a removal of `uid`; false: a message
    App app = App::WhatsApp;
    std::string sender;  // already clean
    std::uint32_t uid = 0;
};

class MockAlertSource {
public:
    explicit MockAlertSource(std::vector<ScriptedEvent> script) : script_(std::move(script)) {}

    // Returns the number of events delivered. `model` is an AlertModel or anything with its on_message and on_removed
    // (the host renderer passes the gen3 face, which owns the model it draws).
    template <class Model>
    unsigned poll(Model &model, std::uint64_t now_ms) {
        unsigned n = 0;
        while (next_ < script_.size() && script_[next_].at_ms <= now_ms) {
            const auto &e = script_[next_++];
            if (e.removed) model.on_removed(e.uid);
            else model.on_message(e.app, e.sender, e.uid, e.at_ms);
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
