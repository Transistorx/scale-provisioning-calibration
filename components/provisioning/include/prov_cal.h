#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "cal_model.h"
#include "cal_session.h"
#include "scale_core.h"

#define PROV_MSG_MAX 128
#define PROV_VERIFY_CYCLES 3
#define PROV_VERIFY_ZERO_RETURN_MS 5000u
#define PROV_VERIFY_HOLD_MS 2000u
#define PROV_VERIFY_ZERO_MARGIN_MS 1000u
#define PROV_VERIFY_ZERO_WAIT_MS (PROV_VERIFY_ZERO_RETURN_MS + PROV_VERIFY_HOLD_MS + PROV_VERIFY_ZERO_MARGIN_MS)
#define PROV_NOISE_MAX_GROWTH 1.25f

typedef enum {
    PJ_IDLE,
    PJ_SETTLING,
    PJ_MEASURING,
    PJ_DONE,
    PJ_NEEDS_CONFIRM,
    PJ_FAIL,
    PJ_REMOVE,
    PJ_PLACE,
    PJ_BUSY
} prov_job_state_t;

typedef enum { PJK_NONE, PJK_TARE, PJK_CALIBRATE, PJK_VERIFY, PJK_RESTORE, PJK_RESET } prov_job_kind_t;

/*
 * Job record. Pure data: the caller serializes access (the worker holds a mutex).
 * prov_job_try_start returns false while a job is running, which maps to HTTP 409.
 * progress is always clamped to 0..1 and msg is always NUL terminated.
 */
typedef struct {
    prov_job_kind_t kind;
    prov_job_state_t state;
    bool running;
    float progress;
    char msg[PROV_MSG_MAX];
    bool live_valid;
    float live_kg;
} prov_job_t;

void prov_job_init(prov_job_t *j);
bool prov_job_try_start(prov_job_t *j, prov_job_kind_t kind);
void prov_job_set(prov_job_t *j, prov_job_state_t st, float progress, const char *msg, bool live_valid, float live_kg);
void prov_job_finish(prov_job_t *j, prov_job_state_t st, const char *msg);
const char *prov_job_state_name(prov_job_state_t st);
const char *prov_sensor_status_name(sensor_status_t st);

typedef enum { PCR_NONE, PCR_SANITY, PCR_OUTLIER } prov_pending_reason_t;

/*
 * The result a "Confirm and save" refers to. Set only when a calibrate ends in needs_confirm,
 * consumed by the next job. A confirm is accepted only when set and the typed kg matches within
 * PROV_PENDING_KG_TOL; the outlier check is overridden only when reason is PCR_OUTLIER.
 */
typedef struct {
    bool set;
    prov_pending_reason_t reason;
    float kg;
    float counts;
} prov_pending_t;

#define PROV_PENDING_KG_TOL 1e-4f
#define PROV_PENDING_COUNTS_TOL 0.10f
#define PROV_CAL_JSON_MAX 1536

typedef struct {
    prov_job_state_t state;
    float progress;
    char msg[PROV_MSG_MAX];
    bool has_live;
    float live_kg;
} prov_report_t;

/*
 * Hardware access for the flows. Every function pointer is required except report, which may be NULL. read_raw returns one raw sample. latest returns the newest
 * published reading. lock(true) must block until the calibration has exclusive use of the
 * sensor. zero_state returns true only when the scale is zeroed and fills the zero reference.
 * apply saves and installs, apply_if_seq does the same only while the live calibration still has
 * expected_seq, restore_previous restores, installs and persists atomically.
 */
typedef struct {
    void *ctx;
    void (*lock)(void *ctx, bool on);
    esp_err_t (*read_raw)(void *ctx, uint32_t timeout_ms, double *raw);
    bool (*zero_state)(void *ctx, int32_t *zero_raw);
    uint32_t (*now_ms)(void *ctx);
    esp_err_t (*cal_copy)(void *ctx, cal_t *out);
    esp_err_t (*apply)(void *ctx, const cal_t *c);
    esp_err_t (*apply_if_seq)(void *ctx, const cal_t *c, uint32_t expected_seq);
    esp_err_t (*restore_previous)(void *ctx);
    esp_err_t (*tare)(void *ctx);
    bool (*latest)(void *ctx, scale_reading_t *r);
    void (*delay_ms)(void *ctx, uint32_t ms);
    void (*report)(void *ctx, const prov_report_t *r);
} prov_ops_t;

typedef struct {
    cal_t cal;
    cal_session_t sess;
} prov_flow_work_t;

typedef struct {
    prov_job_state_t state;
    char msg[PROV_MSG_MAX];
    bool cal_changed;
    prov_pending_t pending;
    bool have_quality;
    cal_quality_t quality;
    float suggest_kg;
    float noise_counts_last;
} prov_outcome_t;

