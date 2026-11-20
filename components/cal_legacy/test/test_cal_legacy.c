#include <math.h>
#include <string.h>
#include "unity.h"
#include "cal_legacy.h"
#include "cal_blob.h"

#define LEG_MAGIC 0x52435931u
#define LEG_PT 8u

static const uint8_t k_golden[CAL_LEGACY_COMBO_SIZE] = {
    0x31, 0x59, 0x43, 0x52, 0x01, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x50, 0x43, 0x48, 0x00, 0x00, 0xA0, 0x3F,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xA0, 0x86, 0x01, 0x00, 0x00, 0x00, 0x00, 0x3F,
    0x80, 0x1A, 0x06, 0x00, 0x00, 0x00, 0x00, 0x40,
    0x40, 0x42, 0x0F, 0x00, 0x00, 0x00, 0xA0, 0x40,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x63, 0x4C, 0x4A, 0x52,
};

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void putf(uint8_t *p, float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    put32(p, u);
}

static uint32_t fnv(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ p[i]) * 16777619u;
    }
    return h;
}

static void seal(uint8_t *b)
{
    put32(b + CAL_LEGACY_COMBO_SIZE - 4, fnv(b, CAL_LEGACY_COMBO_SIZE - 4));
}

static void build_combo(uint8_t *b, int32_t polarity, float factor, float trim, uint32_t count,
                        const int32_t *counts, const float *kg)
{
    memset(b, 0, CAL_LEGACY_COMBO_SIZE);
    put32(b, LEG_MAGIC);
    put32(b + 4, 1);
    put32(b + 8, count);
    put32(b + 12, (uint32_t)polarity);
    putf(b + 16, factor);
    putf(b + 20, trim);
    for (uint32_t i = 0; i < count && i < 8; i++) {
        put32(b + 24 + i * LEG_PT, (uint32_t)counts[i]);
        putf(b + 28 + i * LEG_PT, kg[i]);
    }
    seal(b);
}

static void assert_cal_valid_via_blob(const cal_t *c)
{
    static uint8_t buf[CAL_BLOB_SIZE];
    static cal_t back;
    TEST_ASSERT_EQUAL_UINT32(CAL_BLOB_SIZE, cal_blob_encode(c, buf, sizeof(buf)));
    TEST_ASSERT_TRUE(cal_blob_decode(buf, sizeof(buf), &back));
    TEST_ASSERT_EQUAL_UINT8(c->npoints, back.npoints);
    TEST_ASSERT_EQUAL_UINT8(1, back.imported_unverified);
}

static cal_t c;
static cal_t before;
static kv_ram_t ram;

static const int32_t k_counts[4] = {0, 100000, 400000, 1000000};
static const float k_kg[4] = {0.0f, 0.5f, 2.0f, 5.0f};

TEST_CASE("test_golden_image_checksum_matches_independent_fnv", "[cal_legacy]")
{
    TEST_ASSERT_EQUAL_HEX32(0x524A4C63u, fnv(k_golden, CAL_LEGACY_COMBO_SIZE - 4));
    uint8_t b[CAL_LEGACY_COMBO_SIZE];
    build_combo(b, 1, 200000.0f, 1.25f, 4, k_counts, k_kg);
    TEST_ASSERT_EQUAL_MEMORY(k_golden, b, CAL_LEGACY_COMBO_SIZE);
}

