#include "espos/Sntp.h"
#include "SntpNative.h"
#include "espos/CronScheduler.h"
#include "espos/TaskScheduler.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <sys/time.h>

namespace espos::sntp {
namespace {
constexpr char tag[] = "sntp";
struct Runtime {
    portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    Config config{};
    char server[maximum_server_length + 1]{};
    Status info{};
    TaskId task = invalid_task_id;
    cron::JobId job = cron::invalid_job_id;
    esp_err_t terminal_error = ESP_OK;
    bool sdk_owned = false, configured = false, pending = false, stopping = false;
};
// Permanent control/status never depends on PSRAM/cache accessibility. Task
// Scheduler owns its worker allocation; SDK SNTP owns/releases its own buffers.
DRAM_ATTR Runtime runtime;

std::uint64_t monotonic() {
    const auto now = esp_timer_get_time();
    return now > 0 ? static_cast<std::uint64_t>(now) : 0;
}
std::uint64_t after(std::uint64_t now, std::uint64_t duration) {
    return duration > std::numeric_limits<std::uint64_t>::max() - now ?
        std::numeric_limits<std::uint64_t>::max() : now + duration;
}
TickType_t ticks(std::uint32_t milliseconds) {
    const auto value = (std::uint64_t(milliseconds) * configTICK_RATE_HZ + 999) / 1000;
    return static_cast<TickType_t>(std::min(value, std::uint64_t(portMAX_DELAY) - 1));
}
TickType_t remaining(std::uint64_t deadline) {
    const auto now = monotonic();
    const auto milliseconds = now >= deadline ? 0 : (deadline - now + 999) / 1000;
    return ticks(static_cast<std::uint32_t>(std::min(milliseconds, std::uint64_t(UINT32_MAX))));
}
bool default_network_ready() {
    auto* netif = esp_netif_get_default_netif();
    if (!netif || !esp_netif_is_netif_up(netif) || (esp_netif_get_flags(netif) & ESP_NETIF_DHCP_SERVER)) return false;
    esp_netif_ip_info_t ip{};
    return esp_netif_get_ip_info(netif, &ip) == ESP_OK && ip.ip.addr != 0;
}
bool network_ready() {
    return runtime.config.network_ready ? runtime.config.network_ready(runtime.config.network_context) : default_network_ready();
}
bool identical(const Config& config) {
    return std::strcmp(runtime.server, config.server) == 0 &&
        runtime.config.sync_on_startup == config.sync_on_startup && runtime.config.daily_sync == config.daily_sync &&
        runtime.config.timeout_ms == config.timeout_ms && runtime.config.network_ready == config.network_ready &&
        runtime.config.network_context == config.network_context;
}
void daily(cron::JobContext& context, void*) {
    if (!context.stop_requested() && !context.pause_requested()) (void)Client::instance().request_sync();
}

esp_err_t attempt(TaskContext& task, std::int64_t& utc) {
    // Previous attempts stopped lwIP polling. Discard any old binary-semaphore
    // notification before restarting so it cannot count as a fresh response.
    (void)esp_netif_sntp_sync_wait(0);
    auto result = esp_netif_sntp_start();
    if (result != ESP_OK) return result;
    const auto deadline = after(monotonic(), std::uint64_t(runtime.config.timeout_ms) * 1000);
    for (;;) {
        if (task.stop_requested()) { result = ESP_ERR_NOT_FINISHED; break; }
        const auto now = monotonic();
        if (now >= deadline) { result = ESP_ERR_TIMEOUT; break; }
        const auto slice = std::min<std::uint64_t>(100, (deadline - now + 999) / 1000);
        result = esp_netif_sntp_sync_wait(std::max<TickType_t>(1, ticks(static_cast<std::uint32_t>(slice))));
        if (result == ESP_OK) break;
        if (result != ESP_ERR_TIMEOUT && result != ESP_ERR_NOT_FINISHED) break;
    }
    // The public esp_sntp_stop() wrapper only queues an asynchronous callback.
    // Finish the raw stop in TCP/IP context before publishing completion, so
    // native repeat/retry timers cannot compete with the daily Cron job.
    const auto stopped = detail::stop_native();
    if (stopped != ESP_OK) return stopped;
    if (result == ESP_OK) {
        timeval now{};
        if (gettimeofday(&now, nullptr) != 0 || now.tv_sec < cron::minimum_calendar_utc ||
            now.tv_sec > cron::maximum_calendar_utc) return ESP_ERR_INVALID_RESPONSE;
        utc = now.tv_sec;
    }
    return result;
}

void worker(TaskContext& task, void*) {
    portENTER_CRITICAL(&runtime.lock);
    runtime.info.running = true;
    runtime.info.state = State::Starting;
    if (!runtime.config.sync_on_startup) {
        runtime.info.initial_attempt_complete = true;
        runtime.info.state = State::Idle;
    }
    portEXIT_CRITICAL(&runtime.lock);
    std::uint64_t next_allowed = 0;
    while (!task.stop_requested()) {
        portENTER_CRITICAL(&runtime.lock);
        const bool pending = runtime.pending && !runtime.stopping;
        portEXIT_CRITICAL(&runtime.lock);
        if (!pending || monotonic() < next_allowed) {
            if (!task.delay(std::max<TickType_t>(1, ticks(250)))) break;
            continue;
        }
        if (!network_ready()) {
            portENTER_CRITICAL(&runtime.lock);
            const bool first = !runtime.info.initial_attempt_complete;
            runtime.info.state = State::WaitingForNetwork;
            runtime.info.initial_attempt_complete = true;
            runtime.info.last_error = ESP_ERR_NOT_FINISHED;
            portEXIT_CRITICAL(&runtime.lock);
            if (first) ESP_LOGW(tag, "Startup time sync deferred: no usable network; boot continues");
            if (!task.delay(std::max<TickType_t>(1, ticks(1000)))) break;
            continue;
        }
        portENTER_CRITICAL(&runtime.lock);
        runtime.pending = false;
        const bool initial_attempt = !runtime.info.initial_attempt_complete;
        runtime.info.state = State::Synchronizing;
        ++runtime.info.attempts;
        portEXIT_CRITICAL(&runtime.lock);
        ESP_LOGI(tag, "Synchronizing UTC from %s", runtime.server);
        std::int64_t utc = 0;
        const auto result = attempt(task, utc);
        if (task.stop_requested()) break;
        next_allowed = after(monotonic(), std::uint64_t(result == ESP_OK ?
            minimum_request_interval_ms : retry_interval_ms) * 1000);
        portENTER_CRITICAL(&runtime.lock);
        runtime.info.initial_attempt_complete = true;
        runtime.info.last_error = result;
        if (result == ESP_OK) {
            runtime.info.synchronized = true;
            ++runtime.info.successes;
            runtime.info.last_sync_utc = utc;
            runtime.info.state = State::Synchronized;
        } else {
            runtime.info.state = State::RetryPending;
            runtime.pending = true;
            if (initial_attempt && result != ESP_ERR_TIMEOUT && result != ESP_ERR_INVALID_RESPONSE && result != ESP_ERR_NOT_FINISHED)
                runtime.terminal_error = result;
        }
        portEXIT_CRITICAL(&runtime.lock);
        if (result == ESP_OK) {
            cron::Scheduler::instance().notify_clock_changed();
            ESP_LOGI(tag, "ESP_OS_TIME_SYNCED: UTC %lld", static_cast<long long>(utc));
        } else {
            ESP_LOGW(tag, "Time sync unsuccessful: %s; retry in at least 60 seconds", esp_err_to_name(result));
        }
    }
    portENTER_CRITICAL(&runtime.lock);
    runtime.info.running = false;
    runtime.info.state = State::Stopping;
    portEXIT_CRITICAL(&runtime.lock);
}
}

bool valid_server(const char* server) noexcept {
    if (!server) return false;
    std::size_t length = 0;
    bool numeric = true;
    while (length <= maximum_server_length && server[length]) {
        const auto c = static_cast<unsigned char>(server[length]);
        if (!((c >= '0' && c <= '9') || c == '.')) numeric = false;
        ++length;
    }
    if (!length || length > maximum_server_length) return false;
    if (numeric) {
        unsigned pieces = 0, value = 0, digits = 0;
        bool leading_zero = false;
        for (std::size_t i = 0; i <= length; ++i) {
            if (i == length || server[i] == '.') {
                if (!digits || value > 255 || (digits > 1 && leading_zero)) return false;
                ++pieces; value = digits = 0; leading_zero = false;
            } else {
                if (!digits) leading_zero = server[i] == '0';
                if (++digits > 3) return false;
                value = value * 10 + static_cast<unsigned>(server[i] - '0');
            }
        }
        return pieces == 4;
    }
    if (server[length - 1] == '.') --length;
    if (!length) return false;
    std::size_t label = 0;
    for (std::size_t i = 0; i <= length; ++i) {
        if (i == length || server[i] == '.') {
            if (!label || label > 63 || server[i - 1] == '-') return false;
            label = 0;
        } else {
            const auto c = static_cast<unsigned char>(server[i]);
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
            if (!label && c == '-') return false;
            ++label;
        }
    }
    return true;
}

Client& Client::instance() noexcept { static Client client; return client; }

esp_err_t Client::start(const Config& config) {
    if (!valid_server(config.server) || config.timeout_ms < minimum_timeout_ms || config.timeout_ms > maximum_timeout_ms)
        return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&runtime.lock);
    if (runtime.task != invalid_task_id || runtime.sdk_owned || runtime.job != cron::invalid_job_id) {
        const bool same = runtime.configured && !runtime.stopping && runtime.terminal_error == ESP_OK && identical(config);
        portEXIT_CRITICAL(&runtime.lock);
        return same ? ESP_OK : ESP_ERR_INVALID_STATE;
    }
    runtime.config = config;
    std::memcpy(runtime.server, config.server, std::strlen(config.server) + 1);
    runtime.config.server = runtime.server;
    runtime.info = {};
    runtime.info.state = State::Starting;
    runtime.terminal_error = ESP_OK;
    runtime.configured = runtime.stopping = false;
    runtime.pending = config.sync_on_startup;
    portEXIT_CRITICAL(&runtime.lock);
    auto result = esp_netif_init();
    if (result == ESP_OK) {
        result = esp_event_loop_create_default();
        if (result == ESP_ERR_INVALID_STATE) result = ESP_OK;
    }
    if (result == ESP_OK && esp_sntp_enabled()) result = ESP_ERR_INVALID_STATE;
    if (result == ESP_OK) {
        esp_sntp_config_t sdk = ESP_NETIF_SNTP_DEFAULT_CONFIG(runtime.server);
        sdk.start = false; sdk.wait_for_sync = true; sdk.smooth_sync = false;
        result = esp_netif_sntp_init(&sdk);
        if (result == ESP_OK) {
            runtime.sdk_owned = true;
            esp_sntp_set_sync_mode(SNTP_SYNC_MODE_IMMED);
            result = detail::reset_native(runtime.server);
        }
    }
    if (result == ESP_OK) {
        TaskOptions task;
        task.name = "espos_sntp"; task.stack_bytes = 6144; task.priority = tskIDLE_PRIORITY + 1;
        result = TaskScheduler::instance().create(task, worker, nullptr, runtime.task);
    }
    if (result == ESP_OK && config.daily_sync) {
        auto& scheduler = cron::Scheduler::instance();
        result = scheduler.start();
        cron::JobId job = cron::invalid_job_id;
        if (result == ESP_OK) result = scheduler.every_days({"sntp_daily", false}, 1, daily, nullptr, job);
        if (result == ESP_OK) {
            portENTER_CRITICAL(&runtime.lock); runtime.job = job; portEXIT_CRITICAL(&runtime.lock);
        }
        if (result == ESP_OK) ESP_LOGI(tag, "Daily UTC sync scheduled every 24 hours");
    }
    if (result != ESP_OK) {
        (void)stop();
        portENTER_CRITICAL(&runtime.lock);
        runtime.terminal_error = result; runtime.info.last_error = result; runtime.info.state = State::Failed;
        portEXIT_CRITICAL(&runtime.lock);
        return result;
    }
    portENTER_CRITICAL(&runtime.lock);
    runtime.configured = true;
    runtime.info.daily_scheduled = runtime.job != cron::invalid_job_id;
    runtime.info.daily_job_id = runtime.job;
    portEXIT_CRITICAL(&runtime.lock);
    return ESP_OK;
}

