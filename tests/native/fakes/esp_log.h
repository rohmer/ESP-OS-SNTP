#pragma once
// Retain printf's argument/type checks without flooding deterministic tests.
#include <cstdio>
#define ESP_LOGI(tag, format, ...) do { if(false) std::printf(format, ##__VA_ARGS__); (void)(tag); } while(0)
#define ESP_LOGW(tag, format, ...) ESP_LOGI(tag,format,##__VA_ARGS__)
