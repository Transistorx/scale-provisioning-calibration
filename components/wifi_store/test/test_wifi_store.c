#include <string.h>
#include "unity.h"
#include "wifi_store.h"

#define TAG "[wifi_store]"

static kv_ram_t g_ram;

TEST_CASE("test_seed_populates_slot1_and_key", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "HomeNet", "pw123456", "key-abc"));
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_EQUAL_STRING("HomeNet", c.ssid);
    TEST_ASSERT_EQUAL_STRING("pw123456", c.pass);
    char key[129];
    TEST_ASSERT_TRUE(wifi_store_get_device_key(&kv, key, sizeof(key)));
    TEST_ASSERT_EQUAL_STRING("key-abc", key);
    TEST_ASSERT_FALSE(wifi_store_get(&kv, 2, &c));
}

TEST_CASE("test_seed_does_not_overwrite_existing", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "First", "pw1", "key1"));
    int writes = kv_ram_write_count(&g_ram);
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "Second", "pw2", "key2"));
    TEST_ASSERT_EQUAL(writes, kv_ram_write_count(&g_ram));
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_EQUAL_STRING("First", c.ssid);
    TEST_ASSERT_EQUAL_STRING("pw1", c.pass);
    char key[129];
    TEST_ASSERT_TRUE(wifi_store_get_device_key(&kv, key, sizeof(key)));
    TEST_ASSERT_EQUAL_STRING("key1", key);
}

TEST_CASE("test_seed_fills_only_missing_parts", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_set_device_key(&kv, "userkey"));
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "Net", "pw", "seedkey"));
    char key[129];
    TEST_ASSERT_TRUE(wifi_store_get_device_key(&kv, key, sizeof(key)));
    TEST_ASSERT_EQUAL_STRING("userkey", key);
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_EQUAL_STRING("Net", c.ssid);
}

TEST_CASE("test_seed_write_failure_returns_negative", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    kv_ram_fail_write(&g_ram, 1, false);
    TEST_ASSERT_TRUE(wifi_store_seed(&kv, "Net", "pw", "key") < 0);
    kv_ram_clear_fault(&g_ram);
    wifi_cred_t c;
    TEST_ASSERT_FALSE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "Net", "pw", "key"));
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
}

TEST_CASE("test_slot2_replaces_previous", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, "Old", "oldpass"));
    TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, "New", "newpass"));
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 2, &c));
    TEST_ASSERT_EQUAL_STRING("New", c.ssid);
    TEST_ASSERT_EQUAL_STRING("newpass", c.pass);
}

TEST_CASE("test_slot2_never_touches_slot1", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "Seeded", "seedpw", NULL));
    TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, "Other", "otherpw"));
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_EQUAL_STRING("Seeded", c.ssid);
    TEST_ASSERT_EQUAL_STRING("seedpw", c.pass);
}

TEST_CASE("test_slot2_accepts_same_ssid_as_slot1", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "Same", "pw-one", NULL));
    TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, "Same", "pw-two"));
    wifi_cred_t a, b;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &a));
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 2, &b));
    TEST_ASSERT_EQUAL_STRING("pw-one", a.pass);
    TEST_ASSERT_EQUAL_STRING("pw-two", b.pass);
}

TEST_CASE("test_open_network_empty_password_roundtrips", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, "CafeOpen", ""));
    wifi_cred_t c;
    memset(&c, 0x55, sizeof(c));
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 2, &c));
    TEST_ASSERT_EQUAL_STRING("CafeOpen", c.ssid);
    TEST_ASSERT_EQUAL_STRING("", c.pass);
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "OpenSeed", "", NULL));
    memset(&c, 0x55, sizeof(c));
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_EQUAL_STRING("OpenSeed", c.ssid);
    TEST_ASSERT_EQUAL_STRING("", c.pass);
}

TEST_CASE("test_utf8_and_quotes_roundtrip", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    const char *ssid = "Caf\xc3\xa9 \"Net\" it's \\x";
    const char *pass = "p\xc3\xa4ss \"w\" 'q' \\ ;";
    TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, ssid, pass));
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 2, &c));
    TEST_ASSERT_EQUAL_STRING(ssid, c.ssid);
    TEST_ASSERT_EQUAL_STRING(pass, c.pass);
}

TEST_CASE("test_oversize_ssid_rejected", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    char ssid33[34];
    memset(ssid33, 'a', 33);
    ssid33[33] = '\0';
    char pass65[66];
    memset(pass65, 'b', 65);
    pass65[65] = '\0';
    TEST_ASSERT_TRUE(wifi_store_set_slot2(&kv, ssid33, "pw") < 0);
    TEST_ASSERT_TRUE(wifi_store_set_slot2(&kv, "", "pw") < 0);
    TEST_ASSERT_TRUE(wifi_store_set_slot2(&kv, NULL, "pw") < 0);
    TEST_ASSERT_TRUE(wifi_store_set_slot2(&kv, "ok", pass65) < 0);
    TEST_ASSERT_TRUE(wifi_store_set_slot2(&kv, "ok", NULL) < 0);
    TEST_ASSERT_EQUAL(0, kv_ram_write_count(&g_ram));
    wifi_cred_t c;
    TEST_ASSERT_FALSE(wifi_store_get(&kv, 2, &c));
    ssid33[32] = '\0';
    pass65[64] = '\0';
    TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, ssid33, pass65));
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 2, &c));
    TEST_ASSERT_EQUAL(32, strlen(c.ssid));
    TEST_ASSERT_EQUAL(64, strlen(c.pass));
}

