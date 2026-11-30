# SNTP time synchronization

ESP-OS's optional `sntp` component provides managed UTC synchronization using
ESP-IDF's native `esp_netif` and lwIP SNTP client. It is separate from the existing
FreeRTOS `core_sntp` protocol library: selecting `core_sntp` alone still provides
protocol APIs without automatic clock updates.

## Configure a project

Enable SNTP time synchronization in Project Creator. The defaults synchronize
at startup, use `pool.ntp.org`, wait up to 15 seconds for an online attempt, and
schedule another synchronization every 24 hours. Change the server, startup
toggle, daily toggle or timeout, then generate/regenerate and build the project.
Creator remembers these choices and saves them in project metadata and YAML.

```yaml
libraries:
  sntp: true

sntp:
  enabled: true
  server: "pool.ntp.org"
  sync_on_startup: true
  daily_sync: true
  timeout_ms: 15000
```

Managed startup needs the project's configured Wi-Fi service. The time node
depends on Wi-Fi and Cron readiness in both profiles. A setup AP is not treated
as a usable station connection. Without an online station, initial time sync is
deferred immediately, allowing startup/provisioning to complete. The worker
tries when the station becomes usable. An online attempt that receives no valid
response before its timeout also permits boot to continue, reports the error,
and retries in the background. SDK initialization or worker/job creation errors
fail readiness rather than pretending the service is running.

The daily job is a monotonic interval of 86,400 seconds from registration, not a
calendar appointment at midnight. It can run even when UTC has never been set,
and changing timezone or wall time does not disturb its cadence. Daily callbacks
enqueue work on the SNTP worker, so they do not hold up other scheduled jobs.
The client confirms native SDK polling has stopped in TCP/IP context before
publishing each completed attempt; there are no competing hourly/default SDK
polling timers.

The server accepts ASCII DNS names (optionally ending in a dot) or dotted-decimal
IPv4, up to 253 bytes. Numeric IPv4 requires four octets without octal-style
leading zeros. URLs, custom ports, whitespace and IPv6 literals are rejected.
The timeout is 1,000-120,000 ms. SNTP uses UDP port 123. `pool.ntp.org` supplies a
logical DNS pool rather than a fixed server address. See the
[NTP Pool usage guide](https://www.ntppool.org/en/use.html). Product deployments
should use their organization's server or an appropriate
[vendor pool zone](https://www.ntppool.org/en/vendors.html).

## Library API

Add `sntp` to your component's dependencies and include `<espos/Sntp.h>`.
The native SDK has one global SNTP client, so this service is a process-owned
singleton. Do not run it alongside another raw SDK SNTP owner.

```cpp
#include <espos/Sntp.h>

auto& clock = espos::sntp::Client::instance();
espos::sntp::Config config;
config.server = "pool.ntp.org";
config.sync_on_startup = true;
config.daily_sync = true;
config.timeout_ms = 15000;
auto result = clock.start(config);       // Accepted asynchronously.
// Check result before using the service.

auto info = clock.status();             // Thread-safe copied snapshot.
if (info.synchronized) {
    // At least one plausible UTC response was accepted in this client run.
    // last_sync_utc records that update; last_error describes the last attempt.
}
result = clock.request_sync();           // Nonblocking, coalesced request.
result = clock.stop(5000);               // Cancel daily job, join worker, release SDK.
```

`start()` copies the server. An identical active configuration is idempotent;
changing configuration requires successful `stop()` first. Lifecycle calls must
be externally serialized in ordinary task context. `status()`,
`startup_status()` and `request_sync()` can cross tasks. None are ISR APIs.
Do not call `stop()` from this service's worker or a Cron callback.

`status()` reports the state, worker activity, first-attempt completion, actual
synchronization, attempts/successes, last error, last synchronized UTC and daily
job ID. A successful earlier synchronization remains recorded if a later refresh
fails: use the timestamp and last error to decide freshness. Stopping the client
does not reset the system clock.

`startup_status()` is pending until the worker runs and the initial policy has
settled. `ESP_OK` can mean synchronization succeeded, no network was available,
or the initial online attempt timed out. Services that require an established
clock must explicitly gate on `status().synchronized`; they must not infer clock
validity from `sntp.ready` alone. See the [Aspect startup guide](startup.md).

Queued requests coalesce, including during a live attempt. Successful requests
are separated by at least 15 seconds. Failed attempts retry no faster than once
per minute. An unavailable network is polled with a cooperative delay; it does
not cause NTP packet floods. Manual requests do not bypass these limits.

## Application-owned networking

Selecting the library without automatic startup/daily flags allows manual use,
including Ethernet on a target with no Wi-Fi radio. Initialize and keep your
network interface alive until the client stops. The client initializes shared
`esp_netif`/default-event-loop foundations idempotently; it does not tear those
process-owned foundations down afterward.

Without a callback, readiness requires an up default interface, nonzero IPv4 and
no DHCP-server flag, excluding normal setup APs. An application can supply a
stricter gate:

```cpp
config.network_ready = [](void* context) -> bool {
    // Implement this as a quick, nonblocking check of your interface/IP state.
    return static_cast<MyNetwork*>(context)->has_usable_ip();
};
config.network_context = &network;  // Borrowed until stop() succeeds.
```

No network driver or credentials are hidden inside the library. DNS/gateway
reachability remains the application's responsibility. Clock updates are UTC;
timezone formatting is a separate application choice. Public SNTP is not an
authenticated time source.

## Inspect or control daily synchronization

```cpp
#include <espos/Sntp.h>
#include <espos/CronScheduler.h>

auto& scheduler = espos::cron::Scheduler::instance();
const auto id = espos::sntp::Client::instance().status().daily_job_id;
espos::cron::JobInfo job;
if (id && scheduler.get_info(id, job) == ESP_OK) {
    // Inspect job.name, state, next_due_us, runs and last_error.
    // scheduler.pause(id); scheduler.resume(id); can control future invocations.
}
```

The named job is `sntp_daily`. `daily_scheduled` reflects whether its registered
record is active rather than paused/stopped. Prefer `Client::stop()` when ending
the service: it cancels/waits/removes the job, joins the worker and only then
deinitializes the owned SDK client. A timeout or failed native stop retains resources and rejects new
starts until cleanup succeeds on a later stop retry. A failed SDK initialization
never stops or deinitializes a foreign SNTP owner.

Control/status storage is fixed internal memory. Task Scheduler owns its worker
allocation; native SDK resources use their matching SDK release operations.
The implementation uses the thread-safe native calls described in Espressif's
[SNTP service guide](https://docs.espressif.com/projects/esp-idf/en/v6.1/esp32s3/api-reference/network/esp_netif_programming.html#sntp-service).

See [examples](../examples/README.md),
[native tests](../tests/native/README.md) and
[firmware tests](../tests/firmware/README.md).
