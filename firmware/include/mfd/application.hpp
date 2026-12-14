#pragma once
#include "mfd/clock.hpp"
#include "mfd/navigation.hpp"
#include "mfd/obd_view.hpp"
#include "mfd/recording.hpp"
#include "mfd/settings.hpp"
#include <algorithm>
#include <memory>
#include <new>

namespace mfd {
enum class SettingsRecovery { Defaults, Restored, Saved, SaveFailed };
inline std::string_view name(SettingsRecovery status) {
    constexpr std::array names{"defaults", "restored", "saved", "save-failed"};
    return names.at(static_cast<unsigned>(status));
}

struct RecoverySummary {
    bool pending = true;
    StorageResult result = StorageResult::Ok;
    std::array<std::uint64_t, 6> sessions{};
    std::uint64_t recovered_samples = 0;
    std::optional<RecoveryState> latest_state;
    std::optional<std::uint64_t> latest_session;

    void include(std::uint64_t id, Recovery recovery) {
        ++sessions.at(static_cast<unsigned>(recovery.state));
        recovered_samples += recovery.samples;
        if (!latest_session || id > *latest_session) {
            latest_state = recovery.state;
            latest_session = id;
        }
    }
};

struct QueueStatus {
    std::size_t depth = 0;
    std::size_t high_water = 0;
    std::uint64_t dropped_samples = 0;
    std::uint64_t sync_requests = 0;
    std::uint64_t coalesced_syncs = 0;
};

struct ApplicationSnapshot {
    std::uint64_t sequence = 0;
    std::uint64_t created_ms = 0;
    std::uint64_t uptime_ms = 0;
    TelemetryReadings telemetry{};
    bool ecu_connected = false;
    EngineState engine = EngineState::Unknown;
    NavigationSnapshot navigation{};
    bool phone_connected = false;
    Settings preferences{};
    SettingsRecovery settings_recovery = SettingsRecovery::Defaults;
    Timestamp timestamp{};
    RecordingStatus recording{};
    RecoverySummary recovery{};
    QueueStatus queue{};
    std::uint64_t clock_regressions = 0;
    std::uint64_t rejected_navigation = 0;
    ClockSettings clock{};
    // Raw ATRV (Source::Adapter), without the ADR-016 correction that telemetry[2] carries.
    Reading adapter_voltage_raw{};
    // True once an accepted reading or parameter from the ECU has arrived on the current ECU link, until that
    // link ends. It separates "the ECU has not answered yet" from "the ECU answered and went quiet" (hmi.hpp).
    bool ecu_answered = false;
    // The OBD parameter slots and trouble-code summary, reduced from the stores at publish() (obd_view.hpp).
    ObdView obd{};
};

struct NavigationEvent {
    std::array<std::uint8_t, navigation_frame_size> bytes;
    std::size_t size;
    std::uint64_t phone_link;
};

// Single-owner reducer. Adapters transfer values across their task boundary; this class owns no I/O or locks.
//
// OBD stores. The parameter store and the trouble-code store (about 14 KB together) belong to the application
// and live on the heap behind one pointer, so an Application without OBD data (the mock dashboard builds one per
// frame on the LVGL task's 16 KB stack) stays small. enable_obd() allocates them, once, with a configuration
// and without exceptions; call it at start-up, before radio memory fragments the heap. The first OBD event
// allocates them with defaults if that was not done. Events are accepted on the same rules as TelemetryEvent:
// the ECU link must be up, the event's link must be the current ECU generation that set_ecu(true) returned, and
// it must have been acquired after that link began. set_ecu() starts or ends the stores' link with it.
class Application {
public:
    static constexpr std::size_t recording_capacity = 4;
    static constexpr std::uint64_t display_interval_ms = 100;

    explicit Application(std::uint64_t boot_ms, Settings preferences = {},
                         SettingsRecovery settings = SettingsRecovery::Defaults,
                         RecordingIntervals intervals = {})
        : boot_ms_(boot_ms), now_(boot_ms), last_sync_(boot_ms), preferences_(preferences),
          settings_(settings), intervals_(intervals) {
        publish();
    }

    std::uint64_t set_ecu(bool connected, std::uint64_t now) {
        if (!advance(now)) return 0;
        if (connected != ecu_connected_) {
            ecu_connected_ = connected;
            ecu_answered_ = false;
            if (connected) {
                ++ecu_generation_;
                ecu_since_ = now_;
            } else {
                telemetry_.disconnect_ecu();
                engine_ = EngineState::Unknown;
            }
            if (obd_) obd_->begin_link(connected ? ecu_generation_ : 0);
            publish();
        }
        return connected ? ecu_generation_ : 0;
    }

