#pragma once
#include "esp_err.h"

#define HOUSEKEEPING_PERIOD_MS 60000u
#define HOUSEKEEPING_STACK 8192
#define HOUSEKEEPING_PRIORITY 1

esp_err_t housekeeping_start(void);
