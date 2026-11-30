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

TEST_CASE("test_waits_while_reading_creeps_fallback_without_known_mass", "[cal_session]")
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
    for (int i = 0; i < 300 && st == CALS_SETTLING; i++, t += DT_MS) {
        st = cal_session_feed(&s, noisy(final_level), t);
    }
    TEST_ASSERT_EQUAL(CALS_MEASURING, st);
}

static cal_session_state_t run_flat_dt(cal_session_t *s, float level, uint32_t dt, int spike_meas_idx, float spike, bool *spike_in_meas, uint32_t *t_end)
{
    uint32_t t = 0;
    int meas_count = 0;
    cal_session_state_t st = CALS_SETTLING;
    for (int i = 0; i < 20000 && st <= CALS_MEASURING; i++) {
        float v = noisy(level);
        bool measuring_now = (st == CALS_MEASURING);
        if (measuring_now) {
            if (meas_count == spike_meas_idx) {
                v = spike;
                if (spike_in_meas) {
                    *spike_in_meas = true;
                }
            }
            meas_count++;
        }
        t += dt;
        st = cal_session_feed(s, v, t);
    }
    *t_end = t;
    return st;
}

static cal_session_state_t run_flat(cal_session_t *s, float level, int spike_meas_idx, float spike, uint32_t *t_end)
{
    return run_flat_dt(s, level, DT_MS, spike_meas_idx, spike, NULL, t_end);
}

