#include "cal_legacy.h"
#include <math.h>
#include <string.h>

#define LEG_MAGIC 0x52435931u
#define LEG_VERSION 1u
#define LEG_MAX_POINTS 8
#define LEG_POINT_SIZE 8u
#define LEG_MIN_FACTOR 0.000001f
#define LEG_MIN_TRIM 0.5f
#define LEG_MAX_TRIM 1.5f
#define LEG_MAX_KG 10.0f
#define LEG_HANZ_FACTOR 183257.0f
#define LEG_SD_FLOOR 1000.0f
#define LEG_SD_FRACTION 0.05f

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float rdf(const uint8_t *p)
{
    uint32_t u = rd32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static uint32_t fnv1a(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

static bool factor_ok(float factor)
{
    return isfinite(factor) && factor > LEG_MIN_FACTOR;
}

static bool trim_ok(float trim)
{
    return isfinite(trim) && trim >= LEG_MIN_TRIM && trim <= LEG_MAX_TRIM;
}

static void read_points(const uint8_t *p, int n, int32_t *counts, float *kg)
{
    for (int i = 0; i < n; i++) {
        counts[i] = (int32_t)rd32(p + (size_t)i * LEG_POINT_SIZE);
        kg[i] = rdf(p + (size_t)i * LEG_POINT_SIZE + 4);
    }
}

static bool table_ok(int n, const int32_t *counts, const float *kg)
{
    if (counts[0] != 0 || kg[0] != 0.0f) {
        return false;
    }
    for (int i = 1; i < n; i++) {
        if (!isfinite(kg[i]) || !(kg[i] > kg[i - 1]) || kg[i] > LEG_MAX_KG || counts[i] <= counts[i - 1]) {
            return false;
        }
    }
    return true;
}

static bool build(bool neg, float factor, float trim, int n, const int32_t *counts, const float *kg, cal_t *out)
{
    cal_t w;
    cal_init_default(&w);
    w.default_factor = trim / factor;
    if (!isfinite(w.default_factor) || !(w.default_factor > 0.0f)) {
        return false;
    }
    w.polarity_neg = neg ? 1 : 0;
    for (int i = 1; i < n; i++) {
        float c = (float)counts[i] / trim;
        cal_test_t t;
        memset(&t, 0, sizeof(t));
        t.counts = neg ? -c : c;
        float sd = c * LEG_SD_FRACTION;
        sd = sd > LEG_SD_FLOOR ? sd : LEG_SD_FLOOR;
        t.sd = sd < c ? sd : c;
        t.n = 1;
        if (cal_add_test(&w, kg[i], t, false) != CAL_OK) {
            return false;
        }
        if (w.npoints != i) {
            return false;
        }
    }
    if (w.npoints > 0) {
        w.model = CAL_MODEL_PIECEWISE;
    }
    w.imported_unverified = 1;
    *out = w;
    return true;
}

bool cal_legacy_from_combo(const uint8_t *blob, size_t len, cal_t *out)
{
    if (!blob || !out || len != CAL_LEGACY_COMBO_SIZE) {
        return false;
    }
    if (rd32(blob) != LEG_MAGIC || rd32(blob + 4) != LEG_VERSION) {
        return false;
    }
    if (rd32(blob + CAL_LEGACY_COMBO_SIZE - 4) != fnv1a(blob, CAL_LEGACY_COMBO_SIZE - 4)) {
        return false;
    }
    uint32_t count = rd32(blob + 8);
    int32_t polarity = (int32_t)rd32(blob + 12);
    float factor = rdf(blob + 16);
    float trim = rdf(blob + 20);
    if (count < 1 || count > LEG_MAX_POINTS || (polarity != 1 && polarity != -1) || !factor_ok(factor) ||
        !trim_ok(trim)) {
        return false;
    }
    int32_t counts[LEG_MAX_POINTS];
    float kg[LEG_MAX_POINTS];
    read_points(blob + 24, (int)count, counts, kg);
    if (!table_ok((int)count, counts, kg)) {
        return false;
    }
    return build(polarity < 0, factor, trim, (int)count, counts, kg, out);
}

bool cal_legacy_from_factor(float signed_factor, cal_t *out)
{
    if (!out) {
        return false;
    }
    float factor = fabsf(signed_factor);
    if (!factor_ok(factor)) {
        return false;
    }
    int32_t counts[1] = {0};
    float kg[1] = {0.0f};
    return build(signed_factor < 0.0f, factor, 1.0f, 1, counts, kg, out);
}

bool cal_legacy_from_hanz(int n, const uint8_t *pts, size_t pts_len, float trim, cal_t *out)
{
    if (!pts || !out || n < 2 || n > LEG_MAX_POINTS || pts_len != (size_t)n * LEG_POINT_SIZE || !trim_ok(trim)) {
        return false;
    }
    int32_t counts[LEG_MAX_POINTS];
    float kg[LEG_MAX_POINTS];
    read_points(pts, n, counts, kg);
    if (!table_ok(n, counts, kg)) {
        return false;
    }
    return build(false, LEG_HANZ_FACTOR, trim, n, counts, kg, out);
}

static bool read_exact(const kv_t *kv, const char *key, void *buf, size_t want)
{
    size_t len = want;
    return kv->read(kv->ctx, key, buf, &len) == 0 && len == want;
}

static bool import_combo(const kv_t *kv, cal_t *out)
{
    uint8_t blob[CAL_LEGACY_COMBO_SIZE];
    return read_exact(kv, "config", blob, sizeof(blob)) && cal_legacy_from_combo(blob, sizeof(blob), out);
}

static bool import_factor(const kv_t *kv, cal_t *out)
{
    uint8_t raw[4];
    return read_exact(kv, "factor", raw, sizeof(raw)) && cal_legacy_from_factor(rdf(raw), out);
}

static bool import_hanz(const kv_t *kv, cal_t *out)
{
    uint8_t raw[4];
    if (!read_exact(kv, "n", raw, sizeof(raw))) {
        return false;
    }
    int32_t n = (int32_t)rd32(raw);
    if (n < 2 || n > LEG_MAX_POINTS) {
        return false;
    }
    uint8_t pts[LEG_MAX_POINTS * LEG_POINT_SIZE];
    size_t pts_len = (size_t)n * LEG_POINT_SIZE;
    if (!read_exact(kv, "pts", pts, pts_len)) {
        return false;
    }
    float trim = 1.0f;
    if (read_exact(kv, "trim", raw, sizeof(raw))) {
        trim = rdf(raw);
    }
    return cal_legacy_from_hanz((int)n, pts, pts_len, trim, out);
}

bool cal_legacy_import(const kv_t *legacy_kv_combo, const kv_t *legacy_kv_old, const kv_t *legacy_kv_hanz, cal_t *out)
{
    if (!out) {
        return false;
    }
    if (legacy_kv_combo && import_combo(legacy_kv_combo, out)) {
        return true;
    }
    if (legacy_kv_old && import_factor(legacy_kv_old, out)) {
        return true;
    }
    return legacy_kv_hanz && import_hanz(legacy_kv_hanz, out);
}
