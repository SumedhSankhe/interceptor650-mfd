#include "lvgl_psram.h"

#include "esp_heap_caps.h"

void *mfd_lvgl_malloc(size_t size) {
    void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void *mfd_lvgl_realloc(void *ptr, size_t size) {
    void *p = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p || size == 0) return p;
    return heap_caps_realloc(ptr, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void mfd_lvgl_free(void *ptr) { heap_caps_free(ptr); }
