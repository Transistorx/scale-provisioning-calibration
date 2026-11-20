#include <math.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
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

static void buzzer_task(void *arg)
{
    (void)arg;
    buzzer_state_t st = { .active = false };
    for (;;) {
        scale_reading_t r;
        uint32_t age = 0;
        bool have = scale_task_latest(&r, &age);
        buzzer_input_t in = { .status = ST_SENSOR_ERROR, .kg = 0.0f, .kg_valid = false, .fresh = false };
        if (have) {
            in.status = r.status;
            in.kg = r.kg;
            in.kg_valid = r.kg_valid;
            in.fresh = age <= SENSOR_TIMEOUT_MS;
        }
        bool on = buzzer_decide(&st, &in, (uint32_t)(esp_timer_get_time() / 1000));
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
