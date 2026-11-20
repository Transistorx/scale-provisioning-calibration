#include <stdio.h>
#include <string.h>
#include "prov_forms.h"

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool decode_span(char *dst, size_t cap, const char *src, size_t len)
{
    if (!dst || cap == 0) {
        return false;
    }
    dst[0] = '\0';
    if (!src) {
        return false;
    }
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        char c = src[i];
        if (c == '\0') {
            break;
        }
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            if (i + 2 >= len) {
                dst[0] = '\0';
                return false;
            }
            int h = hex_val(src[i + 1]);
            int l = hex_val(src[i + 2]);
            if (h < 0 || l < 0) {
                dst[0] = '\0';
                return false;
            }
            int v = (h << 4) | l;
            if (v == 0) {
                dst[0] = '\0';
                return false;
            }
            c = (char)v;
            i += 2;
        }
        if (j + 1 >= cap) {
            dst[0] = '\0';
            return false;
        }
        dst[j++] = c;
    }
    dst[j] = '\0';
    return true;
}

bool prov_url_decode(char *dst, size_t cap, const char *src)
{
    if (!src) {
        if (dst && cap) {
            dst[0] = '\0';
        }
        return false;
    }
    return decode_span(dst, cap, src, strlen(src));
}

typedef struct {
    const char *name;
    char *out;
    size_t cap;
    size_t max_len;
    bool seen;
} field_t;

static bool take_field(field_t *f, size_t nf, const char *key, size_t klen, const char *val, size_t vlen)
{
    for (size_t i = 0; i < nf; i++) {
        if (strlen(f[i].name) == klen && memcmp(f[i].name, key, klen) == 0) {
            if (f[i].seen) {
                return false;
            }
            f[i].seen = true;
            if (!decode_span(f[i].out, f[i].cap, val, vlen)) {
                return false;
            }
            return strlen(f[i].out) <= f[i].max_len;
        }
    }
    return true;
}

bool prov_parse_wifi_form(const char *body, char *ssid, size_t ssid_cap, char *pass, size_t pass_cap, char *device_key, size_t key_cap)
{
    if (!ssid || !pass || !device_key || ssid_cap == 0 || pass_cap == 0 || key_cap == 0) {
        return false;
    }
    ssid[0] = '\0';
    pass[0] = '\0';
    device_key[0] = '\0';
    if (!body) {
        return false;
    }
    field_t f[3] = {
        {"ssid", ssid, ssid_cap, PROV_SSID_MAX, false},
        {"password", pass, pass_cap, PROV_PASS_MAX, false},
        {"device_key", device_key, key_cap, (size_t)-1, false},
    };
    const char *p = body;
    bool ok = true;
    while (*p && ok) {
        const char *end = strchr(p, '&');
        size_t seglen = end ? (size_t)(end - p) : strlen(p);
        if (seglen > 0) {
            const char *eq = memchr(p, '=', seglen);
            size_t klen = eq ? (size_t)(eq - p) : seglen;
            const char *val = eq ? eq + 1 : p + seglen;
            size_t vlen = eq ? seglen - klen - 1 : 0;
            ok = take_field(f, 3, p, klen, val, vlen);
        }
        p += seglen;
        if (*p == '&') {
            p++;
        }
    }
    if (!ok || ssid[0] == '\0') {
        ssid[0] = '\0';
        pass[0] = '\0';
        device_key[0] = '\0';
        return false;
    }
    return true;
}

static size_t escape_one(unsigned char c, char *tmp)
{
    switch (c) {
    case '"':
        memcpy(tmp, "\\\"", 2);
        return 2;
    case '\\':
        memcpy(tmp, "\\\\", 2);
        return 2;
    case '/':
        memcpy(tmp, "\\/", 2);
        return 2;
    case '<':
    case '>':
    case '&':
    case '\'':
        snprintf(tmp, 7, "\\u%04x", (unsigned)c);
        return 6;
    default:
        if (c < 0x20 || c == 0x7f) {
            snprintf(tmp, 7, "\\u%04x", (unsigned)c);
            return 6;
        }
        tmp[0] = (char)c;
        return 1;
    }
}

