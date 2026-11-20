#include <string.h>
#include "esp_log.h"
#include "nvs.h"
#include "legacy_kv.h"
#include "legacy_pack.h"

#define LEGACY_I32_KEY "n"

static const char *TAG = "legacy_kv";

static int map_err(esp_err_t e, const char *ns, const char *key)
{
    if (e == ESP_ERR_NVS_NOT_FOUND) {
        return LEGACY_KV_NOT_FOUND;
    }
    ESP_LOGW(TAG, "%s/%s: %s", ns, key, esp_err_to_name(e));
    return LEGACY_KV_IO;
}

static int legacy_read(void *ctx, const char *key, void *buf, size_t *len)
{
    const legacy_kv_ctx_t *c = ctx;
    if (!c || !key || !len) {
        return LEGACY_KV_IO;
    }
    nvs_handle_t h;
    esp_err_t e = nvs_open(c->ns, NVS_READONLY, &h);
    if (e != ESP_OK) {
        return map_err(e, c->ns, key);
    }
    int rc;
    if (strcmp(key, LEGACY_I32_KEY) == 0) {
        int32_t v = 0;
        e = nvs_get_i32(h, key, &v);
        if (e != ESP_OK) {
            rc = map_err(e, c->ns, key);
        } else if (!buf || *len < 4) {
            *len = 4;
            rc = LEGACY_KV_TOO_SMALL;
        } else {
            legacy_pack_i32_le(v, buf);
            *len = 4;
            rc = 0;
        }
    } else {
        size_t need = 0;
        e = nvs_get_blob(h, key, NULL, &need);
        if (e != ESP_OK) {
            rc = map_err(e, c->ns, key);
        } else if (!buf || *len < need) {
            *len = need;
            rc = LEGACY_KV_TOO_SMALL;
        } else {
            e = nvs_get_blob(h, key, buf, &need);
            if (e != ESP_OK) {
                rc = map_err(e, c->ns, key);
            } else {
                *len = need;
                rc = 0;
            }
        }
    }
    nvs_close(h);
    return rc;
}

static int legacy_write(void *ctx, const char *key, const void *buf, size_t len)
{
    (void)ctx;
    (void)key;
    (void)buf;
    (void)len;
    return LEGACY_KV_IO;
}

kv_t legacy_kv_open(legacy_kv_ctx_t *ctx, const char *ns)
{
    strncpy(ctx->ns, ns, LEGACY_NS_MAX - 1);
    ctx->ns[LEGACY_NS_MAX - 1] = '\0';
    kv_t kv = {.read = legacy_read, .write = legacy_write, .ctx = ctx};
    return kv;
}