TEST_CASE("test_combo_valid_blob_imports_points_and_trim", "[cal_legacy]")
{
    memset(&c, 0xAA, sizeof(c));
    TEST_ASSERT_TRUE(cal_legacy_from_combo(k_golden, sizeof(k_golden), &c));
    TEST_ASSERT_EQUAL_UINT8(3, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(1, c.imported_unverified);
    TEST_ASSERT_EQUAL_UINT8(0, c.polarity_neg);
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_EQUAL_FLOAT(k_kg[i + 1], c.points[i].kg);
        TEST_ASSERT_EQUAL_UINT8(1, c.points[i].ntests);
        TEST_ASSERT_EQUAL_UINT16(1, c.points[i].tests[0].n);
        TEST_ASSERT_TRUE(c.points[i].tests[0].sd > 0.0f);
        TEST_ASSERT_FLOAT_WITHIN(1e-6f * (float)k_counts[i + 1], (float)k_counts[i + 1] / 1.25f, cal_point_counts(&c.points[i]));
    }
    TEST_ASSERT_FLOAT_WITHIN(1e-9f, 1.25f / 200000.0f, c.default_factor);
    const int32_t probe[] = {50000, 100000, 250000, 400000, 700000, 1000000, 1500000};
    for (size_t i = 0; i < sizeof(probe) / sizeof(probe[0]); i++) {
        float legacy = ((float)probe[i] / 200000.0f) * 1.25f;
        float got = cal_counts_to_kg(&c, (float)probe[i]);
        TEST_ASSERT_FLOAT_WITHIN(legacy * 2e-4f, legacy, got);
    }
    assert_cal_valid_via_blob(&c);
}

TEST_CASE("test_combo_polarity_minus_one_and_positive", "[cal_legacy]")
{
    uint8_t b[CAL_LEGACY_COMBO_SIZE];
    build_combo(b, -1, 200000.0f, 1.0f, 2, k_counts, k_kg);
    TEST_ASSERT_TRUE(cal_legacy_from_combo(b, sizeof(b), &c));
    TEST_ASSERT_EQUAL_UINT8(1, c.polarity_neg);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.25f, cal_counts_to_kg(&c, -50000.0f));
    build_combo(b, -1, 200000.0f, 1.25f, 2, k_counts, k_kg);
    TEST_ASSERT_TRUE(cal_legacy_from_combo(b, sizeof(b), &c));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.3125f, cal_counts_to_kg(&c, -50000.0f));
    build_combo(b, 1, 200000.0f, 1.0f, 2, k_counts, k_kg);
    TEST_ASSERT_TRUE(cal_legacy_from_combo(b, sizeof(b), &c));
    TEST_ASSERT_EQUAL_UINT8(0, c.polarity_neg);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.25f, cal_counts_to_kg(&c, 50000.0f));
}

TEST_CASE("test_combo_bad_checksum_rejected", "[cal_legacy]")
{
    uint8_t b[CAL_LEGACY_COMBO_SIZE];
    memcpy(b, k_golden, sizeof(b));
    b[40] ^= 0x01;
    cal_init_default(&c);
    before = c;
    TEST_ASSERT_FALSE(cal_legacy_from_combo(b, sizeof(b), &c));
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(c));
}

TEST_CASE("test_combo_wrong_magic_rejected", "[cal_legacy]")
{
    uint8_t b[CAL_LEGACY_COMBO_SIZE];
    memcpy(b, k_golden, sizeof(b));
    put32(b, 0x52435932u);
    seal(b);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(b, sizeof(b), &c));
    memcpy(b, k_golden, sizeof(b));
    put32(b + 4, 2);
    seal(b);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(b, sizeof(b), &c));
}

TEST_CASE("test_combo_bad_length_and_fields_rejected", "[cal_legacy]")
{
    uint8_t b[CAL_LEGACY_COMBO_SIZE + 4];
    TEST_ASSERT_FALSE(cal_legacy_from_combo(k_golden, sizeof(k_golden) - 1, &c));
    memcpy(b, k_golden, sizeof(k_golden));
    memset(b + sizeof(k_golden), 0, 4);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(b, sizeof(k_golden) + 4, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_combo(NULL, sizeof(k_golden), &c));

    uint8_t g[CAL_LEGACY_COMBO_SIZE];
    build_combo(g, 0, 200000.0f, 1.0f, 2, k_counts, k_kg);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    build_combo(g, 1, 200000.0f, 1.6f, 2, k_counts, k_kg);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    build_combo(g, 1, 200000.0f, 0.4f, 2, k_counts, k_kg);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    build_combo(g, 1, NAN, 1.0f, 2, k_counts, k_kg);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    build_combo(g, 1, 0.0f, 1.0f, 2, k_counts, k_kg);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    build_combo(g, 1, 200000.0f, 1.0f, 9, k_counts, k_kg);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    build_combo(g, 1, 200000.0f, 1.0f, 0, k_counts, k_kg);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    const int32_t c_bad[3] = {0, 400000, 100000};
    const float k_ok[3] = {0.0f, 2.0f, 5.0f};
    build_combo(g, 1, 200000.0f, 1.0f, 3, c_bad, k_ok);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    const int32_t c_ok[3] = {0, 100000, 400000};
    const float k_big[3] = {0.0f, 2.0f, 10.5f};
    build_combo(g, 1, 200000.0f, 1.0f, 3, c_ok, k_big);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    const int32_t c_nz[3] = {5, 100000, 400000};
    const float k_nz[3] = {0.0f, 2.0f, 5.0f};
    build_combo(g, 1, 200000.0f, 1.0f, 3, c_nz, k_nz);
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
}

