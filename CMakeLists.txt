idf_component_register(SRCS "src/Sntp.cpp" "src/SntpNative.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_netif esp_event esp_timer lwip freertos task_scheduler cron_scheduler)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
