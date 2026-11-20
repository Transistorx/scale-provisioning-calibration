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
cal_result_t cal_add_test(cal_t *c, float known_kg, cal_test_t t, bool confirm_outlier);
float cal_point_counts(const cal_point_t *p);
float cal_counts_to_kg(const cal_t *c, float net_counts);