TEST_CASE("test_combo_single_point_becomes_factor_only", "[cal_legacy]")
{
    uint8_t b[CAL_LEGACY_COMBO_SIZE];
    build_combo(b, -1, 200000.0f, 1.0f, 1, k_counts, k_kg);
    TEST_ASSERT_TRUE(cal_legacy_from_combo(b, sizeof(b), &c));
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(1, c.polarity_neg);
    TEST_ASSERT_EQUAL_UINT8(1, c.imported_unverified);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.0f, cal_counts_to_kg(&c, -200000.0f));
    assert_cal_valid_via_blob(&c);
}

TEST_CASE("test_factor_negative_sets_polarity", "[cal_legacy]")
{
    TEST_ASSERT_TRUE(cal_legacy_from_factor(-183257.0f, &c));
    TEST_ASSERT_EQUAL_UINT8(1, c.polarity_neg);
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(1, c.imported_unverified);
    TEST_ASSERT_FLOAT_WITHIN(1e-9f, 1.0f / 183257.0f, c.default_factor);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 2.0f, cal_counts_to_kg(&c, -366514.0f));
    TEST_ASSERT_TRUE(cal_legacy_from_factor(183257.0f, &c));
    TEST_ASSERT_EQUAL_UINT8(0, c.polarity_neg);
    assert_cal_valid_via_blob(&c);
}

