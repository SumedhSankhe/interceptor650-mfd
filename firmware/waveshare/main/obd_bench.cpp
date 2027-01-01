// OBD acquisition bench image (MFD_OBD_BENCH, #15): the portable read-only acquisition state machine
// (firmware/include/mfd/obd_acquisition.hpp) drives the delivered Vgate adapter over the link layer in
// vgate_bench.c, and its telemetry events feed the real application that the dashboard renders.
//
// Read-only by construction: every byte written to the adapter is an Action::wire view into the
// `wire_requests` allowlist table of obd.hpp. Nothing here composes a command. Wi-Fi is never started.
//
// Every Mode 01 PID the bike advertises is polled, and the three read-only trouble-code services (03, 07, 0A) are
// read once per link, every 60 s and at once when 0101 changes (obd_acquisition.hpp). Their results go to the
// application, which owns the two portable stores (obd_parameters.hpp, obd_dtc.hpp) behind `app_lock`. The snapshot
// carries a compact view of them (obd_view.hpp); the recording is unchanged. The gen3 face draws the warning light,
// the fuel system loop and the codes (mfd/bike_status.hpp). They are logged, read from the application's stores: one
// compact line per value as it arrives ("OBD param ...", "OBD dtc ..."), a summary of every parameter and code list in
// each status interval ("OBD sum ...") and the bike status as the face decides it, when it changes ("OBD bikestatus").
//
// Threads. One supervisor task owns the state machine and the link. The application is shared with the
// LVGL task under `app_lock`; both read esp_timer inside the lock, so the application's clock is monotonic.
// Link ids: the state machine uses the link layer's ready generation. The application's ECU link is
// opened at link up (Application::set_ecu) and events are re-tagged with its generation before ingest.
#include "obd_bench.hpp"
#ifdef MFD_FILLUP
#include "fillup_board.hpp"
#endif
#include "i2c_bus.h"
#include "link_log.h"
#ifdef MFD_LINK_SPEED
#include "link_speed.h"
#endif

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <memory>
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mfd/bike_status.hpp"
#include "mfd/obd_acquisition.hpp"
#include "mfd/record_format.hpp"
#include "vgate_bench.h"

