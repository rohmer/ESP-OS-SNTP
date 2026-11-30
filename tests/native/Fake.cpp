#include "Fake.h"
#include "espos/TaskScheduler.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "lwip/apps/sntp.h"
#include "sys/time.h"
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace fake {
std::atomic<std::int64_t> now_us{1000},wall_utc{1795737600};
std::atomic<bool> network{true},netif_exists{true},netif_up{true},dhcp_server{false},respond{true},block_wait{false},
    stale_notification{false},worker_allowed{true},sdk_initialized{false},sdk_running{false},task_complete{false};
std::atomic<unsigned> sdk_inits{0},sdk_starts{0},sdk_stops{0},sdk_deinits{0},task_creates{0},task_releases{0},clock_notifications{0};
std::atomic<unsigned> tcpip_calls{0},async_stops{0},raw_outside_tcpip{0};
std::atomic<esp_err_t> netif_error{ESP_OK},event_error{ESP_OK},init_error{ESP_OK},start_error{ESP_OK},
    wait_error{ESP_OK},create_error{ESP_OK},join_error{ESP_OK},release_error{ESP_OK},cron_start_error{ESP_OK},
    cron_schedule_error{ESP_OK},cron_stop_error{ESP_OK},cron_wait_error{ESP_OK},cron_remove_error{ESP_OK},ip_error{ESP_OK},tcpip_error{ESP_OK};
std::atomic<std::uint64_t> cron_interval_us{0};
std::string captured_server;
bool sdk_wait_enabled=false,sdk_autostart=false,sdk_smooth=false;
std::atomic<bool> immediate_mode{false};
std::atomic<unsigned> cleared_servers{0};
std::atomic<bool> sntp_dhcp_enabled{true};
namespace {
thread_local bool in_tcpip=false;
std::thread thread;
std::mutex mutex;
std::condition_variable condition;
std::atomic<bool> stopping{false};
espos::cron::JobFunction callback=nullptr;
void* callback_argument=nullptr;
bool job_exists=false;
espos::cron::JobState job_state=espos::cron::JobState::Scheduled;
}
void force_finish() {
    stopping=true;block_wait=false;worker_allowed=true;condition.notify_all();
    if(thread.joinable()) thread.join();
}
void reset() {
    force_finish();stopping=false;task_complete=false;
    now_us=1000;wall_utc=1795737600;network=netif_exists=netif_up=respond=worker_allowed=true;
    dhcp_server=block_wait=stale_notification=sdk_initialized=sdk_running=false;
    sdk_inits=sdk_starts=sdk_stops=sdk_deinits=task_creates=task_releases=clock_notifications=0;
    tcpip_calls=async_stops=raw_outside_tcpip=0;
    netif_error=event_error=init_error=start_error=wait_error=create_error=join_error=release_error=ESP_OK;
    cron_start_error=cron_schedule_error=cron_stop_error=cron_wait_error=cron_remove_error=ip_error=tcpip_error=ESP_OK;
    cron_interval_us=0;captured_server.clear();sdk_wait_enabled=sdk_autostart=sdk_smooth=false;immediate_mode=false;
    cleared_servers=0;sntp_dhcp_enabled=true;
    std::lock_guard<std::mutex> lock(mutex);job_exists=false;callback=nullptr;callback_argument=nullptr;
}
void advance_ms(std::uint64_t ms) {now_us.fetch_add(static_cast<std::int64_t>(ms*1000));condition.notify_all();}
bool wait(const std::function<bool()>& predicate) {
    for(unsigned i=0;i<2000;++i) {if(predicate())return true;std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    return predicate();
}
bool ready_callback(void*) {return network.load();}
void fire_daily() {
    espos::cron::JobFunction function=nullptr;void* arg=nullptr;
    {std::lock_guard<std::mutex> lock(mutex);if(job_exists&&job_state==espos::cron::JobState::Scheduled){function=callback;arg=callback_argument;}}
    if(function){espos::cron::JobContext context;function(context,arg);}
}
void mark_job_removed(){std::lock_guard<std::mutex> lock(mutex);job_exists=false;}
void set_job_state(espos::cron::JobState state){std::lock_guard<std::mutex> lock(mutex);job_state=state;}
}

std::int64_t esp_timer_get_time(){return fake::now_us.load();}
int gettimeofday(timeval* value,void*){value->tv_sec=fake::wall_utc.load();value->tv_usec=0;return 0;}
esp_err_t esp_netif_init(){return fake::netif_error.load();}
esp_err_t esp_event_loop_create_default(){return fake::event_error.load();}
esp_netif_t* esp_netif_get_default_netif(){static esp_netif_t netif;return fake::netif_exists?&netif:nullptr;}
bool esp_netif_is_netif_up(esp_netif_t*){return fake::netif_up.load();}
unsigned esp_netif_get_flags(esp_netif_t*){return fake::dhcp_server?ESP_NETIF_DHCP_SERVER:0;}
esp_err_t esp_netif_get_ip_info(esp_netif_t*,esp_netif_ip_info_t* value){value->ip.addr=fake::network?1u:0u;return fake::ip_error.load();}
bool esp_sntp_enabled(){return fake::sdk_running.load();}
// The real SDK wrapper only queues work. Deliberately do not execute it here:
// publishing a completed attempt through that wrapper must fail native tests.
void esp_sntp_stop(){++fake::async_stops;}
void esp_sntp_set_sync_mode(sntp_sync_mode_t mode){fake::immediate_mode=mode==SNTP_SYNC_MODE_IMMED;}
void esp_sntp_setserver(std::uint8_t,const void*){++fake::cleared_servers;}
void esp_sntp_setservername(std::uint8_t index,const char* value){if(index==0)fake::captured_server=value;}
void esp_sntp_servermode_dhcp(bool enabled){fake::sntp_dhcp_enabled=enabled;}
esp_err_t esp_netif_tcpip_exec(esp_netif_callback_fn callback,void* context){
    ++fake::tcpip_calls;
    if(fake::tcpip_error!=ESP_OK)return fake::tcpip_error.load();
    fake::in_tcpip=true;const auto result=callback(context);fake::in_tcpip=false;return result;
}
void sntp_stop(){if(!fake::in_tcpip)++fake::raw_outside_tcpip;++fake::sdk_stops;fake::sdk_running=false;}
void sntp_setserver(std::uint8_t,const void*){if(!fake::in_tcpip)++fake::raw_outside_tcpip;++fake::cleared_servers;}
void sntp_setservername(std::uint8_t index,const char* value){
    if(!fake::in_tcpip)++fake::raw_outside_tcpip;
    if(index==0)fake::captured_server=value;
}
void sntp_servermode_dhcp(int enabled){if(!fake::in_tcpip)++fake::raw_outside_tcpip;fake::sntp_dhcp_enabled=enabled!=0;}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t* config){
    ++fake::sdk_inits;
    if(fake::sdk_initialized)return ESP_ERR_INVALID_STATE;
    if(fake::init_error!=ESP_OK)return fake::init_error.load();
    fake::captured_server=config->servers[0];fake::sdk_wait_enabled=config->wait_for_sync;
    fake::sdk_autostart=config->start;fake::sdk_smooth=config->smooth_sync;
    fake::sdk_initialized=true;return ESP_OK;
}
esp_err_t esp_netif_sntp_start(){
    ++fake::sdk_starts;
    if(fake::start_error!=ESP_OK)return fake::start_error.load();
    fake::sdk_running=true;return ESP_OK;
}
esp_err_t esp_netif_sntp_sync_wait(TickType_t ticks){
    if(!fake::sdk_initialized)return ESP_ERR_INVALID_STATE;
    if(!ticks){return fake::stale_notification.exchange(false)?ESP_OK:ESP_ERR_TIMEOUT;}
    if(fake::block_wait){std::this_thread::sleep_for(std::chrono::milliseconds(1));return ESP_ERR_TIMEOUT;}
    if(fake::wait_error!=ESP_OK)return fake::wait_error.load();
    if(fake::sdk_running&&fake::respond)return ESP_OK;
    fake::advance_ms(ticks);return ESP_ERR_TIMEOUT;
}
void esp_netif_sntp_deinit(){++fake::sdk_deinits;fake::sdk_initialized=false;fake::sdk_running=false;}

