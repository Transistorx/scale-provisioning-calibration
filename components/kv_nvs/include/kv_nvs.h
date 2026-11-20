#pragma once
#include "kv.h"

#define KV_NVS_MAX_HANDLES 8

/*
 * Opens a namespace read-write. At most KV_NVS_MAX_HANDLES handles are open at once; when none is
 * free or nvs_open fails, a dead kv (ctx NULL, read and write return a negative error) is returned
 * and the handle table is left unchanged. Open and close are safe from several tasks. Close handles
 * that are no longer needed: the scale task keeps one for its lifetime.
 */

kv_t kv_nvs_open(const char *ns);
void kv_nvs_close(kv_t *kv);
