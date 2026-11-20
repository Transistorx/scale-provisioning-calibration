#include <math.h>
#include <string.h>
#include "unity.h"
#include "net_client.h"

#define TAG "[net_client]"

TEST_CASE("test_payload_ok_three_decimals", TAG)
{
    char b[180];
    int n = net_build_payload(b, sizeof(b), "scale-01", ST_OK, 1.23456f, true);
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_EQUAL_STRING("{\"device_id\":\"scale-01\",\"sensor_status\":\"ok\",\"weight_kg\":1.235}", b);
    TEST_ASSERT_EQUAL((int)strlen(b), n);
}

TEST_CASE("test_payload_unstable_is_null_weight", TAG)
{
    char b[180];
    TEST_ASSERT_GREATER_THAN(0, net_build_payload(b, sizeof(b), "scale-01", ST_UNSTABLE, 2.0f, true));
    TEST_ASSERT_EQUAL_STRING("{\"device_id\":\"scale-01\",\"sensor_status\":\"unstable\",\"weight_kg\":null}", b);
}

TEST_CASE("test_payload_null_when_invalid_or_negative", TAG)
{
    char b[180];
    TEST_ASSERT_GREATER_THAN(0, net_build_payload(b, sizeof(b), "scale-01", ST_OK, -0.5f, true));
    TEST_ASSERT_EQUAL_STRING("{\"device_id\":\"scale-01\",\"sensor_status\":\"sensor_error\",\"weight_kg\":null}", b);
    TEST_ASSERT_GREATER_THAN(0, net_build_payload(b, sizeof(b), "scale-01", ST_OK, NAN, true));
    TEST_ASSERT_NOT_NULL(strstr(b, "\"sensor_error\""));
    TEST_ASSERT_NOT_NULL(strstr(b, "null"));
    TEST_ASSERT_GREATER_THAN(0, net_build_payload(b, sizeof(b), "scale-01", ST_OK, INFINITY, true));
    TEST_ASSERT_NOT_NULL(strstr(b, "\"sensor_error\""));
}

TEST_CASE("test_payload_ok_with_invalid_weight_is_sensor_error", TAG)
{
    char b[180];
    TEST_ASSERT_GREATER_THAN(0, net_build_payload(b, sizeof(b), "scale-01", ST_OK, 3.0f, false));
    TEST_ASSERT_EQUAL_STRING("{\"device_id\":\"scale-01\",\"sensor_status\":\"sensor_error\",\"weight_kg\":null}", b);
}

TEST_CASE("test_payload_zero_weight_is_ok_zero", TAG)
{
    char b[180];
    TEST_ASSERT_GREATER_THAN(0, net_build_payload(b, sizeof(b), "scale-01", ST_OK, 0.0f, true));
    TEST_ASSERT_EQUAL_STRING("{\"device_id\":\"scale-01\",\"sensor_status\":\"ok\",\"weight_kg\":0.000}", b);
}

TEST_CASE("test_payload_error_statuses_never_carry_weight", TAG)
{
    char b[180];
    sensor_status_t sts[] = { ST_ZERO_ERROR, ST_SENSOR_ERROR, ST_NOT_ZEROED, ST_PAUSED };
    for (size_t i = 0; i < sizeof(sts) / sizeof(sts[0]); i++) {
        TEST_ASSERT_GREATER_THAN(0, net_build_payload(b, sizeof(b), "scale-01", sts[i], 5.0f, true));
        TEST_ASSERT_NOT_NULL(strstr(b, "\"weight_kg\":null}"));
    }
}

TEST_CASE("test_payload_fits_180_bytes", TAG)
{
    char b[180];
    int n = net_build_payload(b, sizeof(b), "scale-01", ST_OK, 9999.999f, true);
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_LESS_THAN(180, n);
    n = net_build_payload(b, sizeof(b), "scale-01", ST_SENSOR_ERROR, 0.0f, false);
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_LESS_THAN(180, n);
    n = net_build_payload(b, sizeof(b), "scale-01", ST_OK, 3.4e38f, true);
    TEST_ASSERT_GREATER_THAN(0, n);
    TEST_ASSERT_LESS_THAN(180, n);
}

