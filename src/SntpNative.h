#pragma once
#include "esp_err.h"

namespace espos::sntp::detail {
// Complete the operation in TCP/IP context before returning. Keep raw lwIP
// headers separate from esp_sntp.h's deprecated compatibility-name wrappers.
esp_err_t reset_native(const char* server);
esp_err_t stop_native();
}
