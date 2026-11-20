#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROV_SSID_MAX 32
#define PROV_PASS_MAX 64

bool prov_url_decode(char *dst, size_t cap, const char *src);
bool prov_parse_wifi_form(const char *body, char *ssid, size_t ssid_cap, char *pass, size_t pass_cap, char *device_key, size_t key_cap);
void prov_json_escape(const char *src, char *dst, size_t cap);
size_t prov_format_ap_ssid(char *out, size_t cap, const uint8_t mac[6]);
size_t prov_dns_build_reply(const uint8_t *rx, size_t rx_len, uint8_t *tx, size_t tx_cap);
bool prov_parse_known_kg(const char *s, float *kg);
bool prov_form_get(const char *body, const char *key, char *out, size_t cap);
