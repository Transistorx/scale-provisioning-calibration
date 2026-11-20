#include <stdio.h>
#include <string.h>
#include "esp_err.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "kv_nvs.h"
#include "net_client.h"
#include "wifi_store.h"
#include "provisioning.h"
#include "prov_internal.h"

#define SAVED_BIT ((EventBits_t)(1U << 0))
#define DNS_EXITED_BIT ((EventBits_t)(1U << 1))
#define DNS_PORT 53
#define DNS_BUF 512
#define BODY_MAX 512
#define RESTART_DELAY_MS 1500
#define DNS_STOP_WAIT_MS 2500
#define MUTEX_WAIT_MS 1000
#define SCAN_RAW_MAX 24
#define REDIRECT_URL "http://" PROV_AP_IP "/"
#define NS_NAME "recy"
#define JOB_POSTPONE_MAX_MS PROV_JOB_POSTPONE_MAX_MS
#define JOB_POLL_MS 250

static const char *TAG = "prov";

static EventGroupHandle_t s_ev;
static SemaphoreHandle_t s_mutex;
static httpd_handle_t s_http;
static TaskHandle_t s_dns_task;
static volatile bool s_dns_stop;
static esp_netif_t *s_ap_netif;
static char s_ap_ssid[PROV_SSID_MAX + 1];

static prov_ap_t s_aps[PROV_MAX_APS];
static size_t s_n_aps;
static bool s_scanning;
static wifi_ap_record_t s_raw[SCAN_RAW_MAX];

static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = p;
    while (n--) {
        *v++ = 0;
    }
}

void provisioning_make_ap_ssid(char *out, size_t cap)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    prov_format_ap_ssid(out, cap, mac);
}

static bool lock_take(void)
{
    return s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(MUTEX_WAIT_MS)) == pdTRUE;
}

static void lock_give(void)
{
    xSemaphoreGive(s_mutex);
}

static size_t snapshot(prov_ap_t *out)
{
    size_t n = 0;
    if (lock_take()) {
        n = s_n_aps;
        memcpy(out, s_aps, n * sizeof(prov_ap_t));
        lock_give();
    }
    return n;
}

static void merge_scan(uint16_t count)
{
    prov_ap_t tmp[PROV_MAX_APS];
    size_t n = 0;
    for (uint16_t i = 0; i < count; i++) {
        const char *ssid = (const char *)s_raw[i].ssid;
        if (ssid[0] == '\0') {
            continue;
        }
        size_t k;
        for (k = 0; k < n; k++) {
            if (strncmp(tmp[k].ssid, ssid, PROV_SSID_MAX) == 0) {
                break;
            }
        }
        if (k < n) {
            if (s_raw[i].rssi > tmp[k].rssi) {
                tmp[k].rssi = s_raw[i].rssi;
                tmp[k].open = s_raw[i].authmode == WIFI_AUTH_OPEN;
            }
            continue;
        }
        if (n >= PROV_MAX_APS) {
            continue;
        }
        strncpy(tmp[n].ssid, ssid, PROV_SSID_MAX);
        tmp[n].ssid[PROV_SSID_MAX] = '\0';
        tmp[n].rssi = s_raw[i].rssi;
        tmp[n].open = s_raw[i].authmode == WIFI_AUTH_OPEN;
        n++;
    }
    if (lock_take()) {
        memcpy(s_aps, tmp, n * sizeof(prov_ap_t));
        s_n_aps = n;
        lock_give();
    }
}

static void do_scan(void)
{
    if (!lock_take()) {
        return;
    }
    if (s_scanning) {
        lock_give();
        return;
    }
    s_scanning = true;
    lock_give();

    wifi_scan_config_t cfg = {0};
    esp_err_t e = esp_wifi_scan_start(&cfg, true);
    if (e == ESP_OK) {
        uint16_t count = SCAN_RAW_MAX;
        e = esp_wifi_scan_get_ap_records(&count, s_raw);
        if (e == ESP_OK) {
            merge_scan(count);
            ESP_LOGI(TAG, "scan found %u networks", (unsigned)count);
        }
    }
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "scan failed: %s", esp_err_to_name(e));
    }

    if (lock_take()) {
        s_scanning = false;
        lock_give();
    } else {
        s_scanning = false;
    }
}

