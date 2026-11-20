#include <math.h>
#include "unity.h"
#include "cal_session.h"

#define DT_MS 12u

static uint32_t lcg_state;

static void lcg_seed(uint32_t seed)
{
    lcg_state = seed;
}

static float lcg_noise(float amp)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    float u = (float)(lcg_state >> 8) / 16777216.0f;
    return (2.0f * u - 1.0f) * amp;
}

static cal_session_cfg_t default_cfg(void)
{
    cal_session_cfg_t c = {
        .noise_counts = 20.0f,
        .settle_timeout_ms = 20000,
        .measure_timeout_ms = 20000,
        .target_se_counts = 5.0f,
        .min_net_counts = 1000.0f,
        .sensor_gap_ms = 500,
    };
    return c;
}

static float noisy(float level)
{
    return level + lcg_noise(35.0f);
}

TEST_CASE("test_waits_while_reading_creeps", "[cal_session]")
{
    lcg_seed(1);
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    for (; t <= 4000; t += DT_MS) {
        float level = 100000.0f * (1.0f - expf(-(float)t / 800.0f));
        TEST_ASSERT_EQUAL(CALS_SETTLING, cal_session_feed(&s, noisy(level), t));
    }
    float final_level = 100000.0f * (1.0f - expf(-4000.0f / 800.0f));
    cal_session_state_t st = CALS_SETTLING;
    for (int i = 0; i < 100 && st == CALS_SETTLING; i++, t += DT_MS) {
        st = cal_session_feed(&s, noisy(final_level), t);
    }
    TEST_ASSERT_EQUAL(CALS_MEASURING, st);
}

static cal_session_state_t run_flat(cal_session_t *s, float level, int spike_at, float spike, uint32_t *t_end)
{
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    for (int i = 0; i < 5000 && st <= CALS_MEASURING; i++) {
        float v = noisy(level);
        if (i == spike_at) {
            v = spike;
        }
        t += DT_MS;
        st = cal_session_feed(s, v, t);
    }
    *t_end = t;
    return st;
}

