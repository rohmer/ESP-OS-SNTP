#include "espos/Sntp.h"
#include "espos/CronScheduler.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <sys/time.h>
#if CONFIG_IDF_TARGET_ESP32S3
#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_event.h"
#include "esp_netif.h"
#endif

namespace {
constexpr std::int64_t peer_utc = 1800000000;
auto& client() { return espos::sntp::Client::instance(); }
void phase(const char* name) {
    std::printf("SNTP_WIRE_PHASE: %s\n", name);
    std::fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(150));
}
template<class Condition> void eventually(Condition condition, unsigned milliseconds = 7000) {
    const auto until = esp_timer_get_time() + std::int64_t(milliseconds) * 1000;
    while (!condition() && esp_timer_get_time() < until) vTaskDelay(pdMS_TO_TICKS(10));
    assert(condition());
}
espos::sntp::Config settings(bool startup, bool daily, std::uint32_t timeout = 1200) {
    espos::sntp::Config config;
    config.server = "10.0.2.2";
    config.sync_on_startup = startup; config.daily_sync = daily; config.timeout_ms = timeout;
    return config;
}
void stop_and_check(std::uint64_t old_job = 0) {
    assert(client().stop(3000) == ESP_OK);
    assert(!client().status().running && !esp_sntp_enabled());
    assert(client().status().state == espos::sntp::State::Stopped);
    if (old_job) {
        espos::cron::JobInfo gone;
        assert(espos::cron::Scheduler::instance().get_info(old_job, gone) == ESP_ERR_NOT_FOUND);
    }
}
void check_success() {
    eventually([] { return client().status().successes == 1; });
    const auto status = client().status();
    assert(status.synchronized && status.initial_attempt_complete && status.last_error == ESP_OK);
    assert(status.attempts == 1 && status.last_sync_utc >= peer_utc && status.last_sync_utc <= peer_utc + 5);
    const auto readiness = client().startup_status();
    const bool polling = esp_sntp_enabled();
    std::printf("SNTP_WIRE_COMPLETION_STATE: startup=%d polling=%d running=%d state=%d\n",
        int(readiness), int(polling), int(status.running), int(status.state));
    assert(readiness == ESP_OK && !polling);
    timeval now{}; assert(gettimeofday(&now, nullptr) == 0);
    assert(now.tv_sec >= peer_utc && now.tv_sec <= peer_utc + 5);
    std::printf("SNTP_WIRE_SYNC_OK: utc=%lld attempts=%u successes=%u native_polling=0\n",
        static_cast<long long>(status.last_sync_utc), unsigned(status.attempts), unsigned(status.successes));
}
#if CONFIG_IDF_TARGET_ESP32S3
esp_netif_t* create_ethernet() {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    const esp_netif_config_t netif_config = ESP_NETIF_DEFAULT_ETH();
    auto* netif = esp_netif_new(&netif_config); assert(netif);
    ESP_ERROR_CHECK(esp_netif_dhcpc_stop(netif));
    esp_netif_ip_info_t ip{};
    ESP_ERROR_CHECK(esp_netif_str_to_ip4("10.0.2.15", &ip.ip));
    ESP_ERROR_CHECK(esp_netif_str_to_ip4("255.255.255.0", &ip.netmask));
    ESP_ERROR_CHECK(esp_netif_str_to_ip4("10.0.2.2", &ip.gw));
    ESP_ERROR_CHECK(esp_netif_set_ip_info(netif, &ip));
    const eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    auto* mac = esp_eth_mac_new_openeth(&mac_config); assert(mac);
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    // QEMU's emulated DP83848-compatible PHY lives at MDIO address 1.
    phy_config.phy_addr = 1; phy_config.reset_gpio_num = -1;
    auto* phy = esp_eth_phy_new_generic(&phy_config); assert(phy);
    esp_eth_config_t driver_config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t ethernet = nullptr;
    ESP_ERROR_CHECK(esp_eth_driver_install(&driver_config, &ethernet));
    auto glue = esp_eth_new_netif_glue(ethernet); assert(glue);
    ESP_ERROR_CHECK(esp_netif_attach(netif, glue));
    ESP_ERROR_CHECK(esp_netif_set_default_netif(netif));
    ESP_ERROR_CHECK(esp_eth_start(ethernet));
    eventually([&] { return esp_netif_is_netif_up(netif); });
    std::puts("SNTP_WIRE_ETHERNET_READY: 10.0.2.15/24 gateway=10.0.2.2 open_eth");
    return netif;
}
#endif
}

