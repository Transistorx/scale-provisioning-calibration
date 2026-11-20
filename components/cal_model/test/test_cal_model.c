#include <math.h>
#include "unity.h"
#include "cal_model.h"

static cal_test_t mk(float counts, float sd, uint16_t n)
{
    cal_test_t t = { .counts = counts, .sd = sd, .n = n, .seq = 0 };
    return t;
}

static void add_pts(cal_t *c, const float *kg, const float *counts, int n)
{
    for (int i = 0; i < n; i++) {
        TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(c, kg[i], mk(counts[i], 5.0f, 20), false));
    }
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

TEST_CASE("test_model_is_line_with_fewer_than_3_points", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f };
    const float counts[] = { 200000.0f, 450000.0f };
    add_pts(&c, kg, counts, 2);
    c.model = CAL_MODEL_PIECEWISE;
    cal_select_model(&c);
    TEST_ASSERT_EQUAL(CAL_MODEL_LINE, c.model);
}

TEST_CASE("test_perfectly_linear_data_selects_line", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f, 4.0f, 6.0f, 8.0f };
    const float counts[] = { 200000.0f, 400000.0f, 800000.0f, 1200000.0f, 1600000.0f };
    add_pts(&c, kg, counts, 5);
    TEST_ASSERT_EQUAL(CAL_MODEL_LINE, c.model);
}

TEST_CASE("test_curved_data_selects_piecewise", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f, 4.0f, 6.0f, 8.0f };
    const float counts[] = { 200000.0f, 400000.0f, 880000.0f, 1320000.0f, 1760000.0f };
    add_pts(&c, kg, counts, 5);
    TEST_ASSERT_EQUAL(CAL_MODEL_PIECEWISE, c.model);
}

TEST_CASE("test_leave_one_out_prefers_simpler_on_noise_only_differences", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f, 4.0f, 6.0f, 8.0f };
    const float counts[] = { 200200.0f, 399700.0f, 800400.0f, 1199500.0f, 1600600.0f };
    add_pts(&c, kg, counts, 5);
    TEST_ASSERT_EQUAL(CAL_MODEL_LINE, c.model);
}

TEST_CASE("test_outlier_needs_confirm_and_leaves_table_unchanged", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200000.0f + (float)i, 5.0f, 20), false));
    }
    cal_t before = c;
    TEST_ASSERT_EQUAL(CAL_NEEDS_CONFIRM_OUTLIER, cal_add_test(&c, 1.0f, mk(210000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_MEMORY(&before, &c, sizeof(cal_t));
}

TEST_CASE("test_outlier_accepted_with_confirm", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200000.0f + (float)i, 5.0f, 20), false));
    }
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(210000.0f, 5.0f, 20), true));
    TEST_ASSERT_EQUAL_UINT8(4, c.points[0].ntests);
}

TEST_CASE("test_outlier_not_checked_with_fewer_than_3_tests", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200002.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(210000.0f, 5.0f, 20), false));
}

TEST_CASE("test_sanity_flags_1000_typed_for_1_kg", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200000.0f, 5.0f, 20), false));
    cal_sanity_t s = cal_sanity(&c, 5.0f, 200000.0f);
    TEST_ASSERT_TRUE(s.needs_confirm);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, s.predicted_kg);
    s = cal_sanity(&c, 1.02f, 200000.0f);
    TEST_ASSERT_FALSE(s.needs_confirm);
}

TEST_CASE("test_sanity_band_is_20_percent_both_sides", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200000.0f, 5.0f, 20), false));
    TEST_ASSERT_FALSE(cal_sanity(&c, 1.15f, 200000.0f).needs_confirm);
    TEST_ASSERT_FALSE(cal_sanity(&c, 0.85f, 200000.0f).needs_confirm);
    TEST_ASSERT_TRUE(cal_sanity(&c, 1.25f, 200000.0f).needs_confirm);
    TEST_ASSERT_TRUE(cal_sanity(&c, 0.75f, 200000.0f).needs_confirm);
    TEST_ASSERT_TRUE(cal_sanity(&c, 1.5f, 200000.0f).needs_confirm);
    TEST_ASSERT_TRUE(cal_sanity(&c, 1.0f, 110000.0f).needs_confirm);
    TEST_ASSERT_TRUE(cal_sanity(&c, 1.0f, -5000.0f).needs_confirm);
}

TEST_CASE("test_quality_piecewise_on_curved_data_shows_curvature", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f, 4.0f, 6.0f, 8.0f };
    const float counts[] = { 200000.0f, 400000.0f, 880000.0f, 1320000.0f, 1760000.0f };
    add_pts(&c, kg, counts, 5);
    TEST_ASSERT_EQUAL(CAL_MODEL_PIECEWISE, c.model);
    cal_quality_t q;
    cal_quality(&c, &q);
    TEST_ASSERT_NOT_EQUAL(CAL_Q_PASS, q.grade);
    TEST_ASSERT_TRUE(fabsf(q.residual_g[0]) > 1.0f || fabsf(q.residual_g[4]) > 1.0f);
}

TEST_CASE("test_sanity_never_flags_with_no_real_points", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    cal_sanity_t s = cal_sanity(&c, 9.0f, 1000.0f);
    TEST_ASSERT_FALSE(s.needs_confirm);
}

