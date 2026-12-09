// Task creation with the stack in PSRAM (v2 only, MFD_TASK_STACK_PSRAM). Internal RAM is the scarce resource in v2: Wi-Fi, Bluetooth and
// the decoder leave about 14 KB, and every task stack taken from it is memory the radios and drivers then cannot have. A stack in PSRAM
// costs a little speed and has one rule: such a task must never be running while the flash cache is off (a flash write or erase).
// v2's normal running does neither (NVS is not opened, no update is written; the card is not flash), maintenance mode does not use it.
// Without MFD_TASK_STACK_PSRAM (v1) the macro is plain xTaskCreate, so v1 is unchanged. Returns pdPASS or pdFAIL.
#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef MFD_TASK_STACK_PSRAM
#include "esp_heap_caps.h"
static inline BaseType_t mfd_task_create(TaskFunction_t fn, const char *name, uint32_t stack_bytes, void *arg, UBaseType_t priority,
                                         TaskHandle_t *handle) {
    StackType_t *stack = (StackType_t *)heap_caps_malloc(stack_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    StaticTask_t *tcb = (StaticTask_t *)heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!stack || !tcb) {
        heap_caps_free(stack);
        heap_caps_free(tcb);
        return pdFAIL;
    }
    // The static create call does not free these when the task ends; none of v2's tasks ends.
    return xTaskCreateStatic(fn, name, stack_bytes / sizeof(StackType_t), arg, priority, stack, tcb) ? pdPASS : pdFAIL;
}
#define MFD_TASK_CREATE(fn, name, stack, arg, prio, handle) mfd_task_create((fn), (name), (stack), (arg), (prio), (handle))
// The same, pinned to a core.
static inline BaseType_t mfd_task_create_pinned(TaskFunction_t fn, const char *name, uint32_t stack_bytes, void *arg, UBaseType_t priority,
                                                TaskHandle_t *handle, BaseType_t core) {
    StackType_t *stack = (StackType_t *)heap_caps_malloc(stack_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    StaticTask_t *tcb = (StaticTask_t *)heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!stack || !tcb) {
        heap_caps_free(stack);
        heap_caps_free(tcb);
        return pdFAIL;
    }
    TaskHandle_t h = xTaskCreateStaticPinnedToCore(fn, name, stack_bytes / sizeof(StackType_t), arg, priority, stack, tcb, core);
    if (handle) *handle = h;
    return h ? pdPASS : pdFAIL;
}
#define MFD_TASK_CREATE_PINNED(fn, name, stack, arg, prio, handle, core) mfd_task_create_pinned((fn), (name), (stack), (arg), (prio), (handle), (core))
#else
#define MFD_TASK_CREATE(fn, name, stack, arg, prio, handle) xTaskCreate((fn), (name), (stack), (arg), (prio), (handle))
#define MFD_TASK_CREATE_PINNED(fn, name, stack, arg, prio, handle, core) xTaskCreatePinnedToCore((fn), (name), (stack), (arg), (prio), (handle), (core))
#endif
