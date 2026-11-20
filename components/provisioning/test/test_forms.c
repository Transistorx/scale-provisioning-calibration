#include <string.h>
#include "unity.h"
#include "provisioning.h"

#define TAG "[provisioning]"
#define CANARY 0xA5

TEST_CASE("test_url_decode_plus_and_percent", TAG)
{
    char out[32];
    TEST_ASSERT_TRUE(prov_url_decode(out, sizeof(out), "My+Net%21%2b%2B"));
    TEST_ASSERT_EQUAL_STRING("My Net!++", out);
    TEST_ASSERT_TRUE(prov_url_decode(out, sizeof(out), "Caf%C3%A9"));
    TEST_ASSERT_EQUAL_STRING("Caf\xc3\xa9", out);
    TEST_ASSERT_TRUE(prov_url_decode(out, sizeof(out), ""));
    TEST_ASSERT_EQUAL_STRING("", out);
}

TEST_CASE("test_url_decode_rejects_bad_percent", TAG)
{
    char out[32];
    TEST_ASSERT_FALSE(prov_url_decode(out, sizeof(out), "abc%"));
    TEST_ASSERT_FALSE(prov_url_decode(out, sizeof(out), "abc%4"));
    TEST_ASSERT_FALSE(prov_url_decode(out, sizeof(out), "abc%zz"));
    TEST_ASSERT_FALSE(prov_url_decode(out, sizeof(out), "abc%4g"));
}

TEST_CASE("test_url_decode_rejects_embedded_nul", TAG)
{
    char out[32];
    TEST_ASSERT_FALSE(prov_url_decode(out, sizeof(out), "ab%00cd"));
}

TEST_CASE("test_url_decode_truncation_and_caps", TAG)
{
    char buf[8];
    memset(buf, CANARY, sizeof(buf));
    TEST_ASSERT_FALSE(prov_url_decode(buf, 4, "abcd"));
    TEST_ASSERT_EQUAL_UINT8(0, (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[4]);
    memset(buf, CANARY, sizeof(buf));
    TEST_ASSERT_TRUE(prov_url_decode(buf, 5, "abcd"));
    TEST_ASSERT_EQUAL_STRING("abcd", buf);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[5]);
    memset(buf, CANARY, sizeof(buf));
    TEST_ASSERT_FALSE(prov_url_decode(buf, 0, "a"));
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[0]);
    TEST_ASSERT_FALSE(prov_url_decode(buf, 1, "a"));
    TEST_ASSERT_EQUAL_UINT8(0, (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[1]);
    TEST_ASSERT_FALSE(prov_url_decode(NULL, 4, "a"));
    TEST_ASSERT_FALSE(prov_url_decode(buf, 4, NULL));
}

typedef struct {
    char ssid[40];
    char pass[72];
    char key[24];
} form_out_t;

static void clear_out(form_out_t *o)
{
    memset(o, CANARY, sizeof(*o));
}

