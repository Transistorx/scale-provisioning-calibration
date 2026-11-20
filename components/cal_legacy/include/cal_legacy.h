#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "cal_model.h"
#include "kv.h"

/*
 * Import of the calibration saved by the old Arduino sketch. All integers and
 * floats are little-endian, as dumped by the ESP32.
 *
 * Combined blob (kv key "config", exactly CAL_LEGACY_COMBO_SIZE = 92 bytes):
 *   u32 magic 0x52435931, u32 version 1, u32 count 1..8, i32 polarity -1 or 1,
 *   f32 factor (counts per kg, > 0.000001), f32 trim 0.5..1.5,
 *   8 x { i32 counts, f32 kg } (point 0 is (0,0); counts and kg strictly
 *   increasing after it; kg <= 10), u32 FNV-1a checksum (init 2166136261,
 *   prime 16777619) over the 88 bytes before it.
 * Old single factor (kv key "factor", 4 bytes): f32 signed counts per kg;
 *   sign gives polarity, magnitude must be finite and > 0.000001.
 * Hanz table: kv key "n" (4 bytes, i32 count 2..8), kv key "pts" (n * 8 bytes,
 *   n x { i32 counts, f32 kg } starting with (0,0)), kv key "trim" (4 bytes,
 *   f32 0.5..1.5, taken as 1.0 when absent). The table has no factor; the old
 *   fallback 183257 counts per kg is used as the default.
 *
 * Every success: *out is rebuilt from cal_init_default, imported_unverified = 1,
 * polarity_neg from the legacy sign, one test (n = 1, sd = 1 count at most) per
 * non-zero legacy point, model piecewise to match the old interpolation. Legacy
 * trim is folded in by dividing each point's counts by trim, and default_factor
 * (kg per count) is trim / factor. On failure *out is left untouched.
 * cal_legacy_import tries combo, then factor, then hanz; any kv may be NULL.
 */
#define CAL_LEGACY_COMBO_SIZE 92u

bool cal_legacy_from_combo(const uint8_t *blob, size_t len, cal_t *out);
bool cal_legacy_from_factor(float signed_factor, cal_t *out);
bool cal_legacy_from_hanz(int n, const uint8_t *pts, size_t pts_len, float trim, cal_t *out);
bool cal_legacy_import(const kv_t *legacy_kv_combo, const kv_t *legacy_kv_old, const kv_t *legacy_kv_hanz, cal_t *out);
