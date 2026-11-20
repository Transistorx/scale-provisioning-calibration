#include <string.h>
#include "esp_http_server.h"
#include "esp_log.h"
#include "scale_task.h"
#include "prov_cal.h"
#include "prov_internal.h"

#define BODY_MAX 512
#define WEIGHT_JSON_MAX 640
#define CSRF_HEADER "X-Recy"
#define ERR_MAX 160

static const char *TAG = "prov_api";

static esp_err_t send_json(httpd_req_t *req, const char *status, const char *body)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t send_error(httpd_req_t *req, const char *status, const char *msg)
{
    char buf[ERR_MAX + 40];
    if (prov_json_error(buf, sizeof(buf), msg) == 0) {
        strcpy(buf, "{\"error\":\"error\"}");
    }
    return send_json(req, status, buf);
}

static esp_err_t h_weight(httpd_req_t *req)
{
    prov_job_t job;
    prov_pending_t pending;
    scale_reading_t r;
    memset(&r, 0, sizeof(r));
    bool have = scale_task_latest(&r, NULL);
    prov_cal_worker_job(&job, &pending);
    prov_weight_view_t v = {
        .have_reading = have,
        .status = r.status,
        .null_weight = r.null_weight,
        .kg = r.kg,
        .stable = r.stable,
        .noise_g = prov_cal_worker_noise_g(),
        .state = job.state,
        .progress = job.progress,
        .msg = job.msg,
        .live_valid = job.running && job.live_valid,
        .live_kg = job.live_kg,
        .pending_valid = pending.set,
        .pending_kg = pending.kg,
    };
    char buf[WEIGHT_JSON_MAX];
    if (prov_json_weight(buf, sizeof(buf), &v) == 0) {
        return send_error(req, "500 Internal Server Error", "response too large");
    }
    return send_json(req, "200 OK", buf);
}

static esp_err_t h_cal(httpd_req_t *req)
{
    char buf[PROV_CAL_JSON_MAX];
    cal_t c;
    cal_quality_t q;
    if (scale_task_cal_copy(&c) != ESP_OK) {
        return send_error(req, "503 Service Unavailable", "calibration not available");
    }
    cal_quality(&c, &q);
    float suggest = c.npoints < CAL_MAX_POINTS ? cal_suggest_next_kg(&c) : 0.0f;
    if (prov_json_cal(buf, sizeof(buf), &c, &q, suggest, prov_cal_worker_noise_counts_last()) == 0) {
        return send_error(req, "500 Internal Server Error", "response too large");
    }
    return send_json(req, "200 OK", buf);
}

bool prov_csrf_ok(httpd_req_t *req)
{
    char v[4];
    size_t n = httpd_req_get_hdr_value_len(req, CSRF_HEADER);
    if (n == 0 || n >= sizeof(v)) {
        return false;
    }
    if (httpd_req_get_hdr_value_str(req, CSRF_HEADER, v, sizeof(v)) != ESP_OK) {
        return false;
    }
    return prov_csrf_header_ok(v);
}

static esp_err_t post_job(httpd_req_t *req, prov_job_kind_t kind)
{
    char body[BODY_MAX + 1];
    char err[ERR_MAX];
    char reply[64];
    float kg = 0.0f;
    bool confirm = false;
    size_t total = 0;

    body[0] = '\0';
    if (!prov_csrf_ok(req)) {
        return send_error(req, "403 Forbidden", "missing request header");
    }
    if (req->content_len > BODY_MAX) {
        return send_error(req, "413 Payload Too Large", "request too large");
    }
    while (total < req->content_len) {
        int r = httpd_req_recv(req, body + total, req->content_len - total);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            return send_error(req, "408 Request Timeout", "request timeout");
        }
        if (r <= 0) {
            return ESP_FAIL;
        }
        total += (size_t)r;
    }
    body[total] = '\0';
    if (!prov_validate_request(kind, body, &kg, &confirm, err, sizeof(err))) {
        return send_error(req, "400 Bad Request", err);
    }
    int code = prov_cal_worker_submit(kind, kg, confirm, reply, sizeof(reply));
    if (code == 202) {
        ESP_LOGI(TAG, "job %d started", (int)kind);
        return send_json(req, "202 Accepted", reply);
    }
    if (code == 400) {
        return send_json(req, "400 Bad Request", reply);
    }
    if (code == 503) {
        return send_json(req, "503 Service Unavailable", reply);
    }
    return send_json(req, "409 Conflict", reply);
}

static esp_err_t h_tare(httpd_req_t *req)
{
    return post_job(req, PJK_TARE);
}

static esp_err_t h_calibrate(httpd_req_t *req)
{
    return post_job(req, PJK_CALIBRATE);
}

static esp_err_t h_verify(httpd_req_t *req)
{
    return post_job(req, PJK_VERIFY);
}

static esp_err_t h_restore(httpd_req_t *req)
{
    return post_job(req, PJK_RESTORE);
}

static esp_err_t h_reset(httpd_req_t *req)
{
    return post_job(req, PJK_RESET);
}

static const httpd_uri_t URI_WEIGHT = {.uri = "/api/weight", .method = HTTP_GET, .handler = h_weight};
static const httpd_uri_t URI_CAL = {.uri = "/api/cal", .method = HTTP_GET, .handler = h_cal};

typedef esp_err_t (*post_handler_t)(httpd_req_t *req);

static post_handler_t post_handler_for(prov_job_kind_t kind)
{
    switch (kind) {
    case PJK_TARE:
        return h_tare;
    case PJK_CALIBRATE:
        return h_calibrate;
    case PJK_VERIFY:
        return h_verify;
    case PJK_RESTORE:
        return h_restore;
    case PJK_RESET:
        return h_reset;
    default:
        return NULL;
    }
}

esp_err_t prov_cal_register(httpd_handle_t server)
{
    const httpd_uri_t *gets[] = {&URI_WEIGHT, &URI_CAL};
    for (size_t i = 0; i < sizeof(gets) / sizeof(gets[0]); i++) {
        esp_err_t e = httpd_register_uri_handler(server, gets[i]);
        if (e != ESP_OK) {
            return e;
        }
    }
    for (size_t i = 0; i < prov_post_route_count(); i++) {
        const prov_post_route_t *r = &PROV_POST_ROUTES[i];
        httpd_uri_t u = {.uri = r->path, .method = HTTP_POST, .handler = post_handler_for(r->kind)};
        if (!u.handler) {
            return ESP_ERR_INVALID_STATE;
        }
        esp_err_t e = httpd_register_uri_handler(server, &u);
        if (e != ESP_OK) {
            return e;
        }
    }
    return ESP_OK;
}
