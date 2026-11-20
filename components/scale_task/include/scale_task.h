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
bool scale_task_latest(scale_reading_t *r, uint32_t *age_ms);

/*
 * Explicit user tare. The caller confirms the bin is empty, so the stored zero is not
 * used as a sanity reference. Blocks up to TARE_TIMEOUT_MS. Returns ESP_OK when accepted
 * and persisted, ESP_ERR_INVALID_RESPONSE when rejected (noisy), ESP_ERR_TIMEOUT when the
 * sensor gives no samples, ESP_FAIL when accepted but the zero could not be saved (the
 * zero stays active until reboot).
 */
esp_err_t scale_task_tare(void);

esp_err_t scale_task_read_raw_mean(int n, uint32_t timeout_ms, double *mean, double *sd);

/*
 * While locked the scale task does not touch the HX711 and publishes ST_PAUSED. On return
 * from lock(true) no scale task read is in progress, so the caller may use hx711_read.
 */
void scale_task_calibration_lock(bool on);

/*
 * Live calibration. Only stable while the lock is held or when called from the scale task;
 * otherwise apply_cal may replace it concurrently.
 */
const cal_t *scale_task_cal(void);

/*
 * Saves via cal_store_save and installs on success. The caller task needs at least 4 KB
 * of free stack (cal_store_save uses up to 2.8 KB). Returns ESP_FAIL when the save fails
 * and nothing is installed.
 */
esp_err_t scale_task_apply_cal(const cal_t *c);
