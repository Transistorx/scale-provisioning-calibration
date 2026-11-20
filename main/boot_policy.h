#pragma once
#include <stdbool.h>
#include <stdint.h>

#define LEARNED_STATS_MIN_INTERVAL_S 3600u
#define LEARNED_STATS_MIN_CHANGE 0.10f

typedef enum { BOOT_NORMAL, BOOT_PROVISION } boot_mode_t;

boot_mode_t boot_policy_decide(bool boot_held_3s, bool wifi_connected_within_30s, bool prev_boot_was_prov_timeout);
bool learned_stats_should_write(uint32_t now_s, uint32_t last_write_s, float change_ratio);

#define BOOT_GRACE_MS 6000u
#define BOOT_WIFI_WINDOW_MS 30000u
#define NVS_FAIL_MAX_RESTARTS 3u

typedef enum { NVS_FAIL_RESTART, NVS_FAIL_STAY } nvs_fail_t;

nvs_fail_t nvs_fail_action(uint32_t restarts_so_far);