TEST_CASE("test_empty_seed_is_noop", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "", "", ""));
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "", "pw-without-ssid", NULL));
    TEST_ASSERT_EQUAL(0, kv_ram_write_count(&g_ram));
    wifi_cred_t c;
    char key[129];
    TEST_ASSERT_FALSE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_FALSE(wifi_store_get_device_key(&kv, key, sizeof(key)));
}

TEST_CASE("test_invalid_slot_rejected", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    wifi_store_seed(&kv, "Net", "pw", NULL);
    wifi_cred_t c;
    TEST_ASSERT_FALSE(wifi_store_get(&kv, 0, &c));
    TEST_ASSERT_FALSE(wifi_store_get(&kv, 3, &c));
    TEST_ASSERT_FALSE(wifi_store_get(&kv, -1, &c));
}

static void check_slot2_all_or_nothing(int nth, bool truncate, bool had_old)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "Seeded", "seedpw", NULL));
    if (had_old) {
        TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, "OldNet", "oldpass"));
    }
    kv_ram_fail_write(&g_ram, nth, truncate);
    TEST_ASSERT_TRUE(wifi_store_set_slot2(&kv, "NewNet", "newpass") < 0);
    kv_ram_clear_fault(&g_ram);
    wifi_cred_t c;
    if (had_old) {
        TEST_ASSERT_TRUE(wifi_store_get(&kv, 2, &c));
        bool old = strcmp(c.ssid, "OldNet") == 0 && strcmp(c.pass, "oldpass") == 0;
        bool nu = strcmp(c.ssid, "NewNet") == 0 && strcmp(c.pass, "newpass") == 0;
        TEST_ASSERT_TRUE(old || nu);
    } else if (wifi_store_get(&kv, 2, &c)) {
        TEST_ASSERT_EQUAL_STRING("NewNet", c.ssid);
        TEST_ASSERT_EQUAL_STRING("newpass", c.pass);
    }
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_EQUAL_STRING("Seeded", c.ssid);
    TEST_ASSERT_EQUAL_STRING("seedpw", c.pass);
}

TEST_CASE("test_slot2_write_failure_is_all_or_nothing", TAG)
{
    for (int nth = 1; nth <= 2; nth++) {
        for (int t = 0; t < 2; t++) {
            check_slot2_all_or_nothing(nth, t != 0, true);
            check_slot2_all_or_nothing(nth, t != 0, false);
        }
    }
}

TEST_CASE("test_slot2_failure_keeps_old_credentials", TAG)
{
    for (int nth = 1; nth <= 2; nth++) {
        kv_t kv;
        kv_ram_init(&g_ram, &kv);
        TEST_ASSERT_EQUAL(0, wifi_store_set_slot2(&kv, "OldNet", "oldpass"));
        kv_ram_fail_write(&g_ram, nth, true);
        TEST_ASSERT_TRUE(wifi_store_set_slot2(&kv, "NewNet", "newpass") < 0);
        kv_ram_clear_fault(&g_ram);
        wifi_cred_t c;
        TEST_ASSERT_TRUE(wifi_store_get(&kv, 2, &c));
        TEST_ASSERT_EQUAL_STRING("OldNet", c.ssid);
        TEST_ASSERT_EQUAL_STRING("oldpass", c.pass);
    }
}

TEST_CASE("test_device_key_roundtrip_and_limits", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &kv);
    char key[129];
    char small[4];
    TEST_ASSERT_FALSE(wifi_store_get_device_key(&kv, key, sizeof(key)));
    TEST_ASSERT_TRUE(wifi_store_set_device_key(&kv, "") < 0);
    TEST_ASSERT_TRUE(wifi_store_set_device_key(&kv, NULL) < 0);
    char big[130];
    memset(big, 'k', 129);
    big[129] = '\0';
    TEST_ASSERT_TRUE(wifi_store_set_device_key(&kv, big) < 0);
    big[128] = '\0';
    TEST_ASSERT_EQUAL(0, wifi_store_set_device_key(&kv, big));
    TEST_ASSERT_TRUE(wifi_store_get_device_key(&kv, key, sizeof(key)));
    TEST_ASSERT_EQUAL(128, strlen(key));
    TEST_ASSERT_FALSE(wifi_store_get_device_key(&kv, small, sizeof(small)));
    TEST_ASSERT_EQUAL(0, wifi_store_set_device_key(&kv, "abc"));
    TEST_ASSERT_TRUE(wifi_store_get_device_key(&kv, small, sizeof(small)));
    TEST_ASSERT_EQUAL_STRING("abc", small);
}

