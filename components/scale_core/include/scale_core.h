#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "cal_model.h"

#define SCALE_MEDIAN_SIZE 5
#define SCALE_WINDOW_SIZE 10
/* reported kg holds its last value while the filtered weight stays within this; also the minimum quiet band */
#define SCALE_DEADBAND_KG 0.020f
/* peak-to-peak movement of the filtered window still called stable: +-20 g of load cell jitter (user decision 2026-11-22) */
#define SCALE_STABLE_RANGE_KG 0.040f

typedef enum {
    ST_OK,
    ST_UNSTABLE,
    ST_ZERO_ERROR,
    ST_SENSOR_ERROR,
    ST_NOT_ZEROED,
    ST_PAUSED
} sensor_status_t;

typedef struct {
    float kg;
    sensor_status_t status;
    bool stable;
    float mean_net_counts;
    bool null_weight;
    bool kg_valid;
} scale_reading_t;

typedef struct {
    uint32_t zero_return_ms;
    float rezero_max_kg;
    float tare_vs_stored_max_kg;
    uint32_t armed_window_ms;
} scale_cfg_t;

typedef struct scale_core {
    scale_cfg_t cfg;
    int32_t zero_raw;
    int32_t tare_raw;
    bool zeroed;
    sensor_status_t zero_status;
    bool armed;
    bool armed_returned;
    uint32_t armed_returned_at;
    int32_t med[SCALE_MEDIAN_SIZE];
    uint8_t med_idx;
    uint8_t med_n;
    float win[SCALE_WINDOW_SIZE];
    uint8_t win_idx;
    uint8_t win_n;
    float last_win_kg;
    float db_kg;
    bool db_valid;
    bool stable_timing;
    uint32_t stable_since;
    bool rz_timing;
    uint32_t rz_since;
    float rz_anchor_kg;
    scale_reading_t last;
} scale_core_t;

void scale_cfg_default(scale_cfg_t *cfg);
void scale_core_init(scale_core_t *s, const scale_cfg_t *cfg);

/*
 * mean_raw and sd_raw are the mean and standard deviation of raw ADC counts
 * over the empty-bin tare capture. Returns ST_OK when accepted: the zero is
 * set, the re-zero reference is remembered and filters are reset (the caller
 * persists scale_core_zero_raw). Returns ST_ZERO_ERROR when rejected (noisy
 * bin, non-finite input, or differs from the stored zero by more than
 * tare_vs_stored_max_kg when have_stored); the scale then stays unzeroed and
 * scale_core_step reports ST_ZERO_ERROR until a tare is accepted.
 */
sensor_status_t scale_core_tare(scale_core_t *s, const cal_t *c, double mean_raw, double sd_raw,
                                int32_t stored_zero_raw, bool have_stored);

/*
 * Feed one raw sample. When reading.status is not ST_OK the caller sends a
 * null weight (reading.null_weight is true); reading.kg is still provided.
 * reading.kg_valid is true when the sample computation produced a finite kg
 * (independent of stability); it is false while the filters refill after a
 * reset, tare, re-zero or sensor loss. The buzzer uses kg_valid; the server
 * payload uses null_weight only.
 */
scale_reading_t scale_core_step(scale_core_t *s, const cal_t *c, int32_t raw, uint32_t now_ms);

void scale_core_sensor_lost(scale_core_t *s);

/*
 * Clears median, window, stable timing, armed and re-zero state while keeping the zero
 * and tare reference. The reading is unstable until a full quiet window is seen again.
 */
void scale_core_reset_filters(scale_core_t *s);
scale_reading_t scale_core_current(const scale_core_t *s);
int32_t scale_core_zero_raw(const scale_core_t *s);
int32_t scale_core_tare_raw(const scale_core_t *s);
const char *sensor_status_name(sensor_status_t st);
