#pragma once
#include <cstdint>
struct timeval {std::int64_t tv_sec; std::int32_t tv_usec;};
int gettimeofday(timeval*,void*);
