#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>

using BaseType_t = int;
using UBaseType_t = unsigned int;
using TickType_t = uint32_t;

inline constexpr BaseType_t pdFALSE = 0;
inline constexpr BaseType_t pdTRUE = 1;
inline constexpr BaseType_t pdFAIL = pdFALSE;
inline constexpr BaseType_t pdPASS = pdTRUE;
inline constexpr TickType_t portMAX_DELAY = std::numeric_limits<TickType_t>::max();

inline constexpr TickType_t pdMS_TO_TICKS(uint32_t ms) {
    return static_cast<TickType_t>(ms);
}