TEST_CASE("test_measurement_ignores_spikes", "[cal_session]")
{
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t clean, spiked;
    uint32_t te;
    lcg_seed(7);
    cal_session_start(&clean, &cfg, 0);
    TEST_ASSERT_EQUAL(CALS_DONE, run_flat(&clean, 10000.0f, -1, 0.0f, &te));
    lcg_seed(7);
    cal_session_start(&spiked, &cfg, 0);
    TEST_ASSERT_EQUAL(CALS_DONE, run_flat(&spiked, 10000.0f, 40, 100000.0f, &te));
    cal_test_t a, b;
    uint32_t ms;
    TEST_ASSERT_TRUE(cal_session_result(&clean, &a, &ms));
    TEST_ASSERT_TRUE(cal_session_result(&spiked, &b, &ms));
    float se = b.sd / sqrtf((float)b.n);
    TEST_ASSERT_TRUE(fabsf(b.counts - a.counts) <= se + 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(10.0f, 10000.0f, b.counts);
}

TEST_CASE("test_stops_when_standard_error_reaches_target", "[cal_session]")
{
    lcg_seed(3);
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t te;
    TEST_ASSERT_EQUAL(CALS_DONE, run_flat(&s, 20000.0f, -1, 0.0f, &te));
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
    TEST_ASSERT_TRUE(te < ms + cfg.measure_timeout_ms / 2);
    TEST_ASSERT_TRUE(r.n >= 8);
    TEST_ASSERT_TRUE(r.n <= CALS_MAX_SAMPLES);
    TEST_ASSERT_TRUE(r.sd / sqrtf((float)r.n) <= cfg.target_se_counts);
    TEST_ASSERT_FLOAT_WITHIN(15.0f, 20000.0f, r.counts);
    uint32_t used = (te - ms) / DT_MS;
    TEST_ASSERT_TRUE(r.n <= used + 1);
    TEST_ASSERT_TRUE(r.n + 8 >= used);
}

TEST_CASE("test_never_settles_returns_FAIL_CREEP", "[cal_session]")
{
    lcg_seed(5);
    cal_session_cfg_t cfg = default_cfg();
    cfg.settle_timeout_ms = 3000;
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    while (t <= 3000 + 200) {
        t += DT_MS;
        st = cal_session_feed(&s, noisy(5.0f * (float)t), t);
        if (t < 3000) {
            TEST_ASSERT_EQUAL(CALS_SETTLING, st);
        }
    }
    TEST_ASSERT_EQUAL(CALS_FAIL_CREEP, st);
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_FALSE(cal_session_result(&s, &r, &ms));
}

TEST_CASE("test_net_below_min_returns_FAIL_SMALL", "[cal_session]")
{
    lcg_seed(9);
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t te;
    TEST_ASSERT_EQUAL(CALS_FAIL_SMALL, run_flat(&s, 300.0f, -1, 0.0f, &te));
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_FALSE(cal_session_result(&s, &r, &ms));
}

TEST_CASE("test_no_samples_returns_FAIL_SENSOR_via_tick", "[cal_session]")
{
    lcg_seed(11);
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 1000);
    TEST_ASSERT_EQUAL(CALS_SETTLING, cal_session_tick(&s, 1000 + cfg.sensor_gap_ms - 1));
    TEST_ASSERT_EQUAL(CALS_FAIL_SENSOR, cal_session_tick(&s, 1000 + cfg.sensor_gap_ms + 1));
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    for (int i = 0; i < 20; i++) {
        t += DT_MS;
        cal_session_feed(&s, noisy(5000.0f), t);
    }
    TEST_ASSERT_EQUAL(CALS_MEASURING, s.state);
    TEST_ASSERT_EQUAL(CALS_MEASURING, cal_session_tick(&s, t + cfg.sensor_gap_ms - 1));
    TEST_ASSERT_EQUAL(CALS_FAIL_SENSOR, cal_session_tick(&s, t + cfg.sensor_gap_ms + 1));
}

TEST_CASE("test_result_false_until_DONE", "[cal_session]")
{
    lcg_seed(13);
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_FALSE(cal_session_result(&s, &r, &ms));
    uint32_t t = 0;
    for (int i = 0; i < 30; i++) {
        t += DT_MS;
        cal_session_feed(&s, noisy(8000.0f), t);
    }
    TEST_ASSERT_FALSE(cal_session_result(&s, &r, &ms));
    TEST_ASSERT_TRUE(cal_session_progress(&s) < 1.0f);
    uint32_t te;
    cal_session_start(&s, &cfg, 0);
    TEST_ASSERT_EQUAL(CALS_DONE, run_flat(&s, 8000.0f, -1, 0.0f, &te));
    TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, cal_session_progress(&s));
}

TEST_CASE("test_settle_ms_reported", "[cal_session]")
{
    lcg_seed(17);
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 5000);
    uint32_t t = 5000;
    for (; t < 5000 + 1000; t += DT_MS) {
        float level = 30000.0f * (1.0f - expf(-(float)(t - 5000) / 150.0f));
        cal_session_feed(&s, noisy(level), t);
    }
    cal_session_state_t st = CALS_SETTLING;
    uint32_t t_meas = 0;
    while (st != CALS_DONE && t < 5000 + 30000) {
        t += DT_MS;
        st = cal_session_feed(&s, noisy(30000.0f), t);
        if (st == CALS_MEASURING && t_meas == 0) {
            t_meas = t;
        }
    }
    TEST_ASSERT_EQUAL(CALS_DONE, st);
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
    TEST_ASSERT_TRUE(ms > 1000);
    TEST_ASSERT_TRUE(ms < 3000);
    TEST_ASSERT_TRUE(t_meas != 0);
    TEST_ASSERT_EQUAL_UINT32(t_meas - 5000, ms);
}
