#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "kv_nvs.h"
#include "net_client.h"
#include "nvs_flash.h"
#include "scale_task.h"
#include "wifi_store.h"

#define NET_TASK_PRIORITY 3
#define NET_TASK_STACK 12288
#define NET_HTTP_TIMEOUT_MS 4000
#define NET_ATTEMPT_MS 15000u
#define NET_RESTART_MS 60000u
#define NET_STORE_NS "recy"

#define BIT_ONLINE BIT0
#define BIT_FAIL BIT1

_Static_assert(CONFIG_LWIP_SNTP_MAX_SERVERS >= 3, "set CONFIG_LWIP_SNTP_MAX_SERVERS=3");

extern const char roots_pem_start[] asm("_binary_roots_pem_start");

static const char *TAG = "net";

static EventGroupHandle_t s_ev;
static TaskHandle_t s_task;
static bool s_started;
static bool s_sntp_started;
static volatile bool s_posting = true;
static volatile bool s_paused;
static volatile bool s_pause_ack;
static volatile int s_attempt_slot;
static volatile int s_connected_slot;
static volatile long s_retry_after;
static esp_http_client_handle_t s_http;
static bool s_key_missing_logged;
static bool s_no_creds_logged;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void wait_ms(uint32_t ms)
{
    while (ms > 0 && !s_paused) {
        uint32_t c = ms > 100u ? 100u : ms;
        vTaskDelay(pdMS_TO_TICKS(c));
        ms -= c;
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (s_paused) {
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        ESP_LOGW(TAG, "disconnected, reason=%d", d ? (int)d->reason : -1);
        s_connected_slot = 0;
        xEventGroupClearBits(s_ev, BIT_ONLINE);
        xEventGroupSetBits(s_ev, BIT_FAIL);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *g = data;
        if (g) {
            ESP_LOGI(TAG, "got ip " IPSTR, IP2STR(&g->ip_info.ip));
        }
        s_connected_slot = s_attempt_slot;
        xEventGroupClearBits(s_ev, BIT_FAIL);
        xEventGroupSetBits(s_ev, BIT_ONLINE);
    }
}

static esp_err_t on_http(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_HEADER && evt->header_key && evt->header_value &&
        strcasecmp(evt->header_key, "Retry-After") == 0) {
        s_retry_after = strtol(evt->header_value, NULL, 10);
    }
    return ESP_OK;
}

static void http_close(void)
{
    if (s_http) {
        esp_http_client_cleanup(s_http);
        s_http = NULL;
    }
}

static bool load_slot(int slot, wifi_cred_t *c)
{
    kv_t kv = kv_nvs_open(NET_STORE_NS);
    bool ok = wifi_store_get(&kv, slot, c);
    kv_nvs_close(&kv);
    return ok && c->ssid[0] != '\0';
}

static void begin_sntp(void)
{
    if (s_sntp_started) {
        return;
    }
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
        3, ESP_SNTP_SERVER_LIST("pool.ntp.org", "time.cloudflare.com", "time.google.com"));
    cfg.wait_for_sync = false;
    esp_err_t e = esp_netif_sntp_init(&cfg);
    if (e == ESP_OK) {
        s_sntp_started = true;
    } else {
        ESP_LOGW(TAG, "sntp init failed: %s", esp_err_to_name(e));
    }
}

static bool attempt_slot(int slot)
{
    wifi_cred_t c;
    if (!load_slot(slot, &c)) {
        memset(&c, 0, sizeof(c));
        return false;
    }
    s_no_creds_logged = false;
    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    strlcpy((char *)wc.sta.ssid, c.ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, c.pass, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = c.pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    ESP_LOGI(TAG, "connecting, slot %d, ssid '%s'", slot, c.ssid);
    memset(&c, 0, sizeof(c));

    if (s_paused) {
        memset(&wc, 0, sizeof(wc));
        return false;
    }
    uint32_t start = now_ms();
    s_attempt_slot = slot;
    (void)esp_wifi_disconnect();
    wait_ms(200);
    xEventGroupClearBits(s_ev, BIT_ONLINE | BIT_FAIL);
    esp_err_t e = ESP_OK;
    if (!s_paused) {
        e = esp_wifi_set_config(WIFI_IF_STA, &wc);
    }
    memset(&wc, 0, sizeof(wc));
    if (e == ESP_OK && !s_paused) {
        e = esp_wifi_connect();
    }
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "connect start failed: %s", esp_err_to_name(e));
    } else {
        while (!s_paused && (now_ms() - start) < NET_ATTEMPT_MS) {
            EventBits_t b = xEventGroupWaitBits(s_ev, BIT_ONLINE | BIT_FAIL, pdFALSE, pdFALSE, pdMS_TO_TICKS(100));
            if (b & BIT_ONLINE) {
                return true;
            }
            if (b & BIT_FAIL) {
                break;
            }
        }
    }
    uint32_t used = now_ms() - start;
    if (used < NET_ATTEMPT_MS) {
        wait_ms(NET_ATTEMPT_MS - used);
    }
    return false;
}

