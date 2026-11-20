#include <math.h>
#include <string.h>
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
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
    prov_pending_t pending;
} request_t;

static const char *TAG = "prov_cal";

static SemaphoreHandle_t s_mutex;
static SemaphoreHandle_t s_wake;
static TaskHandle_t s_task;
static prov_gate_t s_gate;
static volatile bool s_closing;
static request_t s_req;
static float s_noise_counts_last;
static float s_noise_g;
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

static bool op_zero_state(void *ctx, int32_t *zero)
{
    (void)ctx;
    return scale_task_zero_state(zero);
}

static uint32_t op_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static esp_err_t op_cal_copy(void *ctx, cal_t *out)
{
    (void)ctx;
    return scale_task_cal_copy(out);
}

static esp_err_t op_apply(void *ctx, const cal_t *c)
{
    (void)ctx;
    return scale_task_apply_cal(c);
}

static esp_err_t op_apply_if_seq(void *ctx, const cal_t *c, uint32_t seq)
{
    (void)ctx;
    return scale_task_apply_cal_if_seq(c, seq);
}

static esp_err_t op_restore(void *ctx)
{
    (void)ctx;
    return scale_task_restore_previous();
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
        prov_job_set(&s_gate.job, r->state, r->progress, r->msg, r->has_live, r->live_kg);
        give();
    }
}

static const prov_ops_t OPS = {
    .ctx = NULL,
    .lock = op_lock,
    .read_raw = op_read_raw,
    .zero_state = op_zero_state,
    .now_ms = op_now_ms,
    .cal_copy = op_cal_copy,
    .apply = op_apply,
    .apply_if_seq = op_apply_if_seq,
    .restore_previous = op_restore,
    .tare = op_tare,
    .latest = op_latest,
    .delay_ms = op_delay,
    .report = op_report,
};

static void run_job(const request_t *req)
{
    prov_outcome_t out;
    switch (req->kind) {
    case PJK_TARE:
        prov_flow_tare(&OPS, &out);
        break;
    case PJK_CALIBRATE:
        prov_flow_calibrate(&OPS, &s_work, req->kg, req->confirm ? &req->pending : NULL, &out);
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
        s_noise_counts_last = out.noise_counts_last;
        s_noise_g = prov_cal_noise_g(&s_work.cal, s_noise_counts_last);
    }
    if (out.state == PJ_NEEDS_CONFIRM) {
        s_gate.pending = out.pending;
    }
    prov_job_finish(&s_gate.job, out.state, out.msg);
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
    prov_gate_init(&s_gate);
    cal_t c;
    if (scale_task_cal_copy(&c) == ESP_OK) {
        s_noise_g = prov_cal_noise_g(&c, 0.0f);
    }
    if (xTaskCreate(worker_task, "prov_cal", WORKER_STACK, NULL, WORKER_PRIORITY, &s_task) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

int prov_cal_worker_submit(prov_job_kind_t kind, float kg, bool confirm, char *reply, size_t cap)
{
    if (s_closing) {
        prov_json_error(reply, cap, "restarting");
        return 503;
    }
    if (!s_task || !take()) {
        prov_json_busy(reply, cap);
        return 409;
    }
    prov_pending_t pend;
    int code = prov_gate_submit(&s_gate, kind, kg, confirm, &pend, reply, cap);
    if (code == 202) {
        s_req.kind = kind;
        s_req.kg = kg;
        s_req.confirm = confirm;
        s_req.pending = pend;
    }
    give();
    if (code == 202) {
        xSemaphoreGive(s_wake);
    }
    return code;
}

void prov_cal_worker_job(prov_job_t *out, prov_pending_t *pending)
{
    if (take()) {
        *out = s_gate.job;
        *pending = s_gate.pending;
        give();
    } else {
        prov_job_init(out);
        out->running = true;
        out->state = PJ_BUSY;
        memset(pending, 0, sizeof(*pending));
    }
}

bool prov_cal_worker_busy(void)
{
    if (!s_task) {
        return false;
    }
    bool busy = true;
    if (take()) {
        busy = s_gate.job.running;
        give();
    }
    return busy;
}

bool prov_cal_worker_close(void)
{
    if (!s_task) {
        return false;
    }
    s_closing = true;
    uint32_t start = (uint32_t)(esp_timer_get_time() / 1000);
    bool owns = take();
    while (prov_close_should_retry(owns, (uint32_t)(esp_timer_get_time() / 1000) - start, PROV_JOB_POSTPONE_MAX_MS)) {
        owns = take();
    }
    if (!owns) {
        ESP_LOGE(TAG, "could not take the job mutex to close the gate, new jobs are refused");
        return true;
    }
    bool running = prov_gate_close(&s_gate);
    give();
    return running;
}

float prov_cal_worker_noise_counts_last(void)
{
    float v = 0.0f;
    if (take()) {
        v = s_noise_counts_last;
        give();
    }
    return v;
}

float prov_cal_worker_noise_g(void)
{
    float g = 0.0f;
    if (take()) {
        g = s_noise_g;
        give();
    }
    return isfinite(g) ? g : 0.0f;
}
