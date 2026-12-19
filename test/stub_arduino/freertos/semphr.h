#pragma once
#include "FreeRTOS.h"

struct StaticSemaphore_t {
    bool held = false;
};

using SemaphoreHandle_t = StaticSemaphore_t*;

inline SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t* buf) {
    if (buf) buf->held = false;
    return buf;
}

inline BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t) {
    if (!sem || sem->held) return pdFALSE;
    sem->held = true;
    return pdTRUE;
}

inline BaseType_t xSemaphoreGive(SemaphoreHandle_t sem) {
    if (!sem || !sem->held) return pdFALSE;
    sem->held = false;
    return pdTRUE;
}
