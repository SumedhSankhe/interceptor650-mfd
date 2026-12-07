// The shared I2C bus mutex (i2c_bus.h). Compiled only with MFD_IMU.
#include "i2c_bus.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static StaticSemaphore_t bus_storage;
static SemaphoreHandle_t bus_mutex;

void mfd_i2c_bus_init(void)
{
    if (!bus_mutex) bus_mutex = xSemaphoreCreateMutexStatic(&bus_storage);
}

bool mfd_i2c_lock(int timeout_ms)
{
    if (!bus_mutex) return true; // not initialised: only the pre-task boot path, which has no concurrent user
    return xSemaphoreTake(bus_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void mfd_i2c_unlock(void)
{
    if (bus_mutex) xSemaphoreGive(bus_mutex);
}
