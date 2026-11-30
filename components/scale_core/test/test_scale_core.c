#include <math.h>
#include <string.h>
#include "unity.h"
#include "cal_model.h"
#include "scale_core.h"

#define ZERO_RAW 100000
#define CPK 210893.0f
#define NEVER 0xFFFFFFFFu

typedef struct {
    scale_core_t s;
    cal_t c;
    uint32_t t;
    uint32_t period;
    uint32_t lcg;
    int noise;
} rig_t;

static int rnd(rig_t *r, int amp)
{
    r->lcg = r->lcg * 1664525u + 1013904223u;
    if (amp <= 0) {
        return 0;
    }
    return (int)((r->lcg >> 16) % (uint32_t)(2 * amp + 1)) - amp;
}

static void rig_init_cfg(rig_t *r, uint32_t period, uint32_t t0, const scale_cfg_t *cfg)
{
    memset(r, 0, sizeof(*r));
    cal_init_default(&r->c);
    scale_core_init(&r->s, cfg);
    r->t = t0;
    r->period = period;
    r->lcg = 12345u;
    r->noise = 60;
    TEST_ASSERT_EQUAL(ST_OK, scale_core_tare(&r->s, &r->c, ZERO_RAW, 20.0, 0, false));
}

static void rig_init(rig_t *r, uint32_t period, uint32_t t0)
{
    scale_cfg_t cfg;
    scale_cfg_default(&cfg);
    rig_init_cfg(r, period, t0, &cfg);
}

static int32_t raw_for(float kg)
{
    return ZERO_RAW + (int32_t)lroundf(kg * CPK);
}

static scale_reading_t feed_n(rig_t *r, float kg, int n)
{
    scale_reading_t out = scale_core_current(&r->s);
    for (int i = 0; i < n; i++) {
        r->t += r->period;
        out = scale_core_step(&r->s, &r->c, raw_for(kg) + rnd(r, r->noise), r->t);
    }
    return out;
}

static scale_reading_t feed_ms(rig_t *r, float kg, uint32_t ms)
{
    return feed_n(r, kg, (int)(ms / r->period));
}

static uint32_t ms_until_ok(rig_t *r, float kg, uint32_t limit)
{
    uint32_t start = r->t;
    while ((uint32_t)(r->t - start) < limit) {
        scale_reading_t o = feed_n(r, kg, 1);
        if (o.status == ST_OK) {
            return r->t - start;
        }
    }
    return NEVER;
}

static uint32_t ms_until_kg_zero(rig_t *r, float rest_kg, uint32_t limit)
{
    uint32_t start = r->t;
    while ((uint32_t)(r->t - start) < limit) {
        scale_reading_t o = feed_n(r, rest_kg, 1);
        if (o.kg == 0.0f) {
            return r->t - start;
        }
    }
    return NEVER;
}

static void ok_window_check(uint32_t period, uint32_t t0)
{
    rig_t r;
    rig_init(&r, period, t0);
    scale_reading_t o = feed_n(&r, 1.0f, 4);
    TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    TEST_ASSERT_TRUE(o.null_weight);
    o = feed_ms(&r, 1.0f, 1000);
    TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    TEST_ASSERT_FALSE(o.stable);
    o = feed_ms(&r, 1.0f, 1000 + 20 * period);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_TRUE(o.stable);
    TEST_ASSERT_FALSE(o.null_weight);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.0f, o.kg);
}

TEST_CASE("test_ok_only_after_stable_window", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 5000);
    uint32_t ms = ms_until_ok(&r, 1.0f, 5000);
    TEST_ASSERT_TRUE(ms >= 1200);
    TEST_ASSERT_TRUE(ms <= 1200 + 14 * 12 + 24);
    ok_window_check(12, 5000);
    ok_window_check(100, 5000);
    ok_window_check(12, 0xFFFFFF00u);
    ok_window_check(100, 0xFFFFF000u);
}

TEST_CASE("test_window_needs_ten_quiet_samples_at_slow_rate", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    uint32_t ms = ms_until_ok(&r, 1.0f, 8000);
    TEST_ASSERT_TRUE(ms >= 1200 + 13 * 100);
    TEST_ASSERT_TRUE(ms <= 1200 + 14 * 100 + 100);
}

