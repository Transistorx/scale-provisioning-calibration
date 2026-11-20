#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "boot_policy.h"
#include "housekeeping.h"
#include "learned_stats.h"
#include "scale_task.h"

#define HK_COPY_TRIES 3

static const char *TAG = "housekeeping";
static cal_t s_work;
static cal_t s_persisted;

static uint32_t now_s(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000);
}

static bool snapshot_cal(void)
{
    for (int i = 0; i < HK_COPY_TRIES; i++) {
        const cal_t *live = scale_task_cal();
        uint32_t seq = live->seq;
        memcpy(&s_work, live, sizeof(s_work));
        if (s_work.seq == seq && live->seq == seq) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return false;
}

static void housekeeping_task(void *arg)
{
    (void)arg;
    uint32_t last_write_s = now_s();
    if (snapshot_cal()) {
        memcpy(&s_persisted, &s_work, sizeof(s_persisted));
    } else {
        ESP_LOGW(TAG, "initial calibration snapshot unstable");
    }
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(HOUSEKEEPING_PERIOD_MS));
        if (!snapshot_cal()) {
            continue;
        }
        float ratio = learned_change_ratio(&s_work, &s_persisted);
        uint32_t t = now_s();
        if (!learned_stats_should_write(t, last_write_s, ratio)) {
            continue;
        }
        if (scale_task_cal()->seq != s_work.seq) {
            continue;
        }
        esp_err_t e = scale_task_apply_cal(&s_work);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "learned stats save failed: %s", esp_err_to_name(e));
            continue;
        }
        memcpy(&s_persisted, &s_work, sizeof(s_persisted));
        last_write_s = t;
        ESP_LOGI(TAG, "learned stats persisted, change %.3f", (double)ratio);
    }
}

esp_err_t housekeeping_start(void)
{
    BaseType_t ok = xTaskCreate(housekeeping_task, "housekeeping", HOUSEKEEPING_STACK, NULL, HOUSEKEEPING_PRIORITY, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