static void read_slot_ssid(const kv_t *kv, int slot, char *out, size_t cap)
{
    wifi_cred_t c;
    out[0] = '\0';
    if (wifi_store_get(kv, slot, &c)) {
        strncpy(out, c.ssid, cap - 1);
        out[cap - 1] = '\0';
    }
    wipe(&c, sizeof(c));
}

static void fmt_mac(char *out, size_t cap)
{
    uint8_t m[6] = {0};
    esp_read_mac(m, ESP_MAC_WIFI_STA);
    snprintf(out, cap, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static esp_err_t redirect(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", REDIRECT_URL);
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t h_root(httpd_req_t *req)
{
    prov_ap_t aps[PROV_MAX_APS];
    char s1[WIFI_STORE_SSID_MAX + 1];
    char s2[WIFI_STORE_SSID_MAX + 1];
    char mac[18];
    kv_t kv = kv_nvs_open(NS_NAME);
    read_slot_ssid(&kv, 1, s1, sizeof(s1));
    read_slot_ssid(&kv, 2, s2, sizeof(s2));
    kv_nvs_close(&kv);
    fmt_mac(mac, sizeof(mac));
    prov_page_data_t d = {
        .ap_ssid = s_ap_ssid,
        .device_id = NET_DEVICE_ID,
        .mac = mac,
        .slot1 = s1,
        .slot2 = s2,
        .aps = aps,
        .n_aps = snapshot(aps),
    };
    return prov_page_send(req, &d);
}

static esp_err_t h_scan(httpd_req_t *req)
{
    ESP_LOGI(TAG, "rescan requested");
    do_scan();
    return redirect(req);
}

static esp_err_t h_state(httpd_req_t *req)
{
    char s1[WIFI_STORE_SSID_MAX + 1];
    char s2[WIFI_STORE_SSID_MAX + 1];
    char e0[200], e1[200], e2[200];
    char out[700];
    kv_t kv = kv_nvs_open(NS_NAME);
    read_slot_ssid(&kv, 1, s1, sizeof(s1));
    read_slot_ssid(&kv, 2, s2, sizeof(s2));
    kv_nvs_close(&kv);
    prov_json_escape(s_ap_ssid, e0, sizeof(e0));
    prov_json_escape(s1, e1, sizeof(e1));
    prov_json_escape(s2, e2, sizeof(e2));
    snprintf(out, sizeof(out), "{\"ap\":\"%s\",\"slot1\":\"%s\",\"slot2\":\"%s\",\"posting\":\"paused\"}", e0, e1, e2);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, out, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_wifi(httpd_req_t *req)
{
    char body[BODY_MAX + 1];
    char ssid[PROV_SSID_MAX + 1];
    char pass[PROV_PASS_MAX + 1];
    char key[WIFI_STORE_DEVICE_KEY_MAX + 1];
    esp_err_t result = ESP_OK;
    kv_t kv;
    int rc = 0;

    if (!prov_csrf_ok(req)) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Missing request header");
        return ESP_FAIL;
    }
    if (req->content_len > BODY_MAX) {
        httpd_resp_send_err(req, HTTPD_413_CONTENT_TOO_LARGE, "Request too large");
        return ESP_FAIL;
    }
    if (req->content_len == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty request");
        return ESP_FAIL;
    }
    if (xEventGroupGetBits(s_ev) & SAVED_BIT) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Already saved, restarting");
        return ESP_FAIL;
    }
    if (prov_cal_worker_busy()) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_send(req, "A calibration job is running, wait until it finishes", HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    }

    size_t total = 0;
    while (total < req->content_len) {
        int r = httpd_req_recv(req, body + total, req->content_len - total);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            httpd_resp_send_err(req, HTTPD_408_REQ_TIMEOUT, "Request timeout");
            wipe(body, sizeof(body));
            return ESP_FAIL;
        }
        if (r <= 0) {
            wipe(body, sizeof(body));
            return ESP_FAIL;
        }
        total += (size_t)r;
    }
    body[total] = '\0';

    bool ok = prov_parse_wifi_form(body, ssid, sizeof(ssid), pass, sizeof(pass), key, sizeof(key));
    wipe(body, sizeof(body));
    if (!ok) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid form: network name 1-32 bytes, password up to 64 bytes");
        result = ESP_FAIL;
        goto done;
    }

    kv = kv_nvs_open(NS_NAME);
    rc = wifi_store_set_slot2(&kv, ssid, pass);
    if (rc != 0) {
        kv_nvs_close(&kv);
        ESP_LOGE(TAG, "store write failed (%d)", rc);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not save settings");
        result = ESP_FAIL;
        goto done;
    }
    if (key[0] != '\0') {
        rc = wifi_store_set_device_key(&kv, key);
    }
    kv_nvs_close(&kv);
    if (rc != 0) {
        ESP_LOGE(TAG, "device key write failed (%d) after slot 2 was saved", rc);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Wi-Fi network saved, but the device key could not be saved. The device is not restarting, try again");
        result = ESP_FAIL;
        goto done;
    }

    ESP_LOGI(TAG, "saved slot 2 ssid '%s'%s", ssid, key[0] ? " and device key" : "");
    result = prov_page_send_saved(req);
    xEventGroupSetBits(s_ev, SAVED_BIT);

done:
    wipe(pass, sizeof(pass));
    wipe(key, sizeof(key));
    return result;
}

