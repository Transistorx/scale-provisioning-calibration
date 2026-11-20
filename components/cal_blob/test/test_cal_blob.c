#include <math.h>
#include <string.h>
#include "unity.h"
#include "cal_blob.h"

#include <stddef.h>
_Static_assert(sizeof(cal_test_t) == 16, "cal_test_t changed: update cal_blob codec and tests");
_Static_assert(sizeof(cal_point_t) == 168, "cal_point_t changed: update cal_blob codec and tests");
_Static_assert(sizeof(cal_t) == 1372, "cal_t changed: update cal_blob codec and tests");
_Static_assert(offsetof(cal_test_t, counts) == 0 && offsetof(cal_test_t, sd) == 4 &&
               offsetof(cal_test_t, n) == 8 && offsetof(cal_test_t, seq) == 12,
               "cal_test_t layout changed: update cal_blob codec and tests");
_Static_assert(offsetof(cal_point_t, kg) == 0 && offsetof(cal_point_t, ntests) == 4 &&
               offsetof(cal_point_t, tests) == 8,
               "cal_point_t layout changed: update cal_blob codec and tests");
_Static_assert(offsetof(cal_t, polarity_neg) == 0 && offsetof(cal_t, npoints) == 1 &&
               offsetof(cal_t, imported_unverified) == 2 && offsetof(cal_t, model) == 4 &&
               offsetof(cal_t, default_factor) == 8 && offsetof(cal_t, seq) == 12 &&
               offsetof(cal_t, points) == 16 && offsetof(cal_t, noise_counts) == 1360 &&
               offsetof(cal_t, settle_ms_p90) == 1364 && offsetof(cal_t, zero_return_counts) == 1368,
               "cal_t layout changed: update cal_blob codec and tests");

#define OFF_POLARITY 8
#define OFF_NPOINTS 9
#define OFF_IMPORTED 10
#define OFF_MODEL 11
#define OFF_FACTOR 12
#define OFF_SEQ 16
#define OFF_POINTS 20
#define OFF_NOISE (OFF_POINTS + CAL_MAX_POINTS * CAL_BLOB_POINT_SIZE)
#define OFF_CRC (CAL_BLOB_SIZE - 4)

static kv_ram_t g_ram;
static kv_t g_kv;
static uint8_t g_buf[CAL_BLOB_SIZE + 16];

static void fill_fields(cal_t *c, float salt, uint32_t seq)
{
    c->polarity_neg = 1;
    c->npoints = CAL_MAX_POINTS;
    c->imported_unverified = 1;
    c->model = CAL_MODEL_PIECEWISE;
    c->default_factor = 0.0001f + salt;
    c->seq = seq;
    c->noise_counts = 11.5f + salt;
    c->settle_ms_p90 = 222.25f + salt;
    c->zero_return_counts = -33.75f - salt;
    for (int i = 0; i < CAL_MAX_POINTS; i++) {
        cal_point_t *p = &c->points[i];
        p->kg = 0.5f + (float)i * 1.25f + salt;
        p->ntests = CAL_TESTS_PER_POINT;
        for (int j = 0; j < CAL_TESTS_PER_POINT; j++) {
            p->tests[j].counts = 1000.0f * (float)(i + 1) + (float)j * 3.5f + salt;
            p->tests[j].sd = 1.0f + (float)(i * 10 + j) * 0.25f;
            p->tests[j].n = (uint16_t)(1000 + i * 100 + j);
            p->tests[j].seq = 70000u + (uint32_t)(i * 1000 + j);
        }
    }
}

static void full_cal(cal_t *c, float salt, uint32_t seq)
{
    memset(c, 0, sizeof(*c));
    fill_fields(c, salt, seq);
}

static void fix_crc(uint8_t *b)
{
    uint32_t crc = cal_blob_crc32(b, OFF_CRC);
    for (int i = 0; i < 4; i++) {
        b[OFF_CRC + i] = (uint8_t)(crc >> (8 * i));
    }
}

static void encode_full(uint8_t *b)
{
    static cal_t c;
    full_cal(&c, 0.0f, 5);
    TEST_ASSERT_EQUAL_UINT32(CAL_BLOB_SIZE, cal_blob_encode(&c, b, CAL_BLOB_SIZE));
}

static void put_f32(uint8_t *p, float f)
{
    memcpy(p, &f, 4);
}

static void reset_store(void)
{
    kv_ram_init(&g_ram, &g_kv);
}

