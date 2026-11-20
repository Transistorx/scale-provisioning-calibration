#include "unity.h"
#include "smoke.h"

TEST_CASE("unity runs", "[smoke]")
{
    TEST_ASSERT_EQUAL_INT(2, smoke_add(1, 1));
}

TEST_CASE("float formatting works", "[smoke]")
{
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.3f, 0.1f + 0.2f);
}
