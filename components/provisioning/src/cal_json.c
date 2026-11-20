#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "prov_cal.h"
#include "prov_forms.h"

#define ESC_BUF 280
#define FORM_FIELD_MAX 24

typedef struct {
    char *b;
    size_t cap;
    size_t n;
    bool bad;
} jb_t;

static void jf(jb_t *j, const char *fmt, ...)
{
    if (j->bad) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(j->b + j->n, j->cap - j->n, fmt, ap);
    va_end(ap);
    if (r < 0 || (size_t)r >= j->cap - j->n) {
        j->bad = true;
        return;
    }
    j->n += (size_t)r;
}

static void jnum(jb_t *j, const char *prefix, double v, int dec)
{
    if (isfinite(v)) {
        jf(j, "%s%.*f", prefix, dec, v);
    } else {
        jf(j, "%snull", prefix);
    }
}

static size_t jend(jb_t *j)
{
    if (j->bad || j->n >= j->cap) {
        if (j->cap > 0) {
            j->b[0] = '\0';
        }
        return 0;
    }
    j->b[j->n] = '\0';
    return j->n;
}

static bool jbegin(jb_t *j, char *buf, size_t cap)
{
    j->b = buf;
    j->cap = cap;
    j->n = 0;
    j->bad = false;
    if (!buf || cap == 0) {
        return false;
    }
    buf[0] = '\0';
    return true;
}

static float clamp01(float p)
{
    if (!isfinite(p) || p < 0.0f) {
        return 0.0f;
    }
    return p > 1.0f ? 1.0f : p;
}

void prov_job_init(prov_job_t *j)
{
    memset(j, 0, sizeof(*j));
    j->kind = PJK_NONE;
    j->state = PJ_IDLE;
}

bool prov_job_try_start(prov_job_t *j, prov_job_kind_t kind)
{
    if (j->running) {
        return false;
    }
    memset(j, 0, sizeof(*j));
    j->kind = kind;
    j->running = true;
    j->state = kind == PJK_CALIBRATE ? PJ_SETTLING : PJ_BUSY;
    return true;
}

void prov_job_set(prov_job_t *j, prov_job_state_t st, float progress, const char *msg, bool live_valid, float live_kg)
{
    j->state = st;
    j->progress = clamp01(progress);
    strncpy(j->msg, msg ? msg : "", PROV_MSG_MAX - 1);
    j->msg[PROV_MSG_MAX - 1] = '\0';
    j->live_valid = live_valid && isfinite(live_kg);
    j->live_kg = j->live_valid ? live_kg : 0.0f;
}

void prov_job_finish(prov_job_t *j, prov_job_state_t st, const char *msg)
{
    prov_job_set(j, st, st == PJ_DONE ? 1.0f : j->progress, msg, false, 0.0f);
    j->running = false;
}

const char *prov_job_state_name(prov_job_state_t st)
{
    switch (st) {
    case PJ_IDLE:
        return "idle";
    case PJ_SETTLING:
        return "settling";
    case PJ_MEASURING:
        return "measuring";
    case PJ_DONE:
        return "done";
    case PJ_NEEDS_CONFIRM:
        return "needs_confirm";
    case PJ_FAIL:
        return "fail";
    case PJ_REMOVE:
        return "remove";
    case PJ_PLACE:
        return "place";
    case PJ_BUSY:
        return "busy";
    }
    return "idle";
}

const char *prov_sensor_status_name(sensor_status_t st)
{
    switch (st) {
    case ST_OK:
        return "ok";
    case ST_UNSTABLE:
        return "unstable";
    case ST_ZERO_ERROR:
        return "zero_error";
    case ST_SENSOR_ERROR:
        return "sensor_error";
    case ST_NOT_ZEROED:
        return "not_zeroed";
    case ST_PAUSED:
        return "paused";
    }
    return "sensor_error";
}

static float grams_per_count(const cal_t *c)
{
    float g = fabsf(cal_counts_to_kg(c, 1000.0f)) * 1.0f;
    if (!isfinite(g) || g <= 0.0f) {
        return c->default_factor * 1000.0f;
    }
    return g;
}