static void assert_cal_equal(const cal_t *a, const cal_t *b)
{
    TEST_ASSERT_EQUAL_MEMORY(a, b, sizeof(cal_t));
}

static void assert_rejected(const char *what)
{
    static cal_t out;
    fix_crc(g_buf);
    TEST_ASSERT_FALSE_MESSAGE(cal_blob_decode(g_buf, CAL_BLOB_SIZE, &out), what);
}

TEST_CASE("test_roundtrip_preserves_every_field", "[cal_blob]")
{
    static cal_t a, b;
    full_cal(&a, 0.0f, 123456);
    size_t n = cal_blob_encode(&a, g_buf, sizeof(g_buf));
    TEST_ASSERT_EQUAL_UINT32(CAL_BLOB_SIZE, n);
    memset(&b, 0xA5, sizeof(b));
    TEST_ASSERT_TRUE(cal_blob_decode(g_buf, n, &b));
    assert_cal_equal(&a, &b);
    full_cal(&a, 7.0f, 4000000000u);
    a.npoints = 3;
    a.model = CAL_MODEL_LINE;
    a.polarity_neg = 0;
    a.imported_unverified = 0;
    n = cal_blob_encode(&a, g_buf, sizeof(g_buf));
    TEST_ASSERT_TRUE(cal_blob_decode(g_buf, n, &b));
    assert_cal_equal(&a, &b);
}

static bool is_padding(size_t off)
{
    if (off == 3) {
        return true;
    }
    size_t base = offsetof(cal_t, points);
    if (off < base || off >= base + CAL_MAX_POINTS * sizeof(cal_point_t)) {
        return false;
    }
    size_t in_point = (off - base) % sizeof(cal_point_t);
    if (in_point >= 5 && in_point <= 7) {
        return true;
    }
    if (in_point < offsetof(cal_point_t, tests)) {
        return false;
    }
    size_t in_test = (in_point - offsetof(cal_point_t, tests)) % sizeof(cal_test_t);
    return in_test == 10 || in_test == 11;
}

TEST_CASE("test_roundtrip_pattern_filled_source_matches_outside_padding", "[cal_blob]")
{
    static cal_t a, b;
    memset(&a, 0x5A, sizeof(a));
    fill_fields(&a, 3.0f, 77);
    size_t n = cal_blob_encode(&a, g_buf, sizeof(g_buf));
    TEST_ASSERT_EQUAL_UINT32(CAL_BLOB_SIZE, n);
    memset(&b, 0xC3, sizeof(b));
    TEST_ASSERT_TRUE(cal_blob_decode(g_buf, n, &b));
    const uint8_t *pa = (const uint8_t *)&a;
    const uint8_t *pb = (const uint8_t *)&b;
    for (size_t i = 0; i < sizeof(cal_t); i++) {
        if (is_padding(i)) {
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(0, pb[i], "padding not zero");
        } else {
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(pa[i], pb[i], "byte outside padding differs: field not in codec");
        }
    }
}

TEST_CASE("test_encode_rejects_small_buffer_and_bad_counts", "[cal_blob]")
{
    static cal_t c;
    full_cal(&c, 0.0f, 1);
    TEST_ASSERT_EQUAL_UINT32(0, cal_blob_encode(&c, g_buf, CAL_BLOB_SIZE - 1));
    c.npoints = CAL_MAX_POINTS + 1;
    TEST_ASSERT_EQUAL_UINT32(0, cal_blob_encode(&c, g_buf, sizeof(g_buf)));
    full_cal(&c, 0.0f, 1);
    c.points[2].ntests = CAL_TESTS_PER_POINT + 1;
    TEST_ASSERT_EQUAL_UINT32(0, cal_blob_encode(&c, g_buf, sizeof(g_buf)));
}

TEST_CASE("test_decode_rejects_flipped_bit", "[cal_blob]")
{
    static cal_t out;
    encode_full(g_buf);
    for (size_t i = 0; i < CAL_BLOB_SIZE; i += 7) {
        g_buf[i] ^= 0x10;
        TEST_ASSERT_FALSE_MESSAGE(cal_blob_decode(g_buf, CAL_BLOB_SIZE, &out), "flipped bit accepted");
        g_buf[i] ^= 0x10;
    }
    TEST_ASSERT_TRUE(cal_blob_decode(g_buf, CAL_BLOB_SIZE, &out));
}

