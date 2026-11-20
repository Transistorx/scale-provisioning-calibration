#pragma once
#include <stdbool.h>
#include "esp_err.h"

#define BUZZER_GPIO 19
#define BUZZER_LIMIT_KG 8.0f
#define BUZZER_RELEASE_KG 7.95f
#define BUZZER_TASK_PRIORITY 4
#define BUZZER_TASK_STACK 3072
#define BUZZER_POLL_MS 50

typedef struct {
    bool active;
} buzzer_state_t;

bool buzzer_update(buzzer_state_t *b, float kg, bool usable);

esp_err_t buzzer_start(void);
