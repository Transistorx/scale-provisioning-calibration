#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"

esp_err_t hx711_init(gpio_num_t dt, gpio_num_t sck);
bool hx711_ready(void);
esp_err_t hx711_read(int32_t *raw, uint32_t timeout_ms);
esp_err_t hx711_measure_sps(uint32_t window_ms, float *sps);

#define HX711_RAW_MAX 0x7FFFFF
#define HX711_RAW_MIN (-0x800000)

static inline int32_t hx711_decode24(uint32_t bits)
{
    bits &= 0xFFFFFFu;
    if (bits & 0x800000u) {
        bits |= 0xFF000000u;
    }
    return (int32_t)bits;
}

static inline bool hx711_raw_is_valid(int32_t raw)
{
    return raw > HX711_RAW_MIN && raw < HX711_RAW_MAX;
}