esp_err_t Client::request_sync() noexcept {
    portENTER_CRITICAL(&runtime.lock);
    if (!runtime.configured || runtime.stopping) { portEXIT_CRITICAL(&runtime.lock); return ESP_ERR_INVALID_STATE; }
    if (runtime.info.state != State::Synchronizing) runtime.pending = true;
    portEXIT_CRITICAL(&runtime.lock);
    return ESP_OK;
}

esp_err_t Client::startup_status() const noexcept {
    portENTER_CRITICAL(&runtime.lock);
    const auto result = runtime.terminal_error != ESP_OK ? runtime.terminal_error :
        runtime.stopping || runtime.info.state == State::Stopped ? ESP_ERR_INVALID_STATE :
        !runtime.configured || !runtime.info.running || !runtime.info.initial_attempt_complete ? ESP_ERR_NOT_FINISHED : ESP_OK;
    portEXIT_CRITICAL(&runtime.lock);
    return result;
}

Status Client::status() const {
    portENTER_CRITICAL(&runtime.lock);
    auto info = runtime.info;
    info.daily_job_id = runtime.job;
    portEXIT_CRITICAL(&runtime.lock);
    if (info.daily_job_id) {
        cron::JobInfo job;
        info.daily_scheduled = cron::Scheduler::instance().get_info(info.daily_job_id, job) == ESP_OK &&
            job.state != cron::JobState::Stopped && job.state != cron::JobState::Paused;
    } else info.daily_scheduled = false;
    return info;
}

