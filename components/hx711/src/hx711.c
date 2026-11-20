#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"
#include "hx711.h"

#define HX711_BITS 24
#define HX711_GAIN_PULSES 1
#define HX711_PULSE_US 1
#define HX711_POLL_MAX_MS 20
#define HX711_MIN_SPS_SAMPLES 3

static const char *TAG = "hx711";
static gpio_num_t s_dt = GPIO_NUM_NC;
static gpio_num_t s_sck = GPIO_NUM_NC;
static bool s_inited;
static SemaphoreHandle_t s_ready_sem;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static void IRAM_ATTR on_dt_fall(void *arg)
{
    (void)arg;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_ready_sem, &woken);
    if (woken == pdTRUE) {
        portYIELD_FROM_ISR();
    }
}

esp_err_t hx711_init(gpio_num_t dt, gpio_num_t sck)
{
    if (dt < 0 || dt > 31 || sck < 0 || sck > 31 || !GPIO_IS_VALID_GPIO(dt) ||
        !GPIO_IS_VALID_OUTPUT_GPIO(sck)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    s_ready_sem = xSemaphoreCreateBinary();
    if (!s_ready_sem) {
        return ESP_ERR_NO_MEM;
    }
    gpio_config_t out = {
        .pin_bit_mask = 1ULL << sck,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t e = gpio_config(&out);
    if (e != ESP_OK) {
        return e;
    }
    gpio_set_level(sck, 0);
    gpio_config_t in = {
        .pin_bit_mask = 1ULL << dt,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    e = gpio_config(&in);
    if (e != ESP_OK) {
        return e;
    }
    e = gpio_install_isr_service(0);
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return e;
    }
    e = gpio_isr_handler_add(dt, on_dt_fall, NULL);
    if (e != ESP_OK) {
        return e;
    }
    s_dt = dt;
    s_sck = sck;
    s_inited = true;
    ESP_LOGI(TAG, "init dt=%d sck=%d", (int)dt, (int)sck);
    return ESP_OK;
}

bool hx711_ready(void)
{
    return s_inited && gpio_get_level(s_dt) == 0;
}

static bool IRAM_ATTR clock_out_sample(int32_t *out)
{
    uint32_t v = 0;
    portENTER_CRITICAL(&s_lock);
    for (int i = 0; i < HX711_BITS; i++) {
        gpio_ll_set_level(&GPIO, s_sck, 1);
        esp_rom_delay_us(HX711_PULSE_US);
        v = (v << 1) | (uint32_t)gpio_ll_get_level(&GPIO, s_dt);
        gpio_ll_set_level(&GPIO, s_sck, 0);
        esp_rom_delay_us(HX711_PULSE_US);
    }
    for (int i = 0; i < HX711_GAIN_PULSES; i++) {
        gpio_ll_set_level(&GPIO, s_sck, 1);
        esp_rom_delay_us(HX711_PULSE_US);
        gpio_ll_set_level(&GPIO, s_sck, 0);
        esp_rom_delay_us(HX711_PULSE_US);
    }
    bool dout_high = gpio_ll_get_level(&GPIO, s_dt) != 0;
    portEXIT_CRITICAL(&s_lock);
    *out = hx711_decode24(v);
    return dout_high;
}

esp_err_t hx711_read(int32_t *raw, uint32_t timeout_ms)
{
    if (!raw) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_inited) {
        return ESP_ERR_INVALID_STATE;
    }
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    for (;;) {
        if (gpio_get_level(s_dt) == 0) {
            int32_t v;
            bool dout_high = clock_out_sample(&v);
            xSemaphoreTake(s_ready_sem, 0);
            if (!dout_high || !hx711_raw_is_valid(v)) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            *raw = v;
            return ESP_OK;
        }
        int64_t left_us = deadline - esp_timer_get_time();
        if (left_us <= 0) {
            return ESP_ERR_TIMEOUT;
        }
        uint32_t wait_ms = (uint32_t)(left_us / 1000);
        if (wait_ms > HX711_POLL_MAX_MS) {
            wait_ms = HX711_POLL_MAX_MS;
        }
        TickType_t ticks = pdMS_TO_TICKS(wait_ms);
        if (ticks == 0) {
            ticks = 1;
        }
        xSemaphoreTake(s_ready_sem, ticks);
    }
}

esp_err_t hx711_measure_sps(uint32_t window_ms, float *sps)
{
    if (!sps || window_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    int32_t raw;
    esp_err_t e = hx711_read(&raw, window_ms + 1000);
    if (e != ESP_OK) {
        return e;
    }
    int64_t t_first = esp_timer_get_time();
    int64_t t_last = t_first;
    int n = 0;
    int64_t end = t_first + (int64_t)window_ms * 1000;
    while (t_last < end) {
        int64_t left_ms = (end - t_last) / 1000 + 200;
        e = hx711_read(&raw, (uint32_t)left_ms);
        if (e != ESP_OK) {
            break;
        }
        t_last = esp_timer_get_time();
        n++;
    }
    if (n < HX711_MIN_SPS_SAMPLES || t_last <= t_first) {
        return e == ESP_OK ? ESP_ERR_TIMEOUT : e;
    }
    *sps = (float)n * 1000000.0f / (float)(t_last - t_first);
    return ESP_OK;
}
