#include <math.h>
#include "unity.h"
#include "buzzer.h"

#define TAG "[buzzer]"

TEST_CASE("test_buzzer_on_at_8_off_at_7_95_hysteresis", TAG)
{
    buzzer_state_t b = { .active = false };
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.0f, true));
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.99f, true));
    TEST_ASSERT_TRUE(buzzer_update(&b, 8.0f, true));
    TEST_ASSERT_TRUE(buzzer_update(&b, 7.99f, true));
    TEST_ASSERT_TRUE(buzzer_update(&b, 7.96f, true));
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.95f, true));
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.99f, true));
    TEST_ASSERT_TRUE(buzzer_update(&b, 9.0f, true));
}

TEST_CASE("test_buzzer_exact_edges", TAG)
{
    buzzer_state_t b = { .active = false };
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.9999f, true));
    TEST_ASSERT_TRUE(buzzer_update(&b, 8.0f, true));
    TEST_ASSERT_TRUE(buzzer_update(&b, 7.9501f, true));
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.95f, true));
    TEST_ASSERT_FALSE(b.active);
}

TEST_CASE("test_buzzer_off_when_unusable_or_nan", TAG)
{
    buzzer_state_t b = { .active = false };
    TEST_ASSERT_TRUE(buzzer_update(&b, 9.0f, true));
    TEST_ASSERT_FALSE(buzzer_update(&b, 9.0f, false));
    TEST_ASSERT_FALSE(b.active);
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.97f, true));
    TEST_ASSERT_TRUE(buzzer_update(&b, 9.0f, true));
    TEST_ASSERT_FALSE(buzzer_update(&b, NAN, true));
    TEST_ASSERT_FALSE(b.active);
    TEST_ASSERT_TRUE(buzzer_update(&b, 9.0f, true));
    TEST_ASSERT_FALSE(buzzer_update(&b, INFINITY, true));
    TEST_ASSERT_FALSE(b.active);
}

TEST_CASE("test_buzzer_unusable_clears_state_so_no_resume_in_band", TAG)
{
    buzzer_state_t b = { .active = true };
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.97f, false));
    TEST_ASSERT_FALSE(buzzer_update(&b, 7.97f, true));
}

TEST_CASE("test_buzzer_null_state_is_off", TAG)
{
    TEST_ASSERT_FALSE(buzzer_update(NULL, 9.0f, true));
}

static buzzer_input_t in(sensor_status_t st, float kg, bool valid)
{
    buzzer_input_t i = { .status = st, .kg = kg, .kg_valid = valid, .fresh = true };
    return i;
}

TEST_CASE("test_buzzer_unstable_8_5_kg_turns_on", TAG)
{
    buzzer_state_t b = { .active = false };
    buzzer_input_t i = in(ST_UNSTABLE, 8.5f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &i, 1000));
}

TEST_CASE("test_buzzer_alarm_stays_on_through_unstable_sample", TAG)
{
    buzzer_state_t b = { .active = false };
    buzzer_input_t s = in(ST_OK, 8.4f, true);
    buzzer_input_t u = in(ST_UNSTABLE, 8.2f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &s, 1000));
    TEST_ASSERT_TRUE(buzzer_decide(&b, &u, 1050));
    TEST_ASSERT_TRUE(buzzer_decide(&b, &s, 1100));
}

TEST_CASE("test_buzzer_chatter_stays_hysteretic_across_stable_unstable_flips", TAG)
{
    buzzer_state_t b = { .active = false };
    uint32_t t = 0;
    buzzer_input_t a = in(ST_OK, 7.99f, true);
    TEST_ASSERT_FALSE(buzzer_decide(&b, &a, t += 50));
    a = in(ST_UNSTABLE, 8.0f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &a, t += 50));
    a = in(ST_OK, 7.97f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &a, t += 50));
    a = in(ST_UNSTABLE, 7.99f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &a, t += 50));
    a = in(ST_OK, 7.96f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &a, t += 50));
    a = in(ST_UNSTABLE, 7.95f, true);
    TEST_ASSERT_FALSE(buzzer_decide(&b, &a, t += 50));
    a = in(ST_OK, 7.99f, true);
    TEST_ASSERT_FALSE(buzzer_decide(&b, &a, t += 50));
}

TEST_CASE("test_buzzer_unstable_without_kg_holds_then_off_after_3000_ms", TAG)
{
    buzzer_state_t b = { .active = false };
    buzzer_input_t v = in(ST_OK, 9.0f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &v, 10000));
    buzzer_input_t u = in(ST_UNSTABLE, 0.0f, false);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &u, 10050));
    TEST_ASSERT_TRUE(buzzer_decide(&b, &u, 12000));
    TEST_ASSERT_TRUE(buzzer_decide(&b, &u, 13000));
    TEST_ASSERT_FALSE(buzzer_decide(&b, &u, 13001));
    TEST_ASSERT_FALSE(b.active);
    TEST_ASSERT_FALSE(buzzer_decide(&b, &u, 13050));
}

TEST_CASE("test_buzzer_hold_never_turns_on_and_needs_prior_valid", TAG)
{
    buzzer_state_t b = { .active = false };
    buzzer_input_t u = in(ST_UNSTABLE, 0.0f, false);
    TEST_ASSERT_FALSE(buzzer_decide(&b, &u, 100));
    buzzer_state_t c = { .active = true };
    TEST_ASSERT_FALSE(buzzer_decide(&c, &u, 100));
}

TEST_CASE("test_buzzer_error_statuses_turn_off_at_once_and_clear_state", TAG)
{
    sensor_status_t bad[] = { ST_SENSOR_ERROR, ST_PAUSED, ST_ZERO_ERROR, ST_NOT_ZEROED };
    for (size_t k = 0; k < sizeof(bad) / sizeof(bad[0]); k++) {
        buzzer_state_t b = { .active = false };
        buzzer_input_t v = in(ST_OK, 9.0f, true);
        TEST_ASSERT_TRUE(buzzer_decide(&b, &v, 1000));
        buzzer_input_t e = in(bad[k], 9.0f, true);
        TEST_ASSERT_FALSE(buzzer_decide(&b, &e, 1050));
        TEST_ASSERT_FALSE(b.active);
        buzzer_input_t band = in(ST_OK, 7.97f, true);
        TEST_ASSERT_FALSE(buzzer_decide(&b, &band, 1100));
        buzzer_input_t u = in(ST_UNSTABLE, 0.0f, false);
        TEST_ASSERT_FALSE(buzzer_decide(&b, &u, 1150));
    }
}

TEST_CASE("test_buzzer_stale_and_nan_and_null_are_off", TAG)
{
    buzzer_state_t b = { .active = false };
    buzzer_input_t v = in(ST_OK, 9.0f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &v, 1000));
    v.fresh = false;
    TEST_ASSERT_FALSE(buzzer_decide(&b, &v, 1050));
    v = in(ST_OK, 9.0f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &v, 1100));
    v = in(ST_UNSTABLE, NAN, true);
    TEST_ASSERT_FALSE(buzzer_decide(&b, &v, 1150));
    v = in(ST_OK, 9.0f, true);
    TEST_ASSERT_TRUE(buzzer_decide(&b, &v, 1200));
    v = in(ST_OK, INFINITY, true);
    TEST_ASSERT_FALSE(buzzer_decide(&b, &v, 1250));
    TEST_ASSERT_FALSE(buzzer_decide(&b, NULL, 1300));
    TEST_ASSERT_FALSE(buzzer_decide(NULL, &v, 1300));
}
