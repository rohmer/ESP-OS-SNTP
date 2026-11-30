#pragma once
#include <cstdint>
#define SNTP_MAX_SERVERS 3
#ifndef LWIP_DHCP_GET_NTP_SRV
#define LWIP_DHCP_GET_NTP_SRV 1
#endif
void sntp_stop();
void sntp_setserver(std::uint8_t,const void*);
void sntp_setservername(std::uint8_t,const char*);
#if LWIP_DHCP_GET_NTP_SRV
void sntp_servermode_dhcp(int);
#endif