TEST_CASE("test_decode_rejects_wrong_magic", "[cal_blob]")
{
    encode_full(g_buf);
    g_buf[0] ^= 0xFF;
    assert_rejected("magic");
}

TEST_CASE("test_decode_rejects_future_version", "[cal_blob]")
{
    encode_full(g_buf);
    g_buf[4] = (uint8_t)(CAL_BLOB_VERSION + 1);
    assert_rejected("future version");
    g_buf[4] = 0;
    assert_rejected("version zero");
}

TEST_CASE("test_decode_rejects_truncated", "[cal_blob]")
{
    static cal_t out;
    encode_full(g_buf);
    TEST_ASSERT_FALSE(cal_blob_decode(g_buf, CAL_BLOB_SIZE - 1, &out));
    TEST_ASSERT_FALSE(cal_blob_decode(g_buf, CAL_BLOB_SIZE / 2, &out));
    TEST_ASSERT_FALSE(cal_blob_decode(g_buf, 0, &out));
    TEST_ASSERT_FALSE(cal_blob_decode(g_buf, CAL_BLOB_SIZE + 1, &out));
    TEST_ASSERT_FALSE(cal_blob_decode(NULL, CAL_BLOB_SIZE, &out));
}

TEST_CASE("test_decode_rejects_bad_content_with_valid_crc", "[cal_blob]")
{
    static cal_t out;
    encode_full(g_buf);
    g_buf[OFF_NPOINTS] = CAL_MAX_POINTS + 1;
    assert_rejected("npoints");

    encode_full(g_buf);
    g_buf[OFF_POINTS + 3 * CAL_BLOB_POINT_SIZE + 4] = CAL_TESTS_PER_POINT + 1;
    assert_rejected("ntests");

    encode_full(g_buf);
    g_buf[OFF_POLARITY] = 2;
    assert_rejected("polarity");

    encode_full(g_buf);
    g_buf[OFF_IMPORTED] = 2;
    assert_rejected("imported");

    encode_full(g_buf);
    g_buf[OFF_MODEL] = 2;
    assert_rejected("model");

    encode_full(g_buf);
    put_f32(g_buf + OFF_FACTOR, 0.0f);
    assert_rejected("factor zero");

    encode_full(g_buf);
    put_f32(g_buf + OFF_FACTOR, -1.0f);
    assert_rejected("factor negative");

    encode_full(g_buf);
    put_f32(g_buf + OFF_FACTOR, NAN);
    assert_rejected("factor nan");

    encode_full(g_buf);
    put_f32(g_buf + OFF_POINTS, INFINITY);
    assert_rejected("kg inf");

    encode_full(g_buf);
    put_f32(g_buf + OFF_POINTS + 5, NAN);
    assert_rejected("counts nan");

    encode_full(g_buf);
    put_f32(g_buf + OFF_POINTS + 5 + 4, INFINITY);
    assert_rejected("sd inf");

    for (int k = 0; k < 3; k++) {
        encode_full(g_buf);
        put_f32(g_buf + OFF_NOISE + 4 * k, NAN);
        assert_rejected("stat nan");
    }

    encode_full(g_buf);
    fix_crc(g_buf);
    TEST_ASSERT_TRUE(cal_blob_decode(g_buf, CAL_BLOB_SIZE, &out));
}

TEST_CASE("test_decode_failure_leaves_output_untouched", "[cal_blob]")
{
    static cal_t out, keep;
    full_cal(&keep, 1.0f, 9);
    out = keep;
    encode_full(g_buf);
    g_buf[100] ^= 1;
    TEST_ASSERT_FALSE(cal_blob_decode(g_buf, CAL_BLOB_SIZE, &out));
    assert_cal_equal(&keep, &out);
}

TEST_CASE("test_decoded_counts_are_in_bounds", "[cal_blob]")
{
    static cal_t out;
    encode_full(g_buf);
    TEST_ASSERT_TRUE(cal_blob_decode(g_buf, CAL_BLOB_SIZE, &out));
    for (int i = 0; i < out.npoints; i++) {
        TEST_ASSERT_TRUE(isfinite(cal_point_counts(&out.points[i])));
    }
}

TEST_CASE("test_blob_fits_nvs_limit", "[cal_blob]")
{
    static cal_t c;
    full_cal(&c, 0.0f, 1);
    size_t n = cal_blob_encode(&c, g_buf, sizeof(g_buf));
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(n <= CAL_BLOB_NVS_LIMIT);
    cal_init_default(&c);
    TEST_ASSERT_EQUAL_UINT32(n, cal_blob_encode(&c, g_buf, sizeof(g_buf)));
}

