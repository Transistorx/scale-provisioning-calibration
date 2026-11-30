#include <math.h>
#include <string.h>
#include "scale_core.h"

#define ZERO_BAND_KG 0.010f
#define STABLE_BAND_DEFAULT_KG 0.010f
#define STABLE_BAND_MIN_KG 0.004f
#define STABLE_BAND_MAX_KG 0.030f
#define STABLE_BAND_NOISE_MULT 6.0f
#define STEP_RESET_KG 0.040f
#define STABLE_MS 1200u
#define TARE_MAX_SD_KG 0.020f

static scale_reading_t make_reading_v(float kg, sensor_status_t st, float mean_net, bool kg_valid)
{
    scale_reading_t r;
    r.kg = kg;
    r.status = st;
    r.stable = (st == ST_OK);
    r.mean_net_counts = mean_net;
    r.null_weight = (st != ST_OK);
    r.kg_valid = kg_valid;
    return r;
}

static scale_reading_t make_reading(float kg, sensor_status_t st, float mean_net)
{
    return make_reading_v(kg, st, mean_net, false);
}

static void reset_window(scale_core_t *s)
{
    s->win_idx = 0;
    s->win_n = 0;
    s->stable_timing = false;
    s->rz_timing = false;
}

static void reset_filters(scale_core_t *s)
{
    s->med_idx = 0;
    s->med_n = 0;
    s->last_win_kg = 0.0f;
    s->db_valid = false;
    reset_window(s);
}

void scale_cfg_default(scale_cfg_t *cfg)
{
    cfg->zero_return_ms = 5000;
    cfg->rezero_max_kg = 0.05f;
    cfg->tare_vs_stored_max_kg = 0.2f;
    cfg->armed_window_ms = 60000;
}

void scale_core_init(scale_core_t *s, const scale_cfg_t *cfg)
{
    memset(s, 0, sizeof(*s));
    s->cfg = *cfg;
    s->zero_status = ST_NOT_ZEROED;
    s->last = make_reading(0.0f, ST_NOT_ZEROED, 0.0f);
}

static float stable_band_kg(const cal_t *c)
{
    float n = c->noise_counts;
    if (!isfinite(n) || n <= 0.0f) {
        return STABLE_BAND_DEFAULT_KG;
    }
    float band = STABLE_BAND_NOISE_MULT * fabsf(cal_counts_to_kg(c, n));
    if (!isfinite(band) || band < STABLE_BAND_MIN_KG) {
        return STABLE_BAND_MIN_KG;
    }
    if (band > STABLE_BAND_MAX_KG) {
        return STABLE_BAND_MAX_KG;
    }
    return band;
}

sensor_status_t scale_core_tare(scale_core_t *s, const cal_t *c, double mean_raw, double sd_raw,
                                int32_t stored_zero_raw, bool have_stored)
{
    s->zeroed = false;
    s->zero_status = ST_ZERO_ERROR;
    s->armed = false;
    s->armed_returned = false;
    reset_filters(s);
    s->last = make_reading(0.0f, ST_ZERO_ERROR, 0.0f);

    if (!isfinite(mean_raw) || !isfinite(sd_raw) || fabs(mean_raw) > 2.0e9) {
        return ST_ZERO_ERROR;
    }
    float sd_kg = fabsf(cal_counts_to_kg(c, (float)sd_raw));
    if (!isfinite(sd_kg) || sd_kg > TARE_MAX_SD_KG) {
        return ST_ZERO_ERROR;
    }
    if (have_stored) {
        float diff_kg = fabsf(cal_counts_to_kg(c, (float)(mean_raw - (double)stored_zero_raw)));
        if (!isfinite(diff_kg) || diff_kg > s->cfg.tare_vs_stored_max_kg) {
            return ST_ZERO_ERROR;
        }
    }
    s->zero_raw = (int32_t)lround(mean_raw);
    s->tare_raw = s->zero_raw;
    s->zeroed = true;
    s->zero_status = ST_OK;
    s->last = make_reading(0.0f, ST_UNSTABLE, 0.0f);
    return ST_OK;
}

