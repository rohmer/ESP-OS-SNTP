#pragma once
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#define CONFIG_LWIP_SNTP_MAX_SERVERS 3
struct esp_sntp_config_t {
    bool smooth_sync=false,server_from_dhcp=false,wait_for_sync=true,start=true;
    const char* servers[1]{};
};
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) {false,false,true,true,{server}}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t*);
esp_err_t esp_netif_sntp_start();
esp_err_t esp_netif_sntp_sync_wait(TickType_t);
void esp_netif_sntp_deinit();
