#include "cal_model.h"
#include <math.h>
#include <string.h>

#define CAL_DEFAULT_COUNTS_PER_KG 210893.0f
#define CAL_MAX_KG 10.0f
#define CAL_MERGE_KG 0.001f

void cal_init_default(cal_t *c)
{
    memset(c, 0, sizeof(*c));
    c->model = CAL_MODEL_LINE;
    c->default_factor = 1.0f / CAL_DEFAULT_COUNTS_PER_KG;
}

float cal_point_counts(const cal_point_t *p)
{
    float wsum = 0.0f;
    float acc = 0.0f;
    for (uint8_t i = 0; i < p->ntests; i++) {
        const cal_test_t *t = &p->tests[i];
        float var = t->sd * t->sd;
        if (var < 1.0f) {
            var = 1.0f;
        }
        float w = (float)(t->n ? t->n : 1) / var;
        wsum += w;
        acc += w * t->counts;
    }
    return wsum > 0.0f ? acc / wsum : 0.0f;
}

static bool order_ok(const cal_t *c)
{
    float prev = 0.0f;
    for (uint8_t i = 0; i < c->npoints; i++) {
        float m = cal_point_counts(&c->points[i]);
        if (!(m > prev)) {
            return false;
        }
        prev = m;
    }
    return true;
}

cal_result_t cal_add_test(cal_t *c, float known_kg, cal_test_t t, bool confirm_outlier)
{
    (void)confirm_outlier;
    if (!isfinite(known_kg) || known_kg <= 0.0f || known_kg > CAL_MAX_KG || !isfinite(t.counts) || !isfinite(t.sd)) {
        return CAL_ERR_RANGE;
    }

    cal_t w = *c;
    if (w.npoints == 0) {
        w.polarity_neg = t.counts < 0.0f ? 1 : 0;
    }
    if (w.polarity_neg) {
        t.counts = -t.counts;
    }
    if (t.counts <= 0.0f) {
        return CAL_ERR_RANGE;
    }

    int idx = -1;
    for (uint8_t i = 0; i < w.npoints; i++) {
        if (fabsf(w.points[i].kg - known_kg) <= CAL_MERGE_KG) {
            idx = i;
            break;
        }
    }

    w.seq++;
    t.seq = w.seq;

    if (idx < 0) {
        if (w.npoints >= CAL_MAX_POINTS) {
            return CAL_ERR_FULL;
        }
        int pos = w.npoints;
        while (pos > 0 && w.points[pos - 1].kg > known_kg) {
            w.points[pos] = w.points[pos - 1];
            pos--;
        }
        memset(&w.points[pos], 0, sizeof(w.points[pos]));
        w.points[pos].kg = known_kg;
        w.npoints++;
        idx = pos;
    }

    cal_point_t *p = &w.points[idx];
    if (p->ntests >= CAL_TESTS_PER_POINT) {
        memmove(&p->tests[0], &p->tests[1], sizeof(p->tests[0]) * (CAL_TESTS_PER_POINT - 1));
        p->ntests = CAL_TESTS_PER_POINT - 1;
    }
    p->tests[p->ntests++] = t;

    if (!order_ok(&w)) {
        return CAL_ERR_ORDER;
    }

    *c = w;
    return CAL_OK;
}

float cal_counts_to_kg(const cal_t *c, float net_counts)
{
    float x = c->polarity_neg ? -net_counts : net_counts;
    if (c->npoints == 0) {
        return x * c->default_factor;
    }

    if (c->model == CAL_MODEL_PIECEWISE) {
        float x0 = 0.0f;
        float y0 = 0.0f;
        float x1 = cal_point_counts(&c->points[0]);
        float y1 = c->points[0].kg;
        for (uint8_t i = 1; i < c->npoints && x > x1; i++) {
            x0 = x1;
            y0 = y1;
            x1 = cal_point_counts(&c->points[i]);
            y1 = c->points[i].kg;
        }
        float dx = x1 - x0;
        if (dx <= 0.0f) {
            return x * c->default_factor;
        }
        return y0 + (x - x0) * (y1 - y0) / dx;
    }

    float sxy = 0.0f;
    float sxx = 0.0f;
    for (uint8_t i = 0; i < c->npoints; i++) {
        float m = cal_point_counts(&c->points[i]);
        sxy += m * c->points[i].kg;
        sxx += m * m;
    }
    if (sxx <= 0.0f) {
        return x * c->default_factor;
    }
    return x * (sxy / sxx);
}
