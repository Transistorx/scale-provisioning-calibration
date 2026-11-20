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
#define HX_BARRIER_SLICE_MS 500
#define PAUSED_PERIOD_MS 100
#define SPS_WINDOW_MS 1000
#define SPS_MIN 5.0f
#define SPS_MAX 100.0f
#define SPS_RETRY_MS 30000u
#define STATE_LOCK_MS 5000
#define TARE_LOCK_MS (2 * TARE_TIMEOUT_MS + STATE_LOCK_MS)
#define APPLY_CAL_MIN_STACK 4096u
#define LOG_PERIOD_MS 1000u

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
static SemaphoreHandle_t s_tare_mutex;
static volatile bool s_locked;
static volatile uint32_t s_last_sample_ms;
static bool s_started;
static volatile bool s_cal_loaded;
static volatile float s_sps;
static volatile bool s_reset_pending;
static volatile int32_t s_last_raw;
static volatile int32_t s_zero_cache;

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
    scale_reading_t r = {.kg = 0.0f, .status = st, .stable = false, .mean_net_counts = 0.0f, .null_weight = true, .kg_valid = false};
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

static esp_err_t capture_locked(int n, int64_t deadline_us, double *mean, double *sd)
{
    double sum = 0.0;
    double sq = 0.0;
    int count = 0;
    while (count < n) {
        int64_t left_us = deadline_us - esp_timer_get_time();
        if (left_us <= 0) {
            return ESP_ERR_TIMEOUT;
        }
        int32_t raw;
        esp_err_t e = hx711_read(&raw, (uint32_t)(left_us / 1000) + 1);
        if (e == ESP_ERR_INVALID_RESPONSE) {
            vTaskDelay(1);
            continue;
        }
        if (e != ESP_OK) {
            return e;
        }
        sum += (double)raw;
        sq += (double)raw * (double)raw;
        count++;
        s_last_sample_ms = now_ms();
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
    esp_err_t e = capture_locked(n, deadline, mean, sd);
    xSemaphoreGive(s_hx_mutex);
    return e;
}

static esp_err_t do_tare(bool automatic)
{
    TickType_t tare_wait = automatic ? 0 : pdMS_TO_TICKS(TARE_LOCK_MS);
    if (xSemaphoreTake(s_tare_mutex, tare_wait) != pdTRUE) {
        return automatic ? ESP_ERR_INVALID_STATE : ESP_ERR_TIMEOUT;
    }
    esp_err_t result = ESP_ERR_TIMEOUT;
    publish_status(ST_NOT_ZEROED);

    double mean = 0.0;
    double sd = 0.0;
    int64_t deadline = esp_timer_get_time() + (int64_t)TARE_TIMEOUT_MS * 1000;
    if (xSemaphoreTake(s_hx_mutex, pdMS_TO_TICKS(TARE_TIMEOUT_MS)) != pdTRUE) {
        goto out;
    }
    if (s_locked) {
        xSemaphoreGive(s_hx_mutex);
        result = ESP_ERR_INVALID_STATE;
        goto out;
    }
    result = capture_locked(TARE_SAMPLES, deadline, &mean, &sd);
    xSemaphoreGive(s_hx_mutex);
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "tare capture failed: %s", esp_err_to_name(result));
        goto out;
    }

    int32_t stored = 0;
    bool have_stored = automatic && load_stored_zero(&stored);
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        result = ESP_ERR_TIMEOUT;
        goto out;
    }
    if (automatic && (s_core.zeroed || s_locked)) {
        xSemaphoreGive(s_state_mutex);
        result = ESP_ERR_INVALID_STATE;
        goto out;
    }
    sensor_status_t st = scale_core_tare(&s_core, &s_cal, mean, sd, stored, have_stored);
    int32_t zero = scale_core_zero_raw(&s_core);
    scale_reading_t cur = scale_core_current(&s_core);
    xSemaphoreGive(s_state_mutex);
    if (st != ST_OK) {
        ESP_LOGW(TAG, "tare rejected: mean=%.1f sd=%.1f stored=%d have=%d", mean, sd, (int)stored, (int)have_stored);
        publish(&cur);
        result = ESP_ERR_INVALID_RESPONSE;
        goto out;
    }
    s_zero_cache = zero;
    ESP_LOGI(TAG, "tare accepted: zero_raw=%d sd=%.1f", (int)zero, sd);
    int rc = store_zero(zero);
    if (rc != 0) {
        ESP_LOGE(TAG, "persisting zero_raw failed: %d", rc);
        result = ESP_FAIL;
        goto out;
    }
    result = ESP_OK;