static int32_t median5(const int32_t *v)
{
    int32_t a[SCALE_MEDIAN_SIZE];
    memcpy(a, v, sizeof(a));
    for (int i = 1; i < SCALE_MEDIAN_SIZE; i++) {
        int32_t k = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > k) {
            a[j + 1] = a[j];
            j--;
        }
        a[j + 1] = k;
    }
    return a[SCALE_MEDIAN_SIZE / 2];
}

static bool rezero_possible(const scale_core_t *s, const cal_t *c, float kg, float mean_counts, int32_t *candidate)
{
    float max_kg = s->cfg.rezero_max_kg;
    if (!(max_kg > 0.0f) || fabsf(kg) > max_kg) {
        return false;
    }
    bool negative = kg < -ZERO_BAND_KG;
    if (!negative && !s->armed) {
        return false;
    }
    int32_t cand = s->zero_raw + (int32_t)lroundf(mean_counts);
    float total_kg = fabsf(cal_counts_to_kg(c, (float)(cand - s->tare_raw)));
    if (!isfinite(total_kg) || total_kg > max_kg) {
        return false;
    }
    *candidate = cand;
    return true;
}

scale_reading_t scale_core_step(scale_core_t *s, const cal_t *c, int32_t raw, uint32_t now_ms)
{
    if (!s->zeroed) {
        s->last = make_reading(0.0f, s->zero_status, 0.0f);
        return s->last;
    }

    s->med[s->med_idx] = raw;
    s->med_idx = (uint8_t)((s->med_idx + 1) % SCALE_MEDIAN_SIZE);
    if (s->med_n < SCALE_MEDIAN_SIZE) {
        s->med_n++;
    }
    if (s->med_n < SCALE_MEDIAN_SIZE) {
        s->last = make_reading(0.0f, ST_UNSTABLE, 0.0f);
        return s->last;
    }

    float net = (float)(median5(s->med) - s->zero_raw);
    float sample_kg = cal_counts_to_kg(c, net);
    if (!isfinite(sample_kg)) {
        reset_filters(s);
        s->last = make_reading(0.0f, ST_SENSOR_ERROR, 0.0f);
        return s->last;
    }

    if (s->win_n && fabsf(sample_kg - s->last_win_kg) > STEP_RESET_KG) {
        reset_window(s);
    }

    s->win[s->win_idx] = net;
    s->win_idx = (uint8_t)((s->win_idx + 1) % SCALE_WINDOW_SIZE);
    if (s->win_n < SCALE_WINDOW_SIZE) {
        s->win_n++;
    }

    float sum = 0.0f;
    float mn = s->win[0];
    float mx = s->win[0];
    for (int i = 0; i < s->win_n; i++) {
        sum += s->win[i];
        mn = fminf(mn, s->win[i]);
        mx = fmaxf(mx, s->win[i]);
    }
    float mean_counts = sum / (float)s->win_n;
    float kg = cal_counts_to_kg(c, mean_counts);
    s->last_win_kg = kg;
    if (!isfinite(kg)) {
        reset_filters(s);
        s->last = make_reading(0.0f, ST_SENSOR_ERROR, 0.0f);
        return s->last;
    }

    float rz_band = stable_band_kg(c); /* re-zero timer restarts on movement beyond this, never the wider deadband floor */
    float band = rz_band;
    if (band < SCALE_STABLE_RANGE_KG) {
        band = SCALE_STABLE_RANGE_KG; /* +-20 g jitter is noise, not instability */
    }
    float tight = rz_band;
    if (tight < SCALE_DEADBAND_KG) {
        tight = SCALE_DEADBAND_KG;
    }
    float range_kg = fabsf(cal_counts_to_kg(c, mx) - cal_counts_to_kg(c, mn));
    bool quiet = s->win_n == SCALE_WINDOW_SIZE && range_kg <= band;
    /* the display hold needs the tighter band: a window still moving inside the wide stable range must not ratchet it */
    bool hold_ok = quiet && range_kg <= tight;
    if (!quiet) {
        s->stable_timing = false;
        s->rz_timing = false;
    } else if (!s->stable_timing) {
        s->stable_timing = true;
        s->stable_since = now_ms;
    }
    bool live_stable = quiet && (uint32_t)(now_ms - s->stable_since) >= STABLE_MS;
    sensor_status_t status = live_stable ? ST_OK : ST_UNSTABLE;

    float loaded_kg = s->cfg.rezero_max_kg + ZERO_BAND_KG;
    if (live_stable && kg > loaded_kg) {
        s->armed = true;
        s->armed_returned = false;
    } else if (s->armed && kg <= loaded_kg) {
        if (!s->armed_returned) {
            s->armed_returned = true;
            s->armed_returned_at = now_ms;
        } else if ((uint32_t)(now_ms - s->armed_returned_at) >= s->cfg.armed_window_ms) {
            s->armed = false;
            s->armed_returned = false;
        }
    }

    int32_t candidate = 0;
    if (live_stable && rezero_possible(s, c, kg, mean_counts, &candidate)) {
        if (!s->rz_timing || fabsf(kg - s->rz_anchor_kg) > rz_band) {
            s->rz_timing = true;
            s->rz_since = now_ms;
            s->rz_anchor_kg = kg;
        }
        if ((uint32_t)(now_ms - s->rz_since) >= s->cfg.zero_return_ms) {
            s->zero_raw = candidate;
            s->armed = false;
            s->armed_returned = false;
            reset_filters(s);
            s->last = make_reading(0.0f, ST_UNSTABLE, 0.0f);
            return s->last;
        }
    } else {
        s->rz_timing = false;
    }

    if (fabsf(kg) < ZERO_BAND_KG) {
        kg = 0.0f;
    }
    if (kg < 0.0f) {
        status = ST_ZERO_ERROR;
    }
    /* reporting deadband only: tare, re-zero and calibration use mean_counts / raw data, never this value.
     * It holds only while the reading is stable; while moving the value tracks the filtered weight. */
    if (status == ST_OK && hold_ok && kg != 0.0f && s->db_valid && s->db_kg != 0.0f && fabsf(kg - s->db_kg) <= SCALE_DEADBAND_KG) {
        kg = s->db_kg;
    } else {
        s->db_kg = kg;
        s->db_valid = true;
    }
    s->last = make_reading_v(kg, status, mean_counts, true);
    return s->last;
}

void scale_core_sensor_lost(scale_core_t *s)
{
    s->armed = false;
    s->armed_returned = false;
    reset_filters(s);
    s->last = make_reading(0.0f, ST_SENSOR_ERROR, 0.0f);
}

void scale_core_reset_filters(scale_core_t *s)
{
    s->armed = false;
    s->armed_returned = false;
    reset_filters(s);
    s->last = make_reading(0.0f, s->zeroed ? ST_UNSTABLE : s->zero_status, 0.0f);
}

scale_reading_t scale_core_current(const scale_core_t *s)
{
    return s->last;
}

int32_t scale_core_zero_raw(const scale_core_t *s)
{
    return s->zero_raw;
}

int32_t scale_core_tare_raw(const scale_core_t *s)
{
    return s->tare_raw;
}

const char *sensor_status_name(sensor_status_t st)
{
    switch (st) {
    case ST_OK:
        return "ok";
    case ST_UNSTABLE:
        return "unstable";
    case ST_ZERO_ERROR:
        return "zero_error";
    case ST_SENSOR_ERROR:
        return "sensor_error";
    case ST_PAUSED:
        return "paused";
    default:
        return "not_zeroed";
    }
}
