#pragma once
using esp_err_t = int;
inline constexpr int ESP_OK=0,ESP_FAIL=-1,ESP_ERR_NO_MEM=0x101,ESP_ERR_INVALID_ARG=0x102,
    ESP_ERR_INVALID_STATE=0x103,ESP_ERR_INVALID_SIZE=0x104,ESP_ERR_NOT_FOUND=0x105,
    ESP_ERR_NOT_SUPPORTED=0x106,ESP_ERR_TIMEOUT=0x107,ESP_ERR_INVALID_RESPONSE=0x108,
    ESP_ERR_NOT_FINISHED=0x109;
inline const char* esp_err_to_name(esp_err_t error) {
    switch(error) {case ESP_OK:return "ESP_OK";case ESP_ERR_TIMEOUT:return "ESP_ERR_TIMEOUT";
    case ESP_ERR_NOT_FINISHED:return "ESP_ERR_NOT_FINISHED";default:return "native error";}
}
