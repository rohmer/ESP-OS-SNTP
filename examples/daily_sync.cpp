#include "Examples.h"
#include "espos/Sntp.h"
#include "espos/CronScheduler.h"
#include "esp_log.h"

namespace espos::examples::sntp {
// Manual applications can start the default startup-plus-daily policy. Managed
// Project Creator applications already start their configured client through
// Aspect; in that case only call inspect_daily_job()/request_refresh().
esp_err_t start_daily() {
    return espos::sntp::Client::instance().start();
}
void inspect_daily_job() {
    const auto id = espos::sntp::Client::instance().status().daily_job_id;
    espos::cron::JobInfo info;
    if (id && espos::cron::Scheduler::instance().get_info(id, info) == ESP_OK) {
        ESP_LOGI("sntp_example", "%s next monotonic deadline=%llu us; runs=%llu",
            info.name, static_cast<unsigned long long>(info.next_due_us),
            static_cast<unsigned long long>(info.runs));
    } else ESP_LOGI("sntp_example", "No daily synchronization job is registered");
}
}
