#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "housekeeping.h"
#include "learned_stats.h"
#include "scale_task.h"

#define HK_LOADED_POLL_MS 500

static const char *TAG = "housekeeping";
static cal_t s_work;
static cal_t s_base;

static uint32_t now_s(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000);
}

static void housekeeping_task(void *arg)
{
    (void)arg;
    while (scale_task_cal_copy(&s_base) != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(HK_LOADED_POLL_MS));
    }
    uint32_t last_seen_seq = s_base.seq;
    uint32_t last_write_s = now_s();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(HOUSEKEEPING_PERIOD_MS));
        if (scale_task_cal_copy(&s_work) != ESP_OK) {
            continue;
        }
        uint32_t t = now_s();
        hk_action_t act = learned_stats_decide(&s_work, &s_base, last_seen_seq, t, last_write_s);
        if (act == HK_REBASELINE) {
            s_base = s_work;
            last_seen_seq = s_work.seq;
            continue;
        }
        if (act != HK_PERSIST) {
            continue;
        }
        last_write_s = t;
        esp_err_t e = scale_task_persist_live();
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "learned stats save failed: %s", esp_err_to_name(e));
            continue;
        }
        if (scale_task_cal_copy(&s_base) == ESP_OK) {
            last_seen_seq = s_base.seq;
        }
        ESP_LOGI(TAG, "learned stats persisted, stack free min %u B",
                 (unsigned)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t)));
    }
}

esp_err_t housekeeping_start(void)
{
    BaseType_t ok = xTaskCreate(housekeeping_task, "housekeeping", HOUSEKEEPING_STACK, NULL, HOUSEKEEPING_PRIORITY, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
