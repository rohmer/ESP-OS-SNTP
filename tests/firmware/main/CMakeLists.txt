get_filename_component(sntp_examples_root "${CMAKE_CURRENT_LIST_DIR}/../../../../.." ABSOLUTE)
idf_component_register(SRCS "main.cpp"
    "${sntp_examples_root}/examples/sntp/manual_sync.cpp"
    "${sntp_examples_root}/examples/sntp/daily_sync.cpp"
    PRIV_REQUIRES sntp cron_scheduler grasp esp_netif esp_event esp_eth esp_timer lwip freertos log)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_20)
