idf_component_register(SRCS "src/scale_task.c" INCLUDE_DIRS "include"
                       REQUIRES scale_core cal_model cal_blob kv kv_nvs hx711
                       PRIV_REQUIRES freertos log esp_timer)