    // `freshness` applies to the link this call opens (see NavFreshness).
    std::uint64_t set_phone(bool connected, std::uint64_t now, NavFreshness freshness = NavFreshness::ActiveOnly) {
        if (!advance(now)) return 0;
        if (connected != phone_connected_) {
            phone_connected_ = connected;
            if (connected) {
                ++phone_generation_;
                navigation_.connect(freshness);
            } else {
                navigation_.disconnect();
            }
            publish();
        }
        return connected ? phone_generation_ : 0;
    }

    bool ingest(TelemetryEvent event, std::uint64_t now) {
        if (!advance(now)) return false;
        const auto index = static_cast<unsigned>(event.metric);
        if (index >= latest_.telemetry.size()) return false;
        const bool independent_voltage = event.metric == Metric::Voltage &&
            (event.reading.source == Source::Battery || event.reading.source == Source::Adapter);
        if (independent_voltage ? event.ecu_link != 0 :
            (!ecu_connected_ || event.ecu_link != ecu_generation_ || event.reading.acquired_ms < ecu_since_)) return false;
        if (!telemetry_.ingest(event.metric, event.reading, now_)) return false;
        if (!independent_voltage && (event.reading.quality == Quality::Valid ||
                                     event.reading.quality == Quality::Simulated)) ecu_answered_ = true;
        const auto next = engine_state(telemetry_, ecu_connected_, now_);
        const bool stopped = engine_ == EngineState::Running && next == EngineState::Stopped;
        engine_ = next;
        if (stopped) schedule(true);
        return true;
    }

    // Reserve the OBD stores now. Returns false when the heap cannot supply them. Idempotent: the first call
    // fixes the configuration.
    bool enable_obd(obd::ParameterConfig config = {}) {
        if (obd_) return true;
        obd_.reset(new (std::nothrow) ObdStores(config));
        if (!obd_) return false;
        obd_->begin_link(ecu_connected_ ? ecu_generation_ : 0);
        return true;
    }

    bool ingest(const obd::ParameterEvent &event, std::uint64_t now) {
        if (!advance(now)) return false;
        if (!obd_link_ok(event.link, event.acquired_ms) || !enable_obd()) return false;
        if (!obd_->params.apply(event, now_)) return false;
        if (event.quality == Quality::Valid) ecu_answered_ = true;
        return true;
    }

    // `read` is about 1 KB: it is passed by reference and never copied.
    bool ingest(const obd::DtcRead &read, std::uint64_t now) {
        if (!advance(now)) return false;
        if (!obd_link_ok(read.link, read.read_ms) || !enable_obd()) return false;
        return obd_->dtcs.apply(read, now_);
    }

    // Read-only access for logging. Null until the stores exist. The caller serialises with the application.
    const obd::ParameterStore *parameters() const { return obd_ ? &obd_->params : nullptr; }
    const obd::DtcStore *trouble_codes() const { return obd_ ? &obd_->dtcs : nullptr; }

    // An external navigation source (the K1G provider of MFD_MAPNAV, mfd/k1g_nav.hpp) replaces the v1 frame reducer: from the
    // first call on, the snapshot the face sees is the one given here, computed by the source for its own clock, and
    // `session_up` is the face's "phone connected" (the source's session, not a Bluetooth link). set_phone() and
    // ingest(NavigationEvent) are then not used. Returns false for a clock that ran backwards.
    bool set_navigation_source(const NavigationSnapshot &snapshot, bool session_up, std::uint64_t now) {
        if (!advance(now)) return false;
        external_nav_ = snapshot;
        external_nav_valid_ = true;
        phone_connected_ = session_up;
        return true;
    }

    bool ingest(NavigationEvent event, std::uint64_t now) {
        if (!advance(now)) return false;
        if (!phone_connected_ || event.phone_link != phone_generation_ ||
            event.size > event.bytes.size() || !navigation_.ingest(event.bytes.data(), event.size, now_)) {
            ++rejected_navigation_;
            return false;
        }
        return true;
    }

    bool set_clock(Timestamp clock, std::uint64_t now) {
        if (!advance(now)) return false;
        clock_ = clock;
        clock_anchor_ms_ = now_;
        return true;
    }

    // Rider-local presentation only. Stored and recorded time remain UTC.
    bool apply_clock_settings(ClockSettings settings, std::uint64_t now) {
        if (!advance(now)) return false;
        clock_settings_ = settings;
        publish();
        return true;
    }

    bool apply_settings(Settings preferences, SettingsRecovery result, std::uint64_t now) {
        if (!advance(now)) return false;
        if (result != SettingsRecovery::SaveFailed) preferences_ = preferences;
        settings_ = result;
        publish();
        return true;
    }

    void accept_storage(RecordingStatus status) { recording_ = status; }
    void accept_recovery(RecoverySummary summary) { recovery_ = summary; }

