#pragma once
#include "kv.h"

#define LEGACY_NS_COMBO "recy-combo"
#define LEGACY_NS_OLD "recy-scale"
#define LEGACY_NS_HANZ "recy_scale"
#define LEGACY_NS_MAX 16

typedef struct {
    char ns[LEGACY_NS_MAX];
} legacy_kv_ctx_t;

kv_t legacy_kv_open(legacy_kv_ctx_t *ctx, const char *ns);
