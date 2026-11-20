#include "seeds.h"
#include "seed_secrets.h"

const char *seed_ssid(void)
{
    return SEED_SSID_STR;
}

const char *seed_pass(void)
{
    return SEED_PASS_STR;
}

const char *seed_device_key(void)
{
    return SEED_DEVICE_KEY_STR;
}
