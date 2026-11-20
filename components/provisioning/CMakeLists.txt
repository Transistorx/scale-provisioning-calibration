idf_component_register(SRCS "src/forms.c" "src/page.c" "src/cal_json.c" "src/cal_flow.c" "src/cal_job.c" "src/cal_api.c" "src/provisioning.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common cal_model cal_session scale_core
                       PRIV_REQUIRES esp_http_server esp_wifi esp_netif esp_event lwip esp_hw_support
                                     wifi_store kv_nvs kv net_client log freertos scale_task cal_blob esp_timer)
