#include <math.h>
#include <string.h>
#include "cal_blob.h"

#define KEY_A "cal_a"
#define KEY_B "cal_b"
#define KEY_PTR "cal_ptr"

static const uint32_t crc_nibble[16] = {
    0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu,
    0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
    0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu,
    0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
};

uint32_t cal_blob_crc32(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        crc = (crc >> 4) ^ crc_nibble[crc & 0x0Fu];
        crc = (crc >> 4) ^ crc_nibble[crc & 0x0Fu];
    }
    return ~crc;
}

typedef struct {
    uint8_t *p;
} wr_t;

typedef struct {
    const uint8_t *p;
} rd_t;

static void w8(wr_t *w, uint8_t v)
{
    *w->p++ = v;
}

static void w16(wr_t *w, uint16_t v)
{
    w8(w, (uint8_t)v);
    w8(w, (uint8_t)(v >> 8));
}

static void w32(wr_t *w, uint32_t v)
{
    w16(w, (uint16_t)v);
    w16(w, (uint16_t)(v >> 16));
}

static void wf(wr_t *w, float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    w32(w, u);
}

static uint8_t r8(rd_t *r)
{
    return *r->p++;
}

static uint16_t r16(rd_t *r)
{
    uint16_t lo = r8(r);
    uint16_t hi = r8(r);
    return (uint16_t)(lo | (hi << 8));
}

static uint32_t r32(rd_t *r)
{
    uint32_t lo = r16(r);
    uint32_t hi = r16(r);
    return lo | (hi << 16);
}

