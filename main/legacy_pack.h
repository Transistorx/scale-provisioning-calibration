#pragma once
#include <stdint.h>

#define LEGACY_KV_NOT_FOUND (-1)
#define LEGACY_KV_TOO_SMALL (-2)
#define LEGACY_KV_IO (-3)

static inline void legacy_pack_i32_le(int32_t v, uint8_t out[4])
{
    uint32_t u = (uint32_t)v;
    out[0] = (uint8_t)(u & 0xFFu);
    out[1] = (uint8_t)((u >> 8) & 0xFFu);
    out[2] = (uint8_t)((u >> 16) & 0xFFu);
    out[3] = (uint8_t)((u >> 24) & 0xFFu);
}