TEST_CASE("test_median_removes_single_spike", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    scale_reading_t o = feed_ms(&r, 1.0f, 2500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    for (int i = 0; i < 40; i++) {
        r.t += r.period;
        int32_t raw = raw_for(1.0f) + rnd(&r, r.noise);
        if (i % 8 == 3) {
            raw += 800000;
        }
        o = scale_core_step(&r.s, &r.c, raw, r.t);
        TEST_ASSERT_EQUAL(ST_OK, o.status);
        TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.0f, o.kg);
    }
}

TEST_CASE("test_step_change_resets_window_fast", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    scale_reading_t o = feed_ms(&r, 1.0f, 2500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    o = feed_n(&r, 1.05f, 9);
    TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.05f, o.kg);
    o = feed_ms(&r, 1.05f, 600);
    TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    o = feed_ms(&r, 1.05f, 1500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.05f, o.kg);
}

TEST_CASE("test_zero_band_snaps_under_10g_to_zero", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    scale_reading_t o = feed_ms(&r, 0.006f, 2500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, o.kg);
    rig_init(&r, 12, 1000);
    o = feed_ms(&r, -0.006f, 2500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, o.kg);
    rig_init(&r, 12, 1000);
    o = feed_ms(&r, 0.014f, 2500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.004f, 0.014f, o.kg);
}

static void load_stable(rig_t *r, float load_kg)
{
    scale_reading_t o = feed_ms(r, load_kg, 3000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, load_kg, o.kg);
}

static void creep_case(uint32_t period, float rest_kg)
{
    rig_t r;
    rig_init(&r, period, 77000);
    load_stable(&r, 1.0f);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
    scale_reading_t o = feed_ms(&r, rest_kg, 4500);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, rest_kg, o.kg);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
    uint32_t ms = 4500 + ms_until_kg_zero(&r, rest_kg, 12000);
    TEST_ASSERT_TRUE(ms >= 6200);
    TEST_ASSERT_TRUE(ms <= 9000);
    o = feed_ms(&r, rest_kg, 4000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, o.kg);
    TEST_ASSERT_INT_WITHIN(120, ZERO_RAW + (int32_t)lroundf(rest_kg * CPK), scale_core_zero_raw(&r.s));
}

TEST_CASE("test_positive_creep_after_removal_is_rezeroed", "[scale_core]")
{
    creep_case(12, 0.020f);
    creep_case(100, 0.020f);
}

TEST_CASE("test_negative_creep_rezeroed_too", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    load_stable(&r, 1.0f);
    scale_reading_t o = feed_ms(&r, -0.020f, 3500);
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, o.status);
    TEST_ASSERT_TRUE(o.null_weight);
    TEST_ASSERT_TRUE(o.kg < -0.015f);
    TEST_ASSERT_TRUE(ms_until_kg_zero(&r, -0.020f, 12000) != NEVER);
    o = feed_ms(&r, -0.020f, 4000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, o.kg);
    TEST_ASSERT_INT_WITHIN(120, ZERO_RAW - (int32_t)lroundf(0.020f * CPK), scale_core_zero_raw(&r.s));
    creep_case(100, -0.020f);
}

TEST_CASE("test_rezero_timer_restarts_on_small_added_item_inside_display_deadband", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    load_stable(&r, 1.0f);
    scale_reading_t o = feed_ms(&r, 0.020f, 3500);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 0.020f, o.kg);
    /* +15 g: beyond the old stable band, inside the 20 g display deadband; the 5 s re-zero timer must restart */
    o = feed_ms(&r, 0.035f, 3500);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
    o = feed_ms(&r, 0.035f, 6000);
    TEST_ASSERT_TRUE(scale_core_zero_raw(&r.s) != ZERO_RAW);
}

TEST_CASE("test_rezero_never_exceeds_50g_total", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    load_stable(&r, 1.0f);
    TEST_ASSERT_TRUE(ms_until_kg_zero(&r, 0.030f, 12000) != NEVER);
    scale_reading_t o = feed_ms(&r, 1.030f, 3000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.0f, o.kg);
    o = feed_ms(&r, 0.060f, 15000);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 0.030f, o.kg);
    TEST_ASSERT_TRUE(scale_core_zero_raw(&r.s) - scale_core_tare_raw(&r.s) <= (int32_t)(0.0505f * CPK));
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_tare_raw(&r.s));

    rig_init(&r, 12, 1000);
    load_stable(&r, 1.0f);
    o = feed_ms(&r, 0.080f, 20000);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 0.080f, o.kg);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
}