extern "C" void app_main() {
    assert(std::strcmp(espos::sntp::Config{}.server, "pool.ntp.org") == 0);
#if CONFIG_IDF_TARGET_ESP32S3
    (void)create_ethernet();
    phase("valid");
    auto config = settings(true, true);
    assert(client().start(config) == ESP_OK);
    check_success();
    auto status = client().status();
    assert(status.daily_scheduled && status.daily_job_id != 0);
    espos::cron::JobInfo daily;
    ESP_ERROR_CHECK(espos::cron::Scheduler::instance().get_info(status.daily_job_id, daily));
    assert(std::strcmp(daily.name, "sntp_daily") == 0 && daily.schedule.interval_us == 86400000000ULL);
    assert(daily.runs == 0 && daily.next_due_us > std::uint64_t(esp_timer_get_time()) + 86300000000ULL);
    std::puts("SNTP_WIRE_DAILY_OK: interval_us=86400000000 runs=0");
    assert(client().request_sync() == ESP_OK);
    vTaskDelay(pdMS_TO_TICKS(400)); assert(client().status().attempts == 1);
    stop_and_check(status.daily_job_id);

    phase("valid-manual");
    config = settings(false, false);
    assert(client().start(config) == ESP_OK);
    eventually([] { return client().startup_status() == ESP_OK; });
    assert(client().status().attempts == 0 && !esp_sntp_enabled());
    assert(client().request_sync() == ESP_OK);
    check_success(); stop_and_check();

    for (const char* kind : {"invalid", "silent"}) {
        phase(kind); config = settings(true, false);
        assert(client().start(config) == ESP_OK);
        eventually([] { return client().status().initial_attempt_complete; });
        status = client().status();
        assert(!status.synchronized && status.successes == 0 && status.attempts == 1);
        assert(status.last_error == ESP_ERR_TIMEOUT && client().startup_status() == ESP_OK && !esp_sntp_enabled());
        // Existing plausible wall time must not be mistaken for a new sync.
        assert(status.last_sync_utc == 0);
        assert(client().request_sync() == ESP_OK);
        vTaskDelay(pdMS_TO_TICKS(350)); assert(client().status().attempts == 1);
        std::printf("SNTP_WIRE_TIMEOUT_OK: mode=%s startup_ready=1 synchronized=0 native_polling=0\n", kind);
        stop_and_check();
    }

    phase("offline");
    std::atomic<bool> online{false};
    config = settings(true, true);
    config.network_ready = [](void* value) { return static_cast<std::atomic<bool>*>(value)->load(); };
    config.network_context = &online;
    assert(client().start(config) == ESP_OK);
    eventually([] { return client().startup_status() == ESP_OK; }, 1500);
    assert(client().status().attempts == 0 && !client().status().synchronized);
    std::puts("SNTP_WIRE_DEFERRED_OK: startup_ready=1 attempts=0");
    phase("valid-reconnect"); online = true;
    check_success(); status = client().status(); stop_and_check(status.daily_job_id);

    phase("cancel"); config = settings(true, true, 15000);
    assert(client().start(config) == ESP_OK);
    eventually([] { return client().status().state == espos::sntp::State::Synchronizing && esp_sntp_enabled(); });
    vTaskDelay(pdMS_TO_TICKS(100));
    const auto begin = esp_timer_get_time(); status = client().status();
    stop_and_check(status.daily_job_id);
    assert(esp_timer_get_time() - begin < 3000000);
    std::puts("SNTP_WIRE_CANCEL_OK: worker_joined=1 daily_removed=1 native_deinitialized=1");
    std::puts("SNTP_WIRE_FIRMWARE_DONE");
#else
    // The native library and worker API must link on P4; no physical radio or
    // Ethernet hardware is configured by this compile-only target.
    auto config = settings(false, false);
    ESP_ERROR_CHECK(client().start(config));
    eventually([] { return client().startup_status() == ESP_OK; });
    stop_and_check();
    std::puts("SNTP_NATIVE_P4_CONTRACT_DONE");
#endif
}
