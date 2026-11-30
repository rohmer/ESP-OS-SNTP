#pragma once

#include "esp_err.h"
#include <cstddef>
#include <cstdint>

namespace espos::sntp {

inline constexpr std::size_t maximum_server_length = 253;
inline constexpr std::uint32_t minimum_timeout_ms = 1000;
inline constexpr std::uint32_t maximum_timeout_ms = 120000;
inline constexpr std::uint32_t retry_interval_ms = 60000;
inline constexpr std::uint32_t minimum_request_interval_ms = 15000;

/** A single NTP server or DNS pool name, copied by start(). UDP port 123 is used.
 * IPv4 dotted-decimal and ASCII DNS names are accepted; URLs/IPv6 literals are
 * not. The default callback accepts an up default interface with a nonzero IPv4
 * address and excludes DHCP-server/AP interfaces. Applications may supply a
 * stricter callback, for example their own station-connection readiness gate.
 * Callback/context are borrowed until successful stop(); it must be quick,
 * nonblocking, and must not call Client lifecycle methods. */
struct Config {
    const char* server = "pool.ntp.org";
    bool sync_on_startup = true;
    bool daily_sync = true;
    std::uint32_t timeout_ms = 15000;
    bool (*network_ready)(void*) = nullptr;
    void* network_context = nullptr;
};

enum class State {
    Stopped, Starting, Idle, WaitingForNetwork, Synchronizing, Synchronized,
    RetryPending, Stopping, Failed
};

/** Snapshot of this client run. synchronized means a confirmed plausible UTC
 * response has been accepted during this run; it remains true through a later
 * network failure. last_error and last_sync_utc expose freshness separately.
 * daily_job_id can be inspected with cron::Scheduler::get_info(). */
struct Status {
    State state = State::Stopped;
    bool running = false;
    bool synchronized = false;
    bool initial_attempt_complete = false;
    bool daily_scheduled = false;
    std::uint32_t attempts = 0;
    std::uint32_t successes = 0;
    esp_err_t last_error = ESP_OK;
    std::int64_t last_sync_utc = 0;
    std::uint64_t daily_job_id = 0;
};

/** ESP-IDF has one global SNTP client. This process-owned singleton exclusively
 * owns that client from successful start() through successful stop(). Do not use
 * raw SDK SNTP APIs concurrently. Lifecycle calls require external task-context
 * serialization; status(), startup_status() and request_sync() are thread safe.
 * No method is ISR safe. The worker and Cron callback never overlap requests. */
class Client final {
public:
    static Client& instance() noexcept;
    /** Accept work asynchronously; copied identical active configuration is
     * idempotent. A different active configuration requires successful stop().
     * Initializes shared esp-netif/default-event-loop foundations idempotently;
     * these SDK foundations remain process-owned after stop(). */
    esp_err_t start(const Config& config = {});
    /** Queue a request without blocking the caller/cron worker. Duplicate
     * requests coalesce, including while an attempt is active. Attempts are at
     * least 15 seconds apart; failed requests retry no faster than once/minute. */
    esp_err_t request_sync() noexcept;
    /** Startup policy readiness, not proof of a valid clock: pending until the
     * worker runs, daily job is registered and initial attempt completes. An
     * unavailable network defers immediately; timeout continues boot. Inspect
     * status().synchronized or add an application clock gate when required.
     * SDK initialization/task/scheduling failures remain errors. */
    esp_err_t startup_status() const noexcept;
    Status status() const;
    /** Cancel the daily job and worker, then stop/deinitialize owned SNTP.
     * A timeout or native stop failure retains resources for a later retry. Never call from this
     * client's worker or a cron callback. System UTC is not reset on stop(). */
    esp_err_t stop(std::uint32_t timeout_ms = 5000);
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
private:
    Client() = default;
};

/** Pure validation shared by applications/tests; no SDK calls or allocation. */
bool valid_server(const char* server) noexcept;
const char* state_name(State state) noexcept;
} // namespace espos::sntp
