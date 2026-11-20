#include <stdbool.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "button_monitor.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "boot_policy.h"
#include "buzzer.h"
#include "cal_blob.h"
#include "cal_legacy.h"
#include "housekeeping.h"
#include "kv_nvs.h"
#include "legacy_kv.h"
#include "net_client.h"
#include "provisioning.h"
#include "scale_task.h"
#include "seeds.h"
#include "wifi_store.h"

#define NVS_FAIL_MAGIC 0x4E56464Cu
#define NVS_FAIL_DELAY_MS 5000
#define NVS_FAIL_LOG_MS 10000
#define WIFI_MIN_WAIT_MS 100u
#define PROV_TIMEOUT_MS (10u * 60u * 1000u)
#define AP_SSID_CAP 40
#define APP_NS "recy"
#define RESTART_DELAY_MS 2000
#define FORCE_PROV_KEY "force_prov"
#define RUN_BUTTON_POLL_MS 200

static const char *TAG = "app";

static esp_err_t init_nvs(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "nvs erase and retry: %s", esp_err_to_name(e));
        e = nvs_flash_erase();
        if (e != ESP_OK) {
            return e;
        }
        ESP_LOGE(TAG, "NVS erased: saved Wi-Fi networks, calibration and any legacy Arduino calibration were lost");
        e = nvs_flash_init();
    }
    return e;
}

static bool take_flag(const kv_t *kv, const char *key)
{
    unsigned char v = 0;
    size_t len = sizeof(v);
    if (kv->read(kv->ctx, key, &v, &len) != 0 || len != 1 || v != 1) {
        return false;
    }
    const unsigned char zero = 0;
    int rc = kv->write(kv->ctx, key, &zero, 1);
    if (rc != 0) {
        ESP_LOGW(TAG, "could not clear flag %s: %d", key, rc);
    }
    return true;
}

/* Slot 1 is always the hardcoded network. Rewritten only when flash holds something else. */
static void ensure_slot1(const kv_t *kv)
{
    wifi_cred_t cur;
    if (wifi_store_get(kv, 1, &cur) && strcmp(cur.ssid, seed_ssid()) == 0 && strcmp(cur.pass, seed_pass()) == 0) {
        return;
    }
    int rc = wifi_store_set_slot1(kv, seed_ssid(), seed_pass());
    if (rc != 0) {
        ESP_LOGW(TAG, "could not set Wi-Fi slot 1: %d", rc);
    } else {
        ESP_LOGI(TAG, "Wi-Fi slot 1 set to the hardcoded network");
    }
}

static void import_legacy_if_needed(const kv_t *kv)
{
    static cal_t c;
    cal_src_t src = cal_store_load(kv, &c);
    if (src != CAL_SRC_DEFAULT) {
        ESP_LOGI(TAG, "calibration present, source %d (%s)", (int)src, cal_source_name(&c));
        return;
    }
    if (!cal_store_both_absent(kv)) {
        ESP_LOGE(TAG, "calibration read error, not importing and not saving");
        return;
    }
    legacy_kv_ctx_t cc, co, ch;
    kv_t combo = legacy_kv_open(&cc, LEGACY_NS_COMBO);
    kv_t old = legacy_kv_open(&co, LEGACY_NS_OLD);
    kv_t hanz = legacy_kv_open(&ch, LEGACY_NS_HANZ);
    if (!cal_legacy_import(&combo, &old, &hanz, &c)) {
        ESP_LOGI(TAG, "no legacy calibration to import");
        return;
    }
    int rc = cal_store_save(kv, &c);
    if (rc < 0) {
        ESP_LOGE(TAG, "legacy calibration import could not be saved: %d", rc);
        return;
    }
    ESP_LOGW(TAG, "legacy calibration imported and saved: UNVERIFIED, recalibrate and verify with known weights");
}

static RTC_NOINIT_ATTR struct {
    uint32_t magic;
    uint32_t count;
} s_nvs_fail;

static void nvs_fail_reset(void)
{
    s_nvs_fail.magic = NVS_FAIL_MAGIC;
    s_nvs_fail.count = 0;
}