static esp_err_t h_redirect(httpd_req_t *req)
{
    return redirect(req);
}

static const httpd_uri_t URI_ROOT = {.uri = "/", .method = HTTP_GET, .handler = h_root};
static const httpd_uri_t URI_SCAN = {.uri = "/scan", .method = HTTP_GET, .handler = h_scan};
static const httpd_uri_t URI_STATE = {.uri = "/api/state", .method = HTTP_GET, .handler = h_state};
static const httpd_uri_t URI_WIFI = {.uri = "/wifi", .method = HTTP_POST, .handler = h_wifi};
static const httpd_uri_t URI_CATCH = {.uri = "/*", .method = HTTP_GET, .handler = h_redirect};

static void dns_task(void *arg)
{
    static uint8_t rx[DNS_BUF];
    static uint8_t tx[DNS_BUF];
    (void)arg;

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock >= 0) {
        struct sockaddr_in srv = {0};
        srv.sin_family = AF_INET;
        srv.sin_addr.s_addr = htonl(INADDR_ANY);
        srv.sin_port = htons(DNS_PORT);
        struct timeval tv = {.tv_sec = 1, .tv_usec = 0};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        if (bind(sock, (struct sockaddr *)&srv, sizeof(srv)) < 0) {
            ESP_LOGE(TAG, "dns bind failed");
            close(sock);
            sock = -1;
        }
    } else {
        ESP_LOGE(TAG, "dns socket failed");
    }

    while (sock >= 0 && !s_dns_stop) {
        struct sockaddr_in cli = {0};
        socklen_t clen = sizeof(cli);
        int n = recvfrom(sock, rx, sizeof(rx), 0, (struct sockaddr *)&cli, &clen);
        if (n < 12) {
            continue;
        }
        size_t rn = prov_dns_build_reply(rx, (size_t)n, tx, sizeof(tx));
        if (rn > 0) {
            sendto(sock, tx, rn, 0, (struct sockaddr *)&cli, clen);
        }
    }
    if (sock >= 0) {
        close(sock);
    }
    xEventGroupSetBits(s_ev, DNS_EXITED_BIT);
    vTaskDelete(NULL);
}

static void stop_services(void)
{
    if (s_dns_task) {
        s_dns_stop = true;
        xEventGroupWaitBits(s_ev, DNS_EXITED_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(DNS_STOP_WAIT_MS));
        s_dns_task = NULL;
    }
    if (s_http) {
        httpd_stop(s_http);
        s_http = NULL;
    }
}

static void offer_dns(esp_netif_t *ap)
{
    esp_netif_dns_info_t dns = {0};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = esp_ip4addr_aton(PROV_AP_IP);
    esp_netif_dhcps_stop(ap);
    esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &dns);
    uint8_t offer = 1;
    esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer, sizeof(offer));
    esp_netif_dhcps_start(ap);
}

