# SNTP examples

These buildable C++20 example functions integrate with an existing ESP-OS
application. They do not contain credentials, create a second `app_main`, or
configure an unrelated network driver.

- `manual_sync.cpp`: start a manual-only client, queue a refresh, inspect actual
  synchronization/error state and cooperatively stop.
- `daily_sync.cpp`: start the default first-sync-plus-daily policy and inspect
  the real `sntp_daily` Cron record.

Add the source files to your application component and add `sntp`,
`cron_scheduler` and `log` dependencies; `Examples.h` declares the functions.
Alternatively, add this directory as an extra example component.

Initialize your Wi-Fi/Ethernet connection before `start_manual()` or
`start_daily()`. The client can defer if no usable IP is available, then resumes
when networking becomes usable. A queued refresh is asynchronous. Inspect
`status().synchronized`; startup policy readiness alone does not prove time was
set.

For Project Creator's automatic service, do not call either start example;
Aspect already owns that lifecycle and supplies its station-readiness callback.
You can call `request_refresh()`, `print_status()` and `inspect_daily_job()` on
the configured client. Never start a parallel raw SDK SNTP client.

See [the guide](../docs/sntp.md) for YAML, ownership, daily scheduling,
network prerequisites, retries and stop semantics. The
[firmware test](../tests/firmware/README.md) exercises actual
SDK synchronization with a local deterministic network fixture.
