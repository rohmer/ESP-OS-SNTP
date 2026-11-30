#pragma once
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include <cstdint>
namespace espos::cron {
using JobId=std::uint64_t;
inline constexpr JobId invalid_job_id=0;
inline constexpr std::int64_t minimum_calendar_utc=1577836800,maximum_calendar_utc=253402300799;
enum class JobState {Scheduled,Queued,Running,Paused,Stopped};
struct JobOptions {const char* name=nullptr;bool start_paused=false;};
struct JobInfo {JobState state=JobState::Scheduled;std::uint64_t interval_us=0;};
class JobContext {public: bool stop_requested() const{return false;} bool pause_requested() const{return false;}};
using JobFunction=void(*)(JobContext&,void*);
class Scheduler {
public:
    static Scheduler& instance();
    esp_err_t start();
    esp_err_t every_days(const JobOptions&,std::uint64_t,JobFunction,void*,JobId&);
    esp_err_t stop(JobId);
    esp_err_t wait_idle(JobId,TickType_t);
    esp_err_t remove(JobId);
    esp_err_t get_info(JobId,JobInfo&) const;
    void notify_clock_changed();
};
}