namespace {
using namespace mfd;
constexpr const char *TAG = "obd";
constexpr std::uint64_t status_ms = 5000;

std::unique_ptr<Application> app;
SemaphoreHandle_t app_lock;
// Static storage: the state machine holds a 4 KB reply assembler plus the trouble-code workspace, far too large for
// the 8 KB task stack. The application's stores are heap-allocated by Application::enable_obd (obd_bench_init).
// The acquisition settings of this image: the defaults, or the fast profile (MFD_OBD_FAST_PROFILE, #127).
obd::AcquisitionConfig acquisition_config() {
    obd::AcquisitionConfig c{};
#ifdef MFD_OBD_FAST_PROFILE
    c = obd::fast_profile(c);
#endif
    return c;
}
obd::Acquisition acq{acquisition_config()};
char log_line[400];  // one formatted line at a time; supervisor task only, so not on its stack
std::uint64_t app_ecu_link;  // the application's ECU generation for the current adapter link

std::uint64_t now_ms() { return std::uint64_t(esp_timer_get_time() / 1000); }

const char *metric_name(Metric m) {
    constexpr const char *names[] = {"oil", "intake", "voltage", "rpm"};
    return names[static_cast<unsigned>(m)];
}

void log_reading(const char *what, const Reading &r) {
    ESP_LOGI(TAG, "OBD reading m=%s q=%s src=%s v=%.3f at=%" PRIu64, what, mfd::name(r.quality).data(),
             mfd::name(r.source).data(), r.value ? *r.value : -1.0, r.acquired_ms);
}

void status_line() {
    static char elf[65];
    if (!elf[0]) esp_app_get_elf_sha256(elf, sizeof elf);
    const auto &s = acq.stats();
    std::uint32_t c[7];
    vgate_link_counters(c);
    ESP_LOGI(TAG,
             "OBD status t_s=%" PRIu64 " acq=%s link=%" PRIu64 " ecu=%d timeouts=%" PRIu64 " desyncs=%" PRIu64
             " drops_req=%" PRIu64 " late=%" PRIu64 " old_link=%" PRIu64 " unsolicited=%" PRIu64
             " write_fail=%" PRIu64 " ev_dropped=%" PRIu64 " internal=%" PRIu64 " failed_links=%u scans=%" PRIu32
             " connects=%" PRIu32 " ble_drops=%" PRIu32 " conn_fail=%" PRIu32 " stuck=%" PRIu32
             " disc_fail=%" PRIu32 " ble_write_err=%" PRIu32 " dtc_triggers=%" PRIu64 " stack_hwm=%u elf=%s",
             now_ms() / 1000, obd::name(acq.state()).data(), acq.link(), acq.ecu_discovered() ? 1 : 0,
             s.timeouts, s.desyncs, s.drops_requested, s.late_replies, s.old_link_input, s.unsolicited_bytes,
             s.write_failures, s.events_dropped, s.internal_errors, acq.failed_links(), c[0], c[1], c[2], c[3],
             c[4], c[5], c[6], s.dtc_triggers, unsigned(uxTaskGetStackHighWaterMark(nullptr)), elf);
    link_stat_log();  // LINKSTAT: both links, one line (link_log.h); logging only
    mfd_i2c_stat_log();  // I2CSTAT: the shared I2C bus counters (i2c_bus.h); a no-op without MFD_IMU
    xSemaphoreTake(app_lock, portMAX_DELAY);
    app->tick(now_ms());
    app->publish();
    const auto snap = app->latest();
    xSemaphoreGive(app_lock);
#ifdef MFD_LINK_SPEED
    link_speed_note_engine(snap.engine == EngineState::Running, snap.ecu_answered);  // RPM > 0 and fresh; key on
#endif
    for (auto m : {Metric::Rpm, Metric::Oil, Metric::Intake, Metric::Voltage})
        log_reading(metric_name(m), snap.telemetry[static_cast<unsigned>(m)]);
    log_reading("voltage_raw", snap.adapter_voltage_raw);
    // Bike status as the face decides it (mfd/bike_status.hpp), logged when it changes: warning light, fuel system
    // loop and the trouble-code summary, each with its quality, so "not read", "stale", "error" and "no codes" differ.
    {
        static char last_status[sizeof log_line];
        const auto d = hmi::derive(snap);
        status::format_status(snap.obd, status::link_of(d), log_line, sizeof log_line);
        if (std::strcmp(log_line, last_status) != 0) {
            std::strcpy(last_status, log_line);
            ESP_LOGI(TAG, "OBD bikestatus %s", log_line);
        }
    }
    vgate_link_mem_line("periodic");
    // Summary of everything the stores hold. One line at a time, so the lock is never held across the logger.
    for (std::size_t i = 0; i < obd::param_count; ++i) {
        xSemaphoreTake(app_lock, portMAX_DELAY);
        if (const auto *params = app->parameters())
            obd::format_parameter(*params, params->at(i), now_ms(), log_line, sizeof log_line);
        else
            log_line[0] = '\0';
        xSemaphoreGive(app_lock);
        if (log_line[0]) ESP_LOGI(TAG, "OBD sum %s", log_line);
    }
    for (unsigned m = 0; m < obd::dtc_mode_count; ++m) {
        const auto mode = static_cast<obd::DtcMode>(m);
        bool stale = false;
        xSemaphoreTake(app_lock, portMAX_DELAY);
        if (const auto *dtcs = app->trouble_codes()) {
            obd::format_dtc(dtcs->list(mode), log_line, sizeof log_line);
            stale = dtcs->stale(mode, now_ms(), obd::DtcStore::default_stale_ms);
        } else {
            log_line[0] = '\0';
        }
        xSemaphoreGive(app_lock);
        if (log_line[0]) ESP_LOGI(TAG, "OBD sum dtc %s stale=%d", log_line, stale ? 1 : 0);
    }
}

void config_line() {
    const obd::AcquisitionConfig c = acquisition_config();
    ESP_LOGI(TAG,
             "OBD config first_deadline_ms=%u deadline_ms=%u grace_ms=%u poll_ms=%u/%u/%u/%u max_timeouts=%u "
             "correction_v=%.1f stale_ms=%u",
             unsigned(c.first_deadline_ms), unsigned(c.deadline_ms), unsigned(c.grace_ms), unsigned(c.poll_rpm_ms),
             unsigned(c.poll_oil_ms), unsigned(c.poll_intake_ms), unsigned(c.poll_voltage_ms),
             c.max_consecutive_timeouts, Telemetry::adapter_voltage_correction_v, unsigned(Telemetry::stale_ms));
    const auto store = obd::parameter_config(c);
    ESP_LOGI(TAG, "OBD config tiers medium_ms=%u slow_ms=%u info_ms=%u status_ms=%u dtc_ms=%u param_stale_factor=%u param_stale_floor_ms=%u",
             unsigned(c.poll_medium_ms), unsigned(c.poll_slow_ms), unsigned(c.poll_info_ms), unsigned(c.poll_status_ms), unsigned(c.dtc_ms),
             store.stale_factor, unsigned(store.min_stale_ms));
}

void supervisor(void *) {
    vgate_link_attach();
    std::uint32_t current = 0;  // the link layer's ready generation as last seen
    std::uint64_t last = now_ms(), next_status = last + status_ms;
    config_line();
    acq.start(last);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(20));
        auto now = std::max(now_ms(), last);

