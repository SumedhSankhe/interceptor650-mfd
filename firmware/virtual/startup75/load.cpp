#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "mfd/obd_acquisition.hpp"
#include <cstdio>
#include <atomic>
#include <memory>
#if CONFIG_BT_NIMBLE_ENABLED
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#endif

namespace {
std::atomic<unsigned> writes{0}, events{0};
std::atomic<int> telemetry_start{0}, telemetry_end{0}, ble_start{0}, ble_end{0};
std::atomic<int> ble_status{-1};
std::atomic<bool> synced{false};
void telemetry(void *) {
    telemetry_start = esp_timer_get_time();
    auto acq = std::make_unique<mfd::obd::Acquisition>();
    acq->start(0);
    acq->next_action(0);
    acq->link_up(1, 0);
    for (unsigned step = 0; step < 40; ++step) {
        const uint64_t ms = (esp_timer_get_time() - telemetry_start) / 1000;
        acq->tick(ms);
        auto action = acq->next_action(ms);
        if (action.kind == mfd::obd::ActionKind::Write) {
            ++writes;
            auto cmd = action.command;
            mfd::obd::View reply = "NO DATA\r>";
            if (cmd.substr(0,2) == "AT") reply = cmd == "ATRV" ? "12.5V\r>" : "OK\r>";
            if (cmd == "0100") reply = "7E8 06 41 00 00 10 00 00\r>";
            if (cmd == "010C") reply = "7E8 04 41 0C 0F A0\r>";
            acq->notify(1, reply, ms);
        }
        while (acq->take_event()) ++events;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    acq.reset();
    telemetry_end = esp_timer_get_time();
    vTaskDelete(nullptr);
}
#if CONFIG_BT_NIMBLE_ENABLED
void host(void *) { nimble_port_run(); nimble_port_freertos_deinit(); }
void bluetooth(void *) {
    ble_start = esp_timer_get_time();
    ble_status = nimble_port_init();
    if (ble_status == 0) {
        ble_hs_cfg.sync_cb = []{ synced = true; };
        ble_svc_gap_init();
        ble_svc_gatt_init();
        nimble_port_freertos_init(host);
    }
    ble_end = esp_timer_get_time();
    vTaskDelete(nullptr);
}
#endif
}
extern "C" void start_init_load() {
    configASSERT(xTaskCreatePinnedToCore(telemetry, "telemetry-init", 6144, nullptr, 3, nullptr, 0) == pdPASS);
#if CONFIG_BT_NIMBLE_ENABLED
    configASSERT(xTaskCreatePinnedToCore(bluetooth, "ble-init", 6144, nullptr, 3, nullptr, 0) == pdPASS);
#endif
}
extern "C" void report_init_load() {
    printf("LOAD telemetry_start=%d telemetry_end=%d writes=%u events=%u ble_start=%d ble_end=%d ble_rc=%d synced=%u\n",
        telemetry_start.load(),telemetry_end.load(),writes.load(),events.load(),ble_start.load(),ble_end.load(),ble_status.load(),unsigned(synced.load()));
}