namespace espos {
TaskScheduler& TaskScheduler::instance(){static TaskScheduler instance;return instance;}
bool TaskContext::stop_requested()const{return fake::stopping.load();}
bool TaskContext::delay(TickType_t)const{
    std::unique_lock<std::mutex> lock(fake::mutex);
    fake::condition.wait_for(lock,std::chrono::milliseconds(1),[]{return fake::stopping.load();});
    return !fake::stopping;
}
esp_err_t TaskScheduler::create(const TaskOptions& options,TaskFunction function,void* arg,TaskId& id){
    ++fake::task_creates;
    if(fake::create_error!=ESP_OK){id=0;return fake::create_error.load();}
    if(options.stack_bytes<4096)return ESP_ERR_INVALID_SIZE;
    fake::stopping=false;fake::task_complete=false;id=1;
    fake::thread=std::thread([function,arg]{
        while(!fake::worker_allowed&&!fake::stopping)std::this_thread::sleep_for(std::chrono::milliseconds(1));
        TaskContext context;function(context,arg);fake::task_complete=true;fake::condition.notify_all();
    });return ESP_OK;
}
esp_err_t TaskScheduler::request_stop(TaskId){fake::stopping=true;fake::condition.notify_all();return ESP_OK;}
esp_err_t TaskScheduler::join(TaskId,TickType_t ticks){
    if(fake::join_error!=ESP_OK)return fake::join_error.load();
    std::unique_lock<std::mutex> lock(fake::mutex);
    if(!fake::condition.wait_for(lock,std::chrono::milliseconds(ticks),[]{return fake::task_complete.load();}))return ESP_ERR_TIMEOUT;
    lock.unlock();if(fake::thread.joinable())fake::thread.join();return ESP_OK;
}
esp_err_t TaskScheduler::release(TaskId){
    if(fake::release_error!=ESP_OK)return fake::release_error.load();
    ++fake::task_releases;return ESP_OK;
}
}

