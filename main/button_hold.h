#pragma once
#include <stdbool.h>
#include <stdint.h>

#define BUTTON_HOLD_MS 3000u

typedef struct {
    bool low;
    uint32_t since_ms;
} button_hold_t;

void button_hold_init(button_hold_t *b);
bool button_hold_update(button_hold_t *b, bool level_low, uint32_t now_ms);
