#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "cal_model.h"

#define CALS_WINDOW_MAX 96
#define CALS_WINDOW_MS 1000
#define CALS_MAX_SAMPLES 128
#define CALS_MIN_SETTLE_MS 3000u
#define CALS_TOLERANCE_G 50.0f
#define CALS_MIN_MEASURE_MS 2000u
/* Gram tolerance (CALS_TOLERANCE_G, at most 5 % of the net) used for every settle and creep gate: the spread must stay
 * within it, the 4 s least-squares slope may not move the mean by more than it over the fit window plus the minimum
 * measure time, and the measured mean must stay within it of the settle level. User decision 2026-11-22: a saved point
 * may be off by up to 50 g so that +-50 g of load cell jitter can calibrate (user decision 2026-11-22, was 20 g, and
 * before that a 0.25 % budget). */
#define CALS_BIN_MS 250u
#define CALS_BIN_COUNT 16
#define CALS_BIAS_MIN_SPAN_MS 3500u

typedef enum { CALS_SETTLING, CALS_MEASURING, CALS_DONE, CALS_FAIL_CREEP, CALS_FAIL_SENSOR, CALS_FAIL_SMALL, CALS_FAIL_NOISY } cal_session_state_t;

typedef struct {
    float noise_counts;
    uint32_t settle_timeout_ms;
    uint32_t measure_timeout_ms;
    float target_se_counts;
    float min_net_counts;
    uint32_t sensor_gap_ms;
    /* known calibration mass; with tolerance_g it turns the settle/drift limits into grams (counts per g = net / mass).
     * known_mass_g <= 0 falls back to limits derived from the measured noise only. */
    float known_mass_g;
    float tolerance_g;
} cal_session_cfg_t;

typedef struct cal_session {
    cal_session_cfg_t cfg;
    cal_session_state_t state;
    uint32_t start_ms;
    uint32_t last_sample_ms;
    uint32_t measure_start_ms;
    uint32_t settle_ms;
    float win_v[CALS_WINDOW_MAX];
    uint32_t win_t[CALS_WINDOW_MAX];
    uint8_t win_n;
    uint8_t win_head;
    float samples[CALS_MAX_SAMPLES];
    uint16_t n_samples;
    uint16_t samp_head;
    float mean;
    float sd;
    uint16_t n_kept;
    float need;
    float noise_eff;
    bool noisy;
    float tol0;
    float bias_lim;   /* counts; 0 = no known mass, bias checks off */
    float settle_ref; /* net level of the 4 s window at the settle decision */
    uint8_t restarts; /* measure restarts forced by the drift or bias checks */
    uint16_t bin_id[CALS_BIN_COUNT];
    uint16_t bin_n[CALS_BIN_COUNT];
    uint16_t bin_tsum[CALS_BIN_COUNT];
    float bin_sum[CALS_BIN_COUNT];
} cal_session_t;

void cal_session_start(cal_session_t *s, const cal_session_cfg_t *cfg, uint32_t now_ms);
cal_session_state_t cal_session_feed(cal_session_t *s, double net_counts, uint32_t now_ms);
cal_session_state_t cal_session_tick(cal_session_t *s, uint32_t now_ms);
bool cal_session_result(const cal_session_t *s, cal_test_t *out, uint32_t *settle_ms);
float cal_session_progress(const cal_session_t *s);
/* true when the session never had to restart its measurement, so its sd is a fair noise estimate */
bool cal_session_was_steady(const cal_session_t *s);
