#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "cal_model.h"
#include "scale_core.h"

#define SCALE_HX711_DT_GPIO 4
#define SCALE_HX711_SCK_GPIO 5
#define SCALE_TASK_PRIORITY 5
#define SCALE_TASK_CORE 1
#define SCALE_TASK_STACK 6144
#define STARTUP_SETTLE_MS 30000u
#define TARE_RETRY_MS 10000u
#define SENSOR_TIMEOUT_MS 2000u
#define TARE_SAMPLES 30
#define TARE_TIMEOUT_MS 8000u
#define ZERO_KEY "zero_raw"
#define SCALE_KV_NAMESPACE "recy"

esp_err_t scale_task_start(void);

/*
 * Newest snapshot. A snapshot older than SENSOR_TIMEOUT_MS whose status is ST_OK or
 * ST_UNSTABLE is returned as ST_SENSOR_ERROR with null_weight set.
 */
bool scale_task_latest(scale_reading_t *r, uint32_t *age_ms);

/*
 * Explicit user tare. The caller confirms the bin is empty, so the stored zero is not
 * used as a sanity reference. Blocks up to TARE_TIMEOUT_MS. Returns ESP_OK when accepted
 * and persisted, ESP_ERR_INVALID_RESPONSE when rejected (noisy), ESP_ERR_TIMEOUT when the
 * sensor gives no samples, ESP_FAIL when accepted but the zero could not be saved (the
 * zero stays active until reboot). Tares are serialized; an automatic retry never overrides
 * a user tare.
 */
esp_err_t scale_task_tare(void);

esp_err_t scale_task_read_raw_mean(int n, uint32_t timeout_ms, double *mean, double *sd);

/*
 * While locked the scale task does not touch the HX711 and publishes ST_PAUSED. lock(true)
 * returns only once no HX711 read is in progress. Calibration must read the sensor through
 * scale_task_read_raw_mean only (never hx711_read directly), which is allowed while locked.
 * lock(false) makes the scale task clear its filters before the next weight is published.
 */
void scale_task_calibration_lock(bool on);

/*
 * Live calibration. Only stable while the lock is held or when called from the scale task;
 * otherwise apply_cal may replace it concurrently.
 */
const cal_t *scale_task_cal(void);

/*
 * Saves via cal_store_save and installs on success, then clears the scale filters. The caller
 * task needs at least 4096 bytes of free stack (current headroom, measured at the call) (cal_store_save uses up to 2.8 KB plus NVS);
 * otherwise ESP_ERR_NO_MEM is returned and nothing is saved. The HTTP server task must be
 * created with stack_size >= 8192. Returns ESP_FAIL when the save fails and nothing is
 * installed.
 */
esp_err_t scale_task_apply_cal(const cal_t *c);

/*
/*
 * Copies the live calibration under the state mutex (bounded wait). Returns
 * ESP_ERR_INVALID_STATE until the scale task has loaded its calibration, ESP_ERR_TIMEOUT when
 * the mutex is busy; *out is untouched on any error.
 */
esp_err_t scale_task_cal_copy(cal_t *out);

/*
 * Saves the live calibration as it is, atomically with respect to apply_cal, without
 * installing anything or resetting filters. Same caller stack requirement as apply_cal.
 */
esp_err_t scale_task_persist_live(void);

/*
 * Like apply_cal, but inside the state mutex it first checks that the live calibration still
 * has seq == expected_seq and returns ESP_ERR_INVALID_STATE (nothing saved) when it does not.
 */
esp_err_t scale_task_apply_cal_if_seq(const cal_t *c, uint32_t expected_seq);

/*
 * Restores the previous stored calibration, installs it and clears the filters as one operation
 * under the state mutex. Returns ESP_ERR_NOT_FOUND when there is no previous calibration.
 * Same caller stack requirement as apply_cal.
 */
esp_err_t scale_task_restore_previous(void);

/*
 * Installs c as the live calibration under the state mutex and clears the scale filters,
 * WITHOUT saving it. Returns ESP_ERR_INVALID_STATE before the task is started,
 * ESP_ERR_INVALID_ARG for NULL and ESP_ERR_TIMEOUT when the state mutex cannot be taken.
 */
esp_err_t scale_task_install_cal(const cal_t *c);

/* Current zero reference in raw counts, unlocked cache. Prefer scale_task_zero_state. */
int32_t scale_task_zero_raw(void);

/*
 * Reads the zero reference under the state mutex. Returns true only when the scale is zeroed
 * (an accepted tare or a validated stored zero); false when not zeroed or on timeout.
 */
bool scale_task_zero_state(int32_t *zero_raw);
