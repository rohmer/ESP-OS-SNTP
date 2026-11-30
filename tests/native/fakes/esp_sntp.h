#pragma once
#include <cstdint>
#define LWIP_DHCP_GET_NTP_SRV 1
enum sntp_sync_mode_t {SNTP_SYNC_MODE_IMMED,SNTP_SYNC_MODE_SMOOTH};
bool esp_sntp_enabled();
void esp_sntp_stop();
void esp_sntp_set_sync_mode(sntp_sync_mode_t);
void esp_sntp_setserver(std::uint8_t,const void*);
void esp_sntp_setservername(std::uint8_t,const char*);
void esp_sntp_servermode_dhcp(bool);
