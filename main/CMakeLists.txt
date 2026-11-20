idf_component_register(SRCS "app_main.c" "seeds.c" "boot_policy.c" "learned_stats.c" "legacy_kv.c" "housekeeping.c" "button_hold.c" "button_monitor.c"
                       INCLUDE_DIRS "."
                       REQUIRES scale_task buzzer net_client provisioning cal_blob cal_legacy cal_model kv kv_nvs wifi_store
                       PRIV_REQUIRES nvs_flash driver esp_timer freertos log)
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_BINARY_DIR}/generated")
