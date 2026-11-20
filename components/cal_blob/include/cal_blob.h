#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "cal_model.h"
#include "kv.h"

#define CAL_BLOB_MAGIC 0x424C4143u
#define CAL_BLOB_VERSION 1u
#define CAL_BLOB_HEADER_SIZE 8u
#define CAL_BLOB_TEST_SIZE 14u
#define CAL_BLOB_POINT_SIZE (5u + CAL_TESTS_PER_POINT * CAL_BLOB_TEST_SIZE)
#define CAL_BLOB_PAYLOAD_SIZE (12u + CAL_MAX_POINTS * CAL_BLOB_POINT_SIZE + 12u)
#define CAL_BLOB_SIZE (CAL_BLOB_HEADER_SIZE + CAL_BLOB_PAYLOAD_SIZE + 4u)
#define CAL_BLOB_NVS_LIMIT 1984u

typedef enum { CAL_SRC_SLOT_A, CAL_SRC_SLOT_B, CAL_SRC_DEFAULT } cal_src_t;

uint32_t cal_blob_crc32(const uint8_t *data, size_t len);
size_t cal_blob_encode(const cal_t *c, uint8_t *out, size_t cap);
bool cal_blob_decode(const uint8_t *in, size_t len, cal_t *out);

int cal_store_save(const kv_t *kv, cal_t *c);
cal_src_t cal_store_load(const kv_t *kv, cal_t *c);
bool cal_store_restore_previous(const kv_t *kv, cal_t *c);

/*
 * True only when both calibration slots definitively do not exist: every slot read returned
 * KV_NOT_FOUND. A read error, a present but unreadable or corrupt slot, and any other failure
 * return false. cal_store_load maps all of these to CAL_SRC_DEFAULT; callers that must not
 * overwrite a real calibration (the legacy import) use this to tell empty from unreadable.
 */
bool cal_store_both_absent(const kv_t *kv);

/*
 * Worst-case stack per call, excluding the caller's own cal_t and kv backend.
 * B = CAL_BLOB_SIZE = 1196 bytes, C = sizeof(cal_t) = 1372 bytes, F = frame
 * and register spill allowance, taken as 256 bytes in total for the call chain.
 * cal_blob_crc32, cal_blob_encode:   F                = about 0.3 KB
 * cal_blob_decode:                   C + F            = 1628 B, about 1.7 KB (temporary cal_t)
 * cal_store_load:                    B + F            = 1452 B, about 1.5 KB (decodes into *c)
 * cal_store_save:   max(C + B, B) + F = 2568 + 256    = 2824 B, about 2.8 KB
 * cal_store_restore_previous:        C + B + F        = 2568 + 256 = 2824 B, about 2.8 KB
 * Size a task that calls the store for at least 4 KB plus its own frames and the kv backend.
 */