TEST_CASE("test_factor_zero_nan_rejected", "[cal_legacy]")
{
    cal_init_default(&c);
    before = c;
    TEST_ASSERT_FALSE(cal_legacy_from_factor(0.0f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_factor(0.0000005f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_factor(NAN, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_factor(INFINITY, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_factor(-INFINITY, &c));
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(c));
}

TEST_CASE("test_hanz_two_points_with_trim", "[cal_legacy]")
{
    uint8_t pts[16];
    memset(pts, 0, sizeof(pts));
    put32(pts + 8, 183257u);
    putf(pts + 12, 1.0f);
    TEST_ASSERT_TRUE(cal_legacy_from_hanz(2, pts, sizeof(pts), 1.2f, &c));
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(1, c.imported_unverified);
    TEST_ASSERT_EQUAL_UINT8(0, c.polarity_neg);
    TEST_ASSERT_FLOAT_WITHIN(1e-9f, 1.2f / 183257.0f, c.default_factor);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.2f, cal_counts_to_kg(&c, 183257.0f));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.6f, cal_counts_to_kg(&c, 91628.5f));
    TEST_ASSERT_FLOAT_WITHIN(2e-4f, 2.4f, cal_counts_to_kg(&c, 366514.0f));
    assert_cal_valid_via_blob(&c);
}

TEST_CASE("test_hanz_wrong_length_rejected", "[cal_legacy]")
{
    uint8_t pts[72];
    memset(pts, 0, sizeof(pts));
    put32(pts + 8, 100000u);
    putf(pts + 12, 1.0f);
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(2, pts, 15, 1.0f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(2, pts, 24, 1.0f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(1, pts, 8, 1.0f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(9, pts, 72, 1.0f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(2, NULL, 16, 1.0f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(2, pts, 16, 0.4f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(2, pts, 16, 1.6f, &c));
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(2, pts, 16, NAN, &c));
    put32(pts, 7u);
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(2, pts, 16, 1.0f, &c));
    put32(pts, 0u);
    putf(pts + 12, 11.0f);
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(2, pts, 16, 1.0f, &c));
}

TEST_CASE("test_import_order_prefers_combo", "[cal_legacy]")
{
    kv_t kv;
    kv_ram_init(&ram, &kv);
    int32_t n = 2;
    uint8_t pts[16] = {0};
    put32(pts + 8, 100000u);
    putf(pts + 12, 1.0f);
    TEST_ASSERT_FALSE(cal_legacy_import(&kv, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "n", &n, 4));
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "pts", pts, 16));
    TEST_ASSERT_TRUE(cal_legacy_import(&kv, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(0, c.polarity_neg);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.0f, cal_counts_to_kg(&c, 100000.0f));

    float f = -100000.0f;
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "factor", &f, 4));
    TEST_ASSERT_TRUE(cal_legacy_import(&kv, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(1, c.polarity_neg);
    TEST_ASSERT_FLOAT_WITHIN(1e-9f, 1.0f / 100000.0f, c.default_factor);

    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "config", k_golden, sizeof(k_golden)));
    TEST_ASSERT_TRUE(cal_legacy_import(&kv, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_UINT8(3, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(0, c.polarity_neg);

    TEST_ASSERT_TRUE(cal_legacy_import(NULL, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
    TEST_ASSERT_TRUE(cal_legacy_import(NULL, NULL, &kv, &c));
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
    TEST_ASSERT_FALSE(cal_legacy_import(NULL, NULL, NULL, &c));
}

TEST_CASE("test_import_falls_through_corrupt_combo_to_factor", "[cal_legacy]")
{
    kv_t kv;
    uint8_t bad[CAL_LEGACY_COMBO_SIZE];
    memcpy(bad, k_golden, sizeof(bad));
    bad[30] ^= 0x10;
    kv_ram_init(&ram, &kv);
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "config", bad, sizeof(bad)));
    TEST_ASSERT_FALSE(cal_legacy_import(&kv, &kv, &kv, &c));
    float f = 200000.0f;
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "factor", &f, 4));
    TEST_ASSERT_TRUE(cal_legacy_import(&kv, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(0, c.polarity_neg);
    TEST_ASSERT_EQUAL_UINT8(1, c.imported_unverified);
}

TEST_CASE("test_import_hanz_default_trim_when_absent", "[cal_legacy]")
{
    kv_t kv;
    kv_ram_init(&ram, &kv);
    int32_t n = 2;
    uint8_t pts[16] = {0};
    put32(pts + 8, 183257u);
    putf(pts + 12, 1.0f);
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "n", &n, 4));
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "pts", pts, 16));
    TEST_ASSERT_TRUE(cal_legacy_import(NULL, NULL, &kv, &c));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.0f, cal_counts_to_kg(&c, 183257.0f));
    float t = 1.25f;
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "trim", &t, 4));
    TEST_ASSERT_TRUE(cal_legacy_import(NULL, NULL, &kv, &c));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 1.25f, cal_counts_to_kg(&c, 183257.0f));
    t = 3.0f;
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "trim", &t, 4));
    TEST_ASSERT_FALSE(cal_legacy_import(NULL, NULL, &kv, &c));
}

