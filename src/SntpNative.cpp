#include "SntpNative.h"
#include "esp_netif.h"
#include "lwip/apps/sntp.h"
#include <cstdint>

namespace espos::sntp::detail {
namespace {
esp_err_t reset(void* context) {
    // SDK deinit leaves the server table and DHCP policy intact. Reset both
    // while exclusively owned, before the worker can start another request.
    static_assert(SNTP_MAX_SERVERS >= 1 && SNTP_MAX_SERVERS <= 255);
    for (unsigned i = 0; i < SNTP_MAX_SERVERS; ++i)
        sntp_setserver(static_cast<std::uint8_t>(i), nullptr);
    sntp_setservername(0, static_cast<const char*>(context));
#if LWIP_DHCP_GET_NTP_SRV
    sntp_servermode_dhcp(0);
#endif
    return ESP_OK;
}
esp_err_t stop(void*) {
    sntp_stop();
    return ESP_OK;
}
}
esp_err_t reset_native(const char* server) {
    return esp_netif_tcpip_exec(reset, const_cast<char*>(server));
}
esp_err_t stop_native() { return esp_netif_tcpip_exec(stop, nullptr); }
}
