#pragma once
// Phone link speed (owner decision 2026-12-12, from the night ride): the board is the peripheral, so the iPhone picks the
// connection parameters and the board can only ask for others. Measured on the ride (LOG00074): the link stayed at a
// 30 ms interval, latency 0, supervision timeout 720 ms for 69.6 min, and iOS reported the Royal Enfield app at 20 % of the
// day's battery. This header decides which parameters to ask for, in three states, and tracks each request. Portable:
// no NimBLE, no clock of its own (the caller passes monotonic milliseconds). Read-only: it asks the phone's controller
// for link timing, nothing on the bike.
//
// States (owner):
//   Fast     engine running AND the RE app is navigating (guidance frames arriving): the current fast setting.
//   Slow     engine running, no active navigation: slower, but a phone alert still reaches the board within about 1 s.
//   Slowest  engine not running (RPM 0, no OBD link, or RPM stale): the slowest Apple allows. Entered only after the
//            engine has been off for hold_ms (45 s, inside the owner's 30 to 60 s), so a stop at a light never flips it.
//
// Apple Accessory Design Guidelines R32 Update 1, section 57.6 (private copy, not in the repository), as summarised by the
// owner: latency <= 30; supervision timeout 6 to 18 s; interval min >= 15 ms, max <= 2 s, both multiples of 15 ms; interval
// max >= min + 15 ms (or both 15 ms); max x (latency + 1) <= 6 s; timeout > max x (latency + 1) x 3. iOS may reject a
// request, and it ignores the Peripheral Preferred Connection Parameters characteristic, so the board sends connection
// parameter update requests and checks the result. apple_valid() encodes those rules; the tests run every table entry
// through it.
//
// Chosen values (decisions, not measurements; each is untested on an iPhone until the owner rides it):
//   Fast     30 to 45 ms, latency 0, timeout 6 s. Apple needs max >= min + 15, so the request cannot pin exactly 30 ms;
//            iOS picks within the range (the ride showed 30 ms). Timeout 6 s is Apple's minimum (was 720 ms).
//   Slow     285 to 300 ms, latency 0, timeout 6 s. A phone alert is a notification (at most one interval), then the
//            board's fetch is two more exchanges: about 3 intervals worst case, 0.9 s at 300 ms.
//   Slowest  990 to 1005 ms, latency 0, timeout 6 s (6 s > 3 x 1005 ms). Owner, 2026-12-12 night: about 1 s instead of
//            the slowest allowed (1995 ms), because waking from it took 21 s on the bench. Latency 0 (bench, same night):
//            with peripheral latency the wake took about 21 s from 1995 ms / latency 2 AND from 1005 ms / latency 4, about
//            3.5 interval x (latency + 1), and four of five wake requests from latency 4 ended in a collision (HCI 0x2A).
//            Peripheral latency only lets the board skip events; the phone still wakes at every interval, so it saves the
//            phone nothing.
//
// Waking from Slowest (bench, 2026-12-12 night, owner's iPhone): an update from 1995 ms took 21 s to apply, about ten
// connection events (the phone answers, then sets the change at least six events ahead). Three rules follow from it:
//   - a request waits request_timeout_ms plus update_events intervals of the link as it is now before it counts as refused
//     (8 s was shorter than one update from Slowest, so the late answer was logged as the phone's own change);
//   - any update whose values match a state's candidate is credited to that state, also when it lands after the request
//     timed out or when the phone started it, so the board does not ask again for what the link already has;
//   - the ECU starting to answer (key on: the adapter is powered with the ignition) counts as the engine starting, so
//     the wake to Slow starts at key on instead of at the first RPM; with no RPM the hold returns the link to Slowest;
//   - a collision (HCI 0x2A different transaction collision, 0x23 LMP/LL collision: the phone had another link procedure
//     running) is not a refusal: the same request is sent again after collision_retry_ms. Seen twice on the bench, the
//     second time on the wake from Slowest, where counting it as a refusal added the 30 s back-off. The retry goes
//     through L2CAP (connection parameter update request on the signalling channel) instead of the link-layer
//     procedure: with the 9917b2b build every link-layer request from 1005 ms to Slow collided, nine in a row, while
//     requests to slower settings went through. Any request for a shorter interval than the link has now goes over L2CAP
//     from the start (58a2a91 on the bench: the link-layer wake collided, the L2CAP retry was accepted in 1.3 s and
//     applied 9.6 s after it was sent; fab2d78: after a restart the iPhone came back at 1005 ms and the first request,
//     not yet known as a wake, collided too).
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace mfd::link {
enum class Speed : std::uint8_t { None, Fast, Slow, Slowest };

inline const char *name(Speed s) {
    constexpr const char *names[] = {"none", "fast", "slow", "slowest"};
    return names[static_cast<unsigned>(s)];
}

// Connection parameters in milliseconds (NimBLE takes 1.25 ms and 10 ms units; every value here converts exactly).
struct Params {
    std::uint16_t itvl_min_ms = 0;
    std::uint16_t itvl_max_ms = 0;
    std::uint16_t latency = 0;
    std::uint16_t timeout_ms = 0;
    constexpr std::uint16_t itvl_min_units() const { return static_cast<std::uint16_t>(itvl_min_ms * 4u / 5u); }  // 1.25 ms
    constexpr std::uint16_t itvl_max_units() const { return static_cast<std::uint16_t>(itvl_max_ms * 4u / 5u); }
    constexpr std::uint16_t timeout_units() const { return static_cast<std::uint16_t>(timeout_ms / 10u); }       // 10 ms
};

// Apple ADG R32u1, section 57.6 (see above).
constexpr bool apple_valid(const Params &p) {
    const std::uint32_t worst = std::uint32_t{p.itvl_max_ms} * (p.latency + 1u);
    return p.latency <= 30 && p.timeout_ms >= 6000 && p.timeout_ms <= 18000 && p.itvl_min_ms >= 15 &&
           p.itvl_max_ms <= 2000 && p.itvl_min_ms % 15 == 0 && p.itvl_max_ms % 15 == 0 &&
           (p.itvl_max_ms >= p.itvl_min_ms + 15u || (p.itvl_min_ms == 15 && p.itvl_max_ms == 15)) && worst <= 6000 &&
           p.timeout_ms > worst * 3u;
}

// What the link actually uses, as the host reports it (interval in ms, from the 1.25 ms units).
struct Actual {
    std::uint32_t itvl_ms = 0;
    std::uint16_t latency = 0;
    std::uint32_t timeout_ms = 0;
};

// The phone accepted a request when the link now sits inside it: interval within the requested range, the requested
// latency and the requested timeout. A "success" status with other values (iOS keeping its own) is a refusal.
constexpr bool matches(const Params &req, const Actual &a) {
    return a.itvl_ms >= req.itvl_min_ms && a.itvl_ms <= req.itvl_max_ms && a.latency == req.latency &&
           a.timeout_ms == req.timeout_ms;
}

// Candidates per state, tried in order after a refusal.
inline constexpr Params fast_candidates[] = {{30, 45, 0, 6000}};
inline constexpr Params slow_candidates[] = {{285, 300, 0, 6000}};
inline constexpr Params slowest_candidates[] = {{990, 1005, 0, 6000}};

constexpr const Params *candidates(Speed s, std::size_t &count) {
    switch (s) {
    case Speed::Fast: count = sizeof fast_candidates / sizeof fast_candidates[0]; return fast_candidates;
    case Speed::Slow: count = sizeof slow_candidates / sizeof slow_candidates[0]; return slow_candidates;
    case Speed::Slowest: count = sizeof slowest_candidates / sizeof slowest_candidates[0]; return slowest_candidates;
    case Speed::None: break;
    }
    count = 0;
    return nullptr;
}

// Engine off this long before the link goes to Slowest (owner: 30 to 60 s). The IMU radar ends a ride after the same time
// (mfd/radar_state.hpp), so the two read one number.
inline constexpr std::uint64_t engine_off_hold_ms = 45000;

struct Config {
    std::uint64_t hold_ms = engine_off_hold_ms;  // engine off this long before Slowest (owner: 30 to 60 s)
    std::uint64_t nav_hold_ms = 15000;      // navigation counts as active until this long after the last guidance frame
    std::uint64_t settle_ms = 10000;        // no request until the link has been up this long (pairing, discovery, ANCS setup)
    std::uint64_t dwell_ms = 10000;         // no request sooner than this after the previous accepted one
    std::uint64_t request_timeout_ms = 8000;// a request with no result by then (plus update_events intervals) counts as refused
    std::uint32_t update_events = 14;       // connection events an update may take: answer, then the instant >= 6 events ahead
    std::uint64_t retry_ms = 30000;         // after every candidate of a state was refused, wait this long
    std::uint64_t collision_retry_ms = 2000;// after a collision, send the same request again this long after
    unsigned max_collisions = 5;            // more collisions in a row than this count as one refusal
};

struct Inputs {
    bool connected = false;                         // the phone link is up
    bool engine_running = false;                    // OBD RPM > 0 and fresh (EngineState::Running); anything else is false
    std::optional<std::uint64_t> last_guidance_ms;  // the RE app's last guidance frame (not a phone-warning frame)
    bool ecu_answering = false;                     // the ECU answers over OBD (key on); its start counts as the engine starting
    std::uint32_t itvl_ms = 0;                      // the link's interval now (0: unknown), for the request timeout
    bool pairing = false;                           // the board's pairing window is open (#123): Fast, whatever else
};

struct Request {
    Speed speed = Speed::None;
    Params params;
    unsigned attempt = 0;  // 0 for the first candidate of the state
    bool via_l2cap = false;  // send as an L2CAP connection parameter update request (after a collision)
};

class LinkSpeed {
public:
    explicit LinkSpeed(Config config = {}) : cfg_(config) {}

    // A phone link came up: the phone's own parameters are in use until a request is accepted.
    void on_connect(std::uint64_t now_ms) {
        connected_ = true;
        connected_ms_ = now_ms;
        engine_seen_ms_ = now_ms;  // the engine counts as on for the first hold_ms of a link, whatever the data say
        applied_ = Speed::None;
        pending_ = false;
        attempt_ = 0;
        failed_ = Speed::None;
        accepted_ms_.reset();
        ecu_seen_ = false;
    }
    void on_disconnect() {
        connected_ = false;
        applied_ = Speed::None;
        pending_ = false;
    }

    // Engine on for link purposes: running now, or running within the last hold_ms.
    bool engine_on(std::uint64_t now_ms, bool running) {
        if (running) engine_seen_ms_ = now_ms;
        return now_ms - engine_seen_ms_ < cfg_.hold_ms;
    }
    bool nav_active(std::uint64_t now_ms, const std::optional<std::uint64_t> &last) const {
        return last && now_ms >= *last && now_ms - *last < cfg_.nav_hold_ms;
    }
    Speed desired(std::uint64_t now_ms, const Inputs &in) {
        if (in.ecu_answering && !ecu_seen_) engine_seen_ms_ = now_ms;  // key on: wake now, before the first RPM
        ecu_seen_ = in.ecu_answering;
        const bool on = engine_on(now_ms, in.engine_running);  // advances the engine-off hold in every case
        // Pairing at the board (#123): LE Secure Connections passkey entry is 20 confirm-and-random rounds after the code is
        // typed. At Slow (300 ms) that took about 34 s on the bench (2026-12-18); at Fast it is a few seconds.
        if (in.pairing) return Speed::Fast;
        if (!on) return Speed::Slowest;
        return nav_active(now_ms, in.last_guidance_ms) ? Speed::Fast : Speed::Slow;
    }

    // Called about once a second. Returns a request to send now, if any. Only one request is outstanding.
    std::optional<Request> tick(std::uint64_t now_ms, const Inputs &in) {
        if (!in.connected) {
            if (connected_) on_disconnect();
            return std::nullopt;
        }
        if (!connected_) on_connect(now_ms);
        const Speed want = desired(now_ms, in);  // also advances the engine-off hold
        if (pending_) {
            if (now_ms - sent_ms_ < request_timeout(in.itvl_ms)) return std::nullopt;
            fail(now_ms);  // no answer in time
        }
        if (now_ms - connected_ms_ < cfg_.settle_ms) return std::nullopt;
        if (now_ms < hold_until_) return std::nullopt;
        if (want == applied_) return std::nullopt;
        if (want == failed_ && now_ms < retry_ms_) return std::nullopt;
        if (accepted_ms_ && now_ms - *accepted_ms_ < cfg_.dwell_ms) return std::nullopt;
        if (want != target_) {
            attempt_ = 0;
            collisions_ = 0;
        }
        std::size_t count = 0;
        const Params *list = candidates(want, count);
        if (!list || attempt_ >= count) return std::nullopt;
        target_ = want;
        pending_ = true;
        sent_ms_ = now_ms;
        const bool faster = in.itvl_ms > list[attempt_].itvl_max_ms;  // a shorter interval than now: L2CAP
        return Request{want, list[attempt_], attempt_, collisions_ > 0 || faster};
    }

    // The host's answer for the outstanding request: the status of the connection update event and the parameters in use
    // now. Returns true when the request was accepted (the link sits inside it).
    bool on_result(std::uint64_t now_ms, bool status_ok, const Actual &actual) {
        if (!pending_) return false;
        std::size_t count = 0;
        const Params *list = candidates(target_, count);
        const bool ok = status_ok && list && attempt_ < count && matches(list[attempt_], actual);
        if (ok) {
            collisions_ = 0;
            pending_ = false;
            applied_ = target_;
            attempt_ = 0;
            failed_ = Speed::None;
            accepted_ms_ = now_ms;
            return true;
        }
        fail(now_ms);
        return false;
    }
    // A connection update that does not answer an outstanding request: a late answer (the request already timed out) or
    // one the phone started. Values that match a candidate of a state are credited to that state (the target first);
    // other values mean the phone's own parameters, so the board asks again for what it wants. Returns the credited state.
    Speed on_phone_update(std::uint64_t now_ms, bool status_ok, const Actual &actual) {
        if (pending_) return on_result(now_ms, status_ok, actual) ? applied_ : Speed::None;
        if (!status_ok) return applied_;
        for (const Speed s : {target_, Speed::Fast, Speed::Slow, Speed::Slowest}) {
            std::size_t count = 0;
            const Params *list = candidates(s, count);
            for (std::size_t i = 0; list && i < count; ++i)
                if (matches(list[i], actual)) {
                    applied_ = s;
                    if (s == target_) {
                        attempt_ = 0;
                        failed_ = Speed::None;
                    }
                    accepted_ms_ = now_ms;
                    return s;
                }
        }
        applied_ = Speed::None;
        return Speed::None;
    }
    std::uint64_t request_timeout(std::uint32_t itvl_ms) const {
        return cfg_.request_timeout_ms + std::uint64_t{cfg_.update_events} * itvl_ms;
    }
    // The phone answered with a collision: the same candidate is sent again after collision_retry_ms (not a refusal,
    // unless it keeps colliding).
    void on_collision(std::uint64_t now_ms) {
        if (!pending_) return;
        pending_ = false;
        if (++collisions_ > cfg_.max_collisions) {
            collisions_ = 0;
            fail(now_ms);
            return;
        }
        hold_until_ = now_ms + cfg_.collision_retry_ms;
    }
    // The controller refused the request outright (the call returned an error).
    void on_send_failed(std::uint64_t now_ms) {
        if (pending_) fail(now_ms);
    }

    Speed applied() const { return applied_; }
    Speed target() const { return target_; }
    bool pending() const { return pending_; }
    unsigned attempt() const { return attempt_; }
    const Config &config() const { return cfg_; }

private:
    void fail(std::uint64_t now_ms) {
        pending_ = false;
        std::size_t count = 0;
        candidates(target_, count);
        if (++attempt_ >= count) {  // every candidate of this state was refused: wait before trying the state again
            attempt_ = 0;
            failed_ = target_;
            retry_ms_ = now_ms + cfg_.retry_ms;
        }
    }

    Config cfg_;
    bool connected_ = false;
    std::uint64_t connected_ms_ = 0;
    std::uint64_t engine_seen_ms_ = 0;
    Speed applied_ = Speed::None;
    Speed target_ = Speed::None;
    Speed failed_ = Speed::None;
    bool pending_ = false;
    unsigned attempt_ = 0;
    std::uint64_t sent_ms_ = 0;
    std::uint64_t retry_ms_ = 0;
    std::optional<std::uint64_t> accepted_ms_;
    bool ecu_seen_ = false;
    unsigned collisions_ = 0;
    std::uint64_t hold_until_ = 0;
};
} // namespace mfd::link