TEST_CASE("test_near_equal_kg_points_rejected_combo_and_hanz", "[cal_legacy]")
{
    const int32_t cn[3] = {0, 100000, 100100};
    const float kn[3] = {0.0f, 0.5f, 0.5005f};
    uint8_t g[CAL_LEGACY_COMBO_SIZE];
    uint8_t pts[24];
    build_combo(g, 1, 200000.0f, 1.0f, 3, cn, kn);
    for (int i = 0; i < 3; i++) {
        put32(pts + i * 8, (uint32_t)cn[i]);
        putf(pts + i * 8 + 4, kn[i]);
    }
    cal_init_default(&c);
    before = c;
    TEST_ASSERT_FALSE(cal_legacy_from_combo(g, sizeof(g), &c));
    TEST_ASSERT_FALSE(cal_legacy_from_hanz(3, pts, sizeof(pts), 1.0f, &c));
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(c));

    kv_t kv;
    kv_ram_init(&ram, &kv);
    int32_t n = 3;
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "config", g, sizeof(g)));
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "n", &n, 4));
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "pts", pts, sizeof(pts)));
    TEST_ASSERT_FALSE(cal_legacy_import(&kv, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(c));

    float f = -150000.0f;
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "factor", &f, 4));
    TEST_ASSERT_TRUE(cal_legacy_import(&kv, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(1, c.polarity_neg);

    kv_ram_init(&ram, &kv);
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "config", g, sizeof(g)));
    build_combo(g, 1, 200000.0f, 1.0f, 2, k_counts, k_kg);
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "n", &n, 4));
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "pts", pts, sizeof(pts)));
    TEST_ASSERT_FALSE(cal_legacy_import(&kv, &kv, &kv, &c));
    int32_t n2 = 2;
    uint8_t ok[16] = {0};
    put32(ok + 8, 100000u);
    putf(ok + 12, 1.0f);
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "n", &n2, 4));
    TEST_ASSERT_EQUAL_INT(0, kv.write(kv.ctx, "pts", ok, sizeof(ok)));
    TEST_ASSERT_TRUE(cal_legacy_import(&kv, &kv, &kv, &c));
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
}

#define CURVE_TRIM_FOLD_TOL_KG 0.06f

static float legacy_reading(const int32_t *counts, const float *kg, int count, float trim, float x)
{
    int i = 1;
    while (i < count - 1 && x > (float)counts[i]) {
        i++;
    }
    float a_c = (float)counts[i - 1];
    float v = kg[i - 1] + (x - a_c) * (kg[i] - kg[i - 1]) / ((float)counts[i] - a_c);
    return v * trim;
}

TEST_CASE("test_curved_table_matches_legacy_interpolation_with_and_without_trim", "[cal_legacy]")
{
    const int32_t cn[5] = {0, 100000, 150000, 300000, 700000};
    const float kn[5] = {0.0f, 1.0f, 2.0f, 4.0f, 8.0f};
    const int32_t probe[] = {20000, 100000, 125000, 150000, 200000, 300000, 450000, 700000, 900000};
    uint8_t g[CAL_LEGACY_COMBO_SIZE];
    uint8_t pts[40];
    for (int i = 0; i < 5; i++) {
        put32(pts + i * 8, (uint32_t)cn[i]);
        putf(pts + i * 8 + 4, kn[i]);
    }
    float max_dev = 0.0f;
    for (int pass = 0; pass < 2; pass++) {
        float trim = pass == 0 ? 1.0f : 1.04f;
        build_combo(g, 1, 123456.0f, trim, 5, cn, kn);
        for (int src = 0; src < 2; src++) {
            TEST_ASSERT_TRUE(src == 0 ? cal_legacy_from_combo(g, sizeof(g), &c)
                                      : cal_legacy_from_hanz(5, pts, sizeof(pts), trim, &c));
            TEST_ASSERT_EQUAL_UINT8(4, c.npoints);
            for (size_t i = 0; i < sizeof(probe) / sizeof(probe[0]); i++) {
                float want = legacy_reading(cn, kn, 5, trim, (float)probe[i]);
                float got = cal_counts_to_kg(&c, (float)probe[i]);
                float dev = fabsf(got - want);
                if (pass == 0) {
                    TEST_ASSERT_FLOAT_WITHIN(want * 1e-5f, want, got);
                } else {
                    TEST_ASSERT_TRUE_MESSAGE(dev <= CURVE_TRIM_FOLD_TOL_KG, "trim fold deviation above CURVE_TRIM_FOLD_TOL_KG");
                    if (dev > max_dev) {
                        max_dev = dev;
                    }
                }
            }
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(max_dev > 0.005f, "non-proportional trim fold should visibly differ from legacy");
}

TEST_CASE("test_imported_flag_set_and_cleared_after_real_test", "[cal_legacy]")
{
    TEST_ASSERT_TRUE(cal_legacy_from_combo(k_golden, sizeof(k_golden), &c));
    TEST_ASSERT_EQUAL_UINT8(1, c.imported_unverified);
    cal_test_t t = {.counts = 300000.0f, .sd = 5.0f, .n = 20, .seq = 0};
    TEST_ASSERT_EQUAL_INT(CAL_OK, cal_add_test(&c, 1.5f, t, false));
    TEST_ASSERT_EQUAL_UINT8(0, c.imported_unverified);

    TEST_ASSERT_TRUE(cal_legacy_from_combo(k_golden, sizeof(k_golden), &c));
    before = c;
    TEST_ASSERT_NOT_EQUAL(CAL_OK, cal_add_test(&c, 0.0f, t, false));
    TEST_ASSERT_EQUAL_UINT8(1, c.imported_unverified);
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(c));
}

TEST_CASE("test_every_successful_import_encodes_and_decodes", "[cal_legacy]")
{
    TEST_ASSERT_TRUE(cal_legacy_from_combo(k_golden, sizeof(k_golden), &c));
    assert_cal_valid_via_blob(&c);
    uint8_t g[CAL_LEGACY_COMBO_SIZE];
    const int32_t cn[8] = {0, 1000, 2000, 3000, 4000, 5000, 6000, 7000};
    const float kn[8] = {0, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 10.0f};
    build_combo(g, 1, 190000.0f, 0.5f, 8, cn, kn);
    TEST_ASSERT_TRUE(cal_legacy_from_combo(g, sizeof(g), &c));
    TEST_ASSERT_EQUAL_UINT8(7, c.npoints);
    assert_cal_valid_via_blob(&c);
}

TEST_CASE("test_imported_point_is_dominated_by_one_real_test", "[cal_legacy]")
{
    uint8_t g[CAL_LEGACY_COMBO_SIZE];
    const int32_t cn[2] = {0, 200000};
    const float kn[2] = {0, 1.0f};
    build_combo(g, 1, 190000.0f, 1.0f, 2, cn, kn);
    TEST_ASSERT_TRUE(cal_legacy_from_combo(g, sizeof(g), &c));
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 200000.0f, cal_point_counts(&c.points[0]));
    cal_test_t t = {.counts = 210000.0f, .sd = 40.0f, .n = 64, .seq = 0};
    TEST_ASSERT_EQUAL_INT(CAL_OK, cal_add_test(&c, 1.0f, t, false));
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
    float merged = cal_point_counts(&c.points[0]);
    TEST_ASSERT_TRUE(fabsf(merged - 210000.0f) < 0.01f * 210000.0f);
    TEST_ASSERT_TRUE(fabsf(merged - 210000.0f) < 10.0f);
}

