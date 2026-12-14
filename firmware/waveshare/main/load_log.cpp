// Per-core CPU load and memory, one "LOAD" line every health interval (MFD_MAPNAV; no USB console after sealing, so every later
// measurement has to be in the ride log). Called from the health task (board_health.cpp), which already runs every 10 s: no task of
// its own. Logging only: nothing acts on a value. The arithmetic and the format are portable (mfd/cpu_load.hpp, host tested).
//
//   LOAD t_s=<s> core0=<%> core1=<%> int_free=<B> int_min=<B> int_largest=<B> psram_free=<B> psram_min=<B> | task:core:% ...
//
// Needs FreeRTOS run-time statistics (sdkconfig.mapnav.defaults). The counters are microseconds, 64-bit.
#include <cstring>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mfd/cpu_load.hpp"

namespace {
constexpr UBaseType_t max_tasks = 48;  // the image runs about 30 tasks (own and IDF's)
TaskStatus_t *status = nullptr;
mfd::load::TaskTime *before = nullptr, *now = nullptr;
std::size_t before_n = 0;
std::uint64_t before_us = 0;
char line[320];
}  // namespace

extern "C" void load_log_sample(void) {
    if (!status) {  // first call: allocate in PSRAM, take the first sample, report from the next one
        status = static_cast<TaskStatus_t *>(heap_caps_malloc(sizeof(TaskStatus_t) * max_tasks, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        before = static_cast<mfd::load::TaskTime *>(heap_caps_malloc(sizeof(mfd::load::TaskTime) * max_tasks, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        now = static_cast<mfd::load::TaskTime *>(heap_caps_malloc(sizeof(mfd::load::TaskTime) * max_tasks, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!status || !before || !now) {
            ESP_LOGE("load", "LOAD buffers not allocated");
            status = nullptr;
            return;
        }
    }
    configRUN_TIME_COUNTER_TYPE total = 0;
    const UBaseType_t n = uxTaskGetSystemState(status, max_tasks, &total);
    const std::uint64_t t_us = static_cast<std::uint64_t>(esp_timer_get_time());
    for (UBaseType_t i = 0; i < n; ++i) {
        now[i].id = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(status[i].xHandle));
        now[i].name = status[i].pcTaskName;
        now[i].core = status[i].xCoreID == tskNO_AFFINITY ? -1 : static_cast<int>(status[i].xCoreID);
        now[i].run_us = status[i].ulRunTimeCounter;
        now[i].idle = std::strncmp(status[i].pcTaskName, "IDLE", 4) == 0;
    }
    if (before_n) {
        const auto load = mfd::load::compute(before, before_n, now, n, t_us - before_us);
        mfd::load::MemoryFigures m;
        m.int_free = static_cast<std::uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        m.int_min = static_cast<std::uint32_t>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
        m.int_largest = static_cast<std::uint32_t>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        m.psram_free = static_cast<std::uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        m.psram_min = static_cast<std::uint32_t>(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
        if (mfd::load::format_line(line, sizeof line, static_cast<std::uint32_t>(t_us / 1000000), load, m)) ESP_LOGI("load", "%s", line);
    }
    std::memcpy(before, now, sizeof(mfd::load::TaskTime) * n);
    before_n = n;
    before_us = t_us;
    // The name pointers in `before` are not used again: compute() compares ids only.
}
