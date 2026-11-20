#include <string.h>
#include "esp_http_server.h"
#include "esp_log.h"
#include "scale_task.h"
#include "prov_cal.h"
#include "prov_internal.h"

#define BODY_MAX 512
#define WEIGHT_JSON_MAX 640
#define CAL_JSON_MAX 1536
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
    scale_reading_t r;
    memset(&r, 0, sizeof(r));
    bool have = scale_task_latest(&r, NULL);
    prov_cal_worker_job(&job);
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
    };
    char buf[WEIGHT_JSON_MAX];
    if (prov_json_weight(buf, sizeof(buf), &v) == 0) {
        return send_error(req, "500 Internal Server Error", "response too large");
    }
    return send_json(req, "200 OK", buf);
}

static esp_err_t h_cal(httpd_req_t *req)
{
    char buf[CAL_JSON_MAX];
    if (prov_cal_worker_cal_json(buf, sizeof(buf)) == 0) {
        return send_error(req, "503 Service Unavailable", "calibration not available");
    }
    return send_json(req, "200 OK", buf);
}

static esp_err_t post_job(httpd_req_t *req, prov_job_kind_t kind)
{
    char body[BODY_MAX + 1];
    char err[ERR_MAX];
    char reply[48];
    float kg = 0.0f;
    bool confirm = false;
    size_t total = 0;

    body[0] = '\0';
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
    if (!prov_cal_worker_submit(kind, kg, confirm)) {
        prov_json_busy(reply, sizeof(reply));
        return send_json(req, "409 Conflict", reply);
    }
    ESP_LOGI(TAG, "job %d started", (int)kind);
    prov_json_started(reply, sizeof(reply));
    return send_json(req, "202 Accepted", reply);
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
static const httpd_uri_t URI_TARE = {.uri = "/api/tare", .method = HTTP_POST, .handler = h_tare};
static const httpd_uri_t URI_CALIBRATE = {.uri = "/api/calibrate", .method = HTTP_POST, .handler = h_calibrate};
static const httpd_uri_t URI_VERIFY = {.uri = "/api/verify", .method = HTTP_POST, .handler = h_verify};
static const httpd_uri_t URI_RESTORE = {.uri = "/api/restore", .method = HTTP_POST, .handler = h_restore};
static const httpd_uri_t URI_RESET = {.uri = "/api/reset", .method = HTTP_POST, .handler = h_reset};

esp_err_t prov_cal_register(httpd_handle_t server)
{
    const httpd_uri_t *routes[] = {&URI_WEIGHT, &URI_CAL, &URI_TARE, &URI_CALIBRATE, &URI_VERIFY, &URI_RESTORE, &URI_RESET};
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        esp_err_t e = httpd_register_uri_handler(server, routes[i]);
        if (e != ESP_OK) {
            return e;
        }
    }
    return ESP_OK;
}
