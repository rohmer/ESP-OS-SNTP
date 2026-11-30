# SNTP native contracts

This suite compiles the production `src/Sntp.cpp` and `src/SntpNative.cpp` with deterministic SDK,
Task Scheduler and Cron adapters. A real host thread runs the production worker;
tests control network availability, monotonic time, clock responses and failures.

```sh
cmake -S ESPOS/components/sntp/tests/native -B build/sntp-native -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/sntp-native --parallel 4
ctest --test-dir build/sntp-native --output-on-failure --output-junit results.xml
```

Use CMake 3.22+, a C++20 compiler and threads. On Windows use an x64 Visual Studio
developer shell and a short temporary directory if required. The executable is
built with warnings treated as errors.

The 24 isolated scenarios cover strict server/timeout validation, copied server
storage, real versus policy readiness, offline deferral and later network
availability, initial timeout, one-minute retry backoff, duplicate request
coalescing, daily interval registration/nonblocking dispatch, manual mode,
15-second request spacing, stale notifications, clock plausibility, all partial
startup boundaries, foreign active/inactive SDK ownership, explicit immediate
sync/server-table/DHCP reset, and retryable task/Cron cleanup failures. The fake
distinguishes the SDK's asynchronous stop wrapper from synchronous TCP/IP
execution. Dispatch failures must prevent completion from being reported and
retain SDK callback storage for a later cleanup retry.
A separate compile variant hides the DHCP NTP API and sets
`LWIP_DHCP_GET_NTP_SRV=0`, verifying that static-server support builds independently.

The tests verify the exact 86,400-second monotonic schedule without waiting a
day. They exercise real production control flow, not physical radio hardware or
public Internet time availability. See the [firmware fixture](../firmware/README.md)
for actual SDK/wire checks.
