#include <string.h>
#include "kv.h"

static kv_ram_entry_t *find(kv_ram_t *r, const char *key)
{
    for (int i = 0; i < KV_RAM_MAX_ENTRIES; i++) {
        if (r->entries[i].used && strcmp(r->entries[i].key, key) == 0) {
            return &r->entries[i];
        }
    }
    return NULL;
}

static kv_ram_entry_t *find_or_add(kv_ram_t *r, const char *key)
{
    kv_ram_entry_t *e = find(r, key);
    if (e) {
        return e;
    }
    if (strlen(key) >= KV_RAM_KEY_MAX) {
        return NULL;
    }
    for (int i = 0; i < KV_RAM_MAX_ENTRIES; i++) {
        if (!r->entries[i].used) {
            memset(&r->entries[i], 0, sizeof(r->entries[i]));
            strcpy(r->entries[i].key, key);
            r->entries[i].used = true;
            return &r->entries[i];
        }
    }
    return NULL;
}

static int ram_read(void *ctx, const char *key, void *buf, size_t *len)
{
    kv_ram_t *r = ctx;
    kv_ram_entry_t *e = find(r, key);
    if (!e) {
        return -1;
    }
    if (*len < e->len) {
        *len = e->len;
        return -2;
    }
    memcpy(buf, e->data, e->len);
    *len = e->len;
    return 0;
}

static int ram_write(void *ctx, const char *key, const void *buf, size_t len)
{
    kv_ram_t *r = ctx;
    r->write_count++;
    bool inject = r->fail_at > 0 && r->write_count == r->fail_at;
    if (inject && !r->fail_truncates) {
        return -3;
    }
    if (len > KV_RAM_VALUE_MAX) {
        return -4;
    }
    kv_ram_entry_t *e = find_or_add(r, key);
    if (!e) {
        return -5;
    }
    size_t n = inject ? len / 2 : len;
    memcpy(e->data, buf, n);
    e->len = n;
    return inject ? -3 : 0;
}

void kv_ram_init(kv_ram_t *r, kv_t *out)
{
    memset(r, 0, sizeof(*r));
    out->read = ram_read;
    out->write = ram_write;
    out->ctx = r;
}

void kv_ram_fail_write(kv_ram_t *r, int nth_write_from_now, bool truncate)
{
    r->fail_at = r->write_count + nth_write_from_now;
    r->fail_truncates = truncate;
}

void kv_ram_clear_fault(kv_ram_t *r)
{
    r->fail_at = 0;
}

int kv_ram_write_count(const kv_ram_t *r)
{
    return r->write_count;
}