/*
 * Flows. Each one fills out and never leaves the calibration lock held. Calibrate holds the lock
 * from the first read to the end; apply is called at most once and only after a successful,
 * confirmed measurement; out->state is PJ_DONE, PJ_NEEDS_CONFIRM or PJ_FAIL. On PJ_DONE the new
 * calibration is in w->cal (refreshed through cal_get after apply) and quality is filled.
 *
 * Learned values stored in the new calibration: noise_counts is the session sd on the first
 * measurement and 0.7 * old + 0.3 * new afterwards. settle_ms_p90 is the settle time on the
 * first measurement; later a longer settle moves it halfway up and a shorter one moves it a tenth down.
 *
 * Verify does not hold the lock: it follows the live readings through ops->latest, asks for
 * PROV_VERIFY_CYCLES remove and place cycles, and names a likely cause when it fails.
 * After a remove step the zero is recorded only once PROV_VERIFY_ZERO_WAIT_MS (8000 ms) have passed
 * since the first stable reading below half the known weight: the scale core re-zeroes a small
 * creep after zero_return_ms (5000 ms, scale_cfg_default) of quiet readings, then the 2000 ms
 * stable hold and 1000 ms margin follow. The step timeout (60 s) still bounds the wait.
 *
 * prov_flow_learned_noise is the learned noise update: the first value (old 0 or not finite) is
 * sd, later values are 0.7 * old + 0.3 * sd, grow by at most PROV_NOISE_MAX_GROWTH times the old
 * value per session and shrink without a limit.
 */
float prov_flow_learned_noise(float old, float sd);
void prov_flow_calibrate(const prov_ops_t *ops, prov_flow_work_t *w, float kg, const prov_pending_t *confirm, prov_outcome_t *out);
void prov_flow_tare(const prov_ops_t *ops, prov_outcome_t *out);
void prov_flow_verify(const prov_ops_t *ops, float kg, prov_outcome_t *out);
void prov_flow_restore(const prov_ops_t *ops, prov_flow_work_t *w, prov_outcome_t *out);
void prov_flow_reset(const prov_ops_t *ops, prov_flow_work_t *w, bool confirm, prov_outcome_t *out);

typedef struct {
    bool have_reading;
    sensor_status_t status;
    bool null_weight;
    float kg;
    bool stable;
    float noise_g;
    prov_job_state_t state;
    float progress;
    const char *msg;
    bool live_valid;
    float live_kg;
    bool pending_valid;
    float pending_kg;
} prov_weight_view_t;

/*
 * JSON writers. Each returns the length written, or 0 with buf[0] = 0 when cap is too small.
 * Strings pass through prov_json_escape. kg is null unless status is ST_OK and null_weight is
 * false; live is the calibration job's own live value and is null outside a running job.
 */
size_t prov_json_weight(char *buf, size_t cap, const prov_weight_view_t *v);
size_t prov_json_cal(char *buf, size_t cap, const cal_t *c, const cal_quality_t *q, float suggest_kg, float noise_counts_last);
size_t prov_json_started(char *buf, size_t cap);
size_t prov_json_busy(char *buf, size_t cap);
size_t prov_json_error(char *buf, size_t cap, const char *msg);
float prov_cal_noise_g(const cal_t *c, float noise_counts_last);

/*
 * Request validation shared by the HTTP layer and the tests. body is the form body (may be NULL
 * for kinds that need none). Fills kg and confirm and returns true, or fills err and returns
 * false (HTTP 400). Calibrate and verify need kg; reset needs confirm=1.
 */
bool prov_validate_request(prov_job_kind_t kind, const char *body, float *kg, bool *confirm, char *err, size_t err_cap);

typedef struct {
    prov_job_t job;
    prov_pending_t pending;
    bool closed;
} prov_gate_t;

void prov_gate_init(prov_gate_t *g);

/*
 * Starts a job on the gate and writes the reply body. Returns 202 when started, 409 when a job is
 * running, 503 when the gate is closed (restarting), 400 for a calibrate confirm with nothing
 * (or a different kg) pending. take receives the pending result for a confirm and is cleared
 * otherwise; any accepted job clears the gate's pending result.
 */
int prov_gate_submit(prov_gate_t *g, prov_job_kind_t kind, float kg, bool confirm, prov_pending_t *take, char *buf, size_t cap);

/* Closes the gate for good and returns whether a job is running. */
bool prov_gate_close(prov_gate_t *g);

/*
 * Worker close retry decision: retry taking the gate mutex while it is not owned and fewer than
 * ceiling_ms have passed. A returned prov_cal_worker_close means the gate is closed (the mutex was
 * owned) or, after the ceiling, that new submissions are refused through the closing flag.
 */
#define PROV_JOB_POSTPONE_MAX_MS 120000u
bool prov_close_should_retry(bool owns_mutex, uint32_t elapsed_ms, uint32_t ceiling_ms);

bool prov_csrf_header_ok(const char *value);

typedef struct {
    const char *path;
    prov_job_kind_t kind;
} prov_post_route_t;

/*
 * Every job POST route. The route registration iterates this table and every one of these
 * handlers rejects a request without the exact header X-Recy: 1 before reading the body.
 */
extern const prov_post_route_t PROV_POST_ROUTES[];
size_t prov_post_route_count(void);

/* Job worker (hardware side). */
esp_err_t prov_cal_worker_start(void);
bool prov_cal_worker_busy(void);
bool prov_cal_worker_close(void);
