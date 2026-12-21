#pragma once
#include "FreeRTOS.h"
#include <cstring>

struct StaticQueue_t {
    uint8_t* storage = nullptr;
    size_t   capacity = 0;
    size_t   itemSize = 0;
    size_t   head = 0;
    size_t   tail = 0;
    size_t   count = 0;
};

using QueueHandle_t = StaticQueue_t*;

inline QueueHandle_t xQueueCreateStatic(UBaseType_t length,
                                        UBaseType_t itemSize,
                                        uint8_t* storage,
                                        StaticQueue_t* buf) {
    if (!buf || !storage || length == 0 || itemSize == 0) return nullptr;
    buf->storage = storage;
    buf->capacity = static_cast<size_t>(length);
    buf->itemSize = static_cast<size_t>(itemSize);
    buf->head = 0;
    buf->tail = 0;
    buf->count = 0;
    return buf;
}

inline BaseType_t xQueueSend(QueueHandle_t q, const void* item, TickType_t) {
    if (!q || !item || q->count >= q->capacity) return pdFALSE;
    std::memcpy(q->storage + (q->tail * q->itemSize), item, q->itemSize);
    q->tail = (q->tail + 1) % q->capacity;
    ++q->count;
    return pdTRUE;
}

inline BaseType_t xQueueReceive(QueueHandle_t q, void* out, TickType_t) {
    if (!q || !out || q->count == 0) return pdFALSE;
    std::memcpy(out, q->storage + (q->head * q->itemSize), q->itemSize);
    q->head = (q->head + 1) % q->capacity;
    --q->count;
    return pdTRUE;
}
