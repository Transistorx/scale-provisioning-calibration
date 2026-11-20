#pragma once
#include <stdint.h>
#include <stdbool.h>

#define CAL_MAX_POINTS 8
#define CAL_TESTS_PER_POINT 10

typedef struct { float counts; float sd; uint16_t n; uint32_t seq; } cal_test_t;
typedef struct { float kg; uint8_t ntests; cal_test_t tests[CAL_TESTS_PER_POINT]; } cal_point_t;
typedef enum { CAL_MODEL_LINE, CAL_MODEL_PIECEWISE } cal_model_kind_t;
typedef struct {
    uint8_t polarity_neg;
    uint8_t npoints;
    uint8_t imported_unverified;
    cal_model_kind_t model;
    float default_factor;
    uint32_t seq;
    cal_point_t points[CAL_MAX_POINTS];
    float noise_counts;
    float settle_ms_p90;
    float zero_return_counts;
} cal_t;
typedef enum { CAL_OK, CAL_ERR_RANGE, CAL_ERR_FULL, CAL_ERR_ORDER, CAL_NEEDS_CONFIRM_OUTLIER } cal_result_t;

void cal_init_default(cal_t *c);

/* "imported" when imported_unverified, "default" when there are no points, else "calibrated". */
const char *cal_source_name(const cal_t *c);
cal_result_t cal_add_test(cal_t *c, float known_kg, cal_test_t t, bool confirm_outlier);
float cal_point_counts(const cal_point_t *p);
float cal_counts_to_kg(const cal_t *c, float net_counts);

typedef struct { float predicted_kg; bool needs_confirm; } cal_sanity_t;
typedef enum { CAL_Q_PASS, CAL_Q_WARN, CAL_Q_FAIL } cal_grade_t;
typedef struct { float residual_g[CAL_MAX_POINTS]; float uncertainty_g[CAL_MAX_POINTS]; cal_grade_t grade; } cal_quality_t;

cal_sanity_t cal_sanity(const cal_t *c, float known_kg, float net_counts);
void cal_select_model(cal_t *c);
float cal_uncertainty_kg(const cal_t *c, float kg);
void cal_quality(const cal_t *c, cal_quality_t *q);
float cal_suggest_next_kg(const cal_t *c);
