#pragma once
#include <stdbool.h>
#include "esp_err.h"

#define BOOT_BUTTON_GPIO 0
#define BUTTON_POLL_MS 20
#define BUTTON_TASK_STACK 2560
#define BUTTON_TASK_PRIORITY 2

esp_err_t button_monitor_start(void);
bool button_monitor_held(void);
