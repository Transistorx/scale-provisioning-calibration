idf_component_register(SRCS "src/forms.c" "src/page.c" "src/provisioning.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_common
                       PRIV_REQUIRES esp_http_server esp_wifi esp_netif esp_event lwip esp_hw_support
                                     wifi_store kv_nvs kv net_client log freertos)
