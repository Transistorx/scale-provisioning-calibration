#include "cal_model.h"
#include <math.h>
#include <string.h>

#define CAL_DEFAULT_COUNTS_PER_KG 210893.0f
#define CAL_MAX_KG 10.0f
#define CAL_MERGE_KG 0.001f
#define CAL_MAX_COUNTS 16777215.0f
#define CAL_OUTLIER_SIGMA 4.0f
#define CAL_PIECEWISE_GAIN 0.7f
#define CAL_LOO_FLOOR_KG2 1e-6f
#define CAL_SANITY_BAND 0.2f

void cal_init_default(cal_t *c)
{
    memset(c, 0, sizeof(*c));
    c->model = CAL_MODEL_LINE;
    c->default_factor = 1.0f / CAL_DEFAULT_COUNTS_PER_KG;
}

const char *cal_source_name(const cal_t *c)
{
    if (!c) {
        return "default";
    }
    if (c->imported_unverified) {
        return "imported";
    }
    return c->npoints == 0 ? "default" : "calibrated";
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

static bool point_is_outlier(const cal_point_t *p, float counts)
{
    if (p->ntests < 3) {
        return false;
    }
    float mean = cal_point_counts(p);
    float var_sum = 0.0f;
    float dev_sum = 0.0f;
    for (uint8_t i = 0; i < p->ntests; i++) {
        float v = p->tests[i].sd * p->tests[i].sd;
        var_sum += v < 1.0f ? 1.0f : v;
        float d = p->tests[i].counts - mean;
        dev_sum += d * d;
    }
    float pooled = sqrtf(var_sum / (float)p->ntests);
    float scatter = sqrtf(dev_sum / (float)(p->ntests - 1));
    float sigma = pooled > scatter ? pooled : scatter;
    return fabsf(counts - mean) > CAL_OUTLIER_SIGMA * sigma;
}

cal_result_t cal_add_test(cal_t *c, float known_kg, cal_test_t t, bool confirm_outlier)
{
    if (!isfinite(known_kg) || known_kg <= 0.0f || known_kg > CAL_MAX_KG || !isfinite(t.counts) || !isfinite(t.sd)) {
        return CAL_ERR_RANGE;
    }
    if (fabsf(t.counts) > CAL_MAX_COUNTS || t.sd < 0.0f || t.sd > fabsf(t.counts)) {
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

    if (idx >= 0 && !confirm_outlier && point_is_outlier(&w.points[idx], t.counts)) {
        return CAL_NEEDS_CONFIRM_OUTLIER;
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

    cal_select_model(&w);
    w.imported_unverified = 0;
    *c = w;
    return CAL_OK;
}

static float eval_model(cal_model_kind_t kind, const float *xs, const float *ys, int n, float x, float default_factor)
{
    if (n == 0) {
        return x * default_factor;
    }

    if (kind == CAL_MODEL_PIECEWISE) {
        float x0 = 0.0f;
        float y0 = 0.0f;
        float x1 = xs[0];
        float y1 = ys[0];
        for (int i = 1; i < n && x > x1; i++) {
            x0 = x1;
            y0 = y1;
            x1 = xs[i];
            y1 = ys[i];
        }
        float dx = x1 - x0;
        if (dx <= 0.0f) {
            return x * default_factor;
        }
        return y0 + (x - x0) * (y1 - y0) / dx;
    }

    float sxy = 0.0f;
    float sxx = 0.0f;
    for (int i = 0; i < n; i++) {
        sxy += xs[i] * ys[i];
        sxx += xs[i] * xs[i];
    }
    if (sxx <= 0.0f) {
        return x * default_factor;
    }
    return x * (sxy / sxx);
}

static void point_arrays(const cal_t *c, float *xs, float *ys)
{
    for (uint8_t i = 0; i < c->npoints; i++) {
        xs[i] = cal_point_counts(&c->points[i]);
        ys[i] = c->points[i].kg;
    }
}

float cal_counts_to_kg(const cal_t *c, float net_counts)
{
    float x = c->polarity_neg ? -net_counts : net_counts;
    float xs[CAL_MAX_POINTS];
    float ys[CAL_MAX_POINTS];
    point_arrays(c, xs, ys);
    return eval_model(c->model, xs, ys, c->npoints, x, c->default_factor);
}

static float loo_error(const float *xs, const float *ys, int n, cal_model_kind_t kind, float default_factor)
{
    float total = 0.0f;
    for (int skip = 0; skip < n; skip++) {
        float rx[CAL_MAX_POINTS];
        float ry[CAL_MAX_POINTS];
        int m = 0;
        for (int i = 0; i < n; i++) {
            if (i != skip) {
                rx[m] = xs[i];
                ry[m] = ys[i];
                m++;
            }
        }
        float e = eval_model(kind, rx, ry, m, xs[skip], default_factor) - ys[skip];
        total += e * e;
    }
    return total;
}

void cal_select_model(cal_t *c)
{
    c->model = CAL_MODEL_LINE;
    if (c->npoints < 3) {
        return;
    }
    float xs[CAL_MAX_POINTS];
    float ys[CAL_MAX_POINTS];
    point_arrays(c, xs, ys);
    float line = loo_error(xs, ys, c->npoints, CAL_MODEL_LINE, c->default_factor);
    float pw = loo_error(xs, ys, c->npoints, CAL_MODEL_PIECEWISE, c->default_factor);
    if (line > CAL_LOO_FLOOR_KG2 && pw < CAL_PIECEWISE_GAIN * line) {
        c->model = CAL_MODEL_PIECEWISE;
    }
}

static float point_uncertainty_kg(const cal_point_t *p)
{
    float wsum = 0.0f;
    for (uint8_t i = 0; i < p->ntests; i++) {
        float var = p->tests[i].sd * p->tests[i].sd;
        if (var < 1.0f) {
            var = 1.0f;
        }
        wsum += (float)(p->tests[i].n ? p->tests[i].n : 1) / var;
    }
    float mean = cal_point_counts(p);
    if (wsum <= 0.0f || mean <= 0.0f) {
        return 0.0f;
    }
    return (1.0f / sqrtf(wsum)) * (p->kg / mean);
}

float cal_uncertainty_kg(const cal_t *c, float kg)
{
    if (c->npoints == 0) {
        return c->noise_counts * c->default_factor;
    }
    int best = 0;
    for (int i = 1; i < c->npoints; i++) {
        if (fabsf(c->points[i].kg - kg) < fabsf(c->points[best].kg - kg)) {
            best = i;
        }
    }
    return point_uncertainty_kg(&c->points[best]);
}

void cal_quality(const cal_t *c, cal_quality_t *q)
{
    memset(q, 0, sizeof(*q));
    q->grade = CAL_Q_PASS;
    float sxy = 0.0f;
    float sxx = 0.0f;
    for (uint8_t i = 0; i < c->npoints; i++) {
        float m = cal_point_counts(&c->points[i]);
        sxy += m * c->points[i].kg;
        sxx += m * m;
    }
    float slope = sxx > 0.0f ? sxy / sxx : c->default_factor;
    for (uint8_t i = 0; i < c->npoints; i++) {
        const cal_point_t *p = &c->points[i];
        float u_g = point_uncertainty_kg(p) * 1000.0f;
        float res_g = (cal_point_counts(p) * slope - p->kg) * 1000.0f;
        q->residual_g[i] = res_g;
        q->uncertainty_g[i] = u_g;
        float r = fabsf(res_g);
        if (r > 3.0f * u_g && r > 0.01f * p->kg * 1000.0f) {
            q->grade = CAL_Q_FAIL;
        } else if (r > 2.0f * u_g && q->grade == CAL_Q_PASS) {
            q->grade = CAL_Q_WARN;
        }
    }
}

cal_sanity_t cal_sanity(const cal_t *c, float known_kg, float net_counts)
{
    cal_sanity_t s;
    s.predicted_kg = cal_counts_to_kg(c, net_counts);
    s.needs_confirm = false;
    if (c->npoints > 0) {
        float p = s.predicted_kg;
        s.needs_confirm = !(p > 0.0f) || fabsf(known_kg - p) > CAL_SANITY_BAND * p;
    }
    return s;
}

float cal_suggest_next_kg(const cal_t *c)
{
    if (c->npoints == 0) {
        return 1.0f;
    }
    float best_lo = 0.0f;
    float best_gap = -1.0f;
    float lo = 0.0f;
    for (int i = 0; i <= c->npoints; i++) {
        float hi = i < c->npoints ? c->points[i].kg : CAL_MAX_KG;
        if (hi - lo > best_gap) {
            best_gap = hi - lo;
            best_lo = lo;
        }
        lo = hi;
    }
    return best_lo + best_gap / 2.0f;
}
