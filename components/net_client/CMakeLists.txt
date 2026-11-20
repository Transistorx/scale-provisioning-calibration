idf_component_register(SRCS "src/payload.c" "src/net_client.c" INCLUDE_DIRS "include"
                       REQUIRES scale_core esp_common
                       PRIV_REQUIRES scale_task wifi_store kv_nvs kv freertos log nvs_flash
                                     esp_wifi esp_netif esp_event esp_http_client esp_timer
                       EMBED_TXTFILES "certs/roots.pem")
