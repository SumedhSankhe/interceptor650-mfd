// Host tests for the per-core load arithmetic and the LOAD line (mfd/cpu_load.hpp).
#include "mfd/cpu_load.hpp"
#include <cassert>
#include <cstring>
#include <iostream>

using namespace mfd::load;

namespace {
TaskTime t(std::uint32_t id, const char *name, int core, std::uint64_t run, bool idle = false) { return TaskTime{id, name, core, run, idle}; }

void check_core_load_from_idle() {
    const TaskTime a[] = {t(1, "IDLE0", 0, 0, true), t(2, "IDLE1", 1, 0, true), t(3, "lvgl", -1, 0), t(4, "h264", 1, 0)};
    const TaskTime b[] = {t(1, "IDLE0", 0, 7'000'000, true), t(2, "IDLE1", 1, 2'500'000, true), t(3, "lvgl", -1, 1'100'000),
                          t(4, "h264", 1, 6'000'000)};
    const auto l = compute(a, 4, b, 4, 10'000'000);
    assert(l.core_valid[0] && l.core_valid[1]);
    assert(l.core_permille[0] == 300 && l.core_permille[1] == 750);
    assert(l.row_count == 2);
    assert(std::strcmp(l.rows[0].name, "h264") == 0 && l.rows[0].permille == 600 && l.rows[0].core == 1);  // busiest first
    assert(std::strcmp(l.rows[1].name, "lvgl") == 0 && l.rows[1].permille == 110 && l.rows[1].core == -1);
}

void check_small_tasks_and_missing_tasks_are_left_out() {
    const TaskTime a[] = {t(1, "IDLE0", 0, 0, true), t(2, "tiny", 0, 0), t(3, "gone", 0, 0)};
    const TaskTime b[] = {t(1, "IDLE0", 0, 9'950'000, true), t(2, "tiny", 0, 50'000), t(9, "new", 0, 5'000'000)};
    const auto l = compute(a, 3, b, 3, 10'000'000);
    assert(l.core_valid[0] && !l.core_valid[1] && l.core_permille[0] == 5);
    assert(l.row_count == 0);  // "tiny" is 0.5 %, "new" has no earlier sample
}

void check_row_limit_keeps_the_busiest() {
    TaskTime a[20], b[20];
    for (std::uint32_t i = 0; i < 20; ++i) {
        a[i] = t(i + 1, "x", 0, 0);
        b[i] = t(i + 1, "x", 0, 100'000 + 50'000 * std::uint64_t(i));  // 10 % up to 105 %: capped by the window
    }
    const auto l = compute(a, 20, b, 20, 1'000'000);
    assert(l.row_count == CoreLoad::max_rows);
    for (std::size_t i = 1; i < l.row_count; ++i) assert(l.rows[i - 1].permille >= l.rows[i].permille);
    assert(l.rows[l.row_count - 1].permille > 100 + 7 * 50 - 1);  // the lowest kept is above the dropped ones
}

void check_zero_window() {
    const TaskTime a[] = {t(1, "IDLE0", 0, 0, true)};
    const auto l = compute(a, 1, a, 1, 0);
    assert(!l.core_valid[0] && l.row_count == 0);
}

void check_line() {
    const TaskTime a[] = {t(1, "IDLE0", 0, 0, true), t(2, "IDLE1", 1, 0, true), t(4, "h264", 1, 0)};
    const TaskTime b[] = {t(1, "IDLE0", 0, 7'000'000, true), t(2, "IDLE1", 1, 2'500'000, true), t(4, "h264", 1, 6'000'000)};
    const auto l = compute(a, 3, b, 3, 10'000'000);
    char line[300];
    assert(format_line(line, sizeof line, 120, l, MemoryFigures{40000, 9000, 30000, 3000000, 2900000}));
    assert(std::strcmp(line, "LOAD t_s=120 core0=30% core1=75% int_free=40000 int_min=9000 int_largest=30000 psram_free=3000000 "
                             "psram_min=2900000 | h264:1:60") == 0);
    // A core with no idle sample prints "?".
    const auto none = compute(a, 0, b, 0, 1000);
    assert(format_line(line, sizeof line, 5, none, MemoryFigures{}));
    assert(std::strstr(line, "core0=? core1=?") != nullptr);
    // A buffer too small fails rather than overrun.
    char tiny[20];
    assert(!format_line(tiny, sizeof tiny, 120, l, MemoryFigures{}));
    // The list is cut, never overrun.
    char mid[150];
    const bool ok = format_line(mid, sizeof mid, 120, l, MemoryFigures{40000, 9000, 30000, 3000000, 2900000});
    assert(!ok || std::strlen(mid) < sizeof mid);
}
}  // namespace

int main() {
    check_core_load_from_idle();
    check_small_tasks_and_missing_tasks_are_left_out();
    check_row_limit_keeps_the_busiest();
    check_zero_window();
    check_line();
    std::cout << "cpu_load tests passed\n";
}
