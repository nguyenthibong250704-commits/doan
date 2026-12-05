#pragma once
// Internal RAM of the ESP32-S3 is small (~225 KB), so big task stacks go to PSRAM.
// Only use this for tasks that do NOT write flash / NVS / FATFS themselves.
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

static inline bool spawn_task_psram(TaskFunction_t fn, const char *name, uint32_t stack_bytes, void *arg,
                                    UBaseType_t prio, BaseType_t core)
{
    if (xTaskCreatePinnedToCoreWithCaps(fn, name, stack_bytes, arg, prio, nullptr, core,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
        return true;
    }
    return xTaskCreatePinnedToCore(fn, name, stack_bytes, arg, prio, nullptr, core) == pdPASS; // fallback: internal RAM
}
