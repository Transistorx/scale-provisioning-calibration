idf_component_register(SRCS "src/kv_nvs.c" INCLUDE_DIRS "include" REQUIRES kv nvs_flash
                       PRIV_REQUIRES freertos log)
