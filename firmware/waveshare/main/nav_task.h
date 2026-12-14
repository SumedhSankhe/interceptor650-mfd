// Task creation for the TripperDash++ navigation tasks (MFD_MAPNAV). Internal RAM is the scarce resource of the image (Wi-Fi,
// Bluetooth and the decoder share it), so the two network tasks keep their stacks in PSRAM (owner, 2026-12-13): the K1G task and
// the RTP receiver. A stack in PSRAM costs a little speed and has one rule, from ESP-IDF's "Support for External RAM" guide: the task
// that performs a flash write or erase must have its stack in internal RAM (the cache is off during the write). Neither task here
// writes flash, NVS or the SD card, or takes an I2C transfer. A stack overflow of such a task damages the neighbouring PSRAM
// block, so the stacks are generous and their high-water marks are logged once a minute ("NAV stack", nav_wifi.cpp).
// Returns pdPASS or pdFAIL.
#pragma once
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// The task is never deleted by this image; the stack and control block are never freed.
static inline BaseType_t nav_task_create_psram(TaskFunction_t fn, const char *name, uint32_t stack_bytes, void *arg,
                                               UBaseType_t priority, BaseType_t core, TaskHandle_t *handle)
{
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
