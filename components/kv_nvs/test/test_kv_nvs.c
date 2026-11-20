#include <string.h>
#include "unity.h"
#include "nvs_flash.h"
#include "kv.h"
#include "kv_nvs.h"

static void nvs_ready(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        TEST_ASSERT_EQUAL(ESP_OK, nvs_flash_erase());
        e = nvs_flash_init();
    }
    TEST_ASSERT_EQUAL(ESP_OK, e);
}

static kv_t g_open;

static void close_open(void)
{
    kv_nvs_close(&g_open);
}

static kv_t fresh(void)
{
    close_open();
    nvs_ready();
    g_open = kv_nvs_open("recy_test");
    kv_t kv = g_open;
    TEST_ASSERT_NOT_NULL(kv.read);
    TEST_ASSERT_NOT_NULL(kv.write);
    return kv;
}

TEST_CASE("kv_nvs round trip", "[kv_nvs]")
{
    kv_t kv = fresh();
    const uint8_t in[4] = {1, 2, 3, 4};
    TEST_ASSERT_EQUAL(0, kv.write(kv.ctx, "rt", in, sizeof(in)));
    uint8_t out[8] = {0};
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL(0, kv.read(kv.ctx, "rt", out, &len));
    TEST_ASSERT_EQUAL(4, len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in, out, 4);
}

TEST_CASE("kv_nvs missing key matches kv_ram", "[kv_nvs]")
{
    kv_t kv = fresh();
    static kv_ram_t ram;
    kv_t rk;
    kv_ram_init(&ram, &rk);
    uint8_t b[4];
    size_t l1 = sizeof(b);
    size_t l2 = sizeof(b);
    int a = kv.read(kv.ctx, "no_such_key", b, &l1);
    int r = rk.read(rk.ctx, "no_such_key", b, &l2);
    TEST_ASSERT_EQUAL(r, a);
}

TEST_CASE("kv_nvs too small buffer reports needed length", "[kv_nvs]")
{
    kv_t kv = fresh();
    static kv_ram_t ram;
    kv_t rk;
    kv_ram_init(&ram, &rk);
    const uint8_t in[10] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
    TEST_ASSERT_EQUAL(0, kv.write(kv.ctx, "small", in, sizeof(in)));
    TEST_ASSERT_EQUAL(0, rk.write(rk.ctx, "small", in, sizeof(in)));
    uint8_t b[4];
    size_t l1 = sizeof(b);
    size_t l2 = sizeof(b);
    int a = kv.read(kv.ctx, "small", b, &l1);
    int r = rk.read(rk.ctx, "small", b, &l2);
    TEST_ASSERT_EQUAL(r, a);
    TEST_ASSERT_EQUAL(l2, l1);
    TEST_ASSERT_EQUAL(10, l1);
}

TEST_CASE("kv_nvs overwrite", "[kv_nvs]")
{
    kv_t kv = fresh();
    const uint8_t a[6] = {1, 1, 1, 1, 1, 1};
    const uint8_t b[2] = {7, 8};
    TEST_ASSERT_EQUAL(0, kv.write(kv.ctx, "ow", a, sizeof(a)));
    TEST_ASSERT_EQUAL(0, kv.write(kv.ctx, "ow", b, sizeof(b)));
    uint8_t out[8];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL(0, kv.read(kv.ctx, "ow", out, &len));
    TEST_ASSERT_EQUAL(2, len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(b, out, 2);
}

TEST_CASE("kv_nvs large blob 1196 bytes", "[kv_nvs]")
{
    kv_t kv = fresh();
    static uint8_t in[1196];
    static uint8_t out[1196];
    for (size_t i = 0; i < sizeof(in); i++) {
        in[i] = (uint8_t)(i * 31u + 7u);
    }
    TEST_ASSERT_EQUAL(0, kv.write(kv.ctx, "big", in, sizeof(in)));
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL(0, kv.read(kv.ctx, "big", out, &len));
    TEST_ASSERT_EQUAL(sizeof(in), len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in, out, sizeof(in));
}

TEST_CASE("kv_nvs persists across reopen", "[kv_nvs]")
{
    kv_t kv = fresh();
    const uint8_t in[3] = {4, 5, 6};
    TEST_ASSERT_EQUAL(0, kv.write(kv.ctx, "reopen", in, sizeof(in)));
    kv_t k2 = kv_nvs_open("recy_test");
    uint8_t out[3];
    size_t len = sizeof(out);
    TEST_ASSERT_EQUAL(0, k2.read(k2.ctx, "reopen", out, &len));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in, out, 3);
    kv_nvs_close(&k2);
}