typedef struct {
    kv_t inner;
    const char *fail_key;
    int writes;
} faulty_t;

static faulty_t g_faulty;

static int faulty_read(void *ctx, const char *key, void *buf, size_t *len)
{
    faulty_t *f = ctx;
    if (f->fail_key && strcmp(key, f->fail_key) == 0) {
        return -7;
    }
    return f->inner.read(f->inner.ctx, key, buf, len);
}

static int faulty_write(void *ctx, const char *key, const void *buf, size_t len)
{
    faulty_t *f = ctx;
    f->writes++;
    return f->inner.write(f->inner.ctx, key, buf, len);
}

static void faulty_setup(kv_t *kv, const char *fail_key)
{
    kv_ram_init(&g_ram, &g_faulty.inner);
    g_faulty.fail_key = NULL;
    g_faulty.writes = 0;
    kv->read = faulty_read;
    kv->write = faulty_write;
    kv->ctx = &g_faulty;
    TEST_ASSERT_EQUAL(0, wifi_store_seed(kv, "Kept", "keptpw", "keptkey"));
    g_faulty.fail_key = fail_key;
    g_faulty.writes = 0;
}

static void check_read_error_blocks_seed(const char *fail_key)
{
    kv_t kv;
    faulty_setup(&kv, fail_key);
    TEST_ASSERT_TRUE(wifi_store_seed(&kv, "Intruder", "intruderpw", "intruderkey") < 0);
    TEST_ASSERT_EQUAL(0, g_faulty.writes);
    g_faulty.fail_key = NULL;
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    TEST_ASSERT_EQUAL_STRING("Kept", c.ssid);
    TEST_ASSERT_EQUAL_STRING("keptpw", c.pass);
    char key[129];
    TEST_ASSERT_TRUE(wifi_store_get_device_key(&kv, key, sizeof(key)));
    TEST_ASSERT_EQUAL_STRING("keptkey", key);
}

TEST_CASE("test_seed_read_error_on_slot1_ssid_overwrites_nothing", TAG)
{
    check_read_error_blocks_seed(WIFI_STORE_KEY_W1_SSID);
}

TEST_CASE("test_seed_read_error_on_device_key_overwrites_nothing", TAG)
{
    check_read_error_blocks_seed(WIFI_STORE_KEY_DEVICE_KEY);
}

TEST_CASE("test_seed_read_error_on_slot1_pass_overwrites_nothing", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &g_faulty.inner);
    g_faulty.fail_key = WIFI_STORE_KEY_W1_PASS;
    g_faulty.writes = 0;
    kv.read = faulty_read;
    kv.write = faulty_write;
    kv.ctx = &g_faulty;
    TEST_ASSERT_TRUE(wifi_store_seed(&kv, "Net", "pw", NULL) < 0);
    TEST_ASSERT_EQUAL(0, g_faulty.writes);
    g_faulty.fail_key = NULL;
    wifi_cred_t c;
    TEST_ASSERT_FALSE(wifi_store_get(&kv, 1, &c));
}

TEST_CASE("test_seed_read_error_on_one_part_still_seeds_other", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &g_faulty.inner);
    g_faulty.fail_key = WIFI_STORE_KEY_DEVICE_KEY;
    g_faulty.writes = 0;
    kv.read = faulty_read;
    kv.write = faulty_write;
    kv.ctx = &g_faulty;
    TEST_ASSERT_TRUE(wifi_store_seed(&kv, "Net", "pw", "key") < 0);
    g_faulty.fail_key = NULL;
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    char key[129];
    TEST_ASSERT_FALSE(wifi_store_get_device_key(&kv, key, sizeof(key)));
}

TEST_CASE("test_seed_genuinely_absent_keys_still_seeded_through_wrapper", TAG)
{
    kv_t kv;
    kv_ram_init(&g_ram, &g_faulty.inner);
    g_faulty.fail_key = NULL;
    g_faulty.writes = 0;
    kv.read = faulty_read;
    kv.write = faulty_write;
    kv.ctx = &g_faulty;
    TEST_ASSERT_EQUAL(0, wifi_store_seed(&kv, "Net", "pw", "key"));
    wifi_cred_t c;
    TEST_ASSERT_TRUE(wifi_store_get(&kv, 1, &c));
    char key[129];
    TEST_ASSERT_TRUE(wifi_store_get_device_key(&kv, key, sizeof(key)));
    TEST_ASSERT_EQUAL_STRING("key", key);
}

TEST_CASE("test_get_password_read_error_is_failure_not_empty", TAG)
{
    kv_t kv;
    faulty_setup(&kv, WIFI_STORE_KEY_W1_PASS);
    wifi_cred_t c;
    TEST_ASSERT_FALSE(wifi_store_get(&kv, 1, &c));
}
