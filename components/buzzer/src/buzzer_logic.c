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