esp_err_t Client::stop(std::uint32_t timeout_ms) {
    const auto deadline = after(monotonic(), std::uint64_t(timeout_ms) * 1000);
    portENTER_CRITICAL(&runtime.lock);
    runtime.stopping = true; runtime.pending = false; runtime.info.state = State::Stopping;
    const auto task = runtime.task;
    const auto job = runtime.job;
    portEXIT_CRITICAL(&runtime.lock);
    auto result = task ? TaskScheduler::instance().request_stop(task) : ESP_OK;
    if (result != ESP_OK) return result;
    if (job) {
        auto& scheduler = cron::Scheduler::instance();
        result = scheduler.stop(job);
        if (result == ESP_OK) result = scheduler.wait_idle(job, remaining(deadline));
        if (result == ESP_OK) result = scheduler.remove(job);
        if (result != ESP_OK && result != ESP_ERR_NOT_FOUND) return result;
        portENTER_CRITICAL(&runtime.lock);
        runtime.job = cron::invalid_job_id; runtime.info.daily_job_id = 0; runtime.info.daily_scheduled = false;
        portEXIT_CRITICAL(&runtime.lock);
    }
    if (task) {
        result = TaskScheduler::instance().join(task, remaining(deadline));
        if (result == ESP_OK) result = TaskScheduler::instance().release(task);
        if (result != ESP_OK) return result;
        portENTER_CRITICAL(&runtime.lock); runtime.task = invalid_task_id; portEXIT_CRITICAL(&runtime.lock);
    }
    if (runtime.sdk_owned) {
        // SDK deinit returns void and ignores a failed TCP/IP dispatch. Confirm
        // polling has stopped before it can free the synchronization callback's
        // semaphore/storage; retain ownership on failure for a later retry.
        result = detail::stop_native();
        if (result != ESP_OK) return result;
        esp_netif_sntp_deinit(); runtime.sdk_owned = false;
    }
    portENTER_CRITICAL(&runtime.lock);
    runtime.configured = runtime.stopping = runtime.pending = false;
    runtime.info.running = false; runtime.info.state = State::Stopped;
    runtime.terminal_error = ESP_OK;
    portEXIT_CRITICAL(&runtime.lock);
    return ESP_OK;
}

const char* state_name(State state) noexcept {
    switch (state) {
    case State::Stopped: return "stopped";
    case State::Starting: return "starting";
    case State::Idle: return "idle";
    case State::WaitingForNetwork: return "waiting for network";
    case State::Synchronizing: return "synchronizing";
    case State::Synchronized: return "synchronized";
    case State::RetryPending: return "retry pending";
    case State::Stopping: return "stopping";
    case State::Failed: return "failed";
    }
    return "unknown";
}
} // namespace espos::sntp