out:
    xSemaphoreGive(s_tare_mutex);
    return result;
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
    if (!on) {
        s_reset_pending = true;
        s_locked = false;
        return;
    }
    s_locked = true;
    uint32_t last_log = 0;
    while (xSemaphoreTake(s_hx_mutex, pdMS_TO_TICKS(HX_BARRIER_SLICE_MS)) != pdTRUE) {
        uint32_t t = now_ms();
        if (t - last_log >= 1000) {
            ESP_LOGW(TAG, "calibration lock waiting for a read in progress");
            last_log = t;
        }
    }
    xSemaphoreGive(s_hx_mutex);
}

const cal_t *scale_task_cal(void)
{
    return &s_cal;
}

static bool caller_stack_ok(const char *who)
{
    size_t free_b = (size_t)((uintptr_t)__builtin_frame_address(0) - (uintptr_t)xTaskGetStackStart(NULL));
    if (free_b < APPLY_CAL_MIN_STACK) {
        ESP_LOGE(TAG, "%s: caller stack headroom %u below %u bytes", who, (unsigned)free_b,
                 (unsigned)APPLY_CAL_MIN_STACK);
        return false;
    }
    return true;
}

esp_err_t scale_task_apply_cal(const cal_t *c)
{
    if (!c) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!caller_stack_ok("apply_cal")) {
        return ESP_ERR_NO_MEM;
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
    scale_core_reset_filters(&s_core);
    xSemaphoreGive(s_state_mutex);
    ESP_LOGI(TAG, "calibration applied, seq=%u", (unsigned)s_cal.seq);
    return ESP_OK;
}

esp_err_t scale_task_cal_copy(cal_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_started || !s_cal_loaded) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    memcpy(out, &s_cal, sizeof(*out));
    xSemaphoreGive(s_state_mutex);
    return ESP_OK;
}

esp_err_t scale_task_persist_live(void)
{
    if (!s_started || !s_cal_loaded) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!caller_stack_ok("persist_live")) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    int rc = cal_store_save(&s_kv, &s_cal);
    uint32_t seq = s_cal.seq;
    xSemaphoreGive(s_state_mutex);
    if (rc < 0) {
        ESP_LOGE(TAG, "persist_live: cal_store_save failed: %d", rc);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "live calibration persisted, seq=%u", (unsigned)seq);
    return ESP_OK;
}

esp_err_t scale_task_apply_cal_if_seq(const cal_t *c, uint32_t expected_seq)
{
    if (!c) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_started || !s_cal_loaded) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!caller_stack_ok("apply_cal_if_seq")) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (s_cal.seq != expected_seq) {
        xSemaphoreGive(s_state_mutex);
        return ESP_ERR_INVALID_STATE;
    }
    memcpy(&s_stage, c, sizeof(s_stage));
    int rc = cal_store_save(&s_kv, &s_stage);
    if (rc < 0) {
        xSemaphoreGive(s_state_mutex);
        ESP_LOGE(TAG, "cal_store_save failed: %d", rc);
        return ESP_FAIL;
    }
    memcpy(&s_cal, &s_stage, sizeof(s_cal));
    scale_core_reset_filters(&s_core);
    xSemaphoreGive(s_state_mutex);
    ESP_LOGI(TAG, "calibration applied, seq=%u", (unsigned)s_cal.seq);
    return ESP_OK;
}

esp_err_t scale_task_restore_previous(void)
{
    if (!s_started || !s_cal_loaded) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!caller_stack_ok("restore_previous")) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (!cal_store_restore_previous(&s_kv, &s_stage)) {
        xSemaphoreGive(s_state_mutex);
        return ESP_ERR_NOT_FOUND;
    }
    memcpy(&s_cal, &s_stage, sizeof(s_cal));
    scale_core_reset_filters(&s_core);
    xSemaphoreGive(s_state_mutex);
    ESP_LOGI(TAG, "previous calibration restored, seq=%u", (unsigned)s_cal.seq);
    return ESP_OK;
}

esp_err_t scale_task_install_cal(const cal_t *c)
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
    memcpy(&s_cal, c, sizeof(s_cal));
    scale_core_reset_filters(&s_core);
    xSemaphoreGive(s_state_mutex);
    ESP_LOGI(TAG, "calibration installed without saving, seq=%u", (unsigned)s_cal.seq);
    return ESP_OK;
}

int32_t scale_task_zero_raw(void)
{
    return s_zero_cache;
}

bool scale_task_zero_state(int32_t *zero_raw)
{
    if (!s_started || !zero_raw) {
        return false;
    }
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return false;
    }
    bool zeroed = s_core.zeroed;
    *zero_raw = scale_core_zero_raw(&s_core);
    xSemaphoreGive(s_state_mutex);
    return zeroed;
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
    uint32_t age = now_ms() - s.ts_ms;
    *r = s.r;
    if (age > SENSOR_TIMEOUT_MS && (r->status == ST_OK || r->status == ST_UNSTABLE)) {
        r->status = ST_SENSOR_ERROR;
        r->stable = false;
        r->null_weight = true;
        r->kg_valid = false;
    }
    if (age_ms) {
        *age_ms = age;
    }
    return true;
}

