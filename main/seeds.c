#include "seeds.h"

/* Wi-Fi slot 1, hardcoded on purpose, same network as the Arduino sketch. */
#define HARDCODED_SSID "vivo Y36"
#define HARDCODED_PASS "sept1904"

const char *seed_ssid(void)
{
    return HARDCODED_SSID;
}

const char *seed_pass(void)
{
    return HARDCODED_PASS;
}