static bool try_connect(int first_slot)
{
    int order[2] = { first_slot, first_slot == 1 ? 2 : 1 };
    bool any = false;
    for (int i = 0; i < 2; i++) {
        if (s_paused) {
            return false;
        }
        wifi_cred_t probe;
        bool has = load_slot(order[i], &probe);
        memset(&probe, 0, sizeof(probe));
        if (!has) {
            continue;
        }
        any = true;
        if (attempt_slot(order[i])) {
            return true;
        }
    }
    if (!any) {
        if (!s_no_creds_logged) {
            ESP_LOGW(TAG, "no stored Wi-Fi credentials");
            s_no_creds_logged = true;
        }
        wait_ms(1000);
    }
    return false;
}

static bool ensure_http(void)
{
    if (s_http) {
        return true;
    }
    char key[WIFI_STORE_DEVICE_KEY_MAX + 1];
    kv_t kv = kv_nvs_open(NET_STORE_NS);
    bool have = wifi_store_get_device_key(&kv, key, sizeof(key));
    kv_nvs_close(&kv);
    if (!have || key[0] == '\0') {
        memset(key, 0, sizeof(key));
        if (!s_key_missing_logged) {
            ESP_LOGE(TAG, "device key is missing, not posting");
            s_key_missing_logged = true;
        }
        return false;
    }
    s_key_missing_logged = false;
    esp_http_client_config_t cfg = {
        .url = NET_SERVER_URL,
        .cert_pem = roots_pem_start,
        .method = HTTP_METHOD_POST,
        .timeout_ms = NET_HTTP_TIMEOUT_MS,
        .disable_auto_redirect = true,
        .event_handler = on_http,
        .keep_alive_enable = true,
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) {
        memset(key, 0, sizeof(key));
        ESP_LOGE(TAG, "http client init failed");
        return false;
    }
    esp_err_t e = esp_http_client_set_header(h, "Content-Type", "application/json");
    if (e == ESP_OK) {
        e = esp_http_client_set_header(h, "Accept", "application/json");
    }
    if (e == ESP_OK) {
        e = esp_http_client_set_header(h, "X-Device-Key", key);
    }
    memset(key, 0, sizeof(key));
    if (e != ESP_OK) {
        esp_http_client_cleanup(h);
        return false;
    }
    s_http = h;
    return true;
}

static bool post_once(int *code_out, long *retry_out)
{
    scale_reading_t r;
    uint32_t age = 0;
    if (!scale_task_latest(&r, &age)) {
        return false;
    }
    bool valid = r.status == ST_OK && !r.null_weight && isfinite(r.kg) && r.kg >= 0.0f;
    char body[180];
    int n = net_build_payload(body, sizeof(body), NET_DEVICE_ID, r.status, r.kg, valid);
    if (n < 0) {
        ESP_LOGE(TAG, "payload does not fit");
        return false;
    }
    if (!ensure_http()) {
        return false;
    }
    s_retry_after = 0;
    esp_err_t e = esp_http_client_set_post_field(s_http, body, n);
    int code = -1;
    if (e == ESP_OK) {
        e = esp_http_client_perform(s_http);
        if (e == ESP_OK) {
            code = esp_http_client_get_status_code(s_http);
        } else {
            ESP_LOGW(TAG, "post failed: %s", esp_err_to_name(e));
        }
    }
    if (code <= 0) {
        http_close();
    }
    static int s_last_code = -1000;
    static unsigned s_repeat;
    if (code != s_last_code || ++s_repeat >= 30u) {
        s_last_code = code;
        s_repeat = 0;
        ESP_LOGI(TAG, "Render: %s | HTTP: %d", body, code);
        if (code == 401) {
            ESP_LOGW(TAG, "server rejected the device key");
        }
    }
    *code_out = code;
    *retry_out = s_retry_after;
    return true;
}

