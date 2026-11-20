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
