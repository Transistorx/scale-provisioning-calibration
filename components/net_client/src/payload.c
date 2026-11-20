#include <math.h>
#include <stdio.h>
#include "net_client.h"

bool net_reading_valid(const scale_reading_t *r)
{
    return r && r->status == ST_OK && !r->null_weight && isfinite(r->kg) && r->kg >= 0.0f;
}

int net_build_payload(char *out, size_t cap, const char *device_id, sensor_status_t st, float kg, bool kg_valid)
{
    if (!out || cap == 0 || !device_id) {
        return -1;
    }
    char weight[48];
    bool has_weight = st == ST_OK && kg_valid && isfinite(kg) && kg >= 0.0f;
    if (has_weight) {
        snprintf(weight, sizeof(weight), "%.3f", (double)kg);
    } else {
        snprintf(weight, sizeof(weight), "null");
        if (st == ST_OK) {
            st = ST_SENSOR_ERROR;
        }
    }
    int n = snprintf(out, cap, "{\"device_id\":\"%s\",\"sensor_status\":\"%s\",\"weight_kg\":%s}",
                     device_id, sensor_status_name(st), weight);
    if (n < 0 || (size_t)n >= cap) {
        return -1;
    }
    return n;
}

uint32_t net_next_interval_ms(int http_code, long retry_after_s)
{
    if (http_code >= 200 && http_code <= 299) {
        return NET_SEND_MS;
    }
    if (http_code == 401) {
        return 10000u;
    }
    if (http_code == 429) {
        if (retry_after_s >= 1 && retry_after_s <= 300) {
            return (uint32_t)retry_after_s * 1000u;
        }
        return 30000u;
    }
    return 5000u;
}

bool net_pause_wait_done(bool acked, uint32_t elapsed_ms)
{
    return acked || elapsed_ms >= NET_PAUSE_ACK_MS;
}