float prov_cal_noise_g(const cal_t *c, float noise_counts_last)
{
    float n = c->noise_counts;
    if (!isfinite(n) || n <= 0.0f) {
        n = noise_counts_last;
    }
    if (!isfinite(n) || n <= 0.0f) {
        return 0.0f;
    }
    return n * grams_per_count(c);
}

size_t prov_json_weight(char *buf, size_t cap, const prov_weight_view_t *v)
{
    jb_t j;
    if (!jbegin(&j, buf, cap) || !v) {
        return 0;
    }
    char esc[ESC_BUF];
    prov_json_escape(v->msg ? v->msg : "", esc, sizeof(esc));
    bool ok = v->have_reading && v->status == ST_OK && !v->null_weight && isfinite(v->kg);
    sensor_status_t st = v->have_reading ? v->status : ST_SENSOR_ERROR;
    jf(&j, "{");
    if (ok) {
        jnum(&j, "\"kg\":", v->kg, 3);
    } else {
        jf(&j, "\"kg\":null");
    }
    jf(&j, ",\"status\":\"%s\",\"stable\":%s", prov_sensor_status_name(st), (v->have_reading && v->stable) ? "true" : "false");
    jnum(&j, ",\"noise_g\":", v->noise_g, 3);
    if (v->live_valid) {
        jnum(&j, ",\"live\":", v->live_kg, 3);
    } else {
        jf(&j, ",\"live\":null");
    }
    if (v->pending_valid && v->state == PJ_NEEDS_CONFIRM) {
        jnum(&j, ",\"pending_kg\":", v->pending_kg, 4);
    } else {
        jf(&j, ",\"pending_kg\":null");
    }
    jf(&j, ",\"state\":\"%s\"", prov_job_state_name(v->state));
    jnum(&j, ",\"progress\":", clamp01(v->progress), 3);
    jf(&j, ",\"msg\":\"%s\"}", esc);
    return jend(&j);
}

static const char *grade_name(const cal_quality_t *q)
{
    if (!q) {
        return "none";
    }
    switch (q->grade) {
    case CAL_Q_PASS:
        return "pass";
    case CAL_Q_WARN:
        return "warn";
    case CAL_Q_FAIL:
        return "fail";
    }
    return "none";
}

size_t prov_json_cal(char *buf, size_t cap, const cal_t *c, const cal_quality_t *q, float suggest_kg, float noise_counts_last)
{
    jb_t j;
    if (!jbegin(&j, buf, cap) || !c) {
        return 0;
    }
    bool have_q = q && c->npoints > 0;
    jf(&j, "{\"model\":\"%s\",\"source\":\"%s\",\"imported_unverified\":%s,\"npoints\":%u,\"max_points\":%d,\"full\":%s,\"grade\":\"%s\"",
       c->model == CAL_MODEL_PIECEWISE ? "piecewise" : "line", cal_source_name(c), c->imported_unverified ? "true" : "false", (unsigned)c->npoints,
       CAL_MAX_POINTS, c->npoints >= CAL_MAX_POINTS ? "true" : "false", have_q ? grade_name(q) : "none");
    if (c->npoints < CAL_MAX_POINTS && isfinite(suggest_kg) && suggest_kg > 0.0f) {
        jnum(&j, ",\"suggest_kg\":", suggest_kg, 3);
    } else {
        jf(&j, ",\"suggest_kg\":null");
    }
    jnum(&j, ",\"noise_g\":", prov_cal_noise_g(c, noise_counts_last), 3);
    jnum(&j, ",\"g_per_count\":", grams_per_count(c), 5);
    jf(&j, ",\"points\":[");
    for (uint8_t i = 0; i < c->npoints && i < CAL_MAX_POINTS; i++) {
        const cal_point_t *p = &c->points[i];
        float u_g = cal_uncertainty_kg(c, p->kg) * 1000.0f;
        float last = 0.0f;
        if (p->ntests > 0 && p->kg > 0.0f) {
            last = fabsf(p->tests[p->ntests - 1].counts) / p->kg;
        }
        jf(&j, "%s{", i ? "," : "");
        jnum(&j, "\"kg\":", p->kg, 3);
        jf(&j, ",\"tests\":%u", (unsigned)p->ntests);
        jnum(&j, ",\"u_g\":", u_g, 2);
        jnum(&j, ",\"cpk\":", last, 1);
        if (have_q) {
            jnum(&j, ",\"resid_g\":", q->residual_g[i], 2);
        } else {
            jf(&j, ",\"resid_g\":null");
        }
        jf(&j, "}");
    }
    jf(&j, "]}");
    return jend(&j);
}

