#include <math.h>
#include <string.h>
#include "unity.h"
#include "boot_policy.h"
#include "learned_stats.h"
#include "legacy_pack.h"

TEST_CASE("test_boot_held_always_provisions", "[boot_policy]")
{
    TEST_ASSERT_EQUAL(BOOT_PROVISION, boot_policy_decide(true, true, false));
    TEST_ASSERT_EQUAL(BOOT_PROVISION, boot_policy_decide(true, true, true));
    TEST_ASSERT_EQUAL(BOOT_PROVISION, boot_policy_decide(true, false, false));
    TEST_ASSERT_EQUAL(BOOT_PROVISION, boot_policy_decide(true, false, true));
}

TEST_CASE("test_no_wifi_provisions_first_time", "[boot_policy]")
{
    TEST_ASSERT_EQUAL(BOOT_PROVISION, boot_policy_decide(false, false, false));
}

TEST_CASE("test_no_wifi_after_prov_timeout_stays_normal", "[boot_policy]")
{
    TEST_ASSERT_EQUAL(BOOT_NORMAL, boot_policy_decide(false, false, true));
}

TEST_CASE("test_wifi_ok_normal", "[boot_policy]")
{
    TEST_ASSERT_EQUAL(BOOT_NORMAL, boot_policy_decide(false, true, false));
    TEST_ASSERT_EQUAL(BOOT_NORMAL, boot_policy_decide(false, true, true));
}

TEST_CASE("test_stats_write_at_most_hourly", "[boot_policy]")
{
    TEST_ASSERT_FALSE(learned_stats_should_write(1000, 1000, 0.5f));
    TEST_ASSERT_FALSE(learned_stats_should_write(1000 + 3599, 1000, 0.5f));
    TEST_ASSERT_TRUE(learned_stats_should_write(1000 + 3600, 1000, 0.5f));
    TEST_ASSERT_TRUE(learned_stats_should_write(1000 + 7200, 1000, 0.5f));
}

TEST_CASE("test_stats_write_requires_material_change", "[boot_policy]")
{
    TEST_ASSERT_FALSE(learned_stats_should_write(100000, 0, 0.0f));
    TEST_ASSERT_FALSE(learned_stats_should_write(100000, 0, 0.099f));
    TEST_ASSERT_TRUE(learned_stats_should_write(100000, 0, 0.10f));
    TEST_ASSERT_TRUE(learned_stats_should_write(100000, 0, 2.0f));
}

TEST_CASE("test_stats_nan_change_never_writes", "[boot_policy]")
{
    TEST_ASSERT_FALSE(learned_stats_should_write(100000, 0, NAN));
}

TEST_CASE("test_stats_clock_wraparound", "[boot_policy]")
{
    TEST_ASSERT_FALSE(learned_stats_should_write(3598u, 0xFFFFFFFFu, 0.5f));
    TEST_ASSERT_TRUE(learned_stats_should_write(3600u - 1u, 0xFFFFFFFFu, 0.5f));
    TEST_ASSERT_FALSE(learned_stats_should_write(100u, 0xFFFFFFF0u, 0.5f));
}

static cal_t make_cal(float noise, float settle, float zero)
{
    cal_t c;
    memset(&c, 0, sizeof(c));
    c.noise_counts = noise;
    c.settle_ms_p90 = settle;
    c.zero_return_counts = zero;
    return c;
}

TEST_CASE("test_change_ratio_unchanged_is_zero", "[boot_policy]")
{
    cal_t a = make_cal(10.0f, 500.0f, 4.0f);
    cal_t b = a;
    TEST_ASSERT_EQUAL_FLOAT(0.0f, learned_change_ratio(&a, &b));
}

TEST_CASE("test_change_ratio_is_max_relative", "[boot_policy]")
{
    cal_t p = make_cal(10.0f, 500.0f, 4.0f);
    cal_t n = make_cal(11.0f, 600.0f, 4.0f);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.2f, learned_change_ratio(&n, &p));
    cal_t d = make_cal(5.0f, 500.0f, 4.0f);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.5f, learned_change_ratio(&d, &p));
}

TEST_CASE("test_change_ratio_from_zero_and_bad_values", "[boot_policy]")
{
    cal_t p = make_cal(0.0f, 0.0f, 0.0f);
    cal_t n = make_cal(3.0f, 0.0f, 0.0f);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, learned_change_ratio(&n, &p));
    cal_t bad = make_cal(NAN, INFINITY, 0.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, learned_change_ratio(&bad, &p));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, learned_change_ratio(NULL, &p));
}

TEST_CASE("test_legacy_pack_i32_le", "[boot_policy]")
{
    uint8_t b[4];
    legacy_pack_i32_le(0x01020304, b);
    TEST_ASSERT_EQUAL_UINT8(0x04, b[0]);
    TEST_ASSERT_EQUAL_UINT8(0x03, b[1]);
    TEST_ASSERT_EQUAL_UINT8(0x02, b[2]);
    TEST_ASSERT_EQUAL_UINT8(0x01, b[3]);
    legacy_pack_i32_le(-2, b);
    TEST_ASSERT_EQUAL_UINT8(0xFE, b[0]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, b[1]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, b[2]);
    TEST_ASSERT_EQUAL_UINT8(0xFF, b[3]);
    legacy_pack_i32_le(8, b);
    TEST_ASSERT_EQUAL_UINT8(8, b[0]);
    TEST_ASSERT_EQUAL_UINT8(0, b[3]);
}