static void net_task(void *arg)
{
    (void)arg;
    uint32_t down_since = now_ms();
    uint32_t last_send = 0;
    uint32_t last_clock_msg = 0;
    uint32_t interval = NET_SEND_MS;
    bool sent_once = false;
    bool clock_msg_seen = false;
    bool was_online = false;
    int last_slot = 1;

    for (;;) {
        if (s_paused) {
            http_close();
            s_pause_ack = true;
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        if (!(xEventGroupGetBits(s_ev) & BIT_ONLINE)) {
            if (was_online) {
                was_online = false;
                down_since = now_ms();
                http_close();
                ESP_LOGW(TAG, "link lost");
            }
            if (try_connect(last_slot)) {
                continue;
            }
            if (!s_paused && (now_ms() - down_since) >= NET_RESTART_MS) {
                ESP_LOGW(TAG, "restarting Wi-Fi connection");
                (void)esp_wifi_disconnect();
                (void)esp_wifi_stop();
                vTaskDelay(pdMS_TO_TICKS(500));
                (void)esp_wifi_start();
                (void)esp_wifi_set_ps(WIFI_PS_NONE);
                down_since = now_ms();
            }
            continue;
        }

        if (!was_online) {
            was_online = true;
            sent_once = false;
            interval = NET_SEND_MS;
            if (s_connected_slot > 0) {
                last_slot = s_connected_slot;
            }
            wifi_ap_record_t ap;
            int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
            ESP_LOGI(TAG, "connected, slot %d, RSSI %d dBm", last_slot, rssi);
            begin_sntp();
        }

        if (!s_sntp_started) {
            begin_sntp();
        }
        if (time(NULL) < (time_t)NET_MIN_VALID_EPOCH) {
            uint32_t now = now_ms();
            if (!clock_msg_seen || (now - last_clock_msg) > 10000u) {
                clock_msg_seen = true;
                last_clock_msg = now;
                ESP_LOGI(TAG, "waiting for network time, certificate verification stays on");
            }
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        if (!s_posting) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        uint32_t now = now_ms();
        if (sent_once && (now - last_send) < interval) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        last_send = now;
        sent_once = true;
        int code = 0;
        long retry = 0;
        if (post_once(&code, &retry)) {
            interval = net_next_interval_ms(code, retry);
        } else {
            interval = NET_SEND_MS;
        }
    }
}

esp_err_t net_client_start(void)
{
    if (s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t e = nvs_flash_init();
    if (e != ESP_OK) {
        return e;
    }
    e = esp_netif_init();
    if (e != ESP_OK) {
        return e;
    }
    e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return e;
    }
    if (!esp_netif_create_default_wifi_sta()) {
        return ESP_FAIL;
    }
    s_ev = xEventGroupCreate();
    if (!s_ev) {
        return ESP_ERR_NO_MEM;
    }
    wifi_init_config_t icfg = WIFI_INIT_CONFIG_DEFAULT();
    e = esp_wifi_init(&icfg);
    if (e != ESP_OK) {
        return e;
    }
    e = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (e == ESP_OK) {
        e = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
    }
    if (e == ESP_OK) {
        e = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
    }
    if (e == ESP_OK) {
        e = esp_wifi_set_mode(WIFI_MODE_STA);
    }
    if (e == ESP_OK) {
        e = esp_wifi_start();
    }
    if (e == ESP_OK) {
        e = esp_wifi_set_ps(WIFI_PS_NONE);
    }
    if (e != ESP_OK) {
        return e;
    }
    s_posting = true;
    s_paused = false;
    s_pause_ack = false;
    if (xTaskCreate(net_task, "net", NET_TASK_STACK, NULL, NET_TASK_PRIORITY, &s_task) != pdPASS) {
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    return ESP_OK;
}

void net_client_set_posting(bool on)
{
    s_posting = on;
}

bool net_client_connected_slot(int *slot)
{
    int s = s_connected_slot;
    bool up = s_ev && !s_paused && (xEventGroupGetBits(s_ev) & BIT_ONLINE) && s > 0;
    if (up && slot) {
        *slot = s;
    }
    return up;
}

bool net_client_wait_connected(uint32_t timeout_ms)
{
    if (!s_ev || s_paused) {
        return false;
    }
    EventBits_t b = xEventGroupWaitBits(s_ev, BIT_ONLINE, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    return (b & BIT_ONLINE) != 0 && !s_paused;
}

bool net_client_pause_for_provisioning(void)
{
    s_posting = false;
    s_paused = true;
    if (!s_started) {
        return false;
    }
    uint32_t start = now_ms();
    while (!net_pause_wait_done(s_pause_ack, now_ms() - start)) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    bool acked = s_pause_ack;
    (void)esp_wifi_disconnect();
    s_connected_slot = 0;
    xEventGroupClearBits(s_ev, BIT_ONLINE);
    if (!acked) {
        ESP_LOGW(TAG, "pause not acknowledged within %u ms", (unsigned)NET_PAUSE_ACK_MS);
    }
    return acked;
}
