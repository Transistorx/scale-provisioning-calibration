#include <stddef.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "kv_nvs.h"

#define KV_ERR_NOT_FOUND -1
#define KV_ERR_TOO_SMALL -2
#define KV_ERR_IO -3
#define KV_ERR_NO_HANDLE -4

typedef struct {
    nvs_handle_t h;
    bool used;
} kv_nvs_slot_t;

static const char *TAG = "kv_nvs";
static kv_nvs_slot_t s_slots[KV_NVS_MAX_HANDLES];
static portMUX_TYPE s_table_lock = portMUX_INITIALIZER_UNLOCKED;

static int nvs_read(void *ctx, const char *key, void *buf, size_t *len)
{
    kv_nvs_slot_t *s = ctx;
    if (!s || !s->used || !key || !len) {
        return KV_ERR_NO_HANDLE;
    }
    size_t need = 0;
    esp_err_t e = nvs_get_blob(s->h, key, NULL, &need);
    if (e == ESP_ERR_NVS_NOT_FOUND) {
        return KV_ERR_NOT_FOUND;
    }
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "get_blob size failed: %s", esp_err_to_name(e));
        return KV_ERR_IO;
    }
    if (!buf || *len < need) {
        *len = need;
        return KV_ERR_TOO_SMALL;
    }
    e = nvs_get_blob(s->h, key, buf, &need);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "get_blob failed: %s", esp_err_to_name(e));
        return KV_ERR_IO;
    }
    *len = need;
    return 0;
}

static int nvs_write(void *ctx, const char *key, const void *buf, size_t len)
{
    kv_nvs_slot_t *s = ctx;
    if (!s || !s->used || !key || (!buf && len)) {
        return KV_ERR_NO_HANDLE;
    }
    esp_err_t e = nvs_set_blob(s->h, key, buf, len);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "set_blob failed: %s", esp_err_to_name(e));
        return KV_ERR_IO;
    }
    e = nvs_commit(s->h);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "commit failed: %s", esp_err_to_name(e));
        return KV_ERR_IO;
    }
    return 0;
}

static int dead_read(void *ctx, const char *key, void *buf, size_t *len)
{
    (void)ctx;
    (void)key;
    (void)buf;
    (void)len;
    return KV_ERR_NO_HANDLE;
}

static int dead_write(void *ctx, const char *key, const void *buf, size_t len)
{
    (void)ctx;
    (void)key;
    (void)buf;
    (void)len;
    return KV_ERR_NO_HANDLE;
}

kv_t kv_nvs_open(const char *ns)
{
    kv_t dead = {.read = dead_read, .write = dead_write, .ctx = NULL};
    if (!ns) {
        return dead;
    }
    kv_nvs_slot_t *slot = NULL;
    portENTER_CRITICAL(&s_table_lock);
    for (int i = 0; i < KV_NVS_MAX_HANDLES; i++) {
        if (!s_slots[i].used) {
            slot = &s_slots[i];
            slot->used = true;
            break;
        }
    }
    portEXIT_CRITICAL(&s_table_lock);
    if (!slot) {
        ESP_LOGE(TAG, "no free handle slot");
        return dead;
    }
    esp_err_t e = nvs_open(ns, NVS_READWRITE, &slot->h);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open(%s) failed: %s", ns, esp_err_to_name(e));
        portENTER_CRITICAL(&s_table_lock);
        slot->used = false;
        portEXIT_CRITICAL(&s_table_lock);
        return dead;
    }
    kv_t kv = {.read = nvs_read, .write = nvs_write, .ctx = slot};
    return kv;
}

void kv_nvs_close(kv_t *kv)
{
    if (!kv || !kv->ctx) {
        return;
    }
    kv_nvs_slot_t *s = kv->ctx;
    if (s->used) {
        nvs_close(s->h);
        portENTER_CRITICAL(&s_table_lock);
        s->used = false;
        portEXIT_CRITICAL(&s_table_lock);
    }
    kv->ctx = NULL;
    kv->read = dead_read;
    kv->write = dead_write;
}
