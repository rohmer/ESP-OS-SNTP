#pragma once
#include <cstdint>
#include <mutex>
using TickType_t=std::uint32_t;
using BaseType_t=int;
using UBaseType_t=unsigned;
using portMUX_TYPE=std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(guard) (guard)->lock()
#define portEXIT_CRITICAL(guard) (guard)->unlock()
inline constexpr unsigned configTICK_RATE_HZ=1000,tskIDLE_PRIORITY=0;
inline constexpr TickType_t portMAX_DELAY=UINT32_MAX;
