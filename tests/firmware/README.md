# Native SDK and local-wire contracts

Activate ESP-IDF 6.1, then run from the workspace root:

```sh
python ESPOS/components/sntp/tests/firmware/run.py --mode wire
python ESPOS/components/sntp/tests/firmware/run.py --mode p4
python ESPOS/components/sntp/tests/firmware/run.py --mode managed
```

`wire` builds the production client, TaskScheduler, Cron and bundled kernel,
plus both published C++ examples. It runs an owned ESP32-S3 QEMU process using
the native SDK OpenETH driver and generic PHY at the emulator's MDIO address 1.
The fixture uses static guest address `10.0.2.15`; its NTP peer is `10.0.2.2`.

Only a localhost UDP socket transports raw Ethernet frames. The test peer
answers ARP and actual IPv4/UDP port 123 requests with a fixed synthetic UTC
value, `1800000000`. There is no NAT, DNS, TAP, physical interface, Internet
routing or host UDP/123 listener. Guest `settimeofday` does not set host time.
This proves native SNTP interoperability with the local peer; it does not claim
a public `pool.ntp.org` exchange or physical-board clock accuracy.

The real firmware asserts:

- Confirmed replies set guest UTC and update successful-sync status.
- Manual requests work with startup/daily scheduling disabled.
- The daily Cron job has an exact 86,400,000,000-microsecond interval, is
  inspectable, and is removed on stop. The native suite separately advances a
  fake monotonic clock to exercise its next-day callback; this wire test does
  not wait or claim to accelerate a real day.
- Malformed and silent replies time out, leave synchronization false, and allow
  startup to continue. Native background polling stops after each attempt.
- Missing network readiness defers startup work; reconnect permits a real sync.
- Repeated requests respect the backoff, and stop cancels an active native wait,
  joins the worker, removes its daily job, and deinitializes the native client.

Repeated real-wire runs also exposed that the SDK's public `esp_sntp_stop()`
posts an asynchronous callback. The production adapter now executes raw stop
synchronously in TCP/IP context before publishing completion. The strict
`native_polling=0` assertion remains in the fixture and passes on repeated runs.
The bundled OpenETH model logs an unsupported IPv4 multicast-filter operation
during setup; these tests use working unicast ARP/NTP and do not patch that
emulator or SDK driver.

`p4` compiles and links the same native library/examples for ESP32-P4. It does
not emulate a P4 radio or configure a physical Ethernet interface. `managed`
builds the actual production Minimal application with Wi-Fi, SNTP configuration
header, and Aspect startup enabled using the external `managed-minimal.yaml`.
Wi-Fi behavior itself is not emulated by that compile/link check.

Use `--build-dir`, `--jobs`, or `--timeout` as needed. `--rebuild` incrementally
builds an existing tree; `--no-build` reruns the existing image. Rebuild after
source changes. SDK configuration/compilation shares the startup runner's
checkout-wide lock, keeping component-manager cache pruning serialized.
Dependency locks and sdkconfig stay in the selected test build, preserving
production YAML, SDK configuration and dependency locks.

Results include `validation.json`, `qemu.log`, `wire-events.json` and Ethernet
`wire.pcap`; every owned emulator is stopped in `finally`, including failure
paths. The PCAP can be opened with a standard packet analyzer. Reports record
actual main-stack settings and hashes of production/fixture/native SDK sources.

The primary interfaces are documented in the
[ESP-IDF QEMU guide](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/tools/qemu.html)
and [QEMU socket networking reference](https://www.qemu.org/docs/master/system/invocation.html).
The SDK's `esp_netif_sntp.h` and `esp_netif_sntp.c` define the native init/start,
bounded synchronization wait, callback and deinitialization behavior used here.