TEST_CASE("test_item_above_band_is_not_tared_away", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    scale_reading_t o = feed_ms(&r, 0.080f, 30000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.004f, 0.080f, o.kg);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
    rig_init(&r, 12, 1000);
    o = feed_ms(&r, 0.040f, 30000);
    TEST_ASSERT_FLOAT_WITHIN(0.004f, 0.040f, o.kg);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));

    rig_init(&r, 12, 1000);
    load_stable(&r, 1.0f);
    o = feed_ms(&r, 0.080f, 30000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.004f, 0.080f, o.kg);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));

    rig_init(&r, 12, 1000);
    load_stable(&r, 1.0f);
    feed_ms(&r, 0.0f, 12000);
    o = feed_ms(&r, 0.040f, 30000);
    TEST_ASSERT_FLOAT_WITHIN(0.004f, 0.040f, o.kg);
    TEST_ASSERT_INT_WITHIN(150, ZERO_RAW, scale_core_zero_raw(&r.s));
}

static void item_after_removal(uint32_t period, uint32_t window_ms, bool expect_absorbed)
{
    scale_cfg_t cfg;
    scale_cfg_default(&cfg);
    cfg.armed_window_ms = window_ms;
    rig_t r;
    rig_init_cfg(&r, period, 9000, &cfg);
    load_stable(&r, 1.0f);
    feed_ms(&r, 0.0f, 4500);
    scale_reading_t o = feed_ms(&r, 0.040f, 15000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    if (expect_absorbed) {
        TEST_ASSERT_EQUAL_FLOAT(0.0f, o.kg);
        TEST_ASSERT_INT_WITHIN(150, ZERO_RAW + (int32_t)lroundf(0.040f * CPK), scale_core_zero_raw(&r.s));
    } else {
        TEST_ASSERT_FLOAT_WITHIN(0.004f, 0.040f, o.kg);
        TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
    }
}

TEST_CASE("test_item_placed_after_armed_window_expired_is_not_tared", "[scale_core]")
{
    TEST_ASSERT_EQUAL_UINT32(60000, ({ scale_cfg_t d; scale_cfg_default(&d); d.armed_window_ms; }));
    item_after_removal(12, 3000, false);
    item_after_removal(100, 3000, false);
}

TEST_CASE("test_item_within_zero_return_hold_is_absorbed_documented_tradeoff", "[scale_core]")
{
    item_after_removal(12, 60000, true);
    item_after_removal(100, 60000, true);
}

TEST_CASE("test_sensor_lost_clears_armed_so_creep_is_not_rezeroed_positive", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    load_stable(&r, 1.0f);
    scale_core_sensor_lost(&r.s);
    scale_reading_t o = feed_ms(&r, 0.020f, 15000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.004f, 0.020f, o.kg);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
}

TEST_CASE("test_negative_beyond_band_is_zero_error", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    scale_reading_t o = feed_ms(&r, -0.030f, 3000);
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, o.status);
    TEST_ASSERT_TRUE(o.null_weight);
    TEST_ASSERT_TRUE(o.kg < -0.020f);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
}

TEST_CASE("test_negative_beyond_rezero_max_held_is_never_rezeroed", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    scale_reading_t o = feed_ms(&r, -0.080f, 20000);
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, o.status);
    TEST_ASSERT_TRUE(o.null_weight);
    TEST_ASSERT_TRUE(o.kg < -0.070f);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
}

TEST_CASE("test_negative_drift_without_removal_rezeroed_once_then_total_capped", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    scale_reading_t o = feed_ms(&r, -0.030f, 15000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, o.kg);
    int32_t z = scale_core_zero_raw(&r.s);
    TEST_ASSERT_INT_WITHIN(120, ZERO_RAW - (int32_t)lroundf(0.030f * CPK), z);
    o = feed_ms(&r, -0.070f, 15000);
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, -0.040f, o.kg);
    TEST_ASSERT_EQUAL(z, scale_core_zero_raw(&r.s));
}