static void step_sample(int32_t raw)
{
    uint32_t t = now_ms();
    if (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        return;
    }
    if (s_reset_pending) {
        s_reset_pending = false;
        scale_core_reset_filters(&s_core);
    }
    scale_reading_t r = scale_core_step(&s_core, &s_cal, raw, t);
    s_zero_cache = scale_core_zero_raw(&s_core);
    xSemaphoreGive(s_state_mutex);
    s_last_raw = raw;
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

static uint32_t loop_read_timeout_ms(void)
{
    float sps = s_sps;
    if (!(sps > 0.0f)) {
        return LOOP_READ_MAX_MS;
    }
    float t = (float)LOOP_READ_PERIODS * 1000.0f / sps;
    if (t < LOOP_READ_MIN_MS) {
        return LOOP_READ_MIN_MS;
    }
    if (t > LOOP_READ_MAX_MS) {
        return LOOP_READ_MAX_MS;
    }
    return (uint32_t)t;
}

static void try_measure_sps(void)
{
    if (xSemaphoreTake(s_hx_mutex, pdMS_TO_TICKS(HX_LOCK_WAIT_MS)) != pdTRUE) {
        return;
    }
    if (s_locked) {
        xSemaphoreGive(s_hx_mutex);
        return;
    }
    float sps = 0.0f;
    esp_err_t e = hx711_measure_sps(SPS_WINDOW_MS, &sps);
    xSemaphoreGive(s_hx_mutex);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "HX711 sample rate not measured: %s", esp_err_to_name(e));
        return;
    }
    if (sps < SPS_MIN || sps > SPS_MAX) {
        ESP_LOGW(TAG, "HX711 measured %.1f SPS is out of range, keeping default timeouts", (double)sps);
        return;
    }
    s_sps = sps;
    s_last_sample_ms = now_ms();
    ESP_LOGI(TAG, "HX711 detected, measured %.1f SPS", (double)sps);
}

static void log_status(void)
{
    snapshot_t s;
    if (xQueuePeek(s_queue, &s, 0) != pdTRUE) {
        return;
    }
    ESP_LOGI(TAG, "ADC: %d | Zero: %d | Net: %.1f | Weight: %.3f kg | Status: %s", (int)s_last_raw,
             (int)s_zero_cache, (double)s.r.mean_net_counts, (double)s.r.kg, sensor_status_name(s.r.status));
}

static void scale_task_main(void *arg)
{
    (void)arg;
    while (xSemaphoreTake(s_state_mutex, pdMS_TO_TICKS(STATE_LOCK_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "waiting for state mutex before calibration load");
    }
    cal_src_t src = cal_store_load(&s_kv, &s_cal);
    s_cal_loaded = true;
    xSemaphoreGive(s_state_mutex);
    ESP_LOGI(TAG, "calibration loaded from source %d (%s), seq=%u, points=%d", (int)src, cal_source_name(&s_cal),
             (unsigned)s_cal.seq, (int)s_cal.npoints);
    if (src == CAL_SRC_DEFAULT && !cal_store_both_absent(&s_kv)) {
        ESP_LOGE(TAG, "calibration slots unreadable, running on the default calibration until recalibrated");
    }

    try_measure_sps();
    ESP_LOGI(TAG, "loop read timeout %u ms", (unsigned)loop_read_timeout_ms());

    uint32_t boot = now_ms();
    uint32_t next_tare = boot + STARTUP_SETTLE_MS;
    uint32_t next_sps = boot + SPS_RETRY_MS;
    uint32_t last_log = boot;
    s_last_sample_ms = boot;
    bool lost = false;
    uint32_t last_paused = 0;
    esp_err_t e;

    for (;;) {
        uint32_t t = now_ms();
        if (t - last_log >= LOG_PERIOD_MS) {
            last_log = t;
            log_status();
        }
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
        e = hx711_read(&raw, loop_read_timeout_ms());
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
                    ESP_LOGW(TAG, "no valid HX711 sample for %u ms (%s)", (unsigned)SENSOR_TIMEOUT_MS,
                             esp_err_to_name(e));
                    lost = true;
                }
                sensor_lost();
            }
        }
        if (!(s_sps > 0.0f) && !lost && (int32_t)(now_ms() - next_sps) >= 0) {
            try_measure_sps();
            next_sps = now_ms() + SPS_RETRY_MS;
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
    s_tare_mutex = xSemaphoreCreateMutex();
    if (!s_queue || !s_hx_mutex || !s_state_mutex || !s_tare_mutex) {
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
