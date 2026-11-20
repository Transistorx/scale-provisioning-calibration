#include <math.h>
#include "buzzer.h"

bool buzzer_update(buzzer_state_t *b, float kg, bool usable)
{
    if (!b) {
        return false;
    }
    if (!usable || !isfinite(kg)) {
        b->active = false;
        return false;
    }
    if (kg >= BUZZER_LIMIT_KG) {
        b->active = true;
    } else if (kg <= BUZZER_RELEASE_KG) {
        b->active = false;
    }
    return b->active;
}

bool buzzer_decide(buzzer_state_t *b, const buzzer_input_t *in, uint32_t now_ms)
{
    if (!b) {
        return false;
    }
    if (!in || !in->fresh || (in->status != ST_OK && in->status != ST_UNSTABLE)) {
        b->active = false;
        b->have_valid = false;
        return false;
    }
    if (in->kg_valid) {
        if (!isfinite(in->kg)) {
            b->active = false;
            b->have_valid = false;
            return false;
        }
        b->have_valid = true;
        b->last_valid_ms = now_ms;
        return buzzer_update(b, in->kg, true);
    }
    if (in->status == ST_UNSTABLE && b->active && b->have_valid &&
        (uint32_t)(now_ms - b->last_valid_ms) <= BUZZER_HOLD_MS) {
        return true;
    }
    b->active = false;
    b->have_valid = false;
    return false;
}