TEST_CASE("test_tare_rejects_noisy_bin", "[scale_core]")
{
    cal_t c;
    cal_init_default(&c);
    scale_core_t s;
    scale_cfg_t cfg;
    scale_cfg_default(&cfg);
    scale_core_init(&s, &cfg);
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, scale_core_tare(&s, &c, ZERO_RAW, 0.05 * CPK, 0, false));
    scale_reading_t o = scale_core_step(&s, &c, ZERO_RAW, 10);
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, o.status);
    TEST_ASSERT_TRUE(o.null_weight);
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, scale_core_tare(&s, &c, ZERO_RAW, NAN, 0, false));
    TEST_ASSERT_EQUAL(ST_OK, scale_core_tare(&s, &c, ZERO_RAW, 0.015 * CPK, 0, false));
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, scale_core_tare(&s, &c, ZERO_RAW, 0.025 * CPK, 0, false));
}

TEST_CASE("test_tare_rejects_when_differs_200g_from_stored", "[scale_core]")
{
    cal_t c;
    cal_init_default(&c);
    scale_core_t s;
    scale_cfg_t cfg;
    scale_cfg_default(&cfg);
    scale_core_init(&s, &cfg);
    int32_t stored = ZERO_RAW;
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, scale_core_tare(&s, &c, stored + 0.25 * CPK, 20.0, stored, true));
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, scale_core_tare(&s, &c, stored - 0.25 * CPK, 20.0, stored, true));
    scale_reading_t o = scale_core_step(&s, &c, stored, 10);
    TEST_ASSERT_EQUAL(ST_ZERO_ERROR, o.status);
    TEST_ASSERT_EQUAL(ST_OK, scale_core_tare(&s, &c, stored + 0.15 * CPK, 20.0, stored, true));
    TEST_ASSERT_EQUAL(stored + (int32_t)lround(0.15 * CPK), scale_core_zero_raw(&s));
}

TEST_CASE("test_tare_accepts_when_no_stored_zero", "[scale_core]")
{
    cal_t c;
    cal_init_default(&c);
    scale_core_t s;
    scale_cfg_t cfg;
    scale_cfg_default(&cfg);
    scale_core_init(&s, &cfg);
    scale_reading_t o = scale_core_step(&s, &c, 5, 1);
    TEST_ASSERT_EQUAL(ST_NOT_ZEROED, o.status);
    TEST_ASSERT_EQUAL(ST_OK, scale_core_tare(&s, &c, 1234567.4, 20.0, 99, false));
    TEST_ASSERT_EQUAL(1234567, scale_core_zero_raw(&s));
    TEST_ASSERT_EQUAL(1234567, scale_core_tare_raw(&s));
}

