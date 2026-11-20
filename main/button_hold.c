#include "button_hold.h"

void button_hold_init(button_hold_t *b)
{
    b->low = false;
    b->since_ms = 0;
}

bool button_hold_update(button_hold_t *b, bool level_low, uint32_t now_ms)
{
    if (!level_low) {
        b->low = false;
        return false;
    }
    if (!b->low) {
        b->low = true;
        b->since_ms = now_ms;
        return false;
    }
    return (uint32_t)(now_ms - b->since_ms) >= BUTTON_HOLD_MS;
}