TEST_CASE("test_load_empty_store_gives_default", "[cal_blob]")
{
    static cal_t c, d;
    reset_store();
    cal_init_default(&d);
    memset(&c, 0x33, sizeof(c));
    TEST_ASSERT_EQUAL(CAL_SRC_DEFAULT, cal_store_load(&g_kv, &c));
    assert_cal_equal(&d, &c);
}

TEST_CASE("test_save_alternates_slots", "[cal_blob]")
{
    static cal_t c, l;
    reset_store();
    full_cal(&c, 0.0f, 0);
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &c));
    TEST_ASSERT_EQUAL_UINT32(1, c.seq);
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_A, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_UINT32(1, l.seq);
    c.default_factor = 0.5f;
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &c));
    TEST_ASSERT_EQUAL_UINT32(2, c.seq);
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_B, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_FLOAT(0.5f, l.default_factor);
    c.default_factor = 0.75f;
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &c));
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_A, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_FLOAT(0.75f, l.default_factor);
    TEST_ASSERT_EQUAL_UINT32(3, l.seq);
    assert_cal_equal(&c, &l);
}

static void power_cut_case(int nth, bool truncate, bool pointer_may_tear)
{
    static cal_t good, next, l;
    reset_store();
    full_cal(&good, 0.0f, 0);
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &good));
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &good));
    float before_factor = good.default_factor;
    uint32_t before_seq = good.seq;
    next = good;
    next.default_factor = 9.0f;
    kv_ram_fail_write(&g_ram, nth, truncate);
    TEST_ASSERT_TRUE(cal_store_save(&g_kv, &next) < 0);
    kv_ram_clear_fault(&g_ram);
    TEST_ASSERT_EQUAL_UINT32(before_seq, next.seq);
    TEST_ASSERT_NOT_EQUAL(CAL_SRC_DEFAULT, cal_store_load(&g_kv, &l));
    if (pointer_may_tear) {
        TEST_ASSERT_TRUE(l.default_factor == before_factor || l.default_factor == 9.0f);
    } else {
        TEST_ASSERT_EQUAL_FLOAT(before_factor, l.default_factor);
        TEST_ASSERT_EQUAL_UINT32(before_seq, l.seq);
    }
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &next));
    cal_store_load(&g_kv, &l);
    TEST_ASSERT_EQUAL_FLOAT(9.0f, l.default_factor);
}

TEST_CASE("test_power_cut_before_commit_keeps_previous", "[cal_blob]")
{
    power_cut_case(2, false, false);
    power_cut_case(2, true, true);
}

TEST_CASE("test_power_cut_mid_slot_write_keeps_previous", "[cal_blob]")
{
    power_cut_case(1, true, false);
    power_cut_case(1, false, false);
}

TEST_CASE("test_power_cut_on_first_ever_save_loads_default", "[cal_blob]")
{
    static cal_t c, l, d;
    cal_init_default(&d);
    for (int nth = 1; nth <= 2; nth++) {
        reset_store();
        full_cal(&c, 0.0f, 0);
        kv_ram_fail_write(&g_ram, nth, true);
        TEST_ASSERT_TRUE(cal_store_save(&g_kv, &c) < 0);
        kv_ram_clear_fault(&g_ram);
        TEST_ASSERT_EQUAL_UINT32(0, c.seq);
        if (nth == 1) {
            TEST_ASSERT_EQUAL(CAL_SRC_DEFAULT, cal_store_load(&g_kv, &l));
            assert_cal_equal(&d, &l);
        }
    }
}

TEST_CASE("test_save_is_slot_write_then_pointer_write", "[cal_blob]")
{
    static cal_t c;
    reset_store();
    full_cal(&c, 0.0f, 0);
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &c));
    TEST_ASSERT_EQUAL(2, kv_ram_write_count(&g_ram));
}

TEST_CASE("test_corrupt_pointer_resolves_to_newest_valid_slot", "[cal_blob]")
{
    static cal_t c, l;
    reset_store();
    full_cal(&c, 0.0f, 0);
    cal_store_save(&g_kv, &c);
    c.default_factor = 0.25f;
    cal_store_save(&g_kv, &c);
    TEST_ASSERT_EQUAL(0, g_kv.write(g_kv.ctx, "cal_ptr", "Z", 1));
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_B, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_FLOAT(0.25f, l.default_factor);
    for (int i = 0; i < KV_RAM_MAX_ENTRIES; i++) {
        if (g_ram.entries[i].used && strcmp(g_ram.entries[i].key, "cal_ptr") == 0) {
            g_ram.entries[i].used = false;
        }
    }
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_B, cal_store_load(&g_kv, &l));
}

