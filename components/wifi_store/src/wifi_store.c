#include <string.h>
#include "wifi_store.h"

#define ERR_INVALID (-22)

static int read_str(const kv_t *kv, const char *key, char *out, size_t max_chars)
{
    size_t len = max_chars + 1;
    int rc = kv->read(kv->ctx, key, out, &len);
    if (rc != 0) {
        return rc;
    }
    if (len == 0 || out[len - 1] != '\0' || strlen(out) != len - 1) {
        return ERR_INVALID;
    }
    return 0;
}

static int write_str(const kv_t *kv, const char *key, const char *s)
{
    return kv->write(kv->ctx, key, s, strlen(s) + 1);
}

static int presence(const kv_t *kv, const char *key)
{
    char b[1];
    size_t len = 0;
    int rc = kv->read(kv->ctx, key, b, &len);
    if (rc == 0 || rc == -2) {
        return 1;
    }
    if (rc == -1) {
        return 0;
    }
    return rc < 0 ? rc : -1;
}

static bool valid_len(const char *s, size_t min, size_t max)
{
    if (!s) {
        return false;
    }
    size_t n = strnlen(s, max + 1);
    return n >= min && n <= max;
}

bool wifi_store_get(const kv_t *kv, int slot, wifi_cred_t *out)
{
    if (!kv || !out || (slot != 1 && slot != 2)) {
        return false;
    }
    const char *ks = slot == 1 ? WIFI_STORE_KEY_W1_SSID : WIFI_STORE_KEY_W2_SSID;
    const char *kp = slot == 1 ? WIFI_STORE_KEY_W1_PASS : WIFI_STORE_KEY_W2_PASS;
    wifi_cred_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (read_str(kv, ks, tmp.ssid, WIFI_STORE_SSID_MAX) != 0 || tmp.ssid[0] == '\0') {
        return false;
    }
    int rc = read_str(kv, kp, tmp.pass, WIFI_STORE_PASS_MAX);
    if (rc == -1) {
        tmp.pass[0] = '\0';
    } else if (rc != 0) {
        return false;
    }
    *out = tmp;
    return true;
}

static int set_slot(const kv_t *kv, const char *ks, const char *kp, const char *ssid, const char *pass)
{
    if (!kv || !valid_len(ssid, 1, WIFI_STORE_SSID_MAX) || !valid_len(pass, 0, WIFI_STORE_PASS_MAX)) {
        return ERR_INVALID;
    }
    char old_ssid[WIFI_STORE_SSID_MAX + 1] = "";
    char old_pass[WIFI_STORE_PASS_MAX + 1] = "";
    if (read_str(kv, ks, old_ssid, WIFI_STORE_SSID_MAX) != 0) {
        old_ssid[0] = '\0';
    }
    if (read_str(kv, kp, old_pass, WIFI_STORE_PASS_MAX) != 0) {
        old_pass[0] = '\0';
    }
    int rc = write_str(kv, kp, pass);
    if (rc == 0) {
        rc = write_str(kv, ks, ssid);
    }
    if (rc != 0) {
        write_str(kv, kp, old_pass);
        write_str(kv, ks, old_ssid);
        return rc < 0 ? rc : -1;
    }
    return 0;
}

int wifi_store_set_slot1(const kv_t *kv, const char *ssid, const char *pass)
{
    return set_slot(kv, WIFI_STORE_KEY_W1_SSID, WIFI_STORE_KEY_W1_PASS, ssid, pass);
}

int wifi_store_set_slot2(const kv_t *kv, const char *ssid, const char *pass)
{
    return set_slot(kv, WIFI_STORE_KEY_W2_SSID, WIFI_STORE_KEY_W2_PASS, ssid, pass);
}

int wifi_store_seed(const kv_t *kv, const char *ssid, const char *pass, const char *device_key)
{
    if (!kv) {
        return ERR_INVALID;
    }
    int result = 0;
    if (ssid && ssid[0] != '\0') {
        int have_ssid = presence(kv, WIFI_STORE_KEY_W1_SSID);
        int have_pass = have_ssid == 0 ? presence(kv, WIFI_STORE_KEY_W1_PASS) : 0;
        if (have_ssid < 0) {
            result = have_ssid;
        } else if (have_pass < 0) {
            result = have_pass;
        } else if (have_ssid == 0) {
            const char *p = pass ? pass : "";
            if (!valid_len(ssid, 1, WIFI_STORE_SSID_MAX) || !valid_len(p, 0, WIFI_STORE_PASS_MAX)) {
                result = ERR_INVALID;
            } else {
                int rc = write_str(kv, WIFI_STORE_KEY_W1_PASS, p);
                if (rc == 0) {
                    rc = write_str(kv, WIFI_STORE_KEY_W1_SSID, ssid);
                }
                if (rc != 0) {
                    result = rc < 0 ? rc : -1;
                }
            }
        }
    }
    if (device_key && device_key[0] != '\0') {
        int have_key = presence(kv, WIFI_STORE_KEY_DEVICE_KEY);
        if (have_key < 0) {
            if (result == 0) {
                result = have_key;
            }
        } else if (have_key == 0) {
            if (!valid_len(device_key, 1, WIFI_STORE_DEVICE_KEY_MAX)) {
                if (result == 0) {
                    result = ERR_INVALID;
                }
            } else {
                int rc = write_str(kv, WIFI_STORE_KEY_DEVICE_KEY, device_key);
                if (rc != 0 && result == 0) {
                    result = rc < 0 ? rc : -1;
                }
            }
        }
    }
    return result;
}

bool wifi_store_get_device_key(const kv_t *kv, char *out, size_t cap)
{
    if (!kv || !out || cap < 2) {
        return false;
    }
    char tmp[WIFI_STORE_DEVICE_KEY_MAX + 1];
    if (read_str(kv, WIFI_STORE_KEY_DEVICE_KEY, tmp, WIFI_STORE_DEVICE_KEY_MAX) != 0 || tmp[0] == '\0') {
        return false;
    }
    size_t n = strlen(tmp);
    if (n + 1 > cap) {
        return false;
    }
    memcpy(out, tmp, n + 1);
    return true;
}

int wifi_store_set_device_key(const kv_t *kv, const char *key)
{
    if (!kv || !valid_len(key, 1, WIFI_STORE_DEVICE_KEY_MAX)) {
        return ERR_INVALID;
    }
    int rc = write_str(kv, WIFI_STORE_KEY_DEVICE_KEY, key);
    return rc == 0 ? 0 : (rc < 0 ? rc : -1);
}
