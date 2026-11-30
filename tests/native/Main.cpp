#include "Fake.h"
#include "espos/Sntp.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace {
[[noreturn]]void fail(const char* text,int line){std::fprintf(stderr,"SNTP_FAIL %d: %s\n",line,text);fake::force_finish();std::exit(1);}
#define CHECK(condition) do{if(!(condition))fail(#condition,__LINE__);}while(0)
using espos::sntp::Client;
using espos::sntp::Config;
using espos::sntp::State;
Client& client=Client::instance();
Config options(){Config config;config.timeout_ms=1000;config.network_ready=fake::ready_callback;return config;}
void ready(){CHECK(fake::wait([]{return client.startup_status()!=ESP_ERR_NOT_FINISHED;}));}
void synchronized(){CHECK(fake::wait([]{return client.status().synchronized;}));}
void stop(){CHECK(client.stop()==ESP_OK);CHECK(!fake::sdk_initialized);CHECK(!client.status().running);}
void validation(){
    for(const char* host: {"pool.ntp.org","0.pool.ntp.org","time.example.test.","localhost","192.168.0.1","255.255.255.255","0.0.0.0"})
        CHECK(espos::sntp::valid_server(host));
    for(const char* host: {""," ","http://pool.ntp.org","pool.ntp.org:123","::1","a..b","-a.test","a-.test",".a","a/word","a;set(x)","256.1.1.1","127.1","123","01.2.3.4","1.2.3.4.","a\n.test"})
        CHECK(!espos::sntp::valid_server(host));
    CHECK(!espos::sntp::valid_server(nullptr));
    std::string label(64,'a');CHECK(!espos::sntp::valid_server((label+".org").c_str()));
    std::string maximum=std::string(63,'a')+"."+std::string(63,'b')+"."+std::string(63,'c')+"."+std::string(61,'d');
    CHECK(maximum.size()==253&&espos::sntp::valid_server(maximum.c_str()));
    maximum+='.';CHECK(!espos::sntp::valid_server(maximum.c_str()));
    auto config=options();config.timeout_ms=999;CHECK(client.start(config)==ESP_ERR_INVALID_ARG);
    config.timeout_ms=120001;CHECK(client.start(config)==ESP_ERR_INVALID_ARG);CHECK(fake::sdk_inits==0);
}
void success(){
    auto config=options();CHECK(client.start(config)==ESP_OK);ready();synchronized();
    const auto info=client.status();CHECK(info.running&&info.initial_attempt_complete&&info.daily_scheduled);
    CHECK(info.successes==1&&info.attempts==1&&info.last_error==ESP_OK&&info.last_sync_utc==fake::wall_utc);
    CHECK(fake::sdk_wait_enabled&&!fake::sdk_autostart&&!fake::sdk_smooth&&fake::immediate_mode);
    CHECK(fake::cleared_servers==3&&!fake::sntp_dhcp_enabled);
    CHECK(fake::sdk_stops==1&&!fake::sdk_running);CHECK(fake::wait([]{return fake::clock_notifications==1;}));
    CHECK(fake::tcpip_calls==2&&fake::async_stops==0&&fake::raw_outside_tcpip==0);
    CHECK(fake::cron_interval_us==86400000000ull);CHECK(client.start(config)==ESP_OK&&fake::sdk_inits==1);
    config.server="time.example.org";CHECK(client.start(config)==ESP_ERR_INVALID_STATE);stop();CHECK(fake::sdk_deinits==1);
}
void deferred(){
    fake::network=false;CHECK(client.start(options())==ESP_OK);ready();
    CHECK(client.startup_status()==ESP_OK&&client.status().state==State::WaitingForNetwork);
    CHECK(!client.status().synchronized&&client.status().attempts==0&&fake::sdk_starts==0);
    fake::network=true;synchronized();CHECK(fake::sdk_starts==1);stop();
}
void timeout(){
    fake::respond=false;CHECK(client.start(options())==ESP_OK);ready();
    CHECK(client.startup_status()==ESP_OK&&!client.status().synchronized);
    CHECK(client.status().last_error==ESP_ERR_TIMEOUT&&client.status().attempts==1);
    CHECK(fake::sdk_stops==1&&!fake::sdk_running);stop();
}
void retry(){
    fake::respond=false;CHECK(client.start(options())==ESP_OK);ready();CHECK(client.status().attempts==1);
    fake::advance_ms(59999);std::this_thread::sleep_for(std::chrono::milliseconds(5));CHECK(fake::sdk_starts==1);
    fake::respond=true;fake::advance_ms(1);synchronized();CHECK(fake::sdk_starts==2);stop();
}
void coalescing(){
    fake::block_wait=true;CHECK(client.start(options())==ESP_OK);
    CHECK(fake::wait([]{return client.status().state==State::Synchronizing;}));
    for(unsigned i=0;i<100;++i)CHECK(client.request_sync()==ESP_OK);
    fake::fire_daily();fake::block_wait=false;synchronized();fake::advance_ms(15000);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));CHECK(client.status().attempts==1);stop();
}
void daily(){
    auto config=options();config.sync_on_startup=false;CHECK(client.start(config)==ESP_OK);ready();
    CHECK(client.status().state==State::Idle&&fake::sdk_starts==0&&client.status().daily_scheduled);
    CHECK(fake::cron_interval_us==86400000000ull);
    const auto begin=std::chrono::steady_clock::now();fake::fire_daily();
    CHECK(std::chrono::steady_clock::now()-begin<std::chrono::milliseconds(50));synchronized();
    fake::set_job_state(espos::cron::JobState::Paused);CHECK(!client.status().daily_scheduled);
    fake::set_job_state(espos::cron::JobState::Scheduled);stop();
}
void manual(){
    auto config=options();config.sync_on_startup=config.daily_sync=false;
    CHECK(client.start(config)==ESP_OK);ready();CHECK(fake::sdk_starts==0&&!client.status().daily_scheduled);
    CHECK(client.request_sync()==ESP_OK);synchronized();CHECK(fake::sdk_starts==1);
    CHECK(client.request_sync()==ESP_OK);std::this_thread::sleep_for(std::chrono::milliseconds(5));CHECK(fake::sdk_starts==1);
    fake::advance_ms(15000);CHECK(fake::wait([]{return client.status().successes==2;}));stop();
    CHECK(client.request_sync()==ESP_ERR_INVALID_STATE);
}
void stale(){
    auto config=options();config.sync_on_startup=false;CHECK(client.start(config)==ESP_OK);ready();
    fake::respond=false;fake::stale_notification=true;CHECK(client.request_sync()==ESP_OK);
    CHECK(fake::wait([]{return client.status().last_error==ESP_ERR_TIMEOUT;}));
    CHECK(!client.status().synchronized&&client.status().successes==0&&!fake::stale_notification);stop();
}
void failures(const std::string& test){
    auto config=options();
    if(test=="init_failure")fake::init_error=ESP_ERR_NO_MEM;
    if(test=="task_failure")fake::create_error=ESP_ERR_NO_MEM;
    if(test=="cron_failure")fake::cron_schedule_error=ESP_ERR_NO_MEM;
    CHECK(client.start(config)==ESP_ERR_NO_MEM);CHECK(client.startup_status()==ESP_ERR_NO_MEM);
    CHECK(!fake::sdk_initialized);CHECK(fake::sdk_deinits==(test=="init_failure"?0u:1u));
    CHECK(client.stop()==ESP_OK);
}
void foreign(bool active){
    fake::sdk_initialized=true;fake::sdk_running=active;
    CHECK(client.start(options())==ESP_ERR_INVALID_STATE);
    CHECK(fake::sdk_initialized&&fake::sdk_running==active&&fake::sdk_deinits==0);
    CHECK(client.stop()==ESP_OK&&fake::sdk_deinits==0);fake::sdk_initialized=fake::sdk_running=false;
}
void start_failure(){
    fake::start_error=ESP_FAIL;CHECK(client.start(options())==ESP_OK);ready();
    CHECK(client.startup_status()==ESP_FAIL&&!client.status().synchronized);stop();
}
void invalid_clock(){
    fake::wall_utc=100;CHECK(client.start(options())==ESP_OK);ready();
    CHECK(!client.status().synchronized&&client.status().last_error==ESP_ERR_INVALID_RESPONSE);stop();
}
void cleanup(const std::string& test){
    CHECK(client.start(options())==ESP_OK);ready();synchronized();
    if(test=="stop_timeout")fake::join_error=ESP_ERR_TIMEOUT;
    if(test=="release_failure")fake::release_error=ESP_FAIL;
    if(test=="cron_cleanup")fake::cron_wait_error=ESP_ERR_TIMEOUT;
    CHECK(client.stop()==(test=="release_failure"?ESP_FAIL:ESP_ERR_TIMEOUT));
    CHECK(fake::sdk_initialized&&fake::sdk_deinits==0);
    CHECK(client.request_sync()==ESP_ERR_INVALID_STATE&&client.start(options())==ESP_ERR_INVALID_STATE);
    fake::join_error=fake::release_error=fake::cron_wait_error=ESP_OK;stop();CHECK(fake::sdk_deinits==1);
}
void copied_config(){
    fake::worker_allowed=false;char server[]="time.example.org";auto config=options();config.server=server;
    CHECK(client.start(config)==ESP_OK);server[0]='X';fake::worker_allowed=true;synchronized();
    CHECK(fake::captured_server=="time.example.org");stop();
}
void network_error(){
    Config config;config.timeout_ms=1000;fake::dhcp_server=true;
    CHECK(client.start(config)==ESP_OK);ready();CHECK(fake::sdk_starts==0&&!client.status().synchronized);
    fake::dhcp_server=false;fake::ip_error=ESP_FAIL;std::this_thread::sleep_for(std::chrono::milliseconds(5));CHECK(fake::sdk_starts==0);
    fake::ip_error=ESP_OK;synchronized();stop();
}
void defaults(){
    CHECK(client.startup_status()==ESP_ERR_INVALID_STATE);CHECK(client.request_sync()==ESP_ERR_INVALID_STATE);
    CHECK(client.start()==ESP_OK);ready();synchronized();CHECK(fake::captured_server=="pool.ntp.org");stop();
    CHECK(client.stop()==ESP_OK&&fake::sdk_deinits==1);
}
void reset_failure(){
    fake::tcpip_error=ESP_ERR_NO_MEM;
    CHECK(client.start(options())==ESP_ERR_NO_MEM&&client.startup_status()==ESP_ERR_NO_MEM);
    CHECK(fake::sdk_deinits==0&&fake::sdk_initialized&&fake::task_creates==0);
    CHECK(client.start(options())==ESP_ERR_INVALID_STATE);
    fake::tcpip_error=ESP_OK;stop();CHECK(fake::sdk_deinits==1);
}
void stop_dispatch_failure(){
    auto config=options();config.sync_on_startup=false;
    CHECK(client.start(config)==ESP_OK);ready();
    fake::tcpip_error=ESP_FAIL;CHECK(client.request_sync()==ESP_OK);
    CHECK(fake::wait([]{return client.status().last_error==ESP_FAIL;}));
    CHECK(!client.status().synchronized&&client.status().successes==0);
    CHECK(fake::sdk_running&&fake::sdk_stops==0);
    CHECK(client.stop()==ESP_FAIL&&fake::sdk_running&&fake::sdk_initialized&&fake::sdk_deinits==0);
    CHECK(client.request_sync()==ESP_ERR_INVALID_STATE&&client.start(config)==ESP_ERR_INVALID_STATE);
    fake::tcpip_error=ESP_OK;stop();CHECK(!fake::sdk_running&&fake::sdk_deinits==1);
}
}
int main(int argc,char** argv){
    CHECK(argc==2);fake::reset();const std::string test=argv[1];
    if(test=="validation")validation();else if(test=="success")success();else if(test=="deferred")deferred();
    else if(test=="timeout")timeout();else if(test=="retry")retry();else if(test=="coalescing")coalescing();
    else if(test=="daily")daily();else if(test=="manual")manual();else if(test=="stale")stale();
    else if(test=="init_failure"||test=="task_failure"||test=="cron_failure")failures(test);
    else if(test=="foreign"||test=="inactive_foreign")foreign(test=="foreign");
    else if(test=="start_failure")start_failure();else if(test=="invalid_clock")invalid_clock();
    else if(test=="stop_timeout"||test=="release_failure"||test=="cron_cleanup")cleanup(test);
    else if(test=="copied_config")copied_config();else if(test=="network_error")network_error();
    else if(test=="defaults")defaults();else if(test=="reset_failure")reset_failure();
    else if(test=="stop_dispatch_failure")stop_dispatch_failure();else CHECK(false);
    fake::force_finish();std::printf("SNTP_NATIVE_OK %s\n",test.c_str());
}