static void mark_timeout(void)
{
    kv_t kv = kv_nvs_open(NS_NAME);
    const unsigned char one = 1;
    if (kv.write(kv.ctx, PROV_TIMEOUT_KEY, &one, 1) != 0) {
        ESP_LOGW(TAG, "could not write timeout marker");
    }
    kv_nvs_close(&kv);
}

static void drain_worker(void)
{
    bool running = prov_cal_worker_close();
    TickType_t start = xTaskGetTickCount();
    while (running && (xTaskGetTickCount() - start) < pdMS_TO_TICKS(JOB_POSTPONE_MAX_MS)) {
        vTaskDelay(pdMS_TO_TICKS(JOB_POLL_MS));
        running = prov_cal_worker_busy();
    }
    if (running) {
        ESP_LOGW(TAG, "calibration job still running after %d s, restarting anyway", JOB_POSTPONE_MAX_MS / 1000);
    }
}

static esp_err_t start_services(void)
{
    if (xTaskCreate(dns_task, "prov_dns", 4096, NULL, 5, &s_dns_task) != pdPASS) {
        s_dns_task = NULL;
        ESP_LOGW(TAG, "dns task failed, open http://%s manually", PROV_AP_IP);
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 16;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.lru_purge_enable = true;
    esp_err_t e = httpd_start(&s_http, &cfg);
    if (e != ESP_OK) {
        s_http = NULL;
        return e;
    }
    const httpd_uri_t *routes[] = {&URI_ROOT, &URI_SCAN, &URI_STATE, &URI_WIFI};
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        e = httpd_register_uri_handler(s_http, routes[i]);
        if (e != ESP_OK) {
            return e;
        }
    }
    e = prov_cal_register(s_http);
    if (e != ESP_OK) {
        return e;
    }
    return httpd_register_uri_handler(s_http, &URI_CATCH);
}

esp_err_t provisioning_run(const char *ap_ssid, uint32_t timeout_ms)
{
    if (!ap_ssid || ap_ssid[0] == '\0' || strlen(ap_ssid) > PROV_SSID_MAX || timeout_ms == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    strncpy(s_ap_ssid, ap_ssid, PROV_SSID_MAX);
    s_ap_ssid[PROV_SSID_MAX] = '\0';

    net_client_pause_for_provisioning();

    if (!s_ev) {
        s_ev = xEventGroupCreate();
    }
    if (!s_mutex) {
        s_mutex = xSemaphoreCreateMutex();
    }
    if (!s_ev || !s_mutex) {
        return ESP_ERR_NO_MEM;
    }
    xEventGroupClearBits(s_ev, SAVED_BIT | DNS_EXITED_BIT);
    s_dns_stop = false;

    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
        if (!s_ap_netif) {
            return ESP_FAIL;
        }
    }

    wifi_config_t ap = {0};
    ap.ap.channel = 1;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    ap.ap.max_connection = 4;
    memcpy(ap.ap.ssid, s_ap_ssid, strlen(s_ap_ssid));
    ap.ap.ssid_len = (uint8_t)strlen(s_ap_ssid);

    esp_err_t e = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (e == ESP_OK) {
        e = esp_wifi_set_config(WIFI_IF_AP, &ap);
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "AP setup failed: %s", esp_err_to_name(e));
        return e;
    }
    offer_dns(s_ap_netif);

    ESP_LOGW(TAG, "provisioning: join '%s' and open http://%s (timeout %lu s)", s_ap_ssid, PROV_AP_IP, (unsigned long)(timeout_ms / 1000U));

    do_scan();

    esp_err_t we = prov_cal_worker_start();
    if (we != ESP_OK) {
        ESP_LOGW(TAG, "calibration worker not started: %s", esp_err_to_name(we));
    }

    e = start_services();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "http start failed: %s", esp_err_to_name(e));
        stop_services();
        return e;
    }

    EventBits_t bits = xEventGroupWaitBits(s_ev, SAVED_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    drain_worker();
    if (bits & SAVED_BIT) {
        ESP_LOGI(TAG, "saved, restarting");
        vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS));
    } else {
        ESP_LOGW(TAG, "provisioning timed out");
        mark_timeout();
    }
    stop_services();
    esp_restart();
}
