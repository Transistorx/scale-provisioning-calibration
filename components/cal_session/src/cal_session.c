#include <math.h>
#include <string.h>
#include "cal_session.h"

#define MIN_KEPT 8
#define DRIFT_LIMIT_NOISE 2.0
#define MEASURE_DRIFT_FACTOR 3.0
#define HALF_MIN 4
#define MIN_SPAN_MS 750u
#define RESID_LIMIT_NOISE 1.5
#define MAD_TO_SIGMA 1.4826
#define REJECT_SIGMAS 3.0
#define SIGMA_FLOOR_NOISE 0.5
#define NOISE_EST_FLOOR_FRAC 0.5
#define NOISE_EST_CEIL_MULT 40.0 /* 40 x the 50-count default prior: measures up to about 18 g sigma */
#define SLOPE_HORIZON_S 10.0
#define SQRT2 1.4142135623730951
#define TOL_MAX_NET_FRACTION 0.05
#define NOISY_SIGMAS 3.0
#define TOL_GROWTH_MAX 2.0
#define RANGE_LO_FRAC 0.1
#define MEDIAN_SE_FACTOR 1.2533 /* standard error of a median is about 1.2533 * sigma / sqrt(n) */
#define DRIFT_NOISE_SES 5.0     /* a measure restart needs a half-window step this many standard errors above noise */
#define RANGE_HI_FRAC 0.9

static double prior_noise(const cal_session_t *s)
{
    return s->cfg.noise_counts > 1.0f ? (double)s->cfg.noise_counts : 1.0;
}

/* Noise measured from the live window, clamped around the configured prior; the prior only sets the floor and ceiling. */
static double noise_floor(const cal_session_t *s)
{
    return s->noise_eff > 0.0f ? (double)s->noise_eff : prior_noise(s);
}

