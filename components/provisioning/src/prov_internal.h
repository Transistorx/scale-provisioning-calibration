#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_http_server.h"

#define PROV_MAX_APS 20

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool open;
} prov_ap_t;

typedef struct {
    const char *ap_ssid;
    const char *device_id;
    const char *mac;
    const char *slot1;
    const char *slot2;
    const prov_ap_t *aps;
    size_t n_aps;
} prov_page_data_t;

esp_err_t prov_page_send(httpd_req_t *req, const prov_page_data_t *d);
esp_err_t prov_page_send_saved(httpd_req_t *req);

#include "prov_cal.h"

esp_err_t prov_cal_register(httpd_handle_t server);
int prov_cal_worker_submit(prov_job_kind_t kind, float kg, bool confirm, char *reply, size_t cap);
void prov_cal_worker_job(prov_job_t *out, prov_pending_t *pending);
float prov_cal_worker_noise_counts_last(void);
float prov_cal_worker_noise_g(void);
bool prov_csrf_ok(httpd_req_t *req);