        // Link transitions, as the link layer reports them.
        const auto gen = vgate_link_ready();
        if (gen != current) {
            if (current) {
                acq.link_down(current, now);
                xSemaphoreTake(app_lock, portMAX_DELAY);
                now = std::max(now_ms(), now);
                app->set_ecu(false, now);  // also ends the application's OBD store link
                xSemaphoreGive(app_lock);
                app_ecu_link = 0;
                ESP_LOGI(TAG, "OBD link down gen=%" PRIu32, current);
            }
            current = gen;
            if (gen) {
                xSemaphoreTake(app_lock, portMAX_DELAY);
                now = std::max(now_ms(), now);
                app_ecu_link = app->set_ecu(true, now);  // also starts the application's OBD store link
                xSemaphoreGive(app_lock);
                acq.link_up(gen, now);
                ESP_LOGI(TAG, "OBD link up gen=%" PRIu32 " app_link=%" PRIu64, gen, app_ecu_link);
            }
        }

        vgate_link_poll(acq.state() == obd::AcquisitionState::Connecting);

        // At most one reply per loop: the state machine never has more than one request outstanding.
        char text[256];
        int64_t at_us = 0;
        if (current && vgate_link_take_reply(text, sizeof text, &at_us)) {
            link_note_aux(LINK_OBD);  // the adapter answered (whatever the text): LINKSTAT obd_adapter_age_ms
            const auto at = std::max(std::uint64_t(at_us / 1000), now);
            acq.notify(current, obd::View(text), at);
            now = at;
        }
        acq.tick(now);

        for (;;) {
            const auto a = acq.next_action(now);
            if (a.kind == obd::ActionKind::None) break;
            if (a.kind == obd::ActionKind::Write) {
                const int rc = vgate_link_write(a.wire.data(), a.wire.size(), static_cast<std::uint32_t>(a.link));
                if (rc) {
                    ESP_LOGW(TAG, "OBD tx cmd=%.*s rc=%d", int(a.command.size()), a.command.data(), rc);
                    now = std::max(now_ms(), now);
                    acq.write_failed(a.link, now);
                }
            } else if (a.kind == obd::ActionKind::Drop) {
                ESP_LOGI(TAG, "OBD drop link=%" PRIu64, a.link);
                vgate_link_drop("acquisition");
            }
            // Connect needs nothing here: scanning is allowed while the state machine is Connecting.
        }
        last = now;

        // Hand telemetry to the application, re-tagged with its ECU generation.
        bool locked = false;
        while (auto e = acq.take_event()) {
            auto event = *e;
            if (event.ecu_link) {
                if (event.ecu_link != current || !app_ecu_link) continue;  // an older link: never applied
                event.ecu_link = app_ecu_link;
            }
            if (!locked) {
                xSemaphoreTake(app_lock, portMAX_DELAY);
                locked = true;
            }
            const bool ok = app->ingest(event, std::max(now_ms(), now));
            if (ok && event.reading.value && event.reading.source == Source::Ecu) link_note_rx(LINK_OBD);  // an ECU value the application accepted (not the adapter voltage)
            ESP_LOGI(TAG, "OBD ev m=%s q=%s src=%s v=%.3f at=%" PRIu64 " ok=%d", metric_name(event.metric),
                     mfd::name(event.reading.quality).data(),
                     mfd::name(event.reading.source).data(),
                     event.reading.value ? *event.reading.value : -1.0, event.reading.acquired_ms, ok ? 1 : 0);
        }
        if (locked) xSemaphoreGive(app_lock);