TEST_CASE("test_pointer_to_corrupt_slot_falls_back_to_other", "[cal_blob]")
{
    static cal_t c, l;
    uint8_t junk[64];
    reset_store();
    full_cal(&c, 0.0f, 0);
    cal_store_save(&g_kv, &c);
    c.default_factor = 0.25f;
    cal_store_save(&g_kv, &c);
    memset(junk, 0x77, sizeof(junk));
    g_kv.write(g_kv.ctx, "cal_b", junk, sizeof(junk));
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_A, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_UINT32(1, l.seq);
}

TEST_CASE("test_both_slots_corrupt_loads_default", "[cal_blob]")
{
    static cal_t c, l, d;
    uint8_t junk[64];
    reset_store();
    full_cal(&c, 0.0f, 0);
    cal_store_save(&g_kv, &c);
    cal_store_save(&g_kv, &c);
    memset(junk, 0x77, sizeof(junk));
    g_kv.write(g_kv.ctx, "cal_a", junk, sizeof(junk));
    g_kv.write(g_kv.ctx, "cal_b", junk, 3);
    cal_init_default(&d);
    memset(&l, 0x44, sizeof(l));
    TEST_ASSERT_EQUAL(CAL_SRC_DEFAULT, cal_store_load(&g_kv, &l));
    assert_cal_equal(&d, &l);
}

TEST_CASE("test_restore_previous_returns_last_good_and_becomes_active", "[cal_blob]")
{
    static cal_t c, l, r;
    reset_store();
    full_cal(&c, 0.0f, 0);
    c.default_factor = 0.1f;
    cal_store_save(&g_kv, &c);
    c.default_factor = 0.2f;
    cal_store_save(&g_kv, &c);
    TEST_ASSERT_TRUE(cal_store_restore_previous(&g_kv, &r));
    TEST_ASSERT_EQUAL_FLOAT(0.1f, r.default_factor);
    TEST_ASSERT_EQUAL_UINT32(1, r.seq);
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_A, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_FLOAT(0.1f, l.default_factor);
    r.default_factor = 0.3f;
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &r));
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_B, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_FLOAT(0.3f, l.default_factor);
    TEST_ASSERT_TRUE(l.seq > 2);
}

TEST_CASE("test_restore_previous_fails_without_other_valid_slot", "[cal_blob]")
{
    static cal_t c, l;
    reset_store();
    TEST_ASSERT_FALSE(cal_store_restore_previous(&g_kv, &l));
    full_cal(&c, 0.0f, 0);
    cal_store_save(&g_kv, &c);
    TEST_ASSERT_FALSE(cal_store_restore_previous(&g_kv, &l));
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_A, cal_store_load(&g_kv, &l));
}

TEST_CASE("test_restore_previous_pointer_write_failure_keeps_active", "[cal_blob]")
{
    static cal_t c, l, r;
    reset_store();
    full_cal(&c, 0.0f, 0);
    c.default_factor = 0.1f;
    cal_store_save(&g_kv, &c);
    c.default_factor = 0.2f;
    cal_store_save(&g_kv, &c);
    kv_ram_fail_write(&g_ram, 1, true);
    TEST_ASSERT_FALSE(cal_store_restore_previous(&g_kv, &r));
    kv_ram_clear_fault(&g_ram);
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_B, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_FLOAT(0.2f, l.default_factor);
}

static void save_rejected_case(int which)
{
    static cal_t c, l;
    reset_store();
    full_cal(&c, 0.0f, 0);
    c.default_factor = 0.1f;
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &c));
    c.default_factor = 0.2f;
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &c));
    uint32_t seq = c.seq;
    int writes = kv_ram_write_count(&g_ram);
    switch (which) {
    case 0: c.noise_counts = NAN; break;
    case 1: c.settle_ms_p90 = INFINITY; break;
    case 2: c.zero_return_counts = NAN; break;
    case 3: c.default_factor = 0.0f; break;
    case 4: c.default_factor = -2.0f; break;
    case 5: c.points[4].kg = NAN; break;
    default: c.points[7].tests[9].sd = INFINITY; break;
    }
    TEST_ASSERT_TRUE(cal_store_save(&g_kv, &c) < 0);
    TEST_ASSERT_EQUAL_UINT32(seq, c.seq);
    TEST_ASSERT_EQUAL(writes, kv_ram_write_count(&g_ram));
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_B, cal_store_load(&g_kv, &l));
    TEST_ASSERT_EQUAL_FLOAT(0.2f, l.default_factor);
    TEST_ASSERT_EQUAL_UINT32(seq, l.seq);
}

