#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "kv.h"

#define WIFI_STORE_KEY_W1_SSID "w1_ssid"
#define WIFI_STORE_KEY_W1_PASS "w1_pass"
#define WIFI_STORE_KEY_W2_SSID "w2_ssid"
#define WIFI_STORE_KEY_W2_PASS "w2_pass"
#define WIFI_STORE_KEY_DEVICE_KEY "dev_key"

#define WIFI_STORE_SSID_MAX 32
#define WIFI_STORE_PASS_MAX 64
#define WIFI_STORE_DEVICE_KEY_MAX 128

typedef struct {
    char ssid[WIFI_STORE_SSID_MAX + 1];
    char pass[WIFI_STORE_PASS_MAX + 1];
} wifi_cred_t;

bool wifi_store_get(const kv_t *kv, int slot, wifi_cred_t *out);
int wifi_store_set_slot1(const kv_t *kv, const char *ssid, const char *pass);
int wifi_store_set_slot2(const kv_t *kv, const char *ssid, const char *pass);
int wifi_store_seed(const kv_t *kv, const char *ssid, const char *pass, const char *device_key);
bool wifi_store_get_device_key(const kv_t *kv, char *out, size_t cap);
int wifi_store_set_device_key(const kv_t *kv, const char *key);
