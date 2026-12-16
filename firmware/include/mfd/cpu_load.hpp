#pragma once
// Per-core CPU load from FreeRTOS run-time counters, and the LOAD ride-log line. Portable: the board reads
// uxTaskGetSystemState() into TaskTime records; this header does the arithmetic and the formatting (host tested).
//
// Load of a core = 100 % minus the share of the window its idle task ran. A task's share is its run-time delta over the
// window, in percent of one core. The counters are microseconds of esp_timer, so the window is the same unit.
// Only the numbers: no limit, no decision is taken from them.
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace mfd::load {

struct TaskTime {
    std::uint32_t id = 0;         // any stable identifier of the task (its handle)
    const char *name = "";        // valid for the call
    int core = -1;                // 0, 1, or -1 when the task is not pinned
    std::uint64_t run_us = 0;     // run-time counter now
    bool idle = false;            // an idle task
};

struct TaskLoad {
    const char *name = "";
    int core = -1;
    std::uint32_t permille = 0;   // share of one core over the window, thousandths
};

struct CoreLoad {
    static constexpr std::size_t max_rows = 12;
    std::uint32_t core_permille[2] = {0, 0};
    bool core_valid[2] = {false, false};  // the core's idle task was seen in both samples
    TaskLoad rows[max_rows]{};            // the busiest tasks, at least min_row_permille, busiest first
    std::size_t row_count = 0;
};

inline constexpr std::uint32_t min_row_permille = 10;  // tasks under 1 % of a core are left out of the line

// Compares two samples of the same tasks. A task present in only one sample is skipped. window_us is the time between them.
inline CoreLoad compute(const TaskTime *before, std::size_t before_n, const TaskTime *now, std::size_t now_n, std::uint64_t window_us) {
    CoreLoad out;
    if (window_us == 0) return out;
    std::uint32_t idle_permille[2] = {0, 0};
    for (std::size_t i = 0; i < now_n; ++i) {
        for (std::size_t j = 0; j < before_n; ++j) {
            if (before[j].id != now[i].id) continue;
            const std::uint64_t delta = now[i].run_us >= before[j].run_us ? now[i].run_us - before[j].run_us : 0;
            const std::uint32_t permille = static_cast<std::uint32_t>(delta * 1000 / window_us);
            if (now[i].idle) {
                if (now[i].core == 0 || now[i].core == 1) {
                    idle_permille[now[i].core] = permille > 1000 ? 1000 : permille;
                    out.core_valid[now[i].core] = true;
                }
            } else if (permille >= min_row_permille) {
                // Insert in order, busiest first, keeping at most max_rows.
                std::size_t at = out.row_count < CoreLoad::max_rows ? out.row_count : CoreLoad::max_rows;
                if (out.row_count < CoreLoad::max_rows) ++out.row_count;
                else if (permille <= out.rows[CoreLoad::max_rows - 1].permille) break;
                else at = CoreLoad::max_rows - 1;
                while (at > 0 && out.rows[at - 1].permille < permille) {
                    out.rows[at] = out.rows[at - 1];
                    --at;
                }
                out.rows[at] = TaskLoad{now[i].name, now[i].core, permille};
            }
            break;
        }
    }
    for (int c = 0; c < 2; ++c) out.core_permille[c] = out.core_valid[c] ? 1000 - idle_permille[c] : 0;
    return out;
}

struct MemoryFigures {
    std::uint32_t int_free = 0, int_min = 0, int_largest = 0, psram_free = 0, psram_min = 0;
};

// "LOAD t_s=.. core0=23% core1=9% int_free=.. int_min=.. int_largest=.. psram_free=.. psram_min=.. | lvgl:*:11 h264:1:6"
// A core whose idle task was not seen prints "?". Task rows are task:core:percent, the core "*" when not pinned.
inline bool format_line(char *out, std::size_t cap, std::uint32_t t_s, const CoreLoad &l, const MemoryFigures &m) {
    int n = std::snprintf(out, cap, "LOAD t_s=%u", unsigned(t_s));
    if (n < 0 || static_cast<std::size_t>(n) >= cap) return false;
    auto core = [&](int c) {
        char text[12];
        if (l.core_valid[c]) std::snprintf(text, sizeof text, "%u%%", unsigned((l.core_permille[c] + 5) / 10));
        else std::snprintf(text, sizeof text, "?");
        const int k = std::snprintf(out + n, cap - static_cast<std::size_t>(n), " core%d=%s", c, text);
        if (k < 0 || static_cast<std::size_t>(n + k) >= cap) return false;
        n += k;
        return true;
    };
    if (!core(0) || !core(1)) return false;
    const int k = std::snprintf(out + n, cap - static_cast<std::size_t>(n), " int_free=%u int_min=%u int_largest=%u psram_free=%u psram_min=%u |",
                                unsigned(m.int_free), unsigned(m.int_min), unsigned(m.int_largest), unsigned(m.psram_free),
                                unsigned(m.psram_min));
    if (k < 0 || static_cast<std::size_t>(n + k) >= cap) return false;
    n += k;
    for (std::size_t i = 0; i < l.row_count; ++i) {
        char core_c = l.rows[i].core == 0 ? '0' : l.rows[i].core == 1 ? '1' : '*';
        const int r = std::snprintf(out + n, cap - static_cast<std::size_t>(n), " %s:%c:%u", l.rows[i].name, core_c,
                                    unsigned((l.rows[i].permille + 5) / 10));
        if (r < 0 || static_cast<std::size_t>(n + r) >= cap) break;  // a long list is cut, never overrun
        n += r;
    }
    return true;
}

}  // namespace mfd::load