TEST_CASE("test_payload_too_small_buffer_is_negative", TAG)
{
    char b[20];
    TEST_ASSERT_LESS_THAN(0, net_build_payload(b, sizeof(b), "scale-01", ST_OK, 1.0f, true));
    TEST_ASSERT_LESS_THAN(0, net_build_payload(NULL, 100, "scale-01", ST_OK, 1.0f, true));
    TEST_ASSERT_LESS_THAN(0, net_build_payload(b, 0, "scale-01", ST_OK, 1.0f, true));
    TEST_ASSERT_LESS_THAN(0, net_build_payload(b, sizeof(b), NULL, ST_OK, 1.0f, true));
}

TEST_CASE("test_interval_200_is_1s", TAG)
{
    TEST_ASSERT_EQUAL_UINT32(1000, net_next_interval_ms(200, 0));
    TEST_ASSERT_EQUAL_UINT32(1000, net_next_interval_ms(204, 0));
    TEST_ASSERT_EQUAL_UINT32(1000, net_next_interval_ms(299, 0));
}

TEST_CASE("test_interval_401_is_10s", TAG)
{
    TEST_ASSERT_EQUAL_UINT32(10000, net_next_interval_ms(401, 0));
}

TEST_CASE("test_interval_429_uses_retry_after_within_1_300", TAG)
{
    TEST_ASSERT_EQUAL_UINT32(1000, net_next_interval_ms(429, 1));
    TEST_ASSERT_EQUAL_UINT32(45000, net_next_interval_ms(429, 45));
    TEST_ASSERT_EQUAL_UINT32(300000, net_next_interval_ms(429, 300));
}

TEST_CASE("test_interval_429_out_of_range_is_30s", TAG)
{
    TEST_ASSERT_EQUAL_UINT32(30000, net_next_interval_ms(429, 0));
    TEST_ASSERT_EQUAL_UINT32(30000, net_next_interval_ms(429, 301));
    TEST_ASSERT_EQUAL_UINT32(30000, net_next_interval_ms(429, -5));
}

TEST_CASE("test_interval_5xx_and_negative_are_5s", TAG)
{
    TEST_ASSERT_EQUAL_UINT32(5000, net_next_interval_ms(500, 0));
    TEST_ASSERT_EQUAL_UINT32(5000, net_next_interval_ms(503, 0));
    TEST_ASSERT_EQUAL_UINT32(5000, net_next_interval_ms(0, 0));
    TEST_ASSERT_EQUAL_UINT32(5000, net_next_interval_ms(-1, 0));
    TEST_ASSERT_EQUAL_UINT32(5000, net_next_interval_ms(404, 0));
    TEST_ASSERT_EQUAL_UINT32(5000, net_next_interval_ms(422, 0));
}

TEST_CASE("test_pause_ack_bound_is_15s", TAG)
{
    TEST_ASSERT_EQUAL_UINT32(15000u, NET_PAUSE_ACK_MS);
}

TEST_CASE("test_pause_wait_done_on_ack_or_bound", TAG)
{
    TEST_ASSERT_TRUE(net_pause_wait_done(true, 0));
    TEST_ASSERT_TRUE(net_pause_wait_done(true, 20000u));
    TEST_ASSERT_FALSE(net_pause_wait_done(false, 0));
    TEST_ASSERT_FALSE(net_pause_wait_done(false, NET_PAUSE_ACK_MS - 1u));
    TEST_ASSERT_TRUE(net_pause_wait_done(false, NET_PAUSE_ACK_MS));
    TEST_ASSERT_TRUE(net_pause_wait_done(false, NET_PAUSE_ACK_MS + 1u));
}

TEST_CASE("test_payload_unstable_snapshot_with_computed_kg_is_sent_null", TAG)
{
    scale_reading_t r = { .kg = 8.5f, .status = ST_UNSTABLE, .stable = false, .mean_net_counts = 1.0f,
                          .null_weight = true, .kg_valid = true };
    TEST_ASSERT_FALSE(net_reading_valid(&r));
    char b[180];
    TEST_ASSERT_GREATER_THAN(0, net_build_payload(b, sizeof(b), "scale-01", r.status, r.kg, net_reading_valid(&r)));
    TEST_ASSERT_EQUAL_STRING("{\"device_id\":\"scale-01\",\"sensor_status\":\"unstable\",\"weight_kg\":null}", b);
    r.status = ST_OK;
    r.null_weight = false;
    TEST_ASSERT_TRUE(net_reading_valid(&r));
    TEST_ASSERT_FALSE(net_reading_valid(NULL));
}