TEST_CASE("test_imported_only_point_reports_large_uncertainty", "[cal_legacy]")
{
    uint8_t g[CAL_LEGACY_COMBO_SIZE];
    const int32_t cn[2] = {0, 200000};
    const float kn[2] = {0, 1.0f};
    build_combo(g, 1, 190000.0f, 1.0f, 2, cn, kn);
    TEST_ASSERT_TRUE(cal_legacy_from_combo(g, sizeof(g), &c));
    TEST_ASSERT_TRUE(cal_uncertainty_kg(&c, 1.0f) * 1000.0f > 10.0f);
    cal_test_t t = {.counts = 210000.0f, .sd = 40.0f, .n = 64, .seq = 0};
    TEST_ASSERT_EQUAL_INT(CAL_OK, cal_add_test(&c, 1.0f, t, false));
    TEST_ASSERT_TRUE(cal_uncertainty_kg(&c, 1.0f) * 1000.0f < 1.0f);
}

TEST_CASE("test_imported_sd_is_floor_or_five_percent_and_never_above_counts", "[cal_legacy]")
{
    uint8_t g[CAL_LEGACY_COMBO_SIZE];
    const int32_t cn[4] = {0, 500, 10000, 400000};
    const float kn[4] = {0, 0.1f, 0.2f, 2.0f};
    build_combo(g, 1, 190000.0f, 1.0f, 4, cn, kn);
    TEST_ASSERT_TRUE(cal_legacy_from_combo(g, sizeof(g), &c));
    TEST_ASSERT_EQUAL_UINT8(3, c.npoints);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 500.0f, c.points[0].tests[0].sd);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1000.0f, c.points[1].tests[0].sd);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 20000.0f, c.points[2].tests[0].sd);
    assert_cal_valid_via_blob(&c);
}