TEST_CASE("test_measurement_ignores_spikes", "[cal_session]")
{
    cal_session_cfg_t cfg = default_cfg();
    cfg.target_se_counts = 3.0f;
    cal_session_t clean, spiked;
    uint32_t te, te_clean;
    bool consumed = false;
    lcg_seed(7);
    cal_session_start(&clean, &cfg, 0);
    TEST_ASSERT_EQUAL(CALS_DONE, run_flat(&clean, 10000.0f, -1, 0.0f, &te_clean));
    lcg_seed(7);
    cal_session_start(&spiked, &cfg, 0);
    TEST_ASSERT_EQUAL(CALS_DONE, run_flat_dt(&spiked, 10000.0f, DT_MS, 9, 100000.0f, &consumed, &te));
    TEST_ASSERT_TRUE(consumed);
    TEST_ASSERT_TRUE(te <= te_clean + 3 * DT_MS);
    cal_test_t a, b;
    uint32_t ms;
    TEST_ASSERT_TRUE(cal_session_result(&clean, &a, &ms));
    TEST_ASSERT_TRUE(cal_session_result(&spiked, &b, &ms));
    float se = b.sd / sqrtf((float)b.n);
    TEST_ASSERT_TRUE(fabsf(b.counts - a.counts) <= se);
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
    uint32_t cap_used = used < CALS_MAX_SAMPLES ? used : CALS_MAX_SAMPLES;
    TEST_ASSERT_TRUE(r.n <= used + 1);
    TEST_ASSERT_TRUE(r.n + 8 >= cap_used);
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
    cfg.target_se_counts = 0.01f;
    cal_session_start(&s, &cfg, 0);
    t = 0;
    for (int i = 0; i < 400; i++) {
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
    TEST_ASSERT_TRUE(ms >= CALS_MIN_SETTLE_MS);
    TEST_ASSERT_TRUE(ms < CALS_MIN_SETTLE_MS + 1500);
    TEST_ASSERT_TRUE(t_meas != 0);
    TEST_ASSERT_EQUAL_UINT32(t_meas - 5000, ms);
}

static void creep_stays_settling(uint32_t dt)
{
    lcg_seed(21);
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    for (uint32_t t = dt; t <= 8000; t += dt) {
        float level = 20000.0f + 160.0f * ((float)t / 1000.0f);
        TEST_ASSERT_EQUAL(CALS_SETTLING, cal_session_feed(&s, noisy(level), t));
    }
}

TEST_CASE("test_slow_creep_stays_settling_at_10_and_80_sps_fallback_without_known_mass", "[cal_session]")
{
    creep_stays_settling(100);
    creep_stays_settling(12);
}

TEST_CASE("test_flat_stream_settles_at_10_and_80_sps", "[cal_session]")
{
    static const uint32_t dts[] = { 100, 12 };
    for (int k = 0; k < 2; k++) {
        lcg_seed(23 + (uint32_t)k);
        cal_session_cfg_t cfg = default_cfg();
        cal_session_t s;
        cal_session_start(&s, &cfg, 0);
        uint32_t te;
        cal_session_state_t st = run_flat_dt(&s, 20000.0f, dts[k], -1, 0.0f, NULL, &te);
        TEST_ASSERT_EQUAL(CALS_DONE, st);
        cal_test_t r;
        uint32_t ms;
        TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
        TEST_ASSERT_TRUE(ms >= CALS_MIN_SETTLE_MS && ms <= CALS_MIN_SETTLE_MS + 1500);
        TEST_ASSERT_FLOAT_WITHIN(15.0f, 20000.0f, r.counts);
    }
}

TEST_CASE("test_creep_during_measuring_returns_to_settling_fallback_without_known_mass", "[cal_session]")
{
    lcg_seed(29);
    cal_session_cfg_t cfg = default_cfg();
    cfg.target_se_counts = 0.01f;
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    while (st != CALS_MEASURING && t < 5000) {
        t += DT_MS;
        st = cal_session_feed(&s, noisy(20000.0f), t);
    }
    TEST_ASSERT_EQUAL(CALS_MEASURING, st);
    uint32_t t0 = t;
    bool back = false;
    while (t < t0 + 3000) {
        t += DT_MS;
        st = cal_session_feed(&s, noisy(20000.0f + 400.0f * (float)(t - t0) / 1000.0f), t);
        if (st == CALS_SETTLING) {
            back = true;
            break;
        }
        TEST_ASSERT_EQUAL(CALS_MEASURING, st);
    }
    TEST_ASSERT_TRUE(back);
    TEST_ASSERT_EQUAL_UINT16(0, s.n_samples);
}

TEST_CASE("test_noisy_stream_returns_FAIL_NOISY", "[cal_session]")
{
    lcg_seed(31);
    cal_session_cfg_t cfg = default_cfg();
    cfg.noise_counts = 300.0f;
    cfg.measure_timeout_ms = 4000;
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    while (st <= CALS_MEASURING && t < 30000) {
        t += DT_MS;
        st = cal_session_feed(&s, 20000.0f + lcg_noise(400.0f), t);
    }
    TEST_ASSERT_EQUAL(CALS_FAIL_NOISY, st);
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_FALSE(cal_session_result(&s, &r, &ms));
}

TEST_CASE("test_flat_stream_needs_min_settle_and_min_measure_at_10_and_80_sps", "[cal_session]")
{
    static const uint32_t dts[] = { 100, 12 };
    for (int k = 0; k < 2; k++) {
        lcg_seed(41 + (uint32_t)k);
        cal_session_cfg_t cfg = default_cfg();
        cal_session_t s;
        cal_session_start(&s, &cfg, 0);
        uint32_t te;
        TEST_ASSERT_EQUAL(CALS_DONE, run_flat_dt(&s, 20000.0f, dts[k], -1, 0.0f, NULL, &te));
        cal_test_t r;
        uint32_t ms;
        TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
        TEST_ASSERT_TRUE(ms >= CALS_MIN_SETTLE_MS);
        TEST_ASSERT_TRUE(te - ms >= CALS_MIN_MEASURE_MS);
        TEST_ASSERT_TRUE(te - ms <= CALS_MIN_MEASURE_MS + 2 * dts[k]);
        TEST_ASSERT_TRUE(r.n >= 8);
    }
}

TEST_CASE("test_never_declares_settled_before_three_seconds_even_when_flat", "[cal_session]")
{
    lcg_seed(43);
    cal_session_cfg_t cfg = default_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    for (uint32_t t = 12; t < CALS_MIN_SETTLE_MS; t += 12) {
        TEST_ASSERT_EQUAL(CALS_SETTLING, cal_session_feed(&s, noisy(20000.0f), t));
    }
}

TEST_CASE("test_creeping_stream_fails_creep_at_30_s_with_default_timeouts_fallback_without_known_mass", "[cal_session]")
{
    lcg_seed(47);
    cal_session_cfg_t cfg = default_cfg();
    cfg.settle_timeout_ms = 30000;
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    cal_session_state_t st = CALS_SETTLING;
    uint32_t t = 0;
    while (t < 29900) {
        t += 100;
        st = cal_session_feed(&s, noisy(20000.0f + 160.0f * ((float)t / 1000.0f)), t);
        TEST_ASSERT_EQUAL(CALS_SETTLING, st);
    }
    while (t < 30200 && st == CALS_SETTLING) {
        t += 100;
        st = cal_session_feed(&s, noisy(20000.0f + 160.0f * ((float)t / 1000.0f)), t);
    }
    TEST_ASSERT_EQUAL(CALS_FAIL_CREEP, st);
    TEST_ASSERT_TRUE(t >= 30000);
}

#define KG1_NET 109300.0f
#define KG1_SD 110.0f

static float gauss(float sd)
{
    float a = 0.0f;
    for (int i = 0; i < 4; i++) {
        a += lcg_noise(1.0f);
    }
    return a * sd * 0.8660254f;
}

static cal_session_cfg_t kg1_cfg(void)
{
    cal_session_cfg_t c = default_cfg();
    c.noise_counts = 50.0f;
    c.settle_timeout_ms = 30000;
    c.measure_timeout_ms = 20000;
    c.target_se_counts = 220.0f;
    c.known_mass_g = 1000.0f;
    c.tolerance_g = CALS_TOLERANCE_G;
    c.sensor_gap_ms = 2000;
    return c;
}

TEST_CASE("test_1kg_with_sd_110_settles_in_seconds", "[cal_session]")
{
    static const uint32_t dts[] = { 100, 12 };
    for (int k = 0; k < 2; k++) {
        lcg_seed(61 + (uint32_t)k);
        cal_session_cfg_t cfg = kg1_cfg();
        cal_session_t s;
        cal_session_start(&s, &cfg, 0);
        uint32_t t = 0;
        cal_session_state_t st = CALS_SETTLING;
        while (st <= CALS_MEASURING && t < 10000) {
            t += dts[k];
            /* sd 110 counts (about 1 g) with 20 counts/s creep, far inside the 20 g tolerance */
            st = cal_session_feed(&s, KG1_NET + 20.0f * (float)t / 1000.0f + gauss(KG1_SD), t);
        }
        TEST_ASSERT_EQUAL(CALS_DONE, st);
        TEST_ASSERT_TRUE(t <= 8000);
        cal_test_t r;
        uint32_t ms;
        TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
        TEST_ASSERT_TRUE(ms <= 5500);
        TEST_ASSERT_FLOAT_WITHIN(260.0f, KG1_NET, r.counts); /* includes the 20 counts/s test creep */
        TEST_ASSERT_TRUE(s.noise_eff > 55.0f && s.noise_eff < 170.0f);
    }
}

TEST_CASE("test_1kg_unsettled_creep_still_fails_creep", "[cal_session]")
{
    lcg_seed(71);
    cal_session_cfg_t cfg = kg1_cfg();
    cfg.settle_timeout_ms = 6000;
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    /* about 73 g/s, well over the limits */
    while (st == CALS_SETTLING && t < 8000) {
        t += 100;
        st = cal_session_feed(&s, KG1_NET + 8000.0f * (float)t / 1000.0f + gauss(KG1_SD), t);
        if (t < 6000) {
            TEST_ASSERT_EQUAL(CALS_SETTLING, st);
        }
    }
    TEST_ASSERT_EQUAL(CALS_FAIL_CREEP, st);
}

TEST_CASE("test_1kg_creep_during_measuring_returns_to_settling", "[cal_session]")
{
    lcg_seed(73);
    cal_session_cfg_t cfg = kg1_cfg();
    cfg.target_se_counts = 0.01f;
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    while (st != CALS_MEASURING && t < 5000) {
        t += 100;
        st = cal_session_feed(&s, KG1_NET + gauss(KG1_SD), t);
    }
    TEST_ASSERT_EQUAL(CALS_MEASURING, st);
    uint32_t t0 = t;
    bool back = false;
    while (t < t0 + 3000 && !back) {
        t += 100;
        back = cal_session_feed(&s, KG1_NET + 8000.0f * (float)(t - t0) / 1000.0f + gauss(KG1_SD), t) == CALS_SETTLING;
    }
    TEST_ASSERT_TRUE(back);
    TEST_ASSERT_FALSE(cal_session_was_steady(&s));
}

TEST_CASE("test_absent_or_tiny_weight_fails_small_with_known_mass", "[cal_session]")
{
    static const float levels[] = { 0.0f, 300.0f, 900.0f };
    for (int k = 0; k < 3; k++) {
        lcg_seed(81 + (uint32_t)k);
        cal_session_cfg_t cfg = kg1_cfg();
        cal_session_t s;
        cal_session_start(&s, &cfg, 0);
        uint32_t t = 0;
        cal_session_state_t st = CALS_SETTLING;
        while (st <= CALS_MEASURING && t < 40000) {
            t += 100;
            st = cal_session_feed(&s, levels[k] + gauss(30.0f), t);
        }
        TEST_ASSERT_EQUAL(CALS_FAIL_SMALL, st);
    }
}

TEST_CASE("test_stuck_sensor_still_fails_sensor", "[cal_session]")
{
    lcg_seed(91);
    cal_session_cfg_t cfg = kg1_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    for (uint32_t t = 100; t <= 1000; t += 100) {
        cal_session_feed(&s, KG1_NET + gauss(KG1_SD), t);
    }
    TEST_ASSERT_EQUAL(CALS_FAIL_SENSOR, cal_session_tick(&s, 1000 + cfg.sensor_gap_ms + 1));
}

TEST_CASE("test_typed_mass_far_too_small_does_not_loosen_settle", "[cal_session]")
{
    lcg_seed(95);
    cal_session_cfg_t cfg = kg1_cfg();
    cfg.known_mass_g = 100.0f;
    cfg.settle_timeout_ms = 6000;
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    /* 5 % of net is the cap: 40000 counts/s creep (about 366 g/s) must not pass */
    while (st == CALS_SETTLING && t < 8000) {
        t += 100;
        st = cal_session_feed(&s, KG1_NET + 40000.0f * (float)t / 1000.0f + gauss(KG1_SD), t);
    }
    TEST_ASSERT_EQUAL(CALS_FAIL_CREEP, st);
}

TEST_CASE("test_1kg_placed_after_session_start_settles_in_seconds", "[cal_session]")
{
    lcg_seed(101);
    cal_session_cfg_t cfg = kg1_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    while (st <= CALS_MEASURING && t < 12000) {
        t += 100;
        float ramp = t < 1500 ? (float)t / 1500.0f : 1.0f;
        st = cal_session_feed(&s, KG1_NET * ramp + gauss(KG1_SD), t);
    }
    TEST_ASSERT_EQUAL(CALS_DONE, st);
    TEST_ASSERT_TRUE(t <= 8000);
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
    TEST_ASSERT_FLOAT_WITHIN(300.0f, KG1_NET, r.counts);
}

#define BIAS_MAX (CALS_TOLERANCE_G * KG1_NET / 1000.0f)

static float prof_rate;
static float prof_tau;

static float prof_ramp(float ts)
{
    return KG1_NET + prof_rate * ts;
}

static float prof_exp(float ts)
{
    return KG1_NET * (1.0f - expf(-ts / prof_tau));
}

/* production path (known mass 1 kg): either a FAIL result or a mean within the bias limit of the true 109300 */
static void run_profile(uint32_t dt, float (*lvl)(float), uint32_t seed)
{
    lcg_seed(seed);
    cal_session_cfg_t cfg = kg1_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    while (st <= CALS_MEASURING && t < 60000) {
        t += dt;
        st = cal_session_feed(&s, lvl((float)t / 1000.0f) + gauss(KG1_SD), t);
    }
    if (st == CALS_DONE) {
        cal_test_t r;
        uint32_t ms;
        TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
        TEST_ASSERT_FLOAT_WITHIN(BIAS_MAX, KG1_NET, r.counts);
    } else {
        TEST_ASSERT_TRUE(st == CALS_FAIL_CREEP || st == CALS_FAIL_NOISY);
    }
}

TEST_CASE("test_1kg_linear_ramp_bias_within_quarter_percent_or_fails", "[cal_session]")
{
    static const float g_per_s[] = { 19.0f, 5.0f, 1.0f };
    static const uint32_t dts[] = { 100, 25, 12 };
    for (int k = 0; k < 3; k++) {
        for (int d = 0; d < 3; d++) {
            prof_rate = g_per_s[k] * KG1_NET / 1000.0f;
            run_profile(dts[d], prof_ramp, 111 + (uint32_t)(k * 3 + d));
        }
    }
}

TEST_CASE("test_1kg_exponential_settle_bias_within_quarter_percent_or_fails", "[cal_session]")
{
    static const float taus[] = { 2.0f, 5.0f, 8.0f };
    static const uint32_t dts[] = { 100, 25, 12 };
    for (int k = 0; k < 3; k++) {
        for (int d = 0; d < 3; d++) {
            prof_tau = taus[k];
            run_profile(dts[d], prof_exp, 131 + (uint32_t)(k * 3 + d));
        }
    }
}

TEST_CASE("test_1kg_steady_sd_110_settles_in_seconds_with_small_bias_at_10_and_80_sps", "[cal_session]")
{
    static const uint32_t dts[] = { 100, 12 };
    for (int k = 0; k < 2; k++) {
        for (uint32_t seed = 0; seed < 8; seed++) {
            lcg_seed(151 + seed * 7 + (uint32_t)k);
            cal_session_cfg_t cfg = kg1_cfg();
            cal_session_t s;
            cal_session_start(&s, &cfg, 0);
            uint32_t t = 0;
            cal_session_state_t st = CALS_SETTLING;
            while (st <= CALS_MEASURING && t < 12000) {
                t += dts[k];
                st = cal_session_feed(&s, KG1_NET + gauss(KG1_SD), t);
            }
            TEST_ASSERT_EQUAL(CALS_DONE, st);
            TEST_ASSERT_TRUE(t <= 9000);
            cal_test_t r;
            uint32_t ms;
            TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
            TEST_ASSERT_TRUE(ms <= 6000);
            TEST_ASSERT_FLOAT_WITHIN(BIAS_MAX, KG1_NET, r.counts);
            TEST_ASSERT_TRUE(cal_session_was_steady(&s));
        }
    }
}

TEST_CASE("test_1kg_slow_creep_stays_settling_and_fails_creep_at_10_and_80_sps", "[cal_session]")
{
    static const uint32_t dts[] = { 100, 12 };
    for (int k = 0; k < 2; k++) {
        lcg_seed(171 + (uint32_t)k);
        cal_session_cfg_t cfg = kg1_cfg();
        cal_session_t s;
        cal_session_start(&s, &cfg, 0);
        cal_session_state_t st = CALS_SETTLING;
        uint32_t t = 0;
        /* 12 g/s: above the 50 g over 10 s bias budget (5 g/s), so it must never be saved */
        while (st == CALS_SETTLING && t < 31000) {
            t += dts[k];
            st = cal_session_feed(&s, KG1_NET + 12.0f * KG1_NET / 1000.0f * (float)t / 1000.0f + gauss(KG1_SD), t);
        }
        TEST_ASSERT_EQUAL(CALS_FAIL_CREEP, st);
        TEST_ASSERT_TRUE(t >= 30000);
    }
}

/* +-20 g of load cell jitter at 1 kg (and 5 kg, 10 kg cell): calibration must finish, within 20 g of the true level */
static void jitter_case(float net, float kg, float jitter_g, bool gaussian, uint32_t dt, uint32_t seed)
{
    lcg_seed(seed);
    cal_session_cfg_t cfg = kg1_cfg();
    cfg.known_mass_g = kg * 1000.0f;
    cfg.target_se_counts = (CALS_TOLERANCE_G / 10.0f) * net / (kg * 1000.0f); /* a tenth of the tolerance, as cal_flow sets it */
    float amp = jitter_g * net / (kg * 1000.0f);
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    while (st <= CALS_MEASURING && t < 30000) {
        t += dt;
        float n = gaussian ? gauss(amp / 2.0f) : lcg_noise(amp); /* gaussian: 2 sigma = jitter */
        st = cal_session_feed(&s, net + n, t);
    }
    TEST_ASSERT_EQUAL(CALS_DONE, st);
    TEST_ASSERT_TRUE(t <= 20000);
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
    TEST_ASSERT_FLOAT_WITHIN(CALS_TOLERANCE_G * net / (kg * 1000.0f), net, r.counts);
}

TEST_CASE("test_1kg_with_20g_jitter_calibrates_at_10_and_80_sps", "[cal_session]")
{
    static const uint32_t dts[] = { 100, 12 };
    for (int k = 0; k < 2; k++) {
        for (uint32_t seed = 0; seed < 6; seed++) {
            jitter_case(KG1_NET, 1.0f, 20.0f, false, dts[k], 201 + seed * 5 + (uint32_t)k);
            jitter_case(KG1_NET, 1.0f, 20.0f, true, dts[k], 251 + seed * 5 + (uint32_t)k);
            jitter_case(5.0f * KG1_NET, 5.0f, 20.0f, false, dts[k], 301 + seed * 5 + (uint32_t)k);
        }
    }
}

TEST_CASE("test_1kg_with_50g_jitter_calibrates_at_10_and_80_sps", "[cal_session]")
{
    static const uint32_t dts[] = { 100, 12 };
    for (int k = 0; k < 2; k++) {
        for (uint32_t seed = 0; seed < 6; seed++) {
            jitter_case(KG1_NET, 1.0f, 50.0f, false, dts[k], 401 + seed * 5 + (uint32_t)k);
            jitter_case(KG1_NET, 1.0f, 50.0f, true, dts[k], 451 + seed * 5 + (uint32_t)k);
            jitter_case(5.0f * KG1_NET, 5.0f, 50.0f, false, dts[k], 501 + seed * 5 + (uint32_t)k);
        }
    }
}

TEST_CASE("test_1kg_with_20g_jitter_and_fast_creep_still_fails", "[cal_session]")
{
    lcg_seed(351);
    cal_session_cfg_t cfg = kg1_cfg();
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    /* 12 g/s creep: 120 g over the 10 s bias horizon, over twice the 50 g budget */
    while (st <= CALS_MEASURING && t < 40000) {
        t += 100;
        st = cal_session_feed(&s, KG1_NET + 12.0f * KG1_NET / 1000.0f * (float)t / 1000.0f + lcg_noise(20.0f * KG1_NET / 1000.0f), t);
    }
    TEST_ASSERT_TRUE(st == CALS_FAIL_CREEP || st == CALS_FAIL_NOISY);
}

TEST_CASE("test_no_known_mass_falls_back_to_measured_noise_rules", "[cal_session]")
{
    lcg_seed(121);
    cal_session_cfg_t cfg = kg1_cfg();
    cfg.known_mass_g = 0.0f;
    cal_session_t s;
    cal_session_start(&s, &cfg, 0);
    uint32_t t = 0;
    cal_session_state_t st = CALS_SETTLING;
    while (st <= CALS_MEASURING && t < 30000) {
        t += 100;
        st = cal_session_feed(&s, KG1_NET + gauss(KG1_SD), t);
        if (t < CALS_MIN_SETTLE_MS) {
            TEST_ASSERT_EQUAL(CALS_SETTLING, st);
        }
    }
    TEST_ASSERT_EQUAL(CALS_DONE, st);
    cal_test_t r;
    uint32_t ms;
    TEST_ASSERT_TRUE(cal_session_result(&s, &r, &ms));
    TEST_ASSERT_TRUE(ms >= CALS_MIN_SETTLE_MS);
    TEST_ASSERT_FLOAT_WITHIN(150.0f, KG1_NET, r.counts);

    cfg.settle_timeout_ms = 6000;
    cal_session_start(&s, &cfg, 0);
    t = 0;
    st = CALS_SETTLING;
    while (st == CALS_SETTLING && t < 8000) {
        t += 100;
        st = cal_session_feed(&s, KG1_NET + 8000.0f * (float)t / 1000.0f + gauss(KG1_SD), t);
    }
    TEST_ASSERT_EQUAL(CALS_FAIL_CREEP, st);
}
