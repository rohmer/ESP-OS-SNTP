#pragma once
#include "esp_err.h"
namespace espos::examples::sntp {
esp_err_t start_manual();
esp_err_t request_refresh();
void print_status();
esp_err_t stop();
esp_err_t start_daily();
void inspect_daily_job();
}