        // Parameters and trouble codes go to the application, re-tagged with its ECU generation like the readings
        // above. Events of an older link are dropped. Each line is formatted under the lock from the stored entry
        // and logged after it is released.
        while (auto pe = acq.take_parameter()) {
            if (pe->link != current || !app_ecu_link) continue;
            pe->link = app_ecu_link;
            xSemaphoreTake(app_lock, portMAX_DELAY);
            const bool ok = app->ingest(*pe, std::max(now_ms(), now));
            if (ok) link_note_rx(LINK_OBD);
            const auto *params = app->parameters();
            const auto *entry = params ? params->find(pe->pid) : nullptr;
            if (entry) obd::format_parameter(*params, *entry, std::max(now_ms(), now), log_line, sizeof log_line);
            xSemaphoreGive(app_lock);
#ifdef MFD_FILLUP
            if (ok && pe->quality == Quality::Valid)  // outside app_lock: it may wait on a flash write
                fillup_reading(pe->pid, pe->acquired_ms, pe->raw.data(), pe->raw_len);
#endif
            if (entry) ESP_LOGI(TAG, "OBD param %s ok=%d", log_line, ok ? 1 : 0);
        }
        // Mode 09 (0900, 0904 CALID, 0906 CVN, once per boot, #127): logged only. A read of an older link is dropped.
        // The line carries the raw bytes, so a reply format that was not expected can still be read from the log.
        while (auto m9 = acq.take_mode09()) {
            if (m9->link != current) continue;
            obd::format_mode09(*m9, log_line, sizeof log_line);
            ESP_LOGI(TAG, "OBD mode09 %s", log_line);
        }
        while (obd::DtcRead *read = acq.peek_dtc()) {
            if (read->link == current && app_ecu_link) {
                obd::format_dtc(*read, log_line, sizeof log_line);  // logs the acquisition link id
                read->link = app_ecu_link;  // in place: the read is about 1 KB, so it is never copied
                xSemaphoreTake(app_lock, portMAX_DELAY);
                const bool ok = app->ingest(*read, std::max(now_ms(), now));
                xSemaphoreGive(app_lock);
                ESP_LOGI(TAG, "OBD dtc %s ok=%d", log_line, ok ? 1 : 0);
            }
            acq.pop_dtc();
        }

#ifdef MFD_FILLUP
        fillup_service(now_ms());  // load once, count gaps, save the counter when due
#endif

        if (now >= next_status) {
            next_status += status_ms;
            status_line();
        }
    }
}
} // namespace

void obd_bench_init(const Settings &settings, const ClockSettings &clock) {
    app_lock = xSemaphoreCreateMutex();
#ifdef MFD_FILLUP
    {  // a reading is fresh for as long as the parameter store says so (obd_parameters.hpp)
        const auto p = obd::parameter_config(acquisition_config());
        const auto fresh = [&p](obd::ParamTier tier) {
            return std::max<std::uint32_t>(p.min_stale_ms, p.stale_factor * p.interval_ms[static_cast<unsigned>(tier)]);
        };
        fillup_init(fresh(obd::ParamTier::Priority), fresh(obd::ParamTier::Medium));
    }
#endif
    app = std::make_unique<Application>(now_ms(), settings);
    // Reserve the OBD stores (about 14 KB) before the radio stack runs, with the staleness that matches the poll tiers.
    if (!app->enable_obd(obd::parameter_config(acquisition_config()))) ESP_LOGE(TAG, "OBD stores not allocated");
    app->apply_clock_settings(clock, now_ms());
}

ApplicationSnapshot obd_bench_snapshot(Timestamp clock) {
    xSemaphoreTake(app_lock, portMAX_DELAY);
    const auto now = now_ms();
    app->set_clock(clock, now);
    app->tick(now);
    app->publish();
    const auto snap = app->latest();
    xSemaphoreGive(app_lock);
    return snap;
}

#ifdef MFD_POD_LISTEN
std::uint64_t obd_bench_phone_link(bool connected) {
    xSemaphoreTake(app_lock, portMAX_DELAY);
    const auto link = app->set_phone(connected, now_ms(), NavFreshness::EveryState);
    xSemaphoreGive(app_lock);
    return link;
}

bool obd_bench_navigation(const NavigationEvent &event) {
    xSemaphoreTake(app_lock, portMAX_DELAY);
    const bool ok = app->ingest(event, now_ms());
    xSemaphoreGive(app_lock);
    return ok;
}
#endif

// The supervisor task alone. The combined OBD and phone-time image (MFD_OBD_PHONE) starts it from
// vgate_client_start(), once cts_bench.c has started the shared NimBLE host.
extern "C" void obd_bench_supervisor_start(void) {
    // Float formatting and long log lines; the same priority as the Vgate bench supervisor.
    xTaskCreate(supervisor, "obd", 8192, nullptr, 3, nullptr); // stack_hwm in the status line
}

// The OBD bench alone: this module also starts the NimBLE host.
extern "C" void obd_bench_start(void) {
    vgate_link_start();
    obd_bench_supervisor_start();
}
