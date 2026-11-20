#pragma once
#include "cal_model.h"

float learned_change_ratio(const cal_t *now, const cal_t *persisted);

typedef enum { HK_NONE, HK_REBASELINE, HK_PERSIST } hk_action_t;

hk_action_t learned_stats_decide(const cal_t *now, const cal_t *baseline, uint32_t last_seen_seq, uint32_t now_s,
                                 uint32_t last_write_s);
