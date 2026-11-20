#include <math.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cal_blob.h"
#include "hx711.h"
#include "kv_nvs.h"
#include "scale_task.h"

#define LOOP_READ_MIN_MS 50
#define LOOP_READ_MAX_MS 500
#define LOOP_READ_PERIODS 3
#define HX_LOCK_WAIT_MS 150
#define PAUSED_PERIOD_MS 100
#define SPS_WINDOW_MS 1000
#define STATE_LOCK_MS 5000

typedef struct {
    scale_reading_t r;
    uint32_t ts_ms;
} snapshot_t;

static const char *TAG = "scale_task";

static kv_t s_kv;
static cal_t s_cal;
static cal_t s_stage;
static scale_core_t s_core;
static QueueHandle_t s_queue;
static SemaphoreHandle_t s_hx_mutex;
static SemaphoreHandle_t s_state_mutex;
static volatile bool s_locked;
static volatile uint32_t s_last_sample_ms;
static bool s_started;
static float s_sps;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void publish(const scale_reading_t *r)
{
    snapshot_t s = {.r = *r, .ts_ms = now_ms()};
    if (s.r.status != ST_OK) {
        s.r.null_weight = true;
    }
    xQueueOverwrite(s_queue, &s);
}

static void publish_status(sensor_status_t st)
{
    scale_reading_t r = {.kg = 0.0f, .status = st, .stable = false, .mean_net_counts = 0.0f, .null_weight = true};
    publish(&r);
}

static bool load_stored_zero(int32_t *z)
{
    uint8_t b[4];
    size_t len = sizeof(b);
    if (s_kv.read(s_kv.ctx, ZERO_KEY, b, &len) != 0 || len != sizeof(b)) {
        return false;
    }
    *z = (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24));
    return true;
}

static int store_zero(int32_t z)
{
    uint32_t u = (uint32_t)z;
    uint8_t b[4] = {(uint8_t)u, (uint8_t)(u >> 8), (uint8_t)(u >> 16), (uint8_t)(u >> 24)};
    return s_kv.write(s_kv.ctx, ZERO_KEY, b, sizeof(b));
}

