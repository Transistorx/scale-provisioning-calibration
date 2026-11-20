#pragma once
#include <stddef.h>
#include <stdbool.h>

typedef struct {
    int (*read)(void *ctx, const char *key, void *buf, size_t *len);
    int (*write)(void *ctx, const char *key, const void *buf, size_t len);
    void *ctx;
} kv_t;

#define KV_NOT_FOUND (-1)

#define KV_RAM_MAX_ENTRIES 8
#define KV_RAM_KEY_MAX 16
#define KV_RAM_VALUE_MAX 2048

typedef struct {
    char key[KV_RAM_KEY_MAX];
    unsigned char data[KV_RAM_VALUE_MAX];
    size_t len;
    bool used;
} kv_ram_entry_t;

typedef struct {
    kv_ram_entry_t entries[KV_RAM_MAX_ENTRIES];
    int write_count;
    int fail_at;
    bool fail_truncates;
} kv_ram_t;

void kv_ram_init(kv_ram_t *r, kv_t *out);
void kv_ram_fail_write(kv_ram_t *r, int nth_write_from_now, bool truncate);
void kv_ram_clear_fault(kv_ram_t *r);
int kv_ram_write_count(const kv_ram_t *r);
