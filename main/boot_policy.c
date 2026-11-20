#include <math.h>
#include "boot_policy.h"

boot_mode_t boot_policy_decide(bool boot_held_3s, bool wifi_connected_within_30s, bool prev_boot_was_prov_timeout)
{
    if (boot_held_3s) {
        return BOOT_PROVISION;
    }
    if (wifi_connected_within_30s) {
        return BOOT_NORMAL;
    }
    return prev_boot_was_prov_timeout ? BOOT_NORMAL : BOOT_PROVISION;
}

bool learned_stats_should_write(uint32_t now_s, uint32_t last_write_s, float change_ratio)
{
    if (isnan(change_ratio) || change_ratio < LEARNED_STATS_MIN_CHANGE) {
        return false;
    }
    return (uint32_t)(now_s - last_write_s) >= LEARNED_STATS_MIN_INTERVAL_S;
}

nvs_fail_t nvs_fail_action(uint32_t restarts_so_far)
{
    return restarts_so_far < NVS_FAIL_MAX_RESTARTS ? NVS_FAIL_RESTART : NVS_FAIL_STAY;
}
