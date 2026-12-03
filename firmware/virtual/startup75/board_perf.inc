// Board-only CPU and memory instrumentation for the startup-animation experiment (install_board.py ... perf).
// Needs sdkconfig.resource-monitor.defaults (FreeRTOS run-time statistics). Marks are stored and printed later,
// so printing is not charged to the window being measured.
//   PERF  <label> window_us busy0 busy1 (percent of one core, from the idle tasks) and heap figures in bytes
//   PERFT <label> one line per task that ran in the window: run time in microseconds, percent of the window,
//         and the task's lifetime minimum free stack in bytes
#include "esp_flash.h"
#include "esp_heap_caps.h"

enum { PERF_TASKS = 40, PERF_MARKS = 4, PERF_SECONDS = 30 };
typedef struct {
    const char *label;
    int64_t at;
    unsigned count;
    UBaseType_t id[PERF_TASKS];
    uint32_t run[PERF_TASKS];
    multi_heap_info_t in, dma, ex;
} PerfMark;
static PerfMark perf_marks[PERF_MARKS];
static unsigned perf_count;
static TaskStatus_t perf_tasks[PERF_TASKS];

static void perf_take(PerfMark *m, const char *label) {
    m->label = label;
    m->count = uxTaskGetSystemState(perf_tasks, PERF_TASKS, NULL);
    m->at = esp_timer_get_time();
    for (unsigned i = 0; i < m->count; i++) {
        m->id[i] = perf_tasks[i].xTaskNumber;
        m->run[i] = perf_tasks[i].ulRunTimeCounter;
    }
    heap_caps_get_info(&m->in, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_caps_get_info(&m->dma, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    heap_caps_get_info(&m->ex, MALLOC_CAP_SPIRAM);
}

// Prints the window from `before` (NULL: since boot) to `now`. perf_tasks must still hold now's task list.
static void perf_print(const PerfMark *before, const PerfMark *now) {
    const int64_t window = now->at - (before ? before->at : 0);
    uint32_t idle[2] = {0, 0};
    for (unsigned i = 0; i < now->count; i++) {
        uint32_t delta = now->run[i];
        if (before) {
            for (unsigned j = 0; j < before->count; j++) {
                if (before->id[j] == now->id[i]) { delta -= before->run[j]; break; }
            }
        }
        const char *name = perf_tasks[i].pcTaskName;
        if (strcmp(name, "IDLE0") == 0) idle[0] = delta;
        else if (strcmp(name, "IDLE1") == 0) idle[1] = delta;
        else if (delta > 0) {
            printf("PERFT %s task=%s us=%lu pct=%.1f stack_min=%u\n", now->label, name, (unsigned long)delta,
                   100.0 * delta / window, (unsigned)perf_tasks[i].usStackHighWaterMark);
        }
    }
    printf("PERF %s at_us=%lld window_us=%lld busy0=%.1f busy1=%.1f int_free=%u int_min=%u int_largest=%u "
           "dma_free=%u dma_min=%u dma_largest=%u ps_free=%u ps_min=%u\n",
           now->label, now->at, window, 100.0 - 100.0 * idle[0] / window, 100.0 - 100.0 * idle[1] / window,
           (unsigned)now->in.total_free_bytes, (unsigned)now->in.minimum_free_bytes,
           (unsigned)now->in.largest_free_block, (unsigned)now->dma.total_free_bytes,
           (unsigned)now->dma.minimum_free_bytes, (unsigned)now->dma.largest_free_block,
           (unsigned)now->ex.total_free_bytes, (unsigned)now->ex.minimum_free_bytes);
}

static void perf_mark(const char *label) {
    if (perf_count < PERF_MARKS) perf_take(&perf_marks[perf_count++], label);
}

// Settings byte 0 at the experiment's flash offset: 0 selects the control (no animation).
static bool perf_skip(void) {
    uint8_t first = 0xff;
    ESP_ERROR_CHECK(esp_flash_read(NULL, &first, 0x700000, 1));
    return first == 0;
}

static void perf_periodic(void *unused) {
    static PerfMark previous, current;
    static char label[8];
    previous = perf_marks[perf_count - 1];
    TickType_t wake = xTaskGetTickCount();
    for (unsigned second = 1; second <= PERF_SECONDS; second++) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(1000));
        snprintf(label, sizeof(label), "s%02u", second);
        perf_take(&current, label);
        perf_print(&previous, &current);
        previous = current;
    }
    printf("PERF_DONE\n");
    fflush(stdout);
    vTaskDelete(NULL);
}

// Prints the stored marks, then samples once a second from its own task (the task list buffer is shared, so
// nothing else may call perf_take afterwards).
static void perf_report_and_run(void) {
    static PerfMark now;
    for (unsigned i = 0; i < perf_count; i++) {
        // Refresh names and stack marks for this print; run times come from the stored mark.
        perf_take(&now, perf_marks[i].label);
        PerfMark shown = perf_marks[i];
        // Map the stored counters onto the current task order; tasks created since are skipped by a zero delta.
        for (unsigned k = 0; k < now.count; k++) {
            uint32_t value = 0;
            bool found = false;
            for (unsigned j = 0; j < shown.count; j++) {
                if (shown.id[j] == now.id[k]) { value = shown.run[j]; found = true; break; }
            }
            if (!found && i > 0) {
                for (unsigned j = 0; j < perf_marks[i - 1].count; j++) {
                    if (perf_marks[i - 1].id[j] == now.id[k]) { value = perf_marks[i - 1].run[j]; found = true; break; }
                }
            }
            now.run[k] = value;
        }
        now.at = shown.at;
        now.in = shown.in;
        now.dma = shown.dma;
        now.ex = shown.ex;
        perf_print(i ? &perf_marks[i - 1] : NULL, &now);
    }
    fflush(stdout);
    xTaskCreate(perf_periodic, "perf", 4096, NULL, 1, NULL);
}
