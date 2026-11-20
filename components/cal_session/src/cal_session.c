#include <math.h>
#include <string.h>
#include "cal_session.h"

#define MIN_KEPT 8
#define DRIFT_LIMIT_NOISE 1.5
#define RESID_LIMIT_NOISE 1.5
#define MAD_TO_SIGMA 1.4826
#define REJECT_SIGMAS 3.0
#define SIGMA_FLOOR_NOISE 0.5

static double noise_floor(const cal_session_t *s)
{
    return s->cfg.noise_counts > 1.0f ? (double)s->cfg.noise_counts : 1.0;
}

static bool terminal(cal_session_state_t st)
{
    return st != CALS_SETTLING && st != CALS_MEASURING;
}

static void sort_floats(float *a, int n)
{
    for (int i = 1; i < n; i++) {
        float v = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > v) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = v;
    }
}

static float median_sorted(const float *a, int n)
{
    return (n & 1) ? a[n / 2] : 0.5f * (a[n / 2 - 1] + a[n / 2]);
}

static void measure_stats(cal_session_t *s)
{
    float tmp[CALS_MAX_SAMPLES];
    int n = s->n_samples;
    memcpy(tmp, s->samples, sizeof(float) * (size_t)n);
    sort_floats(tmp, n);
    float med = median_sorted(tmp, n);
    float dev[CALS_MAX_SAMPLES];
    for (int i = 0; i < n; i++) {
        dev[i] = fabsf(s->samples[i] - med);
    }
    sort_floats(dev, n);
    double mad = median_sorted(dev, n);
    double sigma = MAD_TO_SIGMA * mad;
    double floor_sigma = SIGMA_FLOOR_NOISE * noise_floor(s);
    if (sigma < floor_sigma) {
        sigma = floor_sigma;
    }
    double limit = REJECT_SIGMAS * sigma;
    double sum = 0.0;
    int kept = 0;
    for (int i = 0; i < n; i++) {
        if (fabs((double)s->samples[i] - (double)med) <= limit) {
            sum += (double)s->samples[i] - (double)med;
            kept++;
        }
    }
    double mean_off = kept > 0 ? sum / kept : 0.0;
    double ss = 0.0;
    for (int i = 0; i < n; i++) {
        if (fabs((double)s->samples[i] - (double)med) <= limit) {
            double d = ((double)s->samples[i] - (double)med) - mean_off;
            ss += d * d;
        }
    }
    s->n_kept = (uint16_t)kept;
    s->mean = (float)((double)med + mean_off);
    s->sd = kept > 1 ? (float)sqrt(ss / (kept - 1)) : 0.0f;
    double tgt = s->cfg.target_se_counts > 0.0f ? (double)s->cfg.target_se_counts : 1e-6;
    s->need = (float)(((double)s->sd / tgt) * ((double)s->sd / tgt));
}

static void finish_measure(cal_session_t *s)
{
    measure_stats(s);
    s->state = (s->mean >= s->cfg.min_net_counts) ? CALS_DONE : CALS_FAIL_SMALL;
}

static bool window_stats(const cal_session_t *s, double *drift, double *resid_sd, double *mean)
{
    if (s->win_n < CALS_WINDOW) {
        return false;
    }
    double y[CALS_WINDOW];
    double ym = 0.0;
    for (int i = 0; i < CALS_WINDOW; i++) {
        y[i] = (double)s->win[(s->win_head + i) % CALS_WINDOW];
        ym += y[i];
    }
    ym /= CALS_WINDOW;
    double xm = (CALS_WINDOW - 1) / 2.0;
    double sxx = 0.0, sxy = 0.0, syy = 0.0;
    for (int i = 0; i < CALS_WINDOW; i++) {
        double dx = i - xm;
        double dy = y[i] - ym;
        sxx += dx * dx;
        sxy += dx * dy;
        syy += dy * dy;
    }
    double slope = sxy / sxx;
    double ss_res = syy - slope * sxy;
    if (ss_res < 0.0) {
        ss_res = 0.0;
    }
    *drift = fabs(slope) * (CALS_WINDOW - 1);
    *resid_sd = sqrt(ss_res / (CALS_WINDOW - 2));
    *mean = ym;
    return true;
}

