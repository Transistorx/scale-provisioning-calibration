#include <string.h>
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "cal_blob.h"
#include "kv_nvs.h"
#include "scale_task.h"
#include "prov_cal.h"
#include "prov_internal.h"

#define WORKER_STACK 10240
#define WORKER_PRIORITY 3
#define MUTEX_WAIT_MS 1000

typedef struct {
    prov_job_kind_t kind;
    float kg;
    bool confirm;
} request_t;

typedef struct {
    cal_t cal;
    cal_quality_t quality;
    bool have_quality;
    float suggest_kg;
    float noise_counts_last;
} view_t;

static const char *TAG = "prov_cal";

static SemaphoreHandle_t s_mutex;
static SemaphoreHandle_t s_wake;
static TaskHandle_t s_task;
static prov_job_t s_job;
static request_t s_req;
static view_t s_view;
static prov_flow_work_t s_work;

static bool take(void)
{
    return s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(MUTEX_WAIT_MS)) == pdTRUE;
}

static void give(void)
{
    xSemaphoreGive(s_mutex);
}

static void op_lock(void *ctx, bool on)
{
    (void)ctx;
    scale_task_calibration_lock(on);
}

static esp_err_t op_read_raw(void *ctx, uint32_t timeout_ms, double *raw)
{
    (void)ctx;
    double sd = 0.0;
    return scale_task_read_raw_mean(1, timeout_ms, raw, &sd);
}

static int32_t op_zero_raw(void *ctx)
{
    (void)ctx;
    return scale_task_zero_raw();
}

static uint32_t op_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static const cal_t *op_cal_get(void *ctx)
{
    (void)ctx;
    return scale_task_cal();
}

static esp_err_t op_apply(void *ctx, const cal_t *c)
{
    (void)ctx;
    return scale_task_apply_cal(c);
}

static esp_err_t op_install(void *ctx, const cal_t *c)
{
    (void)ctx;
    return scale_task_install_cal(c);
}

static bool op_restore(void *ctx, cal_t *out)
{
    (void)ctx;
    kv_t kv = kv_nvs_open(SCALE_KV_NAMESPACE);
    bool ok = cal_store_restore_previous(&kv, out);
    kv_nvs_close(&kv);
    return ok;
}

static esp_err_t op_tare(void *ctx)
{
    (void)ctx;
    return scale_task_tare();
}

static bool op_latest(void *ctx, scale_reading_t *r)
{
    (void)ctx;
    return scale_task_latest(r, NULL);
}

static void op_delay(void *ctx, uint32_t ms)
{
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static void op_report(void *ctx, const prov_report_t *r)
{
    (void)ctx;
    if (take()) {
        prov_job_set(&s_job, r->state, r->progress, r->msg, r->has_live, r->live_kg);
        give();
    }
}

static const prov_ops_t OPS = {
    .ctx = NULL,
    .lock = op_lock,
    .read_raw = op_read_raw,
    .zero_raw = op_zero_raw,
    .now_ms = op_now_ms,
    .cal_get = op_cal_get,
    .apply = op_apply,
    .install = op_install,
    .restore_previous = op_restore,
    .tare = op_tare,
    .latest = op_latest,
    .delay_ms = op_delay,
    .report = op_report,
};

static void store_view(const prov_outcome_t *out)
{
    s_view.cal = s_work.cal;
    s_view.quality = out->quality;
    s_view.have_quality = out->have_quality;
    s_view.suggest_kg = out->suggest_kg;
    s_view.noise_counts_last = out->noise_counts_last;
}

static void run_job(const request_t *req)
{
    prov_outcome_t out;
    switch (req->kind) {
    case PJK_TARE:
        prov_flow_tare(&OPS, &out);
        break;
    case PJK_CALIBRATE:
        prov_flow_calibrate(&OPS, &s_work, req->kg, req->confirm, &out);
        break;
    case PJK_VERIFY:
        prov_flow_verify(&OPS, req->kg, &out);
        break;
    case PJK_RESTORE:
        prov_flow_restore(&OPS, &s_work, &out);
        break;
    case PJK_RESET:
        prov_flow_reset(&OPS, &s_work, req->confirm, &out);
        break;
    default:
        memset(&out, 0, sizeof(out));
        out.state = PJ_FAIL;
        strncpy(out.msg, "fail: unknown job", sizeof(out.msg) - 1);
        break;
    }
    ESP_LOGI(TAG, "job %d finished: %s", (int)req->kind, prov_job_state_name(out.state));
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (out.cal_changed) {
        store_view(&out);
    }
    prov_job_finish(&s_job, out.state, out.msg);
    give();
}

static void worker_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (xSemaphoreTake(s_wake, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        request_t req;
        xSemaphoreTake(s_mutex, portMAX_DELAY);
        req = s_req;
        give();
        run_job(&req);
    }
}

esp_err_t prov_cal_worker_start(void)
{
    if (s_task) {
        return ESP_OK;
    }
    s_mutex = xSemaphoreCreateMutex();
    s_wake = xSemaphoreCreateBinary();
    if (!s_mutex || !s_wake) {
        return ESP_ERR_NO_MEM;
    }
    prov_job_init(&s_job);
    memset(&s_view, 0, sizeof(s_view));
    const cal_t *live = scale_task_cal();
    if (live) {
        s_view.cal = *live;
        s_view.have_quality = live->npoints > 0;
        if (s_view.have_quality) {
            cal_quality(&s_view.cal, &s_view.quality);
        }
        s_view.suggest_kg = live->npoints < CAL_MAX_POINTS ? cal_suggest_next_kg(live) : 0.0f;
    } else {
        cal_init_default(&s_view.cal);
    }
    if (xTaskCreate(worker_task, "prov_cal", WORKER_STACK, NULL, WORKER_PRIORITY, &s_task) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool prov_cal_worker_submit(prov_job_kind_t kind, float kg, bool confirm)
{
    if (!s_task || !take()) {
        return false;
    }
    bool ok = prov_job_try_start(&s_job, kind);
    if (ok) {
        s_req.kind = kind;
        s_req.kg = kg;
        s_req.confirm = confirm;
    }
    give();
    if (ok) {
        xSemaphoreGive(s_wake);
    }
    return ok;
}

void prov_cal_worker_job(prov_job_t *out)
{
    if (take()) {
        *out = s_job;
        give();
    } else {
        prov_job_init(out);
        out->running = true;
        out->state = PJ_BUSY;
    }
}

bool prov_cal_worker_busy(void)
{
    if (!s_task) {
        return false;
    }
    bool busy = true;
    if (take()) {
        busy = s_job.running;
        give();
    }
    return busy;
}

size_t prov_cal_worker_cal_json(char *buf, size_t cap)
{
    size_t n = 0;
    if (take()) {
        n = prov_json_cal(buf, cap, &s_view.cal, s_view.have_quality ? &s_view.quality : NULL, s_view.suggest_kg, s_view.noise_counts_last);
        give();
    } else if (cap > 0) {
        buf[0] = '\0';
    }
    return n;
}

float prov_cal_worker_noise_g(void)
{
    float g = 0.0f;
    if (take()) {
        g = prov_cal_noise_g(&s_view.cal, s_view.noise_counts_last);
        give();
    }
    return g;
}