TEST_CASE("test_uncertainty_shrinks_as_tests_grow", "[cal_model]")
{
    cal_t a;
    cal_t b;
    cal_init_default(&a);
    cal_init_default(&b);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&a, 1.0f, mk(200000.0f, 20.0f, 20), false));
    for (int i = 0; i < 6; i++) {
        TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&b, 1.0f, mk(200000.0f, 20.0f, 20), false));
    }
    float ua = cal_uncertainty_kg(&a, 1.0f);
    float ub = cal_uncertainty_kg(&b, 1.0f);
    TEST_ASSERT_TRUE(ua > 0.0f);
    TEST_ASSERT_TRUE(ub < ua);
}

TEST_CASE("test_suggest_next_kg_targets_largest_gap", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, cal_suggest_next_kg(&c));
    const float kg[] = { 1.0f, 2.0f };
    const float counts[] = { 200000.0f, 400000.0f };
    add_pts(&c, kg, counts, 2);
    float s = cal_suggest_next_kg(&c);
    TEST_ASSERT_TRUE(s > 2.0f && s <= 8.0f);
}

TEST_CASE("test_quality_grades_pass_for_consistent_line", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f, 4.0f };
    const float counts[] = { 200000.0f, 400000.0f, 800000.0f };
    add_pts(&c, kg, counts, 3);
    cal_quality_t q;
    cal_quality(&c, &q);
    TEST_ASSERT_EQUAL(CAL_Q_PASS, q.grade);
    TEST_ASSERT_TRUE(q.uncertainty_g[0] > 0.0f);
}

TEST_CASE("test_quality_fails_for_bad_line_fit", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f, 4.0f };
    const float counts[] = { 200000.0f, 400000.0f, 880000.0f };
    add_pts(&c, kg, counts, 3);
    c.model = CAL_MODEL_LINE;
    cal_quality_t q;
    cal_quality(&c, &q);
    TEST_ASSERT_EQUAL(CAL_Q_FAIL, q.grade);
}

TEST_CASE("test_merge_boundary_1_000_and_1_002_stay_two_points", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.000f, mk(200000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.002f, mk(200400.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_UINT8(2, c.npoints);
}

TEST_CASE("test_out_of_order_weight_is_inserted_sorted", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 3.0f, mk(600000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 2.0f, mk(400000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_UINT8(3, c.npoints);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, c.points[0].kg);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, c.points[1].kg);
    TEST_ASSERT_EQUAL_FLOAT(3.0f, c.points[2].kg);
}

TEST_CASE("test_adding_to_existing_point_succeeds_when_table_full", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    for (int i = 1; i <= 8; i++) {
        TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, (float)i, mk(200000.0f * (float)i, 5.0f, 20), false));
    }
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 3.0f, mk(600001.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_UINT8(8, c.npoints);
    TEST_ASSERT_EQUAL_UINT8(2, c.points[2].ntests);
}

TEST_CASE("test_counts_to_kg_line_with_multiple_points", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f };
    const float counts[] = { 200000.0f, 410000.0f };
    add_pts(&c, kg, counts, 2);
    double slope = (200000.0 * 1.0 + 410000.0 * 2.0) / (200000.0 * 200000.0 + 410000.0 * 410000.0);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, (float)(300000.0 * slope), cal_counts_to_kg(&c, 300000.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, (float)(1000000.0 * slope), cal_counts_to_kg(&c, 1000000.0f));
}

TEST_CASE("test_counts_to_kg_piecewise_interpolates_and_extrapolates", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    const float kg[] = { 1.0f, 2.0f, 4.0f };
    const float counts[] = { 200000.0f, 400000.0f, 800000.0f };
    add_pts(&c, kg, counts, 3);
    c.model = CAL_MODEL_PIECEWISE;
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.5f, cal_counts_to_kg(&c, 100000.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 3.0f, cal_counts_to_kg(&c, 600000.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.0f, cal_counts_to_kg(&c, 1000000.0f));
}

TEST_CASE("test_wrong_sign_or_zero_counts_return_ERR_RANGE", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 1.0f, mk(0.0f, 0.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(200000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 2.0f, mk(-400000.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_UINT8(1, c.npoints);
}

TEST_CASE("test_absurd_counts_or_sd_return_ERR_RANGE", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 1.0f, mk(16777216.0f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 1.0f, mk(1e30f, 5.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 1.0f, mk(200000.0f, 300000.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 1.0f, mk(200000.0f, INFINITY, 20), false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 1.0f, mk(200000.0f, -1.0f, 20), false));
    TEST_ASSERT_EQUAL(CAL_ERR_RANGE, cal_add_test(&c, 1.0f, mk(NAN, 5.0f, 20), false));
    TEST_ASSERT_EQUAL_UINT8(0, c.npoints);
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, mk(16777215.0f, 5.0f, 20), false));
}

TEST_CASE("test_source_name_default_imported_calibrated", "[cal_model]")
{
    cal_t c;
    cal_init_default(&c);
    TEST_ASSERT_EQUAL_STRING("default", cal_source_name(&c));
    TEST_ASSERT_EQUAL_STRING("default", cal_source_name(NULL));
    cal_test_t t = {.counts = 200000.0f, .sd = 20.0f, .n = 30, .seq = 0};
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(&c, 1.0f, t, false));
    TEST_ASSERT_EQUAL_STRING("calibrated", cal_source_name(&c));
    c.imported_unverified = 1;
    TEST_ASSERT_EQUAL_STRING("imported", cal_source_name(&c));
    cal_init_default(&c);
    c.imported_unverified = 1;
    TEST_ASSERT_EQUAL_STRING("imported", cal_source_name(&c));
}
