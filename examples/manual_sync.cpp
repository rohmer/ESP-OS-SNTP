#include "Examples.h"
#include "espos/Sntp.h"
#include "esp_log.h"

namespace espos::examples::sntp {
// Call after the application has initialized networking. In a generated project
// choose library-only/manual use rather than starting a second managed client.
esp_err_t start_manual() {
    espos::sntp::Config config;
    config.server = "pool.ntp.org";
    config.sync_on_startup = false;
    config.daily_sync = false;
    const auto result = espos::sntp::Client::instance().start(config);
    return result == ESP_OK ? espos::sntp::Client::instance().request_sync() : result;
}
esp_err_t request_refresh() { return espos::sntp::Client::instance().request_sync(); }
void print_status() {
    const auto info = espos::sntp::Client::instance().status();
    ESP_LOGI("sntp_example", "%s; synced=%s attempts=%lu successes=%lu UTC=%lld last=%s",
        espos::sntp::state_name(info.state), info.synchronized ? "yes" : "no",
        static_cast<unsigned long>(info.attempts), static_cast<unsigned long>(info.successes),
        static_cast<long long>(info.last_sync_utc), esp_err_to_name(info.last_error));
}
esp_err_t stop() { return espos::sntp::Client::instance().stop(5000); }
}
