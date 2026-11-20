idf_component_register(SRCS "src/buzzer_logic.c" "src/buzzer.c" INCLUDE_DIRS "include"
                       REQUIRES scale_core
                       PRIV_REQUIRES scale_task freertos esp_timer esp_driver_gpio log)
