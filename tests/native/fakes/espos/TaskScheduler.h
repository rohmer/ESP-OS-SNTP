#pragma once
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include <cstdint>
namespace espos {
using TaskId=std::uint64_t;
inline constexpr TaskId invalid_task_id=0;
struct TaskOptions {const char* name=nullptr;std::uint32_t stack_bytes=4096;UBaseType_t priority=1;};
class TaskContext {
public:
    bool stop_requested() const;
    bool delay(TickType_t) const;
};
using TaskFunction=void(*)(TaskContext&,void*);
class TaskScheduler {
public:
    static TaskScheduler& instance();
    esp_err_t create(const TaskOptions&,TaskFunction,void*,TaskId&);
    esp_err_t request_stop(TaskId);
    esp_err_t join(TaskId,TickType_t);
    esp_err_t release(TaskId);
};
}
