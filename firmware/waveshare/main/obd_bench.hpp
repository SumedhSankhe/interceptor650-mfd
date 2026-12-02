#pragma once
// OBD acquisition bench image (MFD_OBD_BENCH): see obd_bench.cpp.
#include "mfd/application.hpp"

// Called once from dashboard_start (LVGL lock held), before obd_bench_start.
void obd_bench_init(const mfd::Settings &settings, const mfd::ClockSettings &clock);
// The dashboard's snapshot: applies the clock, ticks and publishes the shared application under its lock.
mfd::ApplicationSnapshot obd_bench_snapshot(mfd::Timestamp clock);

extern "C" void obd_bench_start(void);
