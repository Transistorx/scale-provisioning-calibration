#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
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

#define BOOT_BUTTON_GPIO 0
#define BOOT_HOLD_MS 3000
#define BOOT_POLL_MS 50
#define WIFI_WAIT_MS 30000u
#define PROV_TIMEOUT_MS (10u * 60u * 1000u)
#define AP_SSID_CAP 40
#define APP_NS "recy"
#define RESTART_DELAY_MS 2000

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
        e = nvs_flash_init();
    }
    return e;
}

static bool take_prov_timeout_flag(const kv_t *kv)
{
    unsigned char v = 0;
    size_t len = sizeof(v);
    if (kv->read(kv->ctx, PROV_TIMEOUT_KEY, &v, &len) != 0 || len != 1 || v != 1) {
        return false;
    }
    const unsigned char zero = 0;
    int rc = kv->write(kv->ctx, PROV_TIMEOUT_KEY, &zero, 1);
    if (rc != 0) {
        ESP_LOGW(TAG, "could not clear prov_timeout flag: %d", rc);
    }
    return true;
}

static void import_legacy_if_needed(const kv_t *kv)
{
    static cal_t c;
    cal_src_t src = cal_store_load(kv, &c);
    if (src != CAL_SRC_DEFAULT) {
        ESP_LOGI(TAG, "calibration present, source %d", (int)src);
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

static bool boot_button_held_3s(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BOOT_BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t e = gpio_config(&io);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "boot button gpio_config failed: %s", esp_err_to_name(e));
        return false;
    }
    for (int waited = 0; waited < BOOT_HOLD_MS; waited += BOOT_POLL_MS) {
        if (gpio_get_level(BOOT_BUTTON_GPIO) != 0) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(BOOT_POLL_MS));
    }
    return true;
}

void app_main(void)
{
    esp_err_t e = buzzer_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "buzzer_start failed: %s", esp_err_to_name(e));
    }
    ESP_LOGI(TAG, "recyconnect scale starting");

    e = init_nvs();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "nvs init failed: %s", esp_err_to_name(e));
        return;
    }

    kv_t kv = kv_nvs_open(APP_NS);
    int rc = wifi_store_seed(&kv, seed_ssid(), seed_pass(), seed_device_key());
    if (rc < 0) {
        ESP_LOGW(TAG, "wifi seed failed: %d", rc);
    } else {
        ESP_LOGI(TAG, "wifi seed ok: %d", rc);
    }
    bool prev_timeout = take_prov_timeout_flag(&kv);

    import_legacy_if_needed(&kv);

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

    bool held = boot_button_held_3s();
    bool wifi_ok = false;
    if (!held) {
        wifi_ok = net_client_wait_connected(WIFI_WAIT_MS);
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
        int wrc = kv.write(kv.ctx, PROV_TIMEOUT_KEY, &one, 1);
        if (wrc != 0) {
            ESP_LOGW(TAG, "could not write prov_timeout marker: %d", wrc);
        }
        vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS));
        esp_restart();
    }
}
