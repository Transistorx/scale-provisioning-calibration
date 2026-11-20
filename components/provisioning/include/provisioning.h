#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "prov_forms.h"

#define PROV_AP_IP "192.168.4.1"
#define PROV_TIMEOUT_KEY "prov_timeout"

esp_err_t provisioning_run(const char *ap_ssid, uint32_t timeout_ms);
void provisioning_make_ap_ssid(char *out, size_t cap);