namespace espos::cron {
Scheduler& Scheduler::instance(){static Scheduler instance;return instance;}
esp_err_t Scheduler::start(){return fake::cron_start_error.load();}
esp_err_t Scheduler::every_days(const JobOptions&,std::uint64_t n,JobFunction fn,void* arg,JobId& id){
    if(fake::cron_schedule_error!=ESP_OK){id=0;return fake::cron_schedule_error.load();}
    std::lock_guard<std::mutex> lock(fake::mutex);
    fake::job_exists=true;fake::callback=fn;fake::callback_argument=arg;fake::job_state=JobState::Scheduled;
    fake::cron_interval_us=n*86400000000ull;id=1;return ESP_OK;
}
esp_err_t Scheduler::stop(JobId){
    if(fake::cron_stop_error!=ESP_OK)return fake::cron_stop_error.load();
    std::lock_guard<std::mutex> lock(fake::mutex);
    if(!fake::job_exists)return ESP_ERR_NOT_FOUND;fake::job_state=JobState::Stopped;return ESP_OK;
}
esp_err_t Scheduler::wait_idle(JobId,TickType_t){return fake::cron_wait_error.load();}
esp_err_t Scheduler::remove(JobId){
    if(fake::cron_remove_error!=ESP_OK)return fake::cron_remove_error.load();
    std::lock_guard<std::mutex> lock(fake::mutex);fake::job_exists=false;return ESP_OK;
}
esp_err_t Scheduler::get_info(JobId,JobInfo& output)const{
    std::lock_guard<std::mutex> lock(fake::mutex);if(!fake::job_exists)return ESP_ERR_NOT_FOUND;
    output.state=fake::job_state;output.interval_us=fake::cron_interval_us;return ESP_OK;
}
void Scheduler::notify_clock_changed(){++fake::clock_notifications;}
}