    bool tick(std::uint64_t now) {
        if (!advance(now)) return false;
        schedule(false);
        if (now_ - latest_.created_ms >= display_interval_ms) publish();
        return true;
    }

    // Immediate publication for boot, link and settings changes, and deterministic host steps.
    void publish() {
        latest_ = {latest_.sequence + 1, now_, now_ - boot_ms_, telemetry_.snapshot(now_),
                   ecu_connected_, engine_, external_nav_valid_ ? external_nav_ : navigation_.get(now_), phone_connected_, preferences_, settings_,
                   clock_at_now(), recording_, recovery_, queue_, clock_regressions_, rejected_navigation_,
                   clock_settings_, telemetry_.adapter_voltage_raw(now_), ecu_answered_,
                   obd_ ? make_obd_view(&obd_->params, &obd_->dtcs, now_) : ObdView{}};
    }

    ApplicationSnapshot latest() const { return latest_; }

    std::optional<RecordingWork> take_recording() {
        if (!queue_.depth) return {};
        const auto work = work_[head_];
        head_ = (head_ + 1) % work_.size();
        --queue_.depth;
        return work;
    }

private:
    struct ObdStores {
        obd::ParameterStore params;
        obd::DtcStore dtcs;
        explicit ObdStores(obd::ParameterConfig config) : params(config) {}
        void begin_link(std::uint64_t link) {
            params.begin_link(link);
            dtcs.begin_link(link);
        }
    };

    bool obd_link_ok(std::uint64_t link, std::uint64_t acquired_ms) const {
        return ecu_connected_ && link == ecu_generation_ && acquired_ms >= ecu_since_;
    }

    bool advance(std::uint64_t now) {
        if (now < now_) {
            ++clock_regressions_;
            return false;
        }
        now_ = now;
        // Expire the old RPM before classifying an incoming zero as a stop.
        engine_ = engine_state(telemetry_, ecu_connected_, now_);
        return true;
    }

    Timestamp clock_at_now() const {
        if (!clock_.unix_ms || clock_.quality == ClockQuality::Unknown) return {};
        const auto delta = now_ - clock_anchor_ms_;
        constexpr auto limit = std::numeric_limits<std::int64_t>::max();
        if (delta > static_cast<std::uint64_t>(limit)) return {};
        const auto offset = static_cast<std::int64_t>(delta);
        if (*clock_.unix_ms > limit - offset) return {};
        return {*clock_.unix_ms + offset, clock_.quality};
    }

    void schedule(bool stopped) {
        const bool sync = stopped || now_ - last_sync_ >= intervals_.sync_ms;
        const bool sample = stopped || !last_sample_ || now_ - *last_sample_ >= intervals_.sample_ms;
        if (sample) {
            last_sample_ = now_;
            if (queue_.depth == work_.size()) {
                ++queue_.dropped_samples;
            } else {
                push({RecordingSample{now_, telemetry_.recorded(now_), engine_, ecu_connected_, clock_at_now()}, {}});
            }
        }
        if (sync) {
            last_sync_ = now_;
            ++queue_.sync_requests;
            if (!queue_.depth) push({});
            auto &tail = work_[(head_ + queue_.depth - 1) % work_.size()];
            if (tail.sync_ms) ++queue_.coalesced_syncs;
            tail.sync_ms = now_;
        }
    }

    void push(RecordingWork work) {
        work_[(head_ + queue_.depth) % work_.size()] = work;
        ++queue_.depth;
        queue_.high_water = std::max(queue_.high_water, queue_.depth);
    }

    const std::uint64_t boot_ms_;
    std::uint64_t now_;
    std::uint64_t last_sync_;
    std::uint64_t ecu_generation_ = 0;
    std::uint64_t ecu_since_ = 0;
    std::uint64_t phone_generation_ = 0;
    bool ecu_connected_ = false;
    bool ecu_answered_ = false;
    bool phone_connected_ = false;
    Telemetry telemetry_;
    Navigation navigation_;
    NavigationSnapshot external_nav_{};  // set_navigation_source
    bool external_nav_valid_ = false;
    EngineState engine_ = EngineState::Unknown;
    Settings preferences_;
    SettingsRecovery settings_;
    RecordingIntervals intervals_;
    Timestamp clock_{};
    ClockSettings clock_settings_{};
    std::uint64_t clock_anchor_ms_ = 0;
    RecordingStatus recording_{};
    RecoverySummary recovery_{};
    ApplicationSnapshot latest_{};
    std::array<RecordingWork, recording_capacity> work_{};
    std::size_t head_ = 0;
    QueueStatus queue_{};
    std::optional<std::uint64_t> last_sample_;
    std::uint64_t clock_regressions_ = 0;
    std::uint64_t rejected_navigation_ = 0;
    std::unique_ptr<ObdStores> obd_;
};
} // namespace mfd
