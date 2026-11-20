#include <math.h>
#include "unity.h"
#include "cal_model.h"

static cal_test_t mk(float counts, float sd, uint16_t n)
{
    cal_test_t t = { .counts = counts, .sd = sd, .n = n, .seq = 0 };
    return t;
}

TEST_CASE("test_default_factor_gives_1kg_at_210893_counts", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, cal_counts_to_kg(&c, 210893.0f));
}

TEST_CASE("test_add_test_rejects_range", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    cal_test_t t = mk(210893.0f, 5.0f, 20);
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 0.0f, t, false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, -1.0f, t, false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 10.5f, t, false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, NAN, t, false));
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
}

TEST_CASE("test_same_weight_within_1g_merges_into_one_point", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.000f, mk(210000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0008f, mk(210100.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(2, c.points[0].ntests);
}

TEST_CASE("test_fade_keeps_last_10_tests", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    for (int i = 0; i < 12; i++) {
        TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.000f, mk(210000.0f + (float)i, 5.0f, 20), false));
    }
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(10, c.points[0].ntests);
    TEST_ASSERT_EQUAL_FLOAT(210002.0f, c.points[0].tests[0].counts);
    TEST_ASSERT_EQUAL_FLOAT(210011.0f, c.points[0].tests[9].counts);
}

TEST_CASE("test_weighted_mean_prefers_low_noise_test", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(210000.0f, 2.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(210400.0f, 200.0f, 20), false));
    float m = cal_point_counts(&c.points[0]);
    TEST_ASSERT_TRUE(m > 210000.0f);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 210000.0f, m);
}

TEST_CASE("test_table_full_returns_ERR_FULL_and_changes_nothing", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    for (int i = 1; i <= 8; i++) {
        TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, (float)i, mk(200000.0f * (float)i, 5.0f, 20), false));
    }
    cal_t before = c;
    TEST_ASSERT_EQUAL(CAL_ERR_FULL, cal_add_test(&c, 9.0f, mk(1800000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(cal_t));
}

TEST_CASE("test_order_violation_returns_ERR_ORDER", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200000.0f, 5.0f, 20), false));
    cal_t before = c;
    TEST_ASSERT_EQUAL(CAL_ERR_ORDER, cal_add_test(&c, 2.0f, mk(150000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(cal_t));
}

TEST_CASE("test_polarity_detected_from_first_point", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(-200000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_UINT8(1, c.polarity_neg);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, cal_counts_to_kg(&c, -200000.0f));
}