static void nvs_fail_handle(esp_err_t e)
{
    if (s_nvs_fail.magic != NVS_FAIL_MAGIC) {
        nvs_fail_reset();
    }
    if (nvs_fail_action(s_nvs_fail.count) == NVS_FAIL_RESTART) {
        s_nvs_fail.count++;
        ESP_LOGE(TAG, "nvs init failed: %s, restart %u of %u in %d ms", esp_err_to_name(e), (unsigned)s_nvs_fail.count,
                 (unsigned)NVS_FAIL_MAX_RESTARTS, NVS_FAIL_DELAY_MS);
        vTaskDelay(pdMS_TO_TICKS(NVS_FAIL_DELAY_MS));
        esp_restart();
    }
    for (;;) {
        ESP_LOGE(TAG, "storage failure, weighing disabled: %s", esp_err_to_name(e));
        vTaskDelay(pdMS_TO_TICKS(NVS_FAIL_LOG_MS));
    }
}

static uint32_t uptime_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void app_main(void)
{
    esp_err_t e = buzzer_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "buzzer_start failed: %s", esp_err_to_name(e));
    }
    e = button_monitor_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "button_monitor_start failed: %s", esp_err_to_name(e));
    }
    ESP_LOGI(TAG, "recyconnect scale starting");

    e = init_nvs();
    if (e != ESP_OK) {
        nvs_fail_handle(e);
        return;
    }
    nvs_fail_reset();

    kv_t kv = kv_nvs_open(APP_NS);
    ensure_slot1(&kv);
    bool prev_timeout = take_flag(&kv, PROV_TIMEOUT_KEY);
    bool force_prov = take_flag(&kv, FORCE_PROV_KEY);

    import_legacy_if_needed(&kv);
    kv_nvs_close(&kv);

    e = scale_task_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "scale_task_start failed: %s", esp_err_to_name(e));
    }
    e = net_client_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "net_client_start failed: %s", esp_err_to_name(e));
    }
    e = housekeeping_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "housekeeping_start failed: %s", esp_err_to_name(e));
    }

    uint32_t t = uptime_ms();
    if (t < BOOT_GRACE_MS) {
        vTaskDelay(pdMS_TO_TICKS(BOOT_GRACE_MS - t));
    }
    bool held = force_prov || button_monitor_held();
    bool wifi_ok = false;
    if (!held) {
        t = uptime_ms();
        uint32_t left = t < BOOT_WIFI_WINDOW_MS ? BOOT_WIFI_WINDOW_MS - t : WIFI_MIN_WAIT_MS;
        wifi_ok = net_client_wait_connected(left);
    }
    boot_mode_t mode = boot_policy_decide(held, wifi_ok, prev_timeout);
    ESP_LOGI(TAG, "boot mode %s (held=%d wifi=%d prev_timeout=%d)", mode == BOOT_PROVISION ? "PROVISION" : "NORMAL",
             (int)held, (int)wifi_ok, (int)prev_timeout);

    if (mode == BOOT_PROVISION) {
        char ap_ssid[AP_SSID_CAP];
        provisioning_make_ap_ssid(ap_ssid, sizeof(ap_ssid));
        e = provisioning_run(ap_ssid, PROV_TIMEOUT_MS);
        ESP_LOGE(TAG, "provisioning_run returned unexpectedly: %s, restarting", esp_err_to_name(e));
        const unsigned char one = 1;
        kv_t tkv = kv_nvs_open(APP_NS);
        int wrc = tkv.write(tkv.ctx, PROV_TIMEOUT_KEY, &one, 1);
        if (wrc != 0) {
            ESP_LOGW(TAG, "could not write prov_timeout marker: %d", wrc);
        }
        kv_nvs_close(&tkv);
        vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS));
        esp_restart();
    }

    /* Normal mode: holding BOOT for 3 s at any time reboots into provisioning, so the
     * setup page (calibration, replace Wi-Fi slot 2) stays reachable while a network is saved. */
    for (;;) {
        if (button_monitor_held()) {
            ESP_LOGW(TAG, "BOOT held while running, restarting into provisioning");
            const unsigned char one = 1;
            kv_t fkv = kv_nvs_open(APP_NS);
            int frc = fkv.write(fkv.ctx, FORCE_PROV_KEY, &one, 1);
            kv_nvs_close(&fkv);
            if (frc != 0) {
                ESP_LOGW(TAG, "could not write force_prov marker: %d", frc);
            }
            vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS));
            esp_restart();
        }
        vTaskDelay(pdMS_TO_TICKS(RUN_BUTTON_POLL_MS));
    }
}