void prov_json_escape(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) {
        return;
    }
    dst[0] = '\0';
    if (!src) {
        return;
    }
    size_t j = 0;
    for (; *src; src++) {
        char tmp[8];
        size_t n = escape_one((unsigned char)*src, tmp);
        if (j + n + 1 > cap) {
            break;
        }
        memcpy(dst + j, tmp, n);
        j += n;
    }
    dst[j] = '\0';
}

size_t prov_format_ap_ssid(char *out, size_t cap, const uint8_t mac[6])
{
    if (!out || cap == 0) {
        return 0;
    }
    out[0] = '\0';
    if (!mac) {
        return 0;
    }
    char tmp[16];
    int n = snprintf(tmp, sizeof(tmp), "RecyScale-%02X%02X", (unsigned)mac[4], (unsigned)mac[5]);
    if (n < 0) {
        return 0;
    }
    size_t len = (size_t)n;
    if (len + 1 > cap) {
        len = cap - 1;
    }
    memcpy(out, tmp, len);
    out[len] = '\0';
    return (size_t)n;
}

size_t prov_dns_build_reply(const uint8_t *rx, size_t rx_len, uint8_t *tx, size_t tx_cap)
{
    if (!rx || !tx || rx_len < 17) {
        return 0;
    }
    if ((rx[2] & 0x80) != 0 || rx[4] != 0 || rx[5] != 1) {
        return 0;
    }
    size_t off = 12;
    while (off < rx_len && rx[off] != 0) {
        if ((rx[off] & 0xC0) != 0) {
            return 0;
        }
        off += (size_t)rx[off] + 1;
    }
    if (off >= rx_len) {
        return 0;
    }
    off += 1;
    if (off + 4 > rx_len) {
        return 0;
    }
    size_t qend = off + 4;
    uint16_t qtype = (uint16_t)((rx[off] << 8) | rx[off + 1]);
    bool answer = (qtype == 1);
    size_t need = qend + (answer ? 16 : 0);
    if (need > tx_cap) {
        return 0;
    }
    memcpy(tx, rx, qend);
    tx[2] = (uint8_t)((rx[2] & 0x01) | 0x84);
    tx[3] = 0x80;
    tx[6] = 0;
    tx[7] = answer ? 1 : 0;
    tx[8] = 0;
    tx[9] = 0;
    tx[10] = 0;
    tx[11] = 0;
    if (answer) {
        static const uint8_t rr[16] = {0xC0, 0x0C, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x3C, 0x00, 0x04, 192, 168, 4, 1};
        memcpy(tx + qend, rr, sizeof(rr));
    }
    return need;
}

#define KNOWN_KG_MAX 10.0
#define KNOWN_KG_DIGITS 12

bool prov_parse_known_kg(const char *s, float *kg)
{
    if (!s || !kg) {
        return false;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) {
        len--;
    }
    if (len == 0 || len > KNOWN_KG_DIGITS + 1) {
        return false;
    }
    double whole = 0.0;
    double frac = 0.0;
    double scale = 1.0;
    int digits = 0;
    bool seen_point = false;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            digits++;
            if (seen_point) {
                scale /= 10.0;
                frac += (double)(c - '0') * scale;
            } else {
                whole = whole * 10.0 + (double)(c - '0');
            }
        } else if ((c == '.' || c == ',') && !seen_point) {
            seen_point = true;
        } else {
            return false;
        }
    }
    double v = whole + frac;
    if (digits == 0 || !(v > 0.0) || v > KNOWN_KG_MAX) {
        return false;
    }
    *kg = (float)v;
    return true;
}

bool prov_form_get(const char *body, const char *key, char *out, size_t cap)
{
    if (!body || !key || !out || cap == 0) {
        return false;
    }
    out[0] = '\0';
    size_t klen = strlen(key);
    const char *p = body;
    while (*p) {
        const char *end = strchr(p, '&');
        size_t seglen = end ? (size_t)(end - p) : strlen(p);
        if (seglen > klen && memcmp(p, key, klen) == 0 && p[klen] == '=') {
            return decode_span(out, cap, p + klen + 1, seglen - klen - 1);
        }
        p += seglen;
        if (*p == '&') {
            p++;
        }
    }
    return false;
}
