#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "scale_core.h"

#define NET_DEVICE_ID "scale-01"
#define NET_SERVER_URL "https://recyconnect-capstone-2.onrender.com/api/scale/reading"
#define NET_SEND_MS 1000u
#define NET_MIN_VALID_EPOCH 1704067200

int net_build_payload(char *out, size_t cap, const char *device_id, sensor_status_t st, float kg, bool kg_valid);
uint32_t net_next_interval_ms(int http_code, long retry_after_s);

esp_err_t net_client_start(void);
void net_client_set_posting(bool on);
bool net_client_connected_slot(int *slot);
bool net_client_wait_connected(uint32_t timeout_ms);
void net_client_pause_for_provisioning(void);
