#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "scale_core.h"

#define BUZZER_GPIO 19
#define BUZZER_LIMIT_KG 8.0f
#define BUZZER_RELEASE_KG 7.95f
#define BUZZER_TASK_PRIORITY 4
#define BUZZER_TASK_STACK 3072
#define BUZZER_POLL_MS 50
#define BUZZER_HOLD_MS 3000u

typedef struct {
    bool active;
    bool have_valid;
    uint32_t last_valid_ms;
} buzzer_state_t;

typedef struct {
    sensor_status_t status;
    float kg;
    bool kg_valid;
    bool fresh;
} buzzer_input_t;

bool buzzer_update(buzzer_state_t *b, float kg, bool usable);

/*
 * Pure decision. status ST_OK or ST_UNSTABLE with a fresh snapshot, kg_valid and a finite kg drives
 * the hysteresis from the live kg. ST_UNSTABLE with kg_valid false (filters refilling) holds the
 * current state for at most BUZZER_HOLD_MS since the last valid reading, then turns off. Every other
 * case (other status, stale, NaN/inf, no input) turns the output off at once and clears the state.
 */
bool buzzer_decide(buzzer_state_t *b, const buzzer_input_t *in, uint32_t now_ms);

esp_err_t buzzer_start(void);