size_t prov_json_started(char *buf, size_t cap)
{
    jb_t j;
    if (!jbegin(&j, buf, cap)) {
        return 0;
    }
    jf(&j, "{\"started\":true}");
    return jend(&j);
}

size_t prov_json_busy(char *buf, size_t cap)
{
    jb_t j;
    if (!jbegin(&j, buf, cap)) {
        return 0;
    }
    jf(&j, "{\"busy\":true}");
    return jend(&j);
}

size_t prov_json_error(char *buf, size_t cap, const char *msg)
{
    jb_t j;
    if (!jbegin(&j, buf, cap)) {
        return 0;
    }
    char esc[ESC_BUF];
    prov_json_escape(msg ? msg : "", esc, sizeof(esc));
    jf(&j, "{\"error\":\"%s\"}", esc);
    return jend(&j);
}

static void set_err(char *err, size_t cap, const char *m)
{
    if (err && cap > 0) {
        strncpy(err, m, cap - 1);
        err[cap - 1] = '\0';
    }
}

bool prov_validate_request(prov_job_kind_t kind, const char *body, float *kg, bool *confirm, char *err, size_t err_cap)
{
    char f[FORM_FIELD_MAX];
    float k = 0.0f;
    bool c = false;
    if (body && prov_form_get(body, "confirm", f, sizeof(f))) {
        c = strcmp(f, "1") == 0;
    }
    if (kind == PJK_CALIBRATE || kind == PJK_VERIFY) {
        if (!body || !prov_form_get(body, "kg", f, sizeof(f)) || !prov_parse_known_kg(f, &k)) {
            set_err(err, err_cap, "Enter the known weight in kg, between 0.001 and 10 (for example 1.5)");
            return false;
        }
    }
    if (kind == PJK_RESET && !c) {
        set_err(err, err_cap, "Reset needs confirm=1");
        return false;
    }
    if (kg) {
        *kg = k;
    }
    if (confirm) {
        *confirm = c;
    }
    return true;
}

void prov_gate_init(prov_gate_t *g)
{
    memset(g, 0, sizeof(*g));
    prov_job_init(&g->job);
}

int prov_gate_submit(prov_gate_t *g, prov_job_kind_t kind, float kg, bool confirm, prov_pending_t *take, char *buf, size_t cap)
{
    if (take) {
        memset(take, 0, sizeof(*take));
    }
    if (g->closed) {
        prov_json_error(buf, cap, "restarting");
        return 503;
    }
    if (g->job.running) {
        prov_json_busy(buf, cap);
        return 409;
    }
    if (kind == PJK_CALIBRATE && confirm) {
        if (!g->pending.set || !isfinite(kg) || fabsf(kg - g->pending.kg) > PROV_PENDING_KG_TOL) {
            prov_json_error(buf, cap, "nothing to confirm");
            return 400;
        }
        if (take) {
            *take = g->pending;
        }
    }
    memset(&g->pending, 0, sizeof(g->pending));
    prov_job_try_start(&g->job, kind);
    prov_json_started(buf, cap);
    return 202;
}

bool prov_gate_close(prov_gate_t *g)
{
    g->closed = true;
    return g->job.running;
}

bool prov_close_should_retry(bool owns_mutex, uint32_t elapsed_ms, uint32_t ceiling_ms)
{
    return !owns_mutex && elapsed_ms < ceiling_ms;
}

bool prov_csrf_header_ok(const char *value)
{
    return value && strcmp(value, "1") == 0;
}

const prov_post_route_t PROV_POST_ROUTES[] = {
    {"/api/tare", PJK_TARE},
    {"/api/calibrate", PJK_CALIBRATE},
    {"/api/verify", PJK_VERIFY},
    {"/api/restore", PJK_RESTORE},
    {"/api/reset", PJK_RESET},
};

size_t prov_post_route_count(void)
{
    return sizeof(PROV_POST_ROUTES) / sizeof(PROV_POST_ROUTES[0]);
}
