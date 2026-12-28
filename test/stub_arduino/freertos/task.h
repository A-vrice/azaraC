#pragma once
#include "FreeRTOS.h"

using TaskHandle_t = void*;
using TaskFunction_t = void (*)(void*);

inline BaseType_t g_xTaskCreateReturn = pdPASS;

using StackType_t = uint8_t; // ESP-IDF と同じくスタック深さはバイト単位
struct StaticTask_t {};

inline bool g_xTaskCreateStaticOk = true;

inline TaskHandle_t xTaskCreateStatic(TaskFunction_t,
                                      const char*,
                                      uint32_t,
                                      void*,
                                      UBaseType_t,
                                      StackType_t* stack,
                                      StaticTask_t* tcb) {
    return (g_xTaskCreateStaticOk && stack && tcb) ? static_cast<TaskHandle_t>(tcb) : nullptr;
}

inline BaseType_t xTaskCreate(TaskFunction_t,
                              const char*,
                              uint32_t,
                              void*,
                              UBaseType_t,
                              TaskHandle_t*) {
    return g_xTaskCreateReturn;
}

inline void vTaskDelay(TickType_t) {}
inline int g_vTaskDeleteCalls = 0;
inline TaskHandle_t g_lastDeletedTask = nullptr;

inline void vTaskDelete(TaskHandle_t task) {
    ++g_vTaskDeleteCalls;
    g_lastDeletedTask = task;
}