/* Settle/drift tolerance in counts from the known mass (counts per g = net / mass); 0 when not usable. */
static double tol_counts(const cal_session_t *s, double net)
{
    if (!(s->cfg.known_mass_g > 0.0f) || !(s->cfg.tolerance_g > 0.0f) || !(net >= (double)s->cfg.min_net_counts)) {
        return 0.0;
    }
    double tol = (double)s->cfg.tolerance_g * net / (double)s->cfg.known_mass_g;
    double cap = TOL_MAX_NET_FRACTION * net; /* a tiny typed mass must not make the limit loose */
    return tol < cap ? tol : cap;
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

__attribute__((noinline)) static void measure_stats(cal_session_t *s)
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

static double se_of(const cal_session_t *s)
{
    return s->n_kept > 0 ? (double)s->sd / sqrt((double)s->n_kept) : 1e30;
}

static void restart_settling(cal_session_t *s)
{
    s->state = CALS_SETTLING;
    s->tol0 = 0.0f;
    s->n_samples = 0;
    s->samp_head = 0;
    s->n_kept = 0;
    if (s->restarts < 255) {
        s->restarts++;
    }
}

/* Chronological first-half vs second-half median of the measure samples: a trend the mean would absorb. */
__attribute__((noinline)) static bool halves_within(const cal_session_t *s, double lim)
{
    float a[CALS_MAX_SAMPLES / 2];
    float b[CALS_MAX_SAMPLES / 2];
    int n = s->n_samples;
    int h = n / 2;
    if (h < HALF_MIN) {
        return true;
    }
    int start = ((int)s->samp_head - n + CALS_MAX_SAMPLES) % CALS_MAX_SAMPLES;
    for (int k = 0; k < h; k++) {
        a[k] = s->samples[(start + k) % CALS_MAX_SAMPLES];
    }
    for (int k = h; k < n; k++) {
        b[k - h] = s->samples[(start + k) % CALS_MAX_SAMPLES];
    }
    sort_floats(a, h);
    sort_floats(b, n - h);
    return fabs((double)median_sorted(b, n - h) - (double)median_sorted(a, h)) <= lim;
}

static bool bias_within(const cal_session_t *s)
{
    double lim = (double)s->bias_lim;
    return fabs((double)s->mean - (double)s->settle_ref) <= lim && halves_within(s, lim);
}

static void conclude(cal_session_t *s, bool timed_out)
{
    if (s->n_samples < MIN_KEPT) {
        s->state = CALS_FAIL_SENSOR;
        return;
    }
    measure_stats(s);
    if (s->n_kept >= MIN_KEPT && se_of(s) <= (double)s->cfg.target_se_counts) {
        if (s->bias_lim > 0.0f && !bias_within(s)) {
            /* the weight is still moving: the mean would be biased, measure again or give up */
            if (timed_out) {
                s->state = CALS_FAIL_CREEP;
            } else {
                restart_settling(s);
            }
            return;
        }
        s->state = (s->mean >= s->cfg.min_net_counts) ? CALS_DONE : CALS_FAIL_SMALL;
    } else if (timed_out) {
        s->state = CALS_FAIL_NOISY;
    }
}

__attribute__((noinline)) static bool window_stats(const cal_session_t *s, uint32_t now_ms, double *drift, double *resid_sd, double *mean)
{
    double x[CALS_WINDOW_MAX];
    double y[CALS_WINDOW_MAX];
    int n = 0;
    uint32_t oldest_age = 0;
    for (int i = 0; i < s->win_n; i++) {
        uint32_t age = (uint32_t)(now_ms - s->win_t[i]);
        if (age <= CALS_WINDOW_MS) {
            x[n] = -(double)age / 1000.0;
            y[n] = (double)s->win_v[i];
            n++;
            if (age > oldest_age) {
                oldest_age = age;
            }
        }
    }
    if (n < MIN_KEPT || oldest_age < MIN_SPAN_MS) {
        return false;
    }
    double xm = 0.0, ym = 0.0;
    for (int i = 0; i < n; i++) {
        xm += x[i];
        ym += y[i];
    }
    xm /= n;
    ym /= n;
    double sxx = 0.0, sxy = 0.0, syy = 0.0;
    for (int i = 0; i < n; i++) {
        double dx = x[i] - xm;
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
    *drift = fabs(slope);
    *resid_sd = sqrt(ss_res / (n - 2));
    *mean = ym;
    return true;
}

/* Weighted least-squares line over the coarse bins of the last 4 s: slope (counts/s) and mean level.
 * False until the bins cover CALS_BIAS_MIN_SPAN_MS. */
__attribute__((noinline)) static bool bin_fit(const cal_session_t *s, uint32_t now_ms, double *slope, double *mean)
{
    double x[CALS_BIN_COUNT], y[CALS_BIN_COUNT], w[CALS_BIN_COUNT];
    uint16_t cur = (uint16_t)((uint32_t)(now_ms - s->start_ms) / CALS_BIN_MS);
    int nb = 0;
    double wsum = 0.0, xs = 0.0, ys = 0.0, xmin = 1e30, xmax = -1e30;
    for (int i = 0; i < CALS_BIN_COUNT; i++) {
        if (s->bin_n[i] == 0 || (uint16_t)(cur - s->bin_id[i]) >= CALS_BIN_COUNT) {
            continue;
        }
        w[nb] = (double)s->bin_n[i];
        x[nb] = ((double)s->bin_id[i] * CALS_BIN_MS + (double)s->bin_tsum[i] / w[nb]) / 1000.0;
        y[nb] = (double)s->bin_sum[i] / w[nb];
        wsum += w[nb];
        xs += w[nb] * x[nb];
        ys += w[nb] * y[nb];
        if (x[nb] < xmin) {
            xmin = x[nb];
        }
        if (x[nb] > xmax) {
            xmax = x[nb];
        }
        nb++;
    }
    if (nb < 8 || wsum < MIN_KEPT || (xmax - xmin) * 1000.0 < (double)CALS_BIAS_MIN_SPAN_MS) {
        return false;
    }
    double xm = xs / wsum, ym = ys / wsum, sxx = 0.0, sxy = 0.0;
    for (int i = 0; i < nb; i++) {
        sxx += w[i] * (x[i] - xm) * (x[i] - xm);
        sxy += w[i] * (x[i] - xm) * (y[i] - ym);
    }
    if (!(sxx > 0.0)) {
        return false;
    }
    *slope = sxy / sxx;
    *mean = ym;
    return true;
}

static void bin_add(cal_session_t *s, uint32_t now_ms, float v)
{
    uint32_t rel = (uint32_t)(now_ms - s->start_ms);
    uint16_t id = (uint16_t)(rel / CALS_BIN_MS);
    int i = id % CALS_BIN_COUNT;
    if (s->bin_n[i] == 0 || s->bin_id[i] != id) {
        s->bin_id[i] = id;
        s->bin_n[i] = 0;
        s->bin_tsum[i] = 0;
        s->bin_sum[i] = 0.0f;
    }
    s->bin_n[i]++;
    s->bin_tsum[i] = (uint16_t)(s->bin_tsum[i] + rel % CALS_BIN_MS);
    s->bin_sum[i] += v;
}

/* Median, robust half-range (p10..p90) and noise (MAD of successive differences, immune to creep) of the last window. */
__attribute__((noinline)) static bool window_robust(const cal_session_t *s, uint32_t now_ms, double *median, double *halfrange, double *noise)
{
    float v[CALS_WINDOW_MAX];
    float d[CALS_WINDOW_MAX];
    int n = 0;
    int start = ((int)s->win_head - (int)s->win_n + CALS_WINDOW_MAX) % CALS_WINDOW_MAX;
    for (int k = 0; k < s->win_n; k++) {
        int i = (start + k) % CALS_WINDOW_MAX;
        if ((uint32_t)(now_ms - s->win_t[i]) <= CALS_WINDOW_MS) {
            v[n++] = s->win_v[i];
        }
    }
    if (n < MIN_KEPT) {
        return false;
    }
    for (int i = 1; i < n; i++) {
        d[i - 1] = fabsf(v[i] - v[i - 1]);
    }
    sort_floats(d, n - 1);
    *noise = MAD_TO_SIGMA * (double)median_sorted(d, n - 1) / SQRT2;
    sort_floats(v, n);
    *median = (double)median_sorted(v, n);
    int lo = (int)floor(RANGE_LO_FRAC * (n - 1));
    int hi = (int)ceil(RANGE_HI_FRAC * (n - 1));
    *halfrange = 0.5 * ((double)v[hi] - (double)v[lo]);
    return true;
}

/* Step between the medians of the older and newer half of the last window (counts), and the step pure noise of
 * sigma nz could produce at DRIFT_NOISE_SES standard errors, so jitter alone does not restart the measurement. */
__attribute__((noinline)) static bool robust_drift(const cal_session_t *s, uint32_t now_ms, double nz, double *step, double *noise_step)
{
    float old_v[CALS_WINDOW_MAX];
    float new_v[CALS_WINDOW_MAX];
    int no = 0, nn = 0;
    uint32_t half = CALS_WINDOW_MS / 2;
    for (int i = 0; i < s->win_n; i++) {
        uint32_t age = (uint32_t)(now_ms - s->win_t[i]);
        if (age > CALS_WINDOW_MS) {
            continue;
        }
        if (age > half) {
            old_v[no++] = s->win_v[i];
        } else {
            new_v[nn++] = s->win_v[i];
        }
    }
    if (no < HALF_MIN || nn < HALF_MIN) {
        return false;
    }
    sort_floats(old_v, no);
    sort_floats(new_v, nn);
    *step = fabs((double)median_sorted(new_v, nn) - (double)median_sorted(old_v, no));
    *noise_step = DRIFT_NOISE_SES * MEDIAN_SE_FACTOR * nz * sqrt(1.0 / no + 1.0 / nn);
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
            s->state = s->noisy ? CALS_FAIL_NOISY : CALS_FAIL_CREEP;
        }
    } else if ((uint32_t)(now_ms - s->measure_start_ms) >= s->cfg.measure_timeout_ms) {
        conclude(s, true);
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

    s->win_v[s->win_head] = v;
    s->win_t[s->win_head] = now_ms;
    s->win_head = (uint8_t)((s->win_head + 1) % CALS_WINDOW_MAX);
    if (s->win_n < CALS_WINDOW_MAX) {
        s->win_n++;
    }
    bin_add(s, now_ms, v);
    double drift, resid_sd, mean;
    bool have = window_stats(s, now_ms, &drift, &resid_sd, &mean);
    double med = 0.0, halfrange = 0.0, noise = 0.0;
    bool robust = window_robust(s, now_ms, &med, &halfrange, &noise);
    if (robust) {
        double pr = prior_noise(s);
        double lo = NOISE_EST_FLOOR_FRAC * pr;
        double hi = NOISE_EST_CEIL_MULT * pr;
        s->noise_eff = (float)(noise < lo ? lo : (noise > hi ? hi : noise));
    }
    double nz = noise_floor(s);
    double tol = robust ? tol_counts(s, med) : 0.0;
    if (tol > 0.0) {
        /* the limit is latched from the first quiet window (spread within the tolerance, so not a weight still
         * arriving) and may not follow a net that keeps growing: it stays within 2x the latched one */
        if (!(s->tol0 > 0.0f)) {
            if (halfrange <= tol) {
                s->tol0 = (float)tol;
            }
        } else if (tol > TOL_GROWTH_MAX * (double)s->tol0) {
            tol = TOL_GROWTH_MAX * (double)s->tol0;
        }
    }
    double bslope = 0.0, bmean = 0.0, slope_lim = 0.0;
    bool fit = tol > 0.0 && bin_fit(s, now_ms, &bslope, &bmean);
    if (tol > 0.0) {
        /* bias budget: slope times SLOPE_HORIZON_S must stay within the gram tolerance. The horizon covers the 4 s fit,
         * the 2 s minimum measure and the tail of an exponential settle (residual = tau * slope, tau up to about 8 s) */
        slope_lim = tol / SLOPE_HORIZON_S;
    }
    if (robust) {
        s->noisy = tol > 0.0 && NOISY_SIGMAS * nz > tol;
    }

    if (s->state == CALS_SETTLING) {
        bool settled = false;
        if (have) {
            if (tol > 0.0) {
                /* known load: drift over the window and the robust spread must stay within the gram tolerance, no fixed minimum wait */
                settled = s->tol0 > 0.0f && drift * (CALS_WINDOW_MS / 1000.0) <= tol && halfrange <= tol && fit && fabs(bslope) <= slope_lim;
            } else {
                settled = (uint32_t)(now_ms - s->start_ms) >= CALS_MIN_SETTLE_MS && drift < DRIFT_LIMIT_NOISE * nz &&
                          resid_sd < RESID_LIMIT_NOISE * nz;
            }
        }
        if (settled) {
            s->settle_ms = (uint32_t)(now_ms - s->start_ms);
            if (mean < (double)s->cfg.min_net_counts) {
                s->state = CALS_FAIL_SMALL;
                return s->state;
            }
            s->bias_lim = tol > 0.0 ? (float)tol : 0.0f;
            s->settle_ref = (float)bmean;
            s->state = CALS_MEASURING;
            s->measure_start_ms = now_ms;
            s->n_samples = 0;
            s->samp_head = 0;
            s->n_kept = 0;
            return s->state;
        }
        check_time(s, now_ms);
        return s->state;
    }

    /* limits are a step over half the window (0.5 s), so a per-second rate is halved */
    double rstep, noise_step;
    double rlimit = 0.5 * (tol > 0.0 ? tol : MEASURE_DRIFT_FACTOR * DRIFT_LIMIT_NOISE * nz);
    if (robust_drift(s, now_ms, nz, &rstep, &noise_step) && rstep > rlimit && rstep > noise_step) {
        restart_settling(s);
        check_time(s, now_ms);
        return s->state;
    }

    s->samples[s->samp_head] = v;
    s->samp_head = (uint16_t)((s->samp_head + 1) % CALS_MAX_SAMPLES);
    if (s->n_samples < CALS_MAX_SAMPLES) {
        s->n_samples++;
    }
    if (s->n_samples >= MIN_KEPT && (uint32_t)(now_ms - s->measure_start_ms) >= CALS_MIN_MEASURE_MS) {
        conclude(s, false);
        if (s->state != CALS_MEASURING) {
            return s->state;
        }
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

bool cal_session_was_steady(const cal_session_t *s)
{
    return s->restarts == 0;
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
