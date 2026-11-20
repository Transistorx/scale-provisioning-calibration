#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "button_hold.h"
#include "button_monitor.h"

static const char *TAG = "button";
static volatile bool s_held;

static void button_task(void *arg)
{
    (void)arg;
    button_hold_t b;
    button_hold_init(&b);
    for (;;) {
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        if (button_hold_update(&b, gpio_get_level(BOOT_BUTTON_GPIO) == 0, now_ms) && !s_held) {
            s_held = true;
            ESP_LOGI(TAG, "BOOT held for %u ms", (unsigned)BUTTON_HOLD_MS);
        }
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
}

esp_err_t button_monitor_start(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOOT_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t e = gpio_config(&io);
    if (e != ESP_OK) {
        return e;
    }
    BaseType_t ok = xTaskCreate(button_task, "button", BUTTON_TASK_STACK, NULL, BUTTON_TASK_PRIORITY, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

bool button_monitor_held(void)
{
    return s_held;
}