static float rf(rd_t *r)
{
    uint32_t u = r32(r);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static bool cal_valid(const cal_t *c)
{
    if (c->polarity_neg > 1 || c->imported_unverified > 1 || c->npoints > CAL_MAX_POINTS ||
        (c->model != CAL_MODEL_LINE && c->model != CAL_MODEL_PIECEWISE)) {
        return false;
    }
    if (!isfinite(c->default_factor) || !(c->default_factor > 0.0f)) {
        return false;
    }
    if (!isfinite(c->noise_counts) || !isfinite(c->settle_ms_p90) || !isfinite(c->zero_return_counts)) {
        return false;
    }
    for (int i = 0; i < CAL_MAX_POINTS; i++) {
        const cal_point_t *p = &c->points[i];
        if (p->ntests > CAL_TESTS_PER_POINT || !isfinite(p->kg)) {
            return false;
        }
        for (int j = 0; j < CAL_TESTS_PER_POINT; j++) {
            if (!isfinite(p->tests[j].counts) || !isfinite(p->tests[j].sd)) {
                return false;
            }
        }
    }
    return true;
}

size_t cal_blob_encode(const cal_t *c, uint8_t *out, size_t cap)
{
    if (!c || !out || cap < CAL_BLOB_SIZE || !cal_valid(c)) {
        return 0;
    }
    wr_t w = { out };
    w32(&w, CAL_BLOB_MAGIC);
    w16(&w, CAL_BLOB_VERSION);
    w16(&w, CAL_BLOB_SIZE);
    w8(&w, c->polarity_neg);
    w8(&w, c->npoints);
    w8(&w, c->imported_unverified);
    w8(&w, (uint8_t)c->model);
    wf(&w, c->default_factor);
    w32(&w, c->seq);
    for (int i = 0; i < CAL_MAX_POINTS; i++) {
        const cal_point_t *p = &c->points[i];
        wf(&w, p->kg);
        w8(&w, p->ntests);
        for (int j = 0; j < CAL_TESTS_PER_POINT; j++) {
            wf(&w, p->tests[j].counts);
            wf(&w, p->tests[j].sd);
            w16(&w, p->tests[j].n);
            w32(&w, p->tests[j].seq);
        }
    }
    wf(&w, c->noise_counts);
    wf(&w, c->settle_ms_p90);
    wf(&w, c->zero_return_counts);
    w32(&w, cal_blob_crc32(out, CAL_BLOB_SIZE - 4));
    return CAL_BLOB_SIZE;
}

static bool decode_raw(const uint8_t *in, size_t len, cal_t *out)
{
    if (!in || len != CAL_BLOB_SIZE) {
        return false;
    }
    rd_t r = { in };
    if (r32(&r) != CAL_BLOB_MAGIC || r16(&r) != CAL_BLOB_VERSION || r16(&r) != CAL_BLOB_SIZE) {
        return false;
    }
    rd_t cr = { in + CAL_BLOB_SIZE - 4 };
    if (r32(&cr) != cal_blob_crc32(in, CAL_BLOB_SIZE - 4)) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->polarity_neg = r8(&r);
    out->npoints = r8(&r);
    out->imported_unverified = r8(&r);
    uint8_t model = r8(&r);
    if (model != CAL_MODEL_LINE && model != CAL_MODEL_PIECEWISE) {
        return false;
    }
    out->model = (cal_model_kind_t)model;
    out->default_factor = rf(&r);
    out->seq = r32(&r);
    for (int i = 0; i < CAL_MAX_POINTS; i++) {
        cal_point_t *p = &out->points[i];
        p->kg = rf(&r);
        p->ntests = r8(&r);
        for (int j = 0; j < CAL_TESTS_PER_POINT; j++) {
            p->tests[j].counts = rf(&r);
            p->tests[j].sd = rf(&r);
            p->tests[j].n = r16(&r);
            p->tests[j].seq = r32(&r);
        }
    }
    out->noise_counts = rf(&r);
    out->settle_ms_p90 = rf(&r);
    out->zero_return_counts = rf(&r);
    return cal_valid(out);
}

bool cal_blob_decode(const uint8_t *in, size_t len, cal_t *out)
{
    if (!out) {
        return false;
    }
    cal_t t;
    if (!decode_raw(in, len, &t)) {
        return false;
    }
    memcpy(out, &t, sizeof(t));
    return true;
}

typedef struct {
    bool valid[2];
    uint32_t seq[2];
    int active;
} store_view_t;

static const char *slot_key(int s)
{
    return s == 0 ? KEY_A : KEY_B;
}

static bool read_slot(const kv_t *kv, int s, cal_t *out)
{
    uint8_t buf[CAL_BLOB_SIZE];
    size_t len = sizeof(buf);
    if (kv->read(kv->ctx, slot_key(s), buf, &len) != 0) {
        return false;
    }
    return decode_raw(buf, len, out);
}

static int read_pointer(const kv_t *kv)
{
    uint8_t b[4];
    size_t len = sizeof(b);
    if (kv->read(kv->ctx, KEY_PTR, b, &len) != 0 || len != 1) {
        return -1;
    }
    if (b[0] == 'A') {
        return 0;
    }
    if (b[0] == 'B') {
        return 1;
    }
    return -1;
}

static int write_pointer(const kv_t *kv, int s)
{
    char b = (s == 0) ? 'A' : 'B';
    return kv->write(kv->ctx, KEY_PTR, &b, 1) == 0 ? 0 : -1;
}

static int pick_active(int ptr, const bool valid[2], const uint32_t seq[2])
{
    if (ptr >= 0 && valid[ptr]) {
        return ptr;
    }
    if (valid[0] && valid[1]) {
        return (seq[1] > seq[0]) ? 1 : 0;
    }
    if (valid[0]) {
        return 0;
    }
    if (valid[1]) {
        return 1;
    }
    return -1;
}

static void resolve(const kv_t *kv, store_view_t *v, cal_t *scratch)
{
    for (int s = 0; s < 2; s++) {
        v->valid[s] = read_slot(kv, s, scratch);
        v->seq[s] = v->valid[s] ? scratch->seq : 0;
    }
    v->active = pick_active(read_pointer(kv), v->valid, v->seq);
}

__attribute__((noinline)) static void resolve_local(const kv_t *kv, store_view_t *v)
{
    cal_t scratch;
    resolve(kv, v, &scratch);
}

__attribute__((noinline)) static int commit(const kv_t *kv, const cal_t *c, int target)
{
    uint8_t buf[CAL_BLOB_SIZE];
    size_t n = cal_blob_encode(c, buf, sizeof(buf));
    if (n == 0) {
        return -1;
    }
    if (kv->write(kv->ctx, slot_key(target), buf, n) != 0) {
        return -1;
    }
    return write_pointer(kv, target);
}

int cal_store_save(const kv_t *kv, cal_t *c)
{
    store_view_t v;
    resolve_local(kv, &v);
    int target = (v.active == 0) ? 1 : 0;
    uint32_t top = c->seq;
    for (int s = 0; s < 2; s++) {
        if (v.valid[s] && v.seq[s] > top) {
            top = v.seq[s];
        }
    }
    if (top == UINT32_MAX) {
        return -1;
    }
    uint32_t old_seq = c->seq;
    c->seq = top + 1;
    if (commit(kv, c, target) != 0) {
        c->seq = old_seq;
        return -1;
    }
    return 0;
}

static cal_src_t src_of(int s)
{
    return s == 0 ? CAL_SRC_SLOT_A : CAL_SRC_SLOT_B;
}

cal_src_t cal_store_load(const kv_t *kv, cal_t *c)
{
    int ptr = read_pointer(kv);
    if (ptr >= 0 && read_slot(kv, ptr, c)) {
        return src_of(ptr);
    }
    bool valid[2];
    uint32_t seq[2];
    for (int s = 0; s < 2; s++) {
        valid[s] = read_slot(kv, s, c);
        seq[s] = valid[s] ? c->seq : 0;
    }
    int active = pick_active(-1, valid, seq);
    if (active < 0) {
        cal_init_default(c);
        return CAL_SRC_DEFAULT;
    }
    if (active == 0 && !read_slot(kv, 0, c)) {
        cal_init_default(c);
        return CAL_SRC_DEFAULT;
    }
    return src_of(active);
}

bool cal_store_restore_previous(const kv_t *kv, cal_t *c)
{
    cal_t prev;
    store_view_t v;
    resolve(kv, &v, &prev);
    if (v.active < 0) {
        return false;
    }
    int other = 1 - v.active;
    if (!v.valid[other] || !read_slot(kv, other, &prev) || write_pointer(kv, other) != 0) {
        return false;
    }
    *c = prev;
    return true;
}

bool cal_store_both_absent(const kv_t *kv)
{
    for (int s = 0; s < 2; s++) {
        uint8_t b[1];
        size_t len = sizeof(b);
        if (kv->read(kv->ctx, slot_key(s), b, &len) != KV_NOT_FOUND) {
            return false;
        }
    }
    return true;
}