esp_err_t scale_task_read_raw_mean(int n, uint32_t timeout_ms, double *mean, double *sd)
{
    if (n <= 0 || !mean || !sd) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    if (xSemaphoreTake(s_hx_mutex, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    double sum = 0.0;
    double sq = 0.0;
    int count = 0;
    esp_err_t e = ESP_OK;
    while (count < n) {
        int64_t left_us = deadline - esp_timer_get_time();
        if (left_us <= 0) {
            e = ESP_ERR_TIMEOUT;
            break;
        }
        int32_t raw;
        uint32_t left_ms = (uint32_t)(left_us / 1000) + 1;
        e = hx711_read(&raw, left_ms);
        if (e != ESP_OK) {
            break;
        }
        sum += (double)raw;
        sq += (double)raw * (double)raw;
        count++;
        s_last_sample_ms = now_ms();
    }
    xSemaphoreGive(s_hx_mutex);
    if (e != ESP_OK) {
        return e;
    }
    double m = sum / count;
    double var = sq / count - m * m;
    *mean = m;
    *sd = sqrt(var > 0.0 ? var : 0.0);
    if (!isfinite(*mean) || !isfinite(*sd)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

static esp_err_t do_tare(bool have_stored)
{
    int32_t stored = 0;
    if (have_stored) {
        have_stored = load_stored_zero(&stored);
    }
    double mean;
    double sd;
    esp_err_t e = scale_task_read_raw_mean(TARE_SAMPLES, TARE_TIMEOUT_MS, &mean, &sd);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "tare capture failed: %s", esp_err_to_name(e));
        return e;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    sensor_status_t st = scale_core_tare(&s_core, &s_cal, mean, sd, stored, have_stored);
    int32_t zero = scale_core_zero_raw(&s_core);
    scale_reading_t cur = scale_core_current(&s_core);
    xSemaphoreGive(s_state_mutex);
    if (st != ST_OK) {
        ESP_LOGW(TAG, "tare rejected: mean=%.1f sd=%.1f stored=%d have=%d", mean, sd, (int)stored, (int)have_stored);
        publish(&cur);
        return ESP_ERR_INVALID_RESPONSE;
    }
    ESP_LOGI(TAG, "tare accepted: zero_raw=%d sd=%.1f", (int)zero, sd);
    int rc = store_zero(zero);
    if (rc != 0) {
        ESP_LOGE(TAG, "persisting zero_raw failed: %d", rc);
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t scale_task_tare(void)
{
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    return do_tare(false);
}

void scale_task_calibration_lock(bool on)
{
    if (!s_started) {
        return;
    }
    s_locked = on;
    if (on) {
        if (xSemaphoreTake(s_hx_mutex, pdMS_TO_TICKS(TARE_TIMEOUT_MS + HX_LOCK_WAIT_MS)) == pdTRUE) {
            xSemaphoreGive(s_hx_mutex);
        } else {
            ESP_LOGW(TAG, "calibration lock: a read is still in progress");
        }
    }
}

const cal_t *scale_task_cal(void)
{
    return &s_cal;
}

esp_err_t scale_task_apply_cal(const cal_t *c)
{
    if (!c) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    memcpy(&s_stage, c, sizeof(s_stage));
    int rc = cal_store_save(&s_kv, &s_stage);
    if (rc < 0) {
        xSemaphoreGive(s_state_mutex);
        ESP_LOGE(TAG, "cal_store_save failed: %d", rc);
        return ESP_FAIL;
    }
    memcpy(&s_cal, &s_stage, sizeof(s_cal));
    xSemaphoreGive(s_state_mutex);
    ESP_LOGI(TAG, "calibration applied, seq=%u", (unsigned)s_cal.seq);
    return ESP_OK;
}

bool scale_task_latest(scale_reading_t *r, uint32_t *age_ms)
{
    if (!s_queue || !r) {
        return false;
    }
    snapshot_t s;
    if (xQueuePeek(s_queue, &s, 0) != pdTRUE) {
        return false;
    }
    *r = s.r;
    if (age_ms) {
        *age_ms = now_ms() - s.ts_ms;
    }
    return true;
}

static void step_sample(int32_t raw)
{
    uint32_t t = now_ms();
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return;
    }
    scale_reading_t r = scale_core_step(&s_core, &s_cal, raw, t);
    xSemaphoreGive(s_state_mutex);
    publish(&r);
}

static void sensor_lost(void)
{
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return;
    }
    scale_core_sensor_lost(&s_core);
    scale_reading_t r = scale_core_current(&s_core);
    xSemaphoreGive(s_state_mutex);
    r.status = ST_SENSOR_ERROR;
    publish(&r);
}

static bool core_zeroed(void)
{
    bool z = false;
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) == pdTRUE) {
        z = s_core.zeroed;
        xSemaphoreGive(s_state_mutex);
    }
    return z;
}

static void scale_task_main(void *arg)
{
    (void)arg;
    while (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "waiting for state mutex before calibration load");
    }
    cal_src_t src = cal_store_load(&s_kv, &s_cal);
    xSemaphoreGive(s_state_mutex);
    ESP_LOGI(TAG, "calibration loaded from source %d, seq=%u, points=%d", (int)src, (unsigned)s_cal.seq,
             (int)s_cal.npoints);

    float sps = 0.0f;
    esp_err_t e = hx711_measure_sps(SPS_WINDOW_MS, &sps);
    if (e == ESP_OK) {
        s_sps = sps;
        ESP_LOGI(TAG, "HX711 detected, measured %.1f SPS", (double)sps);
    } else {
        ESP_LOGW(TAG, "HX711 sample rate not measured: %s", esp_err_to_name(e));
    }

    uint32_t read_timeout_ms = LOOP_READ_MAX_MS;
    if (s_sps > 0.0f) {
        float t = (float)LOOP_READ_PERIODS * 1000.0f / s_sps;
        read_timeout_ms = t < LOOP_READ_MIN_MS ? LOOP_READ_MIN_MS : (t > LOOP_READ_MAX_MS ? LOOP_READ_MAX_MS : (uint32_t)t);
    }
    ESP_LOGI(TAG, "loop read timeout %u ms", (unsigned)read_timeout_ms);

    uint32_t boot = now_ms();
    uint32_t next_tare = boot + STARTUP_SETTLE_MS;
    s_last_sample_ms = boot;
    bool lost = false;
    uint32_t last_paused = 0;

    for (;;) {
        uint32_t t = now_ms();
        if (xSemaphoreTake(s_hx_mutex, pdMS_TO_TICKS(HX_LOCK_WAIT_MS)) != pdTRUE) {
            continue;
        }
        if (s_locked) {
            xSemaphoreGive(s_hx_mutex);
            if (t - last_paused >= PAUSED_PERIOD_MS) {
                publish_status(ST_PAUSED);
                last_paused = t;
            }
            s_last_sample_ms = t;
            vTaskDelay(pdMS_TO_TICKS(PAUSED_PERIOD_MS / 2));
            continue;
        }
        int32_t raw;
        e = hx711_read(&raw, read_timeout_ms);
        xSemaphoreGive(s_hx_mutex);
        if (e == ESP_OK) {
            s_last_sample_ms = now_ms();
            if (lost) {
                ESP_LOGI(TAG, "HX711 samples resumed");
                lost = false;
            }
            step_sample(raw);
        } else {
            vTaskDelay(1);
            if (now_ms() - s_last_sample_ms >= SENSOR_TIMEOUT_MS) {
                if (!lost) {
                    ESP_LOGW(TAG, "no HX711 sample for %u ms", (unsigned)SENSOR_TIMEOUT_MS);
                    lost = true;
                }
                sensor_lost();
            }
        }
        if (!s_locked && (int32_t)(now_ms() - next_tare) >= 0 && !core_zeroed()) {
            esp_err_t te = do_tare(true);
            if (te != ESP_OK) {
                ESP_LOGW(TAG, "tare failed (%s), retry in %u ms", esp_err_to_name(te), (unsigned)TARE_RETRY_MS);
            }
            next_tare = now_ms() + TARE_RETRY_MS;
        }
    }
}

esp_err_t scale_task_start(void)
{
    if (s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    s_queue = xQueueCreate(1, sizeof(snapshot_t));
    s_hx_mutex = xSemaphoreCreateMutex();
    s_state_mutex = xSemaphoreCreateMutex();
    if (!s_queue || !s_hx_mutex || !s_state_mutex) {
        return ESP_ERR_NO_MEM;
    }
    s_kv = kv_nvs_open(SCALE_KV_NAMESPACE);
    if (!s_kv.ctx) {
        return ESP_FAIL;
    }
    scale_cfg_t cfg;
    scale_cfg_default(&cfg);
    scale_core_init(&s_core, &cfg);
    memset(&s_cal, 0, sizeof(s_cal));
    esp_err_t e = hx711_init(SCALE_HX711_DT_GPIO, SCALE_HX711_SCK_GPIO);
    if (e != ESP_OK) {
        return e;
    }
    publish_status(ST_NOT_ZEROED);
    s_started = true;
    BaseType_t ok = xTaskCreatePinnedToCore(scale_task_main, "scale", SCALE_TASK_STACK, NULL, SCALE_TASK_PRIORITY,
                                            NULL, SCALE_TASK_CORE);
    if (ok != pdPASS) {
        s_started = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