TEST_CASE("test_sensor_lost_gives_sensor_error_and_null_weight_flag", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    scale_reading_t o = feed_ms(&r, 1.0f, 2500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FALSE(o.null_weight);
    scale_core_sensor_lost(&r.s);
    o = scale_core_current(&r.s);
    TEST_ASSERT_EQUAL(ST_SENSOR_ERROR, o.status);
    TEST_ASSERT_TRUE(o.null_weight);
    TEST_ASSERT_FALSE(o.stable);
    o = feed_n(&r, 1.0f, 3);
    TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    o = feed_ms(&r, 1.0f, 2500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
}

TEST_CASE("test_status_names_match_server_strings", "[scale_core]")
{
    TEST_ASSERT_EQUAL_STRING("ok", sensor_status_name(ST_OK));
    TEST_ASSERT_EQUAL_STRING("unstable", sensor_status_name(ST_UNSTABLE));
    TEST_ASSERT_EQUAL_STRING("zero_error", sensor_status_name(ST_ZERO_ERROR));
    TEST_ASSERT_EQUAL_STRING("sensor_error", sensor_status_name(ST_SENSOR_ERROR));
    TEST_ASSERT_EQUAL_STRING("not_zeroed", sensor_status_name(ST_NOT_ZEROED));
    TEST_ASSERT_EQUAL_STRING("paused", sensor_status_name(ST_PAUSED));
}

static scale_reading_t feed_alternating(rig_t *r, int n)
{
    scale_reading_t o = scale_core_current(&r->s);
    for (int i = 0; i < n; i++) {
        r->t += 12;
        float kg = 0.5f + ((i & 1) ? 0.003f : -0.003f);
        o = scale_core_step(&r->s, &r->c, raw_for(kg), r->t);
    }
    return o;
}

TEST_CASE("test_stability_band_is_never_tighter_than_the_deadband", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 12, 1000);
    r.c.noise_counts = 30.0f;
    scale_reading_t o = feed_alternating(&r, 400);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    for (int i = 0; i < 400; i++) {
        r.t += 12;
        float kg = 0.5f + ((i & 1) ? 0.025f : -0.025f); /* 50 g peak to peak: beyond the +-20 g stable range */
        o = scale_core_step(&r.s, &r.c, raw_for(kg), r.t);
    }
    TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    r.noise = 0;
    o = feed_ms(&r, 0.5f, 2500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
}

static float headline(const scale_cfg_t *cfg, float *first_out)
{
    rig_t r;
    rig_init_cfg(&r, 12, 424242, cfg);
    scale_reading_t o = feed_ms(&r, 1.0f, 3000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    *first_out = o.kg;
    feed_ms(&r, 0.020f, 12000);
    o = feed_ms(&r, 1.020f, 3000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    return o.kg;
}

TEST_CASE("test_headline_remove_and_replace_reads_same", "[scale_core]")
{
    scale_cfg_t cfg;
    scale_cfg_default(&cfg);
    float first;
    float second = headline(&cfg, &first);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.0f, first);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, first, second);

    cfg.rezero_max_kg = 0.0f;
    second = headline(&cfg, &first);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.0f, first);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.020f, second);
    TEST_ASSERT_TRUE(fabsf(second - first) > 0.015f);
}

TEST_CASE("test_reset_filters_requires_fresh_window_and_keeps_zero", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    scale_reading_t o = feed_ms(&r, 2.0f, 4000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    scale_core_reset_filters(&r.s);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
    TEST_ASSERT_EQUAL(ST_UNSTABLE, scale_core_current(&r.s).status);
    for (int i = 0; i < SCALE_MEDIAN_SIZE + SCALE_WINDOW_SIZE - 1; i++) {
        o = feed_n(&r, 2.0f, 1);
        TEST_ASSERT_NOT_EQUAL(ST_OK, o.status);
        TEST_ASSERT_TRUE(o.null_weight);
    }
    uint32_t ms = ms_until_ok(&r, 2.0f, 5000);
    TEST_ASSERT_TRUE(ms != NEVER);
    TEST_ASSERT_TRUE(ms >= 1200);
    o = feed_ms(&r, 2.0f, 500);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 2.0f, o.kg);
    TEST_ASSERT_EQUAL(ZERO_RAW, scale_core_zero_raw(&r.s));
}

TEST_CASE("test_kg_valid_false_until_filters_refill_after_reset", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    scale_reading_t o = feed_ms(&r, 2.0f, 4000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_TRUE(o.kg_valid);
    scale_core_reset_filters(&r.s);
    TEST_ASSERT_FALSE(scale_core_current(&r.s).kg_valid);
    for (int i = 0; i < SCALE_MEDIAN_SIZE - 1; i++) {
        o = feed_n(&r, 2.0f, 1);
        TEST_ASSERT_FALSE(o.kg_valid);
        TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    }
    o = feed_n(&r, 2.0f, 1);
    TEST_ASSERT_TRUE(o.kg_valid);
    TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    TEST_ASSERT_TRUE(o.null_weight);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 2.0f, o.kg);
}

TEST_CASE("test_kg_valid_false_after_sensor_lost_and_tare", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    scale_reading_t o = feed_ms(&r, 2.0f, 4000);
    TEST_ASSERT_TRUE(o.kg_valid);
    scale_core_sensor_lost(&r.s);
    TEST_ASSERT_FALSE(scale_core_current(&r.s).kg_valid);
    TEST_ASSERT_EQUAL(ST_SENSOR_ERROR, scale_core_current(&r.s).status);
    TEST_ASSERT_EQUAL(ST_OK, scale_core_tare(&r.s, &r.c, ZERO_RAW, 20.0, 0, false));
    TEST_ASSERT_FALSE(scale_core_current(&r.s).kg_valid);
}

