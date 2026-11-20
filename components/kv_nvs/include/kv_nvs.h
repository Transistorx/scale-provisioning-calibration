#pragma once
#include "kv.h"

kv_t kv_nvs_open(const char *ns);
void kv_nvs_close(kv_t *kv);
