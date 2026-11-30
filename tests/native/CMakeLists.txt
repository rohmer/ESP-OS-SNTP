cmake_minimum_required(VERSION 3.22)
project(ESPOSSntpTests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Threads REQUIRED)
enable_testing()
add_executable(SntpTests Main.cpp Fake.cpp ../../src/Sntp.cpp ../../src/SntpNative.cpp)
target_include_directories(SntpTests PRIVATE fakes ../../include .)
target_link_libraries(SntpTests PRIVATE Threads::Threads)
# The DHCP NTP option is independent of the native static-server client. Hide
# that API entirely in a separate compile to catch accidental dependencies.
add_library(SntpNativeNoDhcp OBJECT ../../src/SntpNative.cpp)
target_include_directories(SntpNativeNoDhcp PRIVATE fakes)
target_compile_definitions(SntpNativeNoDhcp PRIVATE LWIP_DHCP_GET_NTP_SRV=0)
if(MSVC)
    target_compile_options(SntpTests PRIVATE /W4 /WX /utf-8)
    target_compile_options(SntpNativeNoDhcp PRIVATE /W4 /WX /utf-8)
else()
    target_compile_options(SntpTests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_compile_options(SntpNativeNoDhcp PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
foreach(scenario IN ITEMS validation success deferred timeout retry coalescing daily manual stale
                          init_failure task_failure cron_failure foreign inactive_foreign
                          start_failure invalid_clock stop_timeout release_failure cron_cleanup
                          copied_config network_error defaults reset_failure stop_dispatch_failure)
    add_test(NAME Sntp_${scenario} COMMAND SntpTests ${scenario})
    set_tests_properties(Sntp_${scenario} PROPERTIES TIMEOUT 10)
endforeach()
