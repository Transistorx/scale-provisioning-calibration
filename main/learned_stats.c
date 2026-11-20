#include <math.h>
#include "boot_policy.h"
#include "learned_stats.h"

static float field_ratio(float now, float old)
{
    if (!isfinite(now) || !isfinite(old)) {
        return 0.0f;
    }
    float d = fabsf(now - old);
    if (d == 0.0f) {
        return 0.0f;
    }
    float base = fabsf(old);
    if (base < 1e-6f) {
        return 1.0f;
    }
    return d / base;
}

float learned_change_ratio(const cal_t *now, const cal_t *persisted)
{
    if (!now || !persisted) {
        return 0.0f;
    }
    float r = field_ratio(now->noise_counts, persisted->noise_counts);
    float s = field_ratio(now->settle_ms_p90, persisted->settle_ms_p90);
    float z = field_ratio(now->zero_return_counts, persisted->zero_return_counts);
    if (s > r) {
        r = s;
    }
    if (z > r) {
        r = z;
    }
    return r;
}

hk_action_t learned_stats_decide(const cal_t *now, const cal_t *baseline, uint32_t last_seen_seq, uint32_t now_s,
                                 uint32_t last_write_s)
{
    if (!now || !baseline) {
        return HK_NONE;
    }
    if (now->seq != last_seen_seq) {
        return HK_REBASELINE;
    }
    return learned_stats_should_write(now_s, last_write_s, learned_change_ratio(now, baseline)) ? HK_PERSIST : HK_NONE;
}
