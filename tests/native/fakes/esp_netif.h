#pragma once
#include "esp_err.h"
#include <cstdint>
struct esp_netif_t {};
struct esp_netif_ip_info_t {struct {std::uint32_t addr=0;} ip;};
inline constexpr unsigned ESP_NETIF_DHCP_SERVER=1;
esp_err_t esp_netif_init();
esp_netif_t* esp_netif_get_default_netif();
bool esp_netif_is_netif_up(esp_netif_t*);
unsigned esp_netif_get_flags(esp_netif_t*);
esp_err_t esp_netif_get_ip_info(esp_netif_t*,esp_netif_ip_info_t*);
using esp_netif_callback_fn = esp_err_t(*)(void*);
esp_err_t esp_netif_tcpip_exec(esp_netif_callback_fn,void*);
