#include "unity.h"
#include "hx711.h"

TEST_CASE("hx711 decode24 sign extension boundaries", "[hx711]")
{
    TEST_ASSERT_EQUAL_INT32(0, hx711_decode24(0x000000));
    TEST_ASSERT_EQUAL_INT32(1, hx711_decode24(0x000001));
    TEST_ASSERT_EQUAL_INT32(0x7FFFFF, hx711_decode24(0x7FFFFF));
    TEST_ASSERT_EQUAL_INT32(-0x800000, hx711_decode24(0x800000));
    TEST_ASSERT_EQUAL_INT32(-0x7FFFFF, hx711_decode24(0x800001));
    TEST_ASSERT_EQUAL_INT32(-1, hx711_decode24(0xFFFFFF));
    TEST_ASSERT_EQUAL_INT32(-2, hx711_decode24(0xFFFFFE));
}

TEST_CASE("hx711 decode24 ignores bits above 24", "[hx711]")
{
    TEST_ASSERT_EQUAL_INT32(5, hx711_decode24(0xAB000005u));
    TEST_ASSERT_EQUAL_INT32(-1, hx711_decode24(0x01FFFFFFu));
}

TEST_CASE("hx711 saturation values are invalid", "[hx711]")
{
    TEST_ASSERT_FALSE(hx711_raw_is_valid(HX711_RAW_MAX));
    TEST_ASSERT_FALSE(hx711_raw_is_valid(HX711_RAW_MIN));
    TEST_ASSERT_FALSE(hx711_raw_is_valid(hx711_decode24(0x7FFFFF)));
    TEST_ASSERT_FALSE(hx711_raw_is_valid(hx711_decode24(0x800000)));
}

TEST_CASE("hx711 near-saturation and ordinary values are valid", "[hx711]")
{
    TEST_ASSERT_TRUE(hx711_raw_is_valid(HX711_RAW_MAX - 1));
    TEST_ASSERT_TRUE(hx711_raw_is_valid(HX711_RAW_MIN + 1));
    TEST_ASSERT_TRUE(hx711_raw_is_valid(0));
    TEST_ASSERT_TRUE(hx711_raw_is_valid(-123456));
}
