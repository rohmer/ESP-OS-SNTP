# Optional example component. Existing applications may instead add these files
# with target_sources() and declare sntp/cron_scheduler/log dependencies.
idf_component_register(SRCS "manual_sync.cpp" "daily_sync.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES sntp cron_scheduler log)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
