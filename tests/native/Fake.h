#pragma once
#include "esp_err.h"
#include "espos/CronScheduler.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
namespace fake {
extern std::atomic<std::int64_t> now_us,wall_utc;
extern std::atomic<bool> network,netif_exists,netif_up,dhcp_server,respond,block_wait,stale_notification,worker_allowed;
extern std::atomic<bool> sdk_initialized,sdk_running,task_complete;
extern std::atomic<unsigned> sdk_inits,sdk_starts,sdk_stops,sdk_deinits,task_creates,task_releases,clock_notifications;
extern std::atomic<unsigned> tcpip_calls,async_stops,raw_outside_tcpip;
extern std::atomic<esp_err_t> netif_error,event_error,init_error,start_error,wait_error,create_error,join_error,release_error,
    cron_start_error,cron_schedule_error,cron_stop_error,cron_wait_error,cron_remove_error,ip_error,tcpip_error;
extern std::atomic<std::uint64_t> cron_interval_us;
extern std::string captured_server;
extern bool sdk_wait_enabled,sdk_autostart,sdk_smooth;
extern std::atomic<bool> immediate_mode;
extern std::atomic<unsigned> cleared_servers;
extern std::atomic<bool> sntp_dhcp_enabled;
void reset();
void advance_ms(std::uint64_t);
bool wait(const std::function<bool()>&);
void fire_daily();
void mark_job_removed();
void set_job_state(espos::cron::JobState);
void force_finish();
bool ready_callback(void*);
}
