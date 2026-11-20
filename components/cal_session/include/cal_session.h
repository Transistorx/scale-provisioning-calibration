#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "cal_model.h"

#define CALS_WINDOW_MAX 96
#define CALS_WINDOW_MS 1000
#define CALS_MAX_SAMPLES 128
#define CALS_MIN_SETTLE_MS 3000u
#define CALS_MIN_MEASURE_MS 2000u

typedef enum { CALS_SETTLING, CALS_MEASURING, CALS_DONE, CALS_FAIL_CREEP, CALS_FAIL_SENSOR, CALS_FAIL_SMALL, CALS_FAIL_NOISY } cal_session_state_t;

typedef struct {
    float noise_counts;
    uint32_t settle_timeout_ms;
    uint32_t measure_timeout_ms;
    float target_se_counts;
    float min_net_counts;
    uint32_t sensor_gap_ms;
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
} cal_session_t;

void cal_session_start(cal_session_t *s, const cal_session_cfg_t *cfg, uint32_t now_ms);
cal_session_state_t cal_session_feed(cal_session_t *s, double net_counts, uint32_t now_ms);
cal_session_state_t cal_session_tick(cal_session_t *s, uint32_t now_ms);
bool cal_session_result(const cal_session_t *s, cal_test_t *out, uint32_t *settle_ms);
float cal_session_progress(const cal_session_t *s);