static void check_time(cal_session_t *s, uint32_t now_ms)
{
    if (terminal(s->state)) {
        return;
    }
    if ((uint32_t)(now_ms - s->last_sample_ms) > s->cfg.sensor_gap_ms) {
        s->state = CALS_FAIL_SENSOR;
        return;
    }
    if (s->state == CALS_SETTLING) {
        if ((uint32_t)(now_ms - s->start_ms) >= s->cfg.settle_timeout_ms) {
            s->state = CALS_FAIL_CREEP;
        }
    } else if ((uint32_t)(now_ms - s->measure_start_ms) >= s->cfg.measure_timeout_ms) {
        if (s->n_samples >= MIN_KEPT) {
            finish_measure(s);
        } else {
            s->state = CALS_FAIL_SENSOR;
        }
    }
}

void cal_session_start(cal_session_t *s, const cal_session_cfg_t *cfg, uint32_t now_ms)
{
    memset(s, 0, sizeof(*s));
    s->cfg = *cfg;
    s->state = CALS_SETTLING;
    s->start_ms = now_ms;
    s->last_sample_ms = now_ms;
}

cal_session_state_t cal_session_feed(cal_session_t *s, double net_counts, uint32_t now_ms)
{
    if (terminal(s->state)) {
        return s->state;
    }
    if ((uint32_t)(now_ms - s->last_sample_ms) > s->cfg.sensor_gap_ms) {
        s->state = CALS_FAIL_SENSOR;
        return s->state;
    }
    s->last_sample_ms = now_ms;
    float v = (float)net_counts;

    if (s->state == CALS_SETTLING) {
        s->win[s->win_head] = v;
        s->win_head = (uint8_t)((s->win_head + 1) % CALS_WINDOW);
        if (s->win_n < CALS_WINDOW) {
            s->win_n++;
        }
        double drift, resid_sd, mean;
        double nz = noise_floor(s);
        if (window_stats(s, &drift, &resid_sd, &mean) && drift < DRIFT_LIMIT_NOISE * nz && resid_sd < RESID_LIMIT_NOISE * nz) {
            s->settle_ms = (uint32_t)(now_ms - s->start_ms);
            if (mean < (double)s->cfg.min_net_counts) {
                s->state = CALS_FAIL_SMALL;
                return s->state;
            }
            s->state = CALS_MEASURING;
            s->measure_start_ms = now_ms;
            s->n_samples = 0;
            return s->state;
        }
        check_time(s, now_ms);
        return s->state;
    }

    s->samples[s->n_samples++] = v;
    if (s->n_samples >= MIN_KEPT) {
        measure_stats(s);
        if (s->n_kept >= MIN_KEPT && (double)s->sd / sqrt((double)s->n_kept) <= (double)s->cfg.target_se_counts) {
            finish_measure(s);
            return s->state;
        }
    }
    if (s->n_samples >= CALS_MAX_SAMPLES) {
        finish_measure(s);
        return s->state;
    }
    check_time(s, now_ms);
    return s->state;
}

cal_session_state_t cal_session_tick(cal_session_t *s, uint32_t now_ms)
{
    check_time(s, now_ms);
    return s->state;
}

bool cal_session_result(const cal_session_t *s, cal_test_t *out, uint32_t *settle_ms)
{
    if (s->state != CALS_DONE) {
        return false;
    }
    if (out) {
        out->counts = s->mean;
        out->sd = s->sd;
        out->n = s->n_kept;
        out->seq = 0;
    }
    if (settle_ms) {
        *settle_ms = s->settle_ms;
    }
    return true;
}

float cal_session_progress(const cal_session_t *s)
{
    switch (s->state) {
    case CALS_DONE:
        return 1.0f;
    case CALS_SETTLING: {
        double f = s->cfg.settle_timeout_ms ? (double)(s->last_sample_ms - s->start_ms) / s->cfg.settle_timeout_ms : 0.0;
        f = f > 1.0 ? 1.0 : (f < 0.0 ? 0.0 : f);
        return (float)(0.4 * f);
    }
    case CALS_MEASURING: {
        double f = s->need > 1.0f ? (double)s->n_kept / (double)s->need : (s->n_kept >= MIN_KEPT ? 1.0 : (double)s->n_kept / MIN_KEPT);
        f = f > 1.0 ? 1.0 : (f < 0.0 ? 0.0 : f);
        return (float)(0.4 + 0.59 * f);
    }
    default:
        return 0.0f;
    }
}
