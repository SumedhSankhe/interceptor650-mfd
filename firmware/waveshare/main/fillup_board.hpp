#pragma once
// The board's fill-up trip counter (docs/research/fill-up-counter.md): mfd/trip_counter.hpp over NVS namespace "fillup".
// Compiled with MFD_FILLUP (the live images). The OBD supervisor task feeds and saves it; the LVGL task reads it and
// confirms fill-ups; a mutex inside keeps the two apart. Nothing here touches the adapter.
#include "mfd/trip_counter.hpp"
#include <cstdint>
#include <optional>

// Once, before any other call here (obd_bench_init).
void fillup_init();

// OBD supervisor task: one accepted 010D reading, and the periodic load, gap count and save (every loop).
void fillup_speed(std::uint64_t acquired_ms, double speed_kmh);
void fillup_service(std::uint64_t now_ms);

// Any task, without blocking: metres since the last fill-up; nullopt until the stored counter has been read.
std::optional<std::uint32_t> fillup_distance_m();

// LVGL task: the rider confirmed `rider_tenths` of mfd::fillup::entry_unit.
mfd::fillup::Confirm fillup_confirm(std::uint16_t rider_tenths, const mfd::Timestamp &time, std::uint64_t now_ms);

// For a history view: copies the stored fill-ups, oldest first. False until read, or when the stored history is not a
// version this firmware reads. History is about 2.4 KB: do not put it on a small stack.
bool fillup_history(mfd::fillup::History &out);
