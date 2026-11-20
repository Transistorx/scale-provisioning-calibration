idf_component_register(SRCS "app_main.c" "seeds.c" INCLUDE_DIRS "." REQUIRES scale_task buzzer net_client)
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_BINARY_DIR}/generated")
