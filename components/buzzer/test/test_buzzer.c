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