TEST_CASE("test_unstable_reading_carries_computed_kg_with_null_weight", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    scale_reading_t o = feed_ms(&r, 8.5f, 2000);
    TEST_ASSERT_EQUAL(ST_UNSTABLE, o.status);
    TEST_ASSERT_TRUE(o.null_weight);
    TEST_ASSERT_FALSE(o.stable);
    TEST_ASSERT_TRUE(o.kg_valid);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 8.5f, o.kg);
    o = feed_ms(&r, 8.5f, 3000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FALSE(o.null_weight);
    TEST_ASSERT_TRUE(o.kg_valid);
}

TEST_CASE("test_deadband_holds_within_20g_and_updates_outside", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    r.noise = 20;
    scale_reading_t o = feed_ms(&r, 1.0f, 4000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    float held = o.kg;
    TEST_ASSERT_FLOAT_WITHIN(0.02f, 1.0f, held);
    o = feed_ms(&r, 1.015f, 3000);
    TEST_ASSERT_EQUAL_FLOAT(held, o.kg);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    o = feed_ms(&r, 1.022f, 3000);
    TEST_ASSERT_TRUE(o.kg > held + 0.019f);
    TEST_ASSERT_FLOAT_WITHIN(0.004f, 1.022f, o.kg);
    o = feed_ms(&r, 1.060f, 4000);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 1.060f, o.kg);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
}

TEST_CASE("test_deadband_does_not_flag_unstable_for_noise_inside_20g", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    r.noise = 1500;
    TEST_ASSERT_TRUE(ms_until_ok(&r, 1.0f, 8000) != NEVER);
    for (int i = 0; i < 300; i++) {
        TEST_ASSERT_EQUAL(ST_OK, feed_n(&r, 1.0f, 1).status);
    }
}

TEST_CASE("test_20g_jitter_reads_stable_at_10_and_80_sps", "[scale_core]")
{
    static const uint32_t periods[] = { 100, 12 };
    for (int k = 0; k < 2; k++) {
        rig_t r;
        rig_init(&r, periods[k], 1000);
        r.noise = (int)(0.020f * CPK); /* uniform +-20 g on every raw sample */
        TEST_ASSERT_TRUE(ms_until_ok(&r, 1.0f, 8000) != NEVER);
        for (int i = 0; i < 300; i++) {
            scale_reading_t o = feed_n(&r, 1.0f, 1);
            TEST_ASSERT_EQUAL(ST_OK, o.status);
            TEST_ASSERT_FLOAT_WITHIN(0.020f, 1.0f, o.kg);
        }
    }
}

TEST_CASE("test_deadband_leaves_counts_and_tare_unfiltered", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    r.noise = 20;
    scale_reading_t o = feed_ms(&r, 1.0f, 4000);
    float held = o.kg;
    o = feed_ms(&r, 1.015f, 3000);
    TEST_ASSERT_EQUAL_FLOAT(held, o.kg);
    TEST_ASSERT_FLOAT_WITHIN(60.0f, 1.015f * CPK, o.mean_net_counts);
    const double tare_raw = ZERO_RAW + 3333.0;
    TEST_ASSERT_EQUAL(ST_OK, scale_core_tare(&r.s, &r.c, tare_raw, 20.0, 0, false));
    TEST_ASSERT_EQUAL_INT32(ZERO_RAW + 3333, scale_core_zero_raw(&r.s));
    scale_reading_t z = o;
    for (int i = 0; i < 12; i++) {
        r.t += r.period;
        z = scale_core_step(&r.s, &r.c, ZERO_RAW + 3333, r.t);
    }
    TEST_ASSERT_EQUAL_FLOAT(0.0f, z.kg);
}

TEST_CASE("test_deadband_reports_exact_zero_when_small_load_removed", "[scale_core]")
{
    rig_t r;
    rig_init(&r, 100, 1000);
    r.noise = 20;
    scale_reading_t o = feed_ms(&r, 0.015f, 5000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_FLOAT_WITHIN(0.004f, 0.015f, o.kg);
    o = feed_ms(&r, 0.0f, 5000);
    TEST_ASSERT_EQUAL(ST_OK, o.status);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, o.kg);
    o = feed_ms(&r, 0.004f, 3000);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, o.kg);
}