TEST_CASE("test_parse_form_ssid_with_space_and_utf8", TAG)
{
    form_out_t o;
    clear_out(&o);
    TEST_ASSERT_TRUE(prov_parse_wifi_form("ssid=Caf%C3%A9+Net&password=p%40ss+w%26rd&device_key=", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL_STRING("Caf\xc3\xa9 Net", o.ssid);
    TEST_ASSERT_EQUAL_STRING("p@ss w&rd", o.pass);
    TEST_ASSERT_EQUAL_STRING("", o.key);
}

TEST_CASE("test_parse_form_empty_ssid_fails", TAG)
{
    form_out_t o;
    clear_out(&o);
    TEST_ASSERT_FALSE(prov_parse_wifi_form("ssid=&password=abc", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_FALSE(prov_parse_wifi_form("password=abc", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_FALSE(prov_parse_wifi_form("", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_FALSE(prov_parse_wifi_form(NULL, o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_FALSE(prov_parse_wifi_form("ssid=a%00b&password=x", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
}

TEST_CASE("test_parse_form_empty_password_ok", TAG)
{
    form_out_t o;
    clear_out(&o);
    TEST_ASSERT_TRUE(prov_parse_wifi_form("ssid=Open&password=", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL_STRING("Open", o.ssid);
    TEST_ASSERT_EQUAL_STRING("", o.pass);
    TEST_ASSERT_EQUAL_STRING("", o.key);
    clear_out(&o);
    TEST_ASSERT_TRUE(prov_parse_wifi_form("ssid=Open", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL_STRING("", o.pass);
}

TEST_CASE("test_parse_form_oversize_fails", TAG)
{
    form_out_t o;
    char body[256];
    clear_out(&o);
    memset(body, 0, sizeof(body));
    strcpy(body, "ssid=");
    memset(body + 5, 'a', 32);
    strcat(body, "&password=");
    TEST_ASSERT_TRUE(prov_parse_wifi_form(body, o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL(32, strlen(o.ssid));
    memset(body, 0, sizeof(body));
    strcpy(body, "ssid=");
    memset(body + 5, 'a', 33);
    TEST_ASSERT_FALSE(prov_parse_wifi_form(body, o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    memset(body, 0, sizeof(body));
    strcpy(body, "ssid=x&password=");
    memset(body + strlen(body), 'p', 64);
    TEST_ASSERT_TRUE(prov_parse_wifi_form(body, o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    memset(body, 0, sizeof(body));
    strcpy(body, "ssid=x&password=");
    memset(body + strlen(body), 'p', 65);
    TEST_ASSERT_FALSE(prov_parse_wifi_form(body, o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_FALSE(prov_parse_wifi_form("ssid=x&device_key=0123456789012345678901234", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
}

TEST_CASE("test_parse_form_device_key_optional", TAG)
{
    form_out_t o;
    clear_out(&o);
    TEST_ASSERT_TRUE(prov_parse_wifi_form("ssid=N&password=p&device_key=abc%2Bdef", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL_STRING("abc+def", o.key);
    clear_out(&o);
    TEST_ASSERT_TRUE(prov_parse_wifi_form("ssid=N&password=p&device_key=", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL_STRING("", o.key);
    clear_out(&o);
    TEST_ASSERT_TRUE(prov_parse_wifi_form("ssid=N&password=p", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL_STRING("", o.key);
}

TEST_CASE("test_parse_form_repeated_and_unknown_fields", TAG)
{
    form_out_t o;
    clear_out(&o);
    TEST_ASSERT_FALSE(prov_parse_wifi_form("ssid=A&ssid=B&password=p", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL_UINT8(0, (uint8_t)o.ssid[0]);
    TEST_ASSERT_EQUAL_UINT8(0, (uint8_t)o.pass[0]);
    TEST_ASSERT_FALSE(prov_parse_wifi_form("ssid=A&password=p&password=q", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    clear_out(&o);
    TEST_ASSERT_TRUE(prov_parse_wifi_form("x=1&ssid=A&&y&password=p&ssidx=9", o.ssid, 33, o.pass, 65, o.key, sizeof(o.key)));
    TEST_ASSERT_EQUAL_STRING("A", o.ssid);
    TEST_ASSERT_EQUAL_STRING("p", o.pass);
}

TEST_CASE("test_parse_form_never_writes_past_caps", TAG)
{
    form_out_t o;
    clear_out(&o);
    TEST_ASSERT_TRUE(prov_parse_wifi_form("ssid=abcd&password=efgh&device_key=ijkl", o.ssid, 5, o.pass, 5, o.key, 5));
    TEST_ASSERT_EQUAL_STRING("abcd", o.ssid);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)o.ssid[5]);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)o.pass[5]);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)o.key[5]);
    clear_out(&o);
    TEST_ASSERT_FALSE(prov_parse_wifi_form("ssid=abcde&password=x", o.ssid, 5, o.pass, 5, o.key, 5));
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)o.ssid[5]);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)o.pass[5]);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)o.key[5]);
}

TEST_CASE("test_json_escape_blocks_script_close", TAG)
{
    char out[64];
    prov_json_escape("</script>", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("\\u003c\\/script\\u003e", out);
}

TEST_CASE("test_json_escape_quotes_backslash_control", TAG)
{
    char out[96];
    prov_json_escape("a\"b\\c\n\t\x01" "d", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("a\\\"b\\\\c\\u000a\\u0009\\u0001d", out);
    prov_json_escape("Caf\xc3\xa9 it's &", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("Caf\xc3\xa9 it\\u0027s \\u0026", out);
    TEST_ASSERT_NULL(strchr(out, '\''));
    TEST_ASSERT_NULL(strchr(out, '<'));
}

TEST_CASE("test_json_escape_cap_handling", TAG)
{
    char buf[16];
    memset(buf, CANARY, sizeof(buf));
    prov_json_escape("abcdef", buf, 4);
    TEST_ASSERT_EQUAL_STRING("abc", buf);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[4]);
    memset(buf, CANARY, sizeof(buf));
    prov_json_escape("abc", buf, 1);
    TEST_ASSERT_EQUAL_UINT8(0, (uint8_t)buf[0]);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[1]);
    memset(buf, CANARY, sizeof(buf));
    prov_json_escape("abc", buf, 0);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[0]);
    prov_json_escape(NULL, buf, 0);
    memset(buf, CANARY, sizeof(buf));
    prov_json_escape("a<b", buf, 5);
    TEST_ASSERT_EQUAL_STRING("a", buf);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[5]);
    memset(buf, CANARY, sizeof(buf));
    prov_json_escape("a<b", buf, 7);
    TEST_ASSERT_EQUAL_STRING("a", buf);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[7]);
    memset(buf, CANARY, sizeof(buf));
    prov_json_escape("a<b", buf, 8);
    TEST_ASSERT_EQUAL_STRING("a\\u003c", buf);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)buf[8]);
    memset(buf, CANARY, sizeof(buf));
    prov_json_escape("a<b", buf, 9);
    TEST_ASSERT_EQUAL_STRING("a\\u003cb", buf);
}

TEST_CASE("test_format_ap_ssid_known_mac", TAG)
{
    const uint8_t mac[6] = {0x24, 0x6f, 0x28, 0x00, 0xab, 0x0c};
    char out[24];
    size_t n = prov_format_ap_ssid(out, sizeof(out), mac);
    TEST_ASSERT_EQUAL_STRING("RecyScale-AB0C", out);
    TEST_ASSERT_EQUAL(14, n);
    char small[8];
    memset(small, CANARY, sizeof(small));
    prov_format_ap_ssid(small, 5, mac);
    TEST_ASSERT_EQUAL_STRING("Recy", small);
    TEST_ASSERT_EQUAL_UINT8(CANARY, (uint8_t)small[5]);
    TEST_ASSERT_EQUAL(0, prov_format_ap_ssid(small, 0, mac));
}

static size_t make_query(uint8_t *q, uint16_t qtype)
{
    static const uint8_t hdr[12] = {0x12, 0x34, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0};
    memcpy(q, hdr, 12);
    size_t n = 12;
    q[n++] = 3;
    memcpy(q + n, "foo", 3);
    n += 3;
    q[n++] = 3;
    memcpy(q + n, "com", 3);
    n += 3;
    q[n++] = 0;
    q[n++] = (uint8_t)(qtype >> 8);
    q[n++] = (uint8_t)qtype;
    q[n++] = 0;
    q[n++] = 1;
    return n;
}

TEST_CASE("test_dns_reply_a_query", TAG)
{
    uint8_t q[64], r[128];
    size_t qn = make_query(q, 1);
    size_t rn = prov_dns_build_reply(q, qn, r, sizeof(r));
    TEST_ASSERT_EQUAL(qn + 16, rn);
    TEST_ASSERT_EQUAL_UINT8(0x12, r[0]);
    TEST_ASSERT_EQUAL_UINT8(0x34, r[1]);
    TEST_ASSERT_TRUE(r[2] & 0x80);
    TEST_ASSERT_EQUAL_UINT8(0, r[3] & 0x0f);
    TEST_ASSERT_EQUAL_UINT8(1, r[7]);
    TEST_ASSERT_EQUAL_UINT8(192, r[rn - 4]);
    TEST_ASSERT_EQUAL_UINT8(168, r[rn - 3]);
    TEST_ASSERT_EQUAL_UINT8(4, r[rn - 2]);
    TEST_ASSERT_EQUAL_UINT8(1, r[rn - 1]);
}

TEST_CASE("test_dns_reply_aaaa_empty_and_bad_input", TAG)
{
    uint8_t q[64], r[128];
    size_t qn = make_query(q, 28);
    size_t rn = prov_dns_build_reply(q, qn, r, sizeof(r));
    TEST_ASSERT_EQUAL(qn, rn);
    TEST_ASSERT_EQUAL_UINT8(0, r[7]);
    qn = make_query(q, 1);
    TEST_ASSERT_EQUAL(0, prov_dns_build_reply(q, 11, r, sizeof(r)));
    TEST_ASSERT_EQUAL(0, prov_dns_build_reply(q, qn - 1, r, sizeof(r)));
    TEST_ASSERT_EQUAL(0, prov_dns_build_reply(q, qn, r, qn + 15));
    q[2] |= 0x80;
    TEST_ASSERT_EQUAL(0, prov_dns_build_reply(q, qn, r, sizeof(r)));
    q[2] &= 0x7f;
    q[5] = 0;
    TEST_ASSERT_EQUAL(0, prov_dns_build_reply(q, qn, r, sizeof(r)));
}
