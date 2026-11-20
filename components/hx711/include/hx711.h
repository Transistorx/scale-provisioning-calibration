#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"

esp_err_t hx711_init(gpio_num_t dt, gpio_num_t sck);
bool hx711_ready(void);
esp_err_t hx711_read(int32_t *raw, uint32_t timeout_ms);
esp_err_t hx711_measure_sps(uint32_t window_ms, float *sps);
