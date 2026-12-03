#pragma once
// OBD acquisition bench image (MFD_OBD_BENCH): see obd_bench.cpp.
#include "mfd/application.hpp"

// Called once from dashboard_start (LVGL lock held), before obd_bench_start.
void obd_bench_init(const mfd::Settings &settings, const mfd::ClockSettings &clock);
// The dashboard's snapshot: applies the clock, ticks and publishes the shared application under its lock.
mfd::ApplicationSnapshot obd_bench_snapshot(mfd::Timestamp clock);

extern "C" void obd_bench_start(void);

#ifdef MFD_POD_LISTEN
// Pod stand-in (pod_nav.cpp, NimBLE host task): opens or closes the application's phone link with every-state
// navigation freshness and returns its generation (0 when closed); ingests one v1 navigation frame.
std::uint64_t obd_bench_phone_link(bool connected);
bool obd_bench_navigation(const mfd::NavigationEvent &event);
#endif