TEST_CASE("test_save_of_invalid_calibration_fails_and_keeps_previous", "[cal_blob]")
{
    for (int i = 0; i < 7; i++) {
        save_rejected_case(i);
    }
}

TEST_CASE("test_encode_and_decode_agree_on_invalid_floats", "[cal_blob]")
{
    static cal_t c;
    full_cal(&c, 0.0f, 1);
    c.noise_counts = NAN;
    TEST_ASSERT_EQUAL_UINT32(0, cal_blob_encode(&c, g_buf, sizeof(g_buf)));
    full_cal(&c, 0.0f, 1);
    c.default_factor = 0.0f;
    TEST_ASSERT_EQUAL_UINT32(0, cal_blob_encode(&c, g_buf, sizeof(g_buf)));
}

typedef struct {
    kv_t inner;
    const char *fail_key;
    int fail_rc;
} fault_kv_t;

static int fault_read(void *ctx, const char *key, void *buf, size_t *len)
{
    fault_kv_t *f = ctx;
    if (f->fail_key && strcmp(key, f->fail_key) == 0) {
        return f->fail_rc;
    }
    return f->inner.read(f->inner.ctx, key, buf, len);
}

static int fault_write(void *ctx, const char *key, const void *buf, size_t len)
{
    fault_kv_t *f = ctx;
    return f->inner.write(f->inner.ctx, key, buf, len);
}

static kv_t fault_open(fault_kv_t *f, const char *key, int rc)
{
    f->inner = g_kv;
    f->fail_key = key;
    f->fail_rc = rc;
    kv_t k = { .read = fault_read, .write = fault_write, .ctx = f };
    return k;
}

TEST_CASE("test_both_slots_absent_is_empty_not_error", "[cal_blob]")
{
    cal_t tl;
    reset_store();
    TEST_ASSERT_TRUE(cal_store_both_absent(&g_kv));
    TEST_ASSERT_EQUAL(CAL_SRC_DEFAULT, cal_store_load(&g_kv, &tl));
}

TEST_CASE("test_read_error_on_a_slot_is_not_empty", "[cal_blob]")
{
    cal_t tl;
    fault_kv_t f;
    reset_store();
    kv_t k = fault_open(&f, "cal_a", -3);
    TEST_ASSERT_FALSE(cal_store_both_absent(&k));
    TEST_ASSERT_EQUAL(CAL_SRC_DEFAULT, cal_store_load(&k, &tl));
    k = fault_open(&f, "cal_b", -3);
    TEST_ASSERT_FALSE(cal_store_both_absent(&k));
}

TEST_CASE("test_present_corrupt_slot_is_not_empty", "[cal_blob]")
{
    uint8_t junk[64];
    reset_store();
    memset(junk, 0x77, sizeof(junk));
    TEST_ASSERT_EQUAL(0, g_kv.write(g_kv.ctx, "cal_b", junk, sizeof(junk)));
    TEST_ASSERT_FALSE(cal_store_both_absent(&g_kv));
}

TEST_CASE("test_saved_calibration_is_not_empty", "[cal_blob]")
{
    cal_t tc;
    reset_store();
    full_cal(&tc, 0.0f, 0);
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &tc));
    TEST_ASSERT_FALSE(cal_store_both_absent(&g_kv));
}

TEST_CASE("test_valid_slot_loads_when_other_slot_read_errors", "[cal_blob]")
{
    cal_t tc; cal_t tl;
    fault_kv_t f;
    reset_store();
    full_cal(&tc, 0.0f, 0);
    TEST_ASSERT_EQUAL(0, cal_store_save(&g_kv, &tc));
    kv_t k = fault_open(&f, "cal_b", -3);
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_A, cal_store_load(&k, &tl));
    TEST_ASSERT_FALSE(cal_store_both_absent(&k));
    k = fault_open(&f, "cal_ptr", -3);
    TEST_ASSERT_EQUAL(CAL_SRC_SLOT_A, cal_store_load(&k, &tl));
}
