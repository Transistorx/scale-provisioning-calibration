#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "scale_core.h"

#define NET_DEVICE_ID "scale-01"
#define NET_SERVER_URL "https://recyconnect-capstone-2.onrender.com/api/scale/reading"
#define NET_SEND_MS 1000u
#define NET_MIN_VALID_EPOCH 1704067200
#define NET_PAUSE_ACK_MS 15000u

bool net_reading_valid(const scale_reading_t *r);
int net_build_payload(char *out, size_t cap, const char *device_id, sensor_status_t st, float kg, bool kg_valid);
uint32_t net_next_interval_ms(int http_code, long retry_after_s);
bool net_pause_wait_done(bool acked, uint32_t elapsed_ms);

esp_err_t net_client_start(void);
void net_client_set_posting(bool on);
bool net_client_connected_slot(int *slot);
bool net_client_wait_connected(uint32_t timeout_ms);
/*
 * Stops net_client from using Wi-Fi so provisioning can take over.
 * Blocks until the net task acknowledges (it has stopped issuing Wi-Fi calls),
 * for at most NET_PAUSE_ACK_MS (15000 ms: covers a 4 s TLS/read plus DNS worst
 * case); size any caller timeout above that. Returns true if acknowledged,
 * false if the bound expired or net_client was never started. Either way the
 * state below is established before returning (the disconnect is issued by this
 * function, after the ack or when the bound expires).
 * A restart of the Wi-Fi driver already in progress is always completed first.
 *
 * State after return: Wi-Fi driver initialized and started, STA netif up,
 * STA disconnected, auto-reconnect off (net task idle), posting off.
 * net_client_connected_slot and net_client_wait_connected return false while
 * paused, and Wi-Fi and IP events are ignored by net_client. If the bound
 * expired, the net task may still be inside an HTTP call and will not touch
 * Wi-Fi afterwards. There is no resume.
 */
bool net_client_pause_for_provisioning(void);
