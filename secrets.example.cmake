# Copy this file to secrets.cmake (git-ignored) and fill in your own values.
# All three are optional. An empty value seeds nothing. Seeding only fills
# keys that are absent in NVS and never overwrites existing ones.
# After changing secrets.cmake, run: idf.py reconfigure build

set(SEED_SSID "example-network-name")
set(SEED_PASS "example-password-change-me")
set(SEED_DEVICE_KEY "0000000000000000000000000000000000000000000000000000000000000000")
