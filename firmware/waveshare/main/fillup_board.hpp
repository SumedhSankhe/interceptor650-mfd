#pragma once
// The board's fill-up trip counter (docs/research/fill-up-counter.md): mfd/trip_counter.hpp over NVS namespace "fillup".
// Compiled with MFD_FILLUP (the live images). The OBD supervisor task feeds and saves it; the LVGL task reads it and
// confirms fill-ups; a mutex inside keeps the two apart. Nothing here touches the adapter.
#include "mfd/fillup_entry.hpp"
#include "mfd/trip_counter.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>

// Once, before any other call here (obd_bench_init). The two times are how long a reading of the priority tier (RPM)
// and of the medium tier (the others) stays fresh.
void fillup_init(std::uint32_t rpm_fresh_ms, std::uint32_t medium_fresh_ms);

// OBD supervisor task: one accepted, valid Mode 01 reading (PIDs the counter does not use are ignored), and the
// periodic load, gap count and save (every loop).
void fillup_reading(unsigned pid, std::uint64_t acquired_ms, const std::uint8_t *data, std::size_t length);
void fillup_service(std::uint64_t now_ms);

// Any task, without blocking: metres since the last fill-up; nullopt until the stored counter has been read.
std::optional<std::uint32_t> fillup_distance_m();

// LVGL task: where the fuel wheel starts (the last amount entered, else 3.00 gal), and the finished entry.
std::uint16_t fillup_fuel_start();
mfd::fillup::Confirm fillup_confirm(const mfd::fillup::Entered &entered, const mfd::Timestamp &time, std::uint64_t now_ms);

// For a history view: copies the stored fill-ups, oldest first. False until read, or when the stored history is not a
// version this firmware reads. History is about 5 KB: do not put it on a small stack (History::longest_board_m() gives
// the longest stored tank).
bool fillup_history(mfd::fillup::History &out);
