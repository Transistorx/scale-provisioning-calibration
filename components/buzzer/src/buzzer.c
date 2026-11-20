#include <math.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "buzzer.h"
#include "scale_task.h"

static const char *TAG = "buzzer";
static TaskHandle_t s_task;

static void drive(bool on)
{
    gpio_set_level(BUZZER_GPIO, on ? 1 : 0);
}

static bool reading_usable(const scale_reading_t *r, uint32_t age_ms)
{
    if (age_ms > SENSOR_TIMEOUT_MS) {
        return false;
    }
    if (r->status != ST_OK && r->status != ST_UNSTABLE) {
        return false;
    }
    return !r->null_weight && isfinite(r->kg);
}

static void buzzer_task(void *arg)
{
    (void)arg;
    buzzer_state_t st = { .active = false };
    for (;;) {
        scale_reading_t r;
        uint32_t age = 0;
        bool have = scale_task_latest(&r, &age);
        bool usable = have && reading_usable(&r, age);
        bool on = buzzer_update(&st, usable ? r.kg : 0.0f, usable);
        drive(on);
        vTaskDelay(pdMS_TO_TICKS(BUZZER_POLL_MS));
    }
}

esp_err_t buzzer_start(void)
{
    if (s_task) {
        return ESP_ERR_INVALID_STATE;
    }
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << BUZZER_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_set_level(BUZZER_GPIO, 0);
    esp_err_t e = gpio_config(&cfg);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "gpio_config failed: %s", esp_err_to_name(e));
        return e;
    }
    drive(false);
    if (xTaskCreate(buzzer_task, "buzzer", BUZZER_TASK_STACK, NULL, BUZZER_TASK_PRIORITY, &s_task) != pdPASS) {
        s_task = NULL;
        drive(false);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
