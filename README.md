# ESP-OS SNTP

An optional C++20 service built on ESP-IDF 6.1's native `esp_netif`/lwIP SNTP
implementation. It synchronizes the system UTC clock at startup and schedules a
named `sntp_daily` job every 24 hours using the built-in Cron scheduler.

```cpp
#include <espos/Sntp.h>

espos::sntp::Config config;
config.server = "pool.ntp.org";
config.sync_on_startup = true;
config.daily_sync = true;
config.timeout_ms = 15000;
const auto result = espos::sntp::Client::instance().start(config);
```

Use Project Creator's SNTP option for normal managed boot. Application components
add `sntp` to `REQUIRES`/`PRIV_REQUIRES`. A library-only selection lets the
application start this client after its own Wi-Fi or Ethernet initialization.
The existing `core_sntp` protocol-only library remains independent.

- Default server: `pool.ntp.org`; configure another DNS pool/server or IPv4 host.
- Initial sync and daily scheduling are enabled by default.
- No network at startup: defer immediately; retry when a usable interface appears.
- Initial timeout: report an unsynchronized clock and continue boot.
- Initialization, task creation and daily-job registration errors remain errors.
- SDK repeated polling is stopped after each bounded attempt. The Cron callback
  only queues work; it never blocks the Cron worker waiting for a network reply.
- Requests coalesce. Attempts are at least 15 seconds apart; unsuccessful ones
  retry at least 60 seconds apart.

`startup_status()==ESP_OK` reports this startup policy, not proof that UTC is
valid. Use `status().synchronized`, `last_error` and `last_sync_utc` when a service
requires synchronized time. Normal SDK time APIs (`time`, `gettimeofday`) expose
the resulting UTC clock.

See [the guide](docs/sntp.md), [examples](examples/README.md),
[public API](include/espos/Sntp.h), [native contracts](tests/native/README.md) and
[real firmware checks](tests/firmware/README.md).
