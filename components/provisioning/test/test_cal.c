#include <math.h>
#include <string.h>
#include "unity.h"
#include "cal_blob.h"
#include "prov_cal.h"
#include "prov_forms.h"

#define TAG "[provisioning]"
#define CANARY 0xA5
#define VERIFY_PERIOD_MS 15000u
#define VERIFY_ZERO_END_MS 12000u
#define VERIFY_PLACE_START_MS 12500u

TEST_CASE("test_known_kg_accepts_dot_and_comma_decimal", TAG)
{
    float kg = 0;
    TEST_ASSERT_TRUE(prov_parse_known_kg("1", &kg));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, kg);
    TEST_ASSERT_TRUE(prov_parse_known_kg("1.5", &kg));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, kg);
    TEST_ASSERT_TRUE(prov_parse_known_kg("1,5", &kg));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, kg);
    TEST_ASSERT_TRUE(prov_parse_known_kg("  2.25 \t", &kg));
    TEST_ASSERT_EQUAL_FLOAT(2.25f, kg);
    TEST_ASSERT_TRUE(prov_parse_known_kg("10", &kg));
    TEST_ASSERT_EQUAL_FLOAT(10.0f, kg);
    TEST_ASSERT_TRUE(prov_parse_known_kg("0.001", &kg));
    TEST_ASSERT_TRUE(prov_parse_known_kg("1.", &kg));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, kg);
    TEST_ASSERT_TRUE(prov_parse_known_kg(".5", &kg));
    TEST_ASSERT_EQUAL_FLOAT(0.5f, kg);
}

TEST_CASE("test_known_kg_rejects_1000_0_negative_text_nan", TAG)
{
    float kg = 7.0f;
    const char *bad[] = {"1000", "0", "0.0", "-1", "--1", "+1", "", "   ", "abc", "1abc", "1 2", "nan", "NaN", "inf", "-inf",
                         "0x10", "1e1", "1E0", "1.5.2", "1,5,2", ".", ",", "1..5", "1.5kg"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(prov_parse_known_kg(bad[i], &kg), bad[i]);
    }
    TEST_ASSERT_FALSE(prov_parse_known_kg(NULL, &kg));
    TEST_ASSERT_FALSE(prov_parse_known_kg("1", NULL));
}

TEST_CASE("test_known_kg_rejects_10_5", TAG)
{
    float kg = 0;
    TEST_ASSERT_FALSE(prov_parse_known_kg("10.5", &kg));
    TEST_ASSERT_FALSE(prov_parse_known_kg("10,01", &kg));
    TEST_ASSERT_FALSE(prov_parse_known_kg("99999999999999999999", &kg));
}

TEST_CASE("test_form_get_decodes_first_match", TAG)
{
    char v[16];
    TEST_ASSERT_TRUE(prov_form_get("kg=1%2C5&confirm=1", "kg", v, sizeof(v)));
    TEST_ASSERT_EQUAL_STRING("1,5", v);
    TEST_ASSERT_TRUE(prov_form_get("kg=1&confirm=1", "confirm", v, sizeof(v)));
    TEST_ASSERT_EQUAL_STRING("1", v);
    TEST_ASSERT_FALSE(prov_form_get("kg=1", "confirm", v, sizeof(v)));
    TEST_ASSERT_FALSE(prov_form_get("kgx=1", "kg", v, sizeof(v)));
    TEST_ASSERT_FALSE(prov_form_get("kg=12345678901234567890", "kg", v, sizeof(v)));
    TEST_ASSERT_FALSE(prov_form_get(NULL, "kg", v, sizeof(v)));
}

TEST_CASE("test_second_calibrate_while_busy_returns_409", TAG)
{
    prov_gate_t g;
    char body[64];
    prov_pending_t take;
    prov_gate_init(&g);
    TEST_ASSERT_EQUAL(202, prov_gate_submit(&g, PJK_CALIBRATE, 1.0f, false, &take, body, sizeof(body)));
    TEST_ASSERT_EQUAL_STRING("{\"started\":true}", body);
    TEST_ASSERT_TRUE(g.job.running);
    TEST_ASSERT_EQUAL(409, prov_gate_submit(&g, PJK_CALIBRATE, 1.0f, false, &take, body, sizeof(body)));
    TEST_ASSERT_EQUAL_STRING("{\"busy\":true}", body);
    TEST_ASSERT_EQUAL(409, prov_gate_submit(&g, PJK_TARE, 0.0f, false, &take, body, sizeof(body)));
    prov_job_finish(&g.job, PJ_DONE, "ok");
    TEST_ASSERT_FALSE(g.job.running);
    TEST_ASSERT_EQUAL(202, prov_gate_submit(&g, PJK_TARE, 0.0f, false, &take, body, sizeof(body)));
}

TEST_CASE("test_gate_closed_refuses_and_close_reports_running", TAG)
{
    prov_gate_t g;
    char body[64];
    prov_pending_t take;
    prov_gate_init(&g);
    TEST_ASSERT_FALSE(prov_gate_close(&g));
    TEST_ASSERT_EQUAL(503, prov_gate_submit(&g, PJK_RESET, 0.0f, true, &take, body, sizeof(body)));
    TEST_ASSERT_NOT_NULL(strstr(body, "restarting"));
    prov_gate_init(&g);
    TEST_ASSERT_EQUAL(202, prov_gate_submit(&g, PJK_VERIFY, 1.0f, false, &take, body, sizeof(body)));
    TEST_ASSERT_TRUE(prov_gate_close(&g));
    TEST_ASSERT_EQUAL(503, prov_gate_submit(&g, PJK_TARE, 0.0f, false, &take, body, sizeof(body)));
    prov_job_finish(&g.job, PJ_DONE, "ok");
    TEST_ASSERT_FALSE(prov_gate_close(&g));
    TEST_ASSERT_EQUAL(503, prov_gate_submit(&g, PJK_TARE, 0.0f, false, &take, body, sizeof(body)));
}

TEST_CASE("test_gate_confirm_needs_matching_pending", TAG)
{
    prov_gate_t g;
    char body[64];
    prov_pending_t take;
    prov_gate_init(&g);
    TEST_ASSERT_EQUAL(400, prov_gate_submit(&g, PJK_CALIBRATE, 1.5f, true, &take, body, sizeof(body)));
    TEST_ASSERT_NOT_NULL(strstr(body, "nothing to confirm"));
    TEST_ASSERT_FALSE(g.job.running);
    g.pending.set = true;
    g.pending.reason = PCR_SANITY;
    g.pending.kg = 1.5f;
    g.pending.counts = 1000.0f;
    TEST_ASSERT_EQUAL(400, prov_gate_submit(&g, PJK_CALIBRATE, 2.0f, true, &take, body, sizeof(body)));
    TEST_ASSERT_TRUE(g.pending.set);
    TEST_ASSERT_EQUAL(202, prov_gate_submit(&g, PJK_CALIBRATE, 1.50005f, true, &take, body, sizeof(body)));
    TEST_ASSERT_TRUE(take.set);
    TEST_ASSERT_EQUAL(PCR_SANITY, take.reason);
    TEST_ASSERT_FALSE(g.pending.set);
    prov_job_finish(&g.job, PJ_DONE, "ok");
    TEST_ASSERT_EQUAL(400, prov_gate_submit(&g, PJK_CALIBRATE, 1.5f, true, &take, body, sizeof(body)));
    g.pending.set = true;
    g.pending.kg = 1.5f;
    TEST_ASSERT_EQUAL(202, prov_gate_submit(&g, PJK_TARE, 0.0f, false, &take, body, sizeof(body)));
    TEST_ASSERT_FALSE(g.pending.set);
}

TEST_CASE("test_csrf_header_helper_exact_value_only", TAG)
{
    TEST_ASSERT_TRUE(prov_csrf_header_ok("1"));
    const char *bad[] = {"", "0", "11", "1 ", " 1", "true", "1234", "12345678", "yes"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        TEST_ASSERT_FALSE_MESSAGE(prov_csrf_header_ok(bad[i]), bad[i]);
    }
    TEST_ASSERT_FALSE(prov_csrf_header_ok(NULL));
}

TEST_CASE("test_every_job_kind_has_a_guarded_post_route", TAG)
{
    const prov_job_kind_t kinds[] = {PJK_TARE, PJK_CALIBRATE, PJK_VERIFY, PJK_RESTORE, PJK_RESET};
    TEST_ASSERT_EQUAL(sizeof(kinds) / sizeof(kinds[0]), prov_post_route_count());
    for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
        int found = 0;
        for (size_t i = 0; i < prov_post_route_count(); i++) {
            if (PROV_POST_ROUTES[i].kind == kinds[k]) {
                found++;
                TEST_ASSERT_EQUAL_INT(0, strncmp(PROV_POST_ROUTES[i].path, "/api/", 5));
            }
        }
        TEST_ASSERT_EQUAL(1, found);
    }
}

typedef enum { VM_GOOD, VM_STUCK, VM_NO_SENSOR, VM_ZERO_STUCK, VM_CREEP_REZERO } verify_mode_t;

typedef struct {
    int locks;
    int unlocks;
    bool locked;
    int applies;
    int restores;
    int copies;
    int bump_seq_on_copy;
    bool force_seq_mismatch;
    esp_err_t restore_result;
    bool not_zeroed;
    int zero_change_at;
    int tares;
    esp_err_t tare_result;
    esp_err_t apply_result;
    int fail_after;
    int reads;
    uint32_t t;
    uint32_t dt;
    int32_t zero;
    double level;
    double ramp_per_read;
    double amp;
    uint32_t lcg;
    cal_t cal;
    cal_t applied;
    bool have_prev;
    cal_t prev;
    verify_mode_t vmode;
    float vplaced[PROV_VERIFY_CYCLES];
    float vzero[PROV_VERIFY_CYCLES];
    prov_report_t last;
    int reports;
    float max_progress;
    bool saw_remove;
    bool saw_place;
} fake_t;

static double fake_noise(fake_t *f)
{
    f->lcg = f->lcg * 1664525u + 1013904223u;
    return (2.0 * ((double)(f->lcg >> 8) / 16777216.0) - 1.0) * f->amp;
}

static void f_lock(void *c, bool on)
{
    fake_t *f = c;
    if (on) {
        f->locks++;
    } else {
        f->unlocks++;
    }
    f->locked = on;
}

static esp_err_t f_read(void *c, uint32_t timeout, double *raw)
{
    fake_t *f = c;
    TEST_ASSERT_TRUE_MESSAGE(f->locked, "read_raw outside the lock");
    f->reads++;
    if (f->zero_change_at > 0 && f->reads == f->zero_change_at) {
        f->zero += 7;
    }
    if (f->fail_after >= 0 && f->reads > f->fail_after) {
        f->t += timeout;
        return ESP_ERR_TIMEOUT;
    }
    f->t += f->dt;
    f->level += f->ramp_per_read;
    *raw = (double)f->zero + f->level + fake_noise(f);
    return ESP_OK;
}

static bool f_zero_state(void *c, int32_t *z)
{
    fake_t *f = c;
    *z = f->zero;
    return !f->not_zeroed;
}

static uint32_t f_now(void *c)
{
    return ((fake_t *)c)->t;
}

static esp_err_t f_cal_copy(void *c, cal_t *out)
{
    fake_t *f = c;
    f->copies++;
    *out = f->cal;
    if (f->bump_seq_on_copy > 0 && f->copies == f->bump_seq_on_copy) {
        out->seq += 1;
    }
    return ESP_OK;
}

static esp_err_t f_apply(void *c, const cal_t *n)
{
    fake_t *f = c;
    f->applies++;
    if (f->apply_result != ESP_OK) {
        return f->apply_result;
    }
    f->applied = *n;
    f->cal = *n;
    return ESP_OK;
}

static esp_err_t f_apply_if_seq(void *c, const cal_t *n, uint32_t seq)
{
    fake_t *f = c;
    if (f->force_seq_mismatch || f->cal.seq != seq) {
        return ESP_ERR_INVALID_STATE;
    }
    return f_apply(c, n);
}

static esp_err_t f_restore(void *c)
{
    fake_t *f = c;
    f->restores++;
    if (f->restore_result != ESP_OK) {
        return f->restore_result;
    }
    if (!f->have_prev) {
        return ESP_ERR_NOT_FOUND;
    }
    f->cal = f->prev;
    return ESP_OK;
}

static esp_err_t f_tare(void *c)
{
    fake_t *f = c;
    f->tares++;
    return f->tare_result;
}

static bool f_latest(void *c, scale_reading_t *r)
{
    fake_t *f = c;
    if (f->vmode == VM_NO_SENSOR) {
        return false;
    }
    r->status = ST_OK;
    r->null_weight = false;
    r->mean_net_counts = 0.0f;
    if (f->vmode == VM_ZERO_STUCK) {
        r->kg = f->vzero[0];
        r->stable = true;
        return true;
    }
    if (f->vmode == VM_STUCK) {
        r->kg = f->vplaced[0];
        r->stable = true;
        return true;
    }
    uint32_t cycle = f->t / VERIFY_PERIOD_MS;
    uint32_t ph = f->t % VERIFY_PERIOD_MS;
    if (cycle >= PROV_VERIFY_CYCLES) {
        cycle = PROV_VERIFY_CYCLES - 1;
        ph = VERIFY_PERIOD_MS - 1;
    }
    if (ph < 1000) {
        r->kg = cycle == 0 ? f->vplaced[0] : f->vplaced[cycle - 1];
        r->stable = true;
    } else if (ph < 1500) {
        r->kg = 0.5f;
        r->stable = false;
    } else if (ph < VERIFY_ZERO_END_MS) {
        r->kg = f->vzero[cycle];
        r->stable = true;
        if (f->vmode == VM_CREEP_REZERO) {
            if (ph >= 6500 && ph < 7000) {
                r->kg = 0.0f;
                r->stable = false;
                r->status = ST_UNSTABLE;
                r->null_weight = true;
            } else if (ph >= 7000) {
                r->kg = 0.001f;
            }
        }
    } else if (ph < VERIFY_PLACE_START_MS) {
        r->kg = 0.5f;
        r->stable = false;
    } else {
        r->kg = f->vplaced[cycle];
        r->stable = true;
    }
    return true;
}

static void f_delay(void *c, uint32_t ms)
{
    ((fake_t *)c)->t += ms;
}

static void f_report(void *c, const prov_report_t *r)
{
    fake_t *f = c;
    f->last = *r;
    f->reports++;
    TEST_ASSERT_TRUE(r->progress >= 0.0f && r->progress <= 1.0f);
    if (r->progress > f->max_progress) {
        f->max_progress = r->progress;
    }
    if (r->state == PJ_REMOVE) {
        f->saw_remove = true;
    }
    if (r->state == PJ_PLACE) {
        f->saw_place = true;
    }
}

static prov_ops_t make_ops(fake_t *f)
{
    prov_ops_t o = {
        .ctx = f,
        .lock = f_lock,
        .read_raw = f_read,
        .zero_state = f_zero_state,
        .now_ms = f_now,
        .cal_copy = f_cal_copy,
        .apply = f_apply,
        .apply_if_seq = f_apply_if_seq,
        .restore_previous = f_restore,
        .tare = f_tare,
        .latest = f_latest,
        .delay_ms = f_delay,
        .report = f_report,
    };
    return o;
}

static void fake_init(fake_t *f)
{
    memset(f, 0, sizeof(*f));
    cal_init_default(&f->cal);
    f->dt = 50;
    f->zero = 5000;
    f->level = 100000.0;
    f->amp = 10.0;
    f->lcg = 12345;
    f->fail_after = -1;
    for (int i = 0; i < PROV_VERIFY_CYCLES; i++) {
        f->vplaced[i] = 1.0f;
        f->vzero[i] = 0.001f;
    }
}

static uint8_t s_blob[CAL_BLOB_SIZE];

static prov_flow_work_t *work(void)
{
    static prov_flow_work_t w;
    return &w;
}

static void add_point(cal_t *c, float kg, float counts)
{
    cal_test_t t = {.counts = counts, .sd = 20.0f, .n = 30, .seq = 0};
    TEST_ASSERT_EQUAL(CAL_OK, cal_add_test(c, kg, t, false));
}

static void assert_lock_balanced(const fake_t *f)
{
    TEST_ASSERT_EQUAL(f->locks, f->unlocks);
    TEST_ASSERT_FALSE(f->locked);
}

TEST_CASE("test_calibrate_happy_path_applies_once_and_computes_quality", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_DONE, out.state);
    TEST_ASSERT_EQUAL(1, f.applies);
    TEST_ASSERT_EQUAL(1, f.locks);
    assert_lock_balanced(&f);
    TEST_ASSERT_EQUAL_UINT8(1, f.applied.npoints);
    TEST_ASSERT_FLOAT_WITHIN(0.0005f, 0.5f, f.applied.points[0].kg);
    TEST_ASSERT_FLOAT_WITHIN(40.0f, 100000.0f, f.applied.points[0].tests[0].counts);
    TEST_ASSERT_TRUE(cal_blob_encode(&f.applied, s_blob, sizeof(s_blob)) > 0);
    TEST_ASSERT_TRUE(out.cal_changed);
    TEST_ASSERT_TRUE(out.have_quality);
    TEST_ASSERT_TRUE(out.suggest_kg > 0.0f);
    TEST_ASSERT_TRUE(f.applied.noise_counts > 0.0f);
    TEST_ASSERT_TRUE(f.applied.settle_ms_p90 > 0.0f);
    TEST_ASSERT_TRUE(f.max_progress > 0.9f);
    TEST_ASSERT_EQUAL_UINT8(1, work()->cal.npoints);
}

TEST_CASE("test_sanity_confirm_required_returns_needs_confirm_json", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    add_point(&f.cal, 1.0f, 210000.0f);
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 1.0f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_NEEDS_CONFIRM, out.state);
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "1.000"));
    prov_weight_view_t v = {.have_reading = true, .status = ST_PAUSED, .null_weight = true, .state = out.state, .progress = 1.0f, .msg = out.msg};
    char json[512];
    TEST_ASSERT_TRUE(prov_json_weight(json, sizeof(json), &v) > 0);
    TEST_ASSERT_NOT_NULL(strstr(json, "\"state\":\"needs_confirm\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"kg\":null"));
}

TEST_CASE("test_confirm_path_saves_after_needs_confirm", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    add_point(&f.cal, 1.0f, 210000.0f);
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 1.0f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_NEEDS_CONFIRM, out.state);
    TEST_ASSERT_EQUAL(0, f.applies);
    TEST_ASSERT_TRUE(out.pending.set);
    TEST_ASSERT_EQUAL(PCR_SANITY, out.pending.reason);
    prov_pending_t pend = out.pending;
    f.t = 0;
    prov_flow_calibrate(&ops, work(), 1.0f, &pend, &out);
    TEST_ASSERT_EQUAL(PJ_DONE, out.state);
    TEST_ASSERT_EQUAL(1, f.applies);
    TEST_ASSERT_EQUAL_UINT8(1, f.applied.npoints);
    TEST_ASSERT_EQUAL_UINT8(2, f.applied.points[0].ntests);
    TEST_ASSERT_EQUAL(f.locks, f.unlocks);
}

TEST_CASE("test_sensor_loss_during_session_saves_nothing", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.fail_after = 12;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "sensor not responding"));
    TEST_ASSERT_EQUAL(0, f.applies);
    TEST_ASSERT_FALSE(out.cal_changed);
    assert_lock_balanced(&f);
    TEST_ASSERT_EQUAL_UINT8(0, f.cal.npoints);
}

TEST_CASE("test_sensor_dead_from_start_saves_nothing", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.fail_after = 0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
}

TEST_CASE("test_creep_stream_fails_and_never_applies", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.ramp_per_read = 1200.0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "creeping"));
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
}

TEST_CASE("test_noisy_stream_fails_and_never_applies", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    add_point(&f.cal, 1.0f, 20000.0f);
    f.cal.noise_counts = 2200.0f;
    f.level = 40000.0;
    f.amp = 5000.0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 2.0f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "too noisy"));
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
}

TEST_CASE("test_target_se_and_factor_come_from_typed_mass_not_stored_factor", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    /* stored default factor says 109300 counts are 10 kg, the typed 1 kg says otherwise: the old stored-factor
     * target would be about 22 counts and need ~17 s of samples, the typed-mass target is about 218 */
    f.cal.default_factor = 10.0f / 109300.0f;
    f.level = 109300.0;
    f.amp = 700.0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 1.0f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_DONE, out.state);
    TEST_ASSERT_EQUAL(1, f.applies);
    const cal_test_t *t = &f.applied.points[0].tests[0];
    TEST_ASSERT_TRUE(t->n < 150);
    TEST_ASSERT_TRUE(t->sd / sqrtf((float)t->n) <= 218.0f);
    TEST_ASSERT_FLOAT_WITHIN(500.0f, 109300.0f, t->counts);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, 1.0f, cal_counts_to_kg(&f.applied, t->counts));
}

TEST_CASE("test_small_weight_fails_and_never_applies", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.level = 100.0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "too small"));
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
}

TEST_CASE("test_apply_failure_installs_nothing_and_reports", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.apply_result = ESP_FAIL;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_EQUAL(1, f.applies);
    TEST_ASSERT_FALSE(out.cal_changed);
    TEST_ASSERT_EQUAL_UINT8(0, f.cal.npoints);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "ESP_FAIL"));
    assert_lock_balanced(&f);
}

TEST_CASE("test_calibrate_order_error_reports_fail", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    add_point(&f.cal, 1.0f, 100000.0f);
    prov_ops_t ops = make_ops(&f);
    f.level = 150000.0;
    prov_pending_t pend = {.set = true, .reason = PCR_SANITY, .kg = 0.5f, .counts = 150000.0f};
    prov_flow_calibrate(&ops, work(), 0.5f, &pend, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
}

TEST_CASE("test_tare_flow_maps_results", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    prov_ops_t ops = make_ops(&f);
    f.tare_result = ESP_OK;
    prov_flow_tare(&ops, &out);
    TEST_ASSERT_EQUAL(PJ_DONE, out.state);
    f.tare_result = ESP_ERR_INVALID_RESPONSE;
    prov_flow_tare(&ops, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "noisy"));
    f.tare_result = ESP_ERR_TIMEOUT;
    prov_flow_tare(&ops, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "sensor"));
    TEST_ASSERT_EQUAL(3, f.tares);
}

TEST_CASE("test_restore_is_one_atomic_op_and_maps_errors", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    prov_ops_t ops = make_ops(&f);
    prov_flow_restore(&ops, work(), &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "no previous"));
    f.restore_result = ESP_ERR_INVALID_STATE;
    prov_flow_restore(&ops, work(), &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "storage error"));
    f.restore_result = ESP_OK;
    f.have_prev = true;
    cal_init_default(&f.prev);
    add_point(&f.prev, 1.0f, 200000.0f);
    prov_flow_restore(&ops, work(), &out);
    TEST_ASSERT_EQUAL(PJ_DONE, out.state);
    TEST_ASSERT_EQUAL(3, f.restores);
    TEST_ASSERT_EQUAL(0, f.applies);
    TEST_ASSERT_EQUAL_UINT8(1, f.cal.npoints);
    TEST_ASSERT_TRUE(out.cal_changed);
}

TEST_CASE("test_reset_requires_confirm", TAG)
{
    fake_t f;
    prov_outcome_t out;
    char err[64];
    float kg;
    bool confirm;
    TEST_ASSERT_FALSE(prov_validate_request(PJK_RESET, "confirm=0", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_FALSE(prov_validate_request(PJK_RESET, "", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_FALSE(prov_validate_request(PJK_RESET, NULL, &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_TRUE(prov_validate_request(PJK_RESET, "confirm=1", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_TRUE(confirm);
    fake_init(&f);
    add_point(&f.cal, 1.0f, 200000.0f);
    prov_ops_t ops = make_ops(&f);
    prov_flow_reset(&ops, work(), false, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_EQUAL(0, f.applies);
    prov_flow_reset(&ops, work(), true, &out);
    TEST_ASSERT_EQUAL(PJ_DONE, out.state);
    TEST_ASSERT_EQUAL(1, f.applies);
    TEST_ASSERT_EQUAL_UINT8(0, f.applied.npoints);
}

TEST_CASE("test_validate_request_calibrate_and_verify", TAG)
{
    char err[64];
    float kg = 0;
    bool confirm = true;
    TEST_ASSERT_TRUE(prov_validate_request(PJK_CALIBRATE, "kg=1%2C5&confirm=0", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, kg);
    TEST_ASSERT_FALSE(confirm);
    TEST_ASSERT_TRUE(prov_validate_request(PJK_CALIBRATE, "kg=2&confirm=1", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_TRUE(confirm);
    TEST_ASSERT_FALSE(prov_validate_request(PJK_CALIBRATE, "kg=1000", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_TRUE(strlen(err) > 5);
    TEST_ASSERT_FALSE(prov_validate_request(PJK_CALIBRATE, "confirm=1", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_FALSE(prov_validate_request(PJK_VERIFY, "kg=abc", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_TRUE(prov_validate_request(PJK_VERIFY, "kg=0.5", &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_TRUE(prov_validate_request(PJK_TARE, NULL, &kg, &confirm, err, sizeof(err)));
    TEST_ASSERT_TRUE(prov_validate_request(PJK_RESTORE, "", &kg, &confirm, err, sizeof(err)));
}

TEST_CASE("test_verify_flow_reports_pass_spread_and_zero_return", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.vplaced[0] = 1.000f;
    f.vplaced[1] = 1.002f;
    f.vplaced[2] = 0.999f;
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL_MESSAGE(PJ_DONE, out.state, out.msg);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "pass"));
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "spread 3.0 g"));
    TEST_ASSERT_TRUE(f.saw_remove);
    TEST_ASSERT_TRUE(f.saw_place);
    TEST_ASSERT_EQUAL(0, f.locks);
}

TEST_CASE("test_verify_flow_names_zero_creep", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    for (int i = 0; i < PROV_VERIFY_CYCLES; i++) {
        f.vzero[i] = 0.040f;
    }
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "zero creep"));
}

TEST_CASE("test_verify_flow_names_mechanical_bind_on_spread", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.vplaced[0] = 1.000f;
    f.vplaced[1] = 1.040f;
    f.vplaced[2] = 0.990f;
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "mechanical bind"));
}

TEST_CASE("test_verify_flow_times_out_when_weight_never_removed", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.vmode = VM_STUCK;
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "timed out"));
}

TEST_CASE("test_verify_flow_reports_sensor_timeout", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.vmode = VM_NO_SENSOR;
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "sensor"));
}

TEST_CASE("test_json_weight_null_unless_ok_and_bounded", TAG)
{
    char buf[400];
    prov_weight_view_t v = {.have_reading = true, .status = ST_OK, .null_weight = false, .kg = 1.2341f, .stable = true, .noise_g = 0.25f,
                            .state = PJ_IDLE, .progress = 0.0f, .msg = ""};
    TEST_ASSERT_TRUE(prov_json_weight(buf, sizeof(buf), &v) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"kg\":1.234"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"status\":\"ok\""));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"stable\":true"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"live\":null"));
    v.status = ST_UNSTABLE;
    prov_json_weight(buf, sizeof(buf), &v);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"kg\":null"));
    v.status = ST_OK;
    v.null_weight = true;
    prov_json_weight(buf, sizeof(buf), &v);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"kg\":null"));
    v.null_weight = false;
    v.kg = NAN;
    prov_json_weight(buf, sizeof(buf), &v);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"kg\":null"));
    v.have_reading = false;
    v.kg = 1.0f;
    prov_json_weight(buf, sizeof(buf), &v);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"kg\":null"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "sensor_error"));
    v.have_reading = true;
    v.state = PJ_SETTLING;
    v.live_valid = true;
    v.live_kg = 0.75f;
    v.status = ST_PAUSED;
    v.progress = 7.0f;
    prov_json_weight(buf, sizeof(buf), &v);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"live\":0.750"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"progress\":1.000"));
    v.progress = -3.0f;
    prov_json_weight(buf, sizeof(buf), &v);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"progress\":0.000"));
}

TEST_CASE("test_json_weight_escapes_message_and_never_overflows", TAG)
{
    prov_weight_view_t v = {.have_reading = true, .status = ST_OK, .kg = 1.0f, .stable = true, .state = PJ_FAIL, .progress = 0.5f,
                            .msg = "a\"b<script>\\"};
    char buf[400];
    TEST_ASSERT_TRUE(prov_json_weight(buf, sizeof(buf), &v) > 0);
    TEST_ASSERT_NULL(strstr(buf, "<script>"));
    TEST_ASSERT_NULL(strstr(buf, "a\"b"));
    for (size_t cap = 0; cap < 160; cap++) {
        uint8_t raw[200];
        memset(raw, CANARY, sizeof(raw));
        char *p = (char *)raw;
        size_t n = prov_json_weight(p, cap, &v);
        for (size_t i = cap; i < sizeof(raw); i++) {
            TEST_ASSERT_EQUAL_UINT8(CANARY, raw[i]);
        }
        if (cap > 0) {
            TEST_ASSERT_TRUE(n < cap);
            TEST_ASSERT_EQUAL(n, strlen(p));
        }
    }
}

TEST_CASE("test_json_cal_table_and_bounds", TAG)
{
    cal_t c;
    cal_init_default(&c);
    char buf[1536];
    cal_quality_t q;
    cal_quality(&c, &q);
    TEST_ASSERT_TRUE(prov_json_cal(buf, sizeof(buf), &c, &q, 1.0f, 0.0f) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"npoints\":0"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"grade\":\"none\""));
    c.imported_unverified = 1;
    for (int i = 0; i < CAL_MAX_POINTS; i++) {
        add_point(&c, 0.5f * (float)(i + 1), 100000.0f * (float)(i + 1));
    }
    cal_quality(&c, &q);
    size_t n = prov_json_cal(buf, sizeof(buf), &c, &q, 0.0f, 12.0f);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"npoints\":8"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"full\":true"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"suggest_kg\":null"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"grade\":\"pass\""));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"imported_unverified\":false"));
    for (size_t cap = 0; cap < n; cap += 37) {
        uint8_t raw[1600];
        memset(raw, CANARY, sizeof(raw));
        size_t r = prov_json_cal((char *)raw, cap, &c, &q, 0.0f, 12.0f);
        TEST_ASSERT_EQUAL(0, r);
        for (size_t i = (cap ? 1 : 0); i < sizeof(raw); i++) {
            if (i >= cap) {
                TEST_ASSERT_EQUAL_UINT8(CANARY, raw[i]);
            }
        }
    }
}

TEST_CASE("test_json_cal_imported_flag_and_suggestion", TAG)
{
    cal_t c;
    cal_init_default(&c);
    c.imported_unverified = 1;
    char buf[1536];
    TEST_ASSERT_TRUE(prov_json_cal(buf, sizeof(buf), &c, NULL, 1.0f, 30.0f) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"imported_unverified\":true"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"suggest_kg\":1.000"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"full\":false"));
    TEST_ASSERT_TRUE(prov_cal_noise_g(&c, 30.0f) > 0.0f);
}

TEST_CASE("test_json_error_and_job_progress_bounds", TAG)
{
    char buf[96];
    TEST_ASSERT_TRUE(prov_json_error(buf, sizeof(buf), "bad \"kg\"") > 0);
    TEST_ASSERT_NULL(strstr(buf, "\"kg\"\""));
    TEST_ASSERT_EQUAL(0, prov_json_started(buf, 4));
    prov_job_t j;
    prov_job_init(&j);
    prov_job_set(&j, PJ_SETTLING, 5.0f, "x", false, 0);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, j.progress);
    prov_job_set(&j, PJ_SETTLING, -1.0f, "x", false, 0);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, j.progress);
    prov_job_set(&j, PJ_SETTLING, NAN, "x", false, 0);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, j.progress);
}

TEST_CASE("test_calibrate_refuses_when_not_zeroed", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.not_zeroed = true;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "tare first"));
    TEST_ASSERT_EQUAL(0, f.applies);
    TEST_ASSERT_EQUAL(0, f.reads);
    assert_lock_balanced(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "tare first"));
}

TEST_CASE("test_zero_changed_during_session_fails", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.zero_change_at = 5;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "zero changed"));
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
}

static void make_outlier_cal(fake_t *f)
{
    add_point(&f->cal, 1.0f, 100000.0f);
    add_point(&f->cal, 1.0f, 100000.0f);
    add_point(&f->cal, 1.0f, 100000.0f);
}

TEST_CASE("test_outlier_needs_confirm_then_saves_once", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    make_outlier_cal(&f);
    f.level = 100500.0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 1.0f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_NEEDS_CONFIRM, out.state);
    TEST_ASSERT_EQUAL(PCR_OUTLIER, out.pending.reason);
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
    prov_pending_t pend = out.pending;
    f.t = 0;
    prov_flow_calibrate(&ops, work(), 1.0f, &pend, &out);
    TEST_ASSERT_EQUAL(PJ_DONE, out.state);
    TEST_ASSERT_EQUAL(1, f.applies);
    TEST_ASSERT_EQUAL_UINT8(4, f.applied.points[0].ntests);
}

TEST_CASE("test_sanity_confirm_then_outlier_asks_again", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    make_outlier_cal(&f);
    f.level = 130000.0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 1.0f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_NEEDS_CONFIRM, out.state);
    TEST_ASSERT_EQUAL(PCR_SANITY, out.pending.reason);
    prov_pending_t pend = out.pending;
    f.t = 0;
    prov_flow_calibrate(&ops, work(), 1.0f, &pend, &out);
    TEST_ASSERT_EQUAL(PJ_NEEDS_CONFIRM, out.state);
    TEST_ASSERT_EQUAL(PCR_OUTLIER, out.pending.reason);
    TEST_ASSERT_EQUAL(0, f.applies);
    pend = out.pending;
    f.t = 0;
    prov_flow_calibrate(&ops, work(), 1.0f, &pend, &out);
    TEST_ASSERT_EQUAL(PJ_DONE, out.state);
    TEST_ASSERT_EQUAL(1, f.applies);
    assert_lock_balanced(&f);
}

TEST_CASE("test_confirm_with_changed_reading_fails", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    add_point(&f.cal, 1.0f, 210000.0f);
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 1.0f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_NEEDS_CONFIRM, out.state);
    prov_pending_t pend = out.pending;
    f.t = 0;
    f.level = 150000.0;
    prov_flow_calibrate(&ops, work(), 1.0f, &pend, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "reading changed"));
    TEST_ASSERT_EQUAL(0, f.applies);
}

TEST_CASE("test_full_table_reports_fail", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    for (int i = 0; i < CAL_MAX_POINTS; i++) {
        add_point(&f.cal, 0.5f * (float)(i + 1), 100000.0f * (float)(i + 1));
    }
    f.level = 850000.0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 4.25f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "full"));
    TEST_ASSERT_EQUAL(0, f.applies);
    assert_lock_balanced(&f);
}

TEST_CASE("test_negative_polarity_first_point_and_second_point", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.level = -100000.0;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL_MESSAGE(PJ_DONE, out.state, out.msg);
    TEST_ASSERT_EQUAL_UINT8(1, f.applied.polarity_neg);
    TEST_ASSERT_FLOAT_WITHIN(60.0f, 100000.0f, f.applied.points[0].tests[0].counts);
    f.level = -200000.0;
    f.t = 0;
    prov_flow_calibrate(&ops, work(), 1.0f, NULL, &out);
    TEST_ASSERT_EQUAL_MESSAGE(PJ_DONE, out.state, out.msg);
    TEST_ASSERT_EQUAL_UINT8(2, f.applied.npoints);
    assert_lock_balanced(&f);
}

TEST_CASE("test_existing_cal_with_nan_learned_values", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.cal.noise_counts = NAN;
    f.cal.settle_ms_p90 = NAN;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL_MESSAGE(PJ_DONE, out.state, out.msg);
    TEST_ASSERT_TRUE(isfinite(f.applied.noise_counts));
    TEST_ASSERT_TRUE(isfinite(f.applied.settle_ms_p90));
    TEST_ASSERT_TRUE(cal_blob_encode(&f.applied, s_blob, sizeof(s_blob)) > 0);
}

TEST_CASE("test_calibration_changed_between_copies_fails_without_saving", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.bump_seq_on_copy = 2;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "calibration changed"));
    TEST_ASSERT_EQUAL(0, f.applies);
    TEST_ASSERT_FALSE(out.cal_changed);
    assert_lock_balanced(&f);
}

TEST_CASE("test_apply_if_seq_invalid_state_maps_to_changed_message", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.force_seq_mismatch = true;
    prov_ops_t ops = make_ops(&f);
    prov_flow_calibrate(&ops, work(), 0.5f, NULL, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "calibration changed"));
    TEST_ASSERT_EQUAL(0, f.applies);
    TEST_ASSERT_FALSE(out.cal_changed);
    TEST_ASSERT_EQUAL_UINT8(0, f.cal.npoints);
    assert_lock_balanced(&f);
}

TEST_CASE("test_verify_flow_names_zero_stuck_above_tolerance", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    for (int i = 0; i < PROV_VERIFY_CYCLES; i++) {
        f.vzero[i] = 0.300f;
    }
    f.vmode = VM_ZERO_STUCK;
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "zero did not return"));
}

TEST_CASE("test_verify_flow_judges_accuracy", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    for (int i = 0; i < PROV_VERIFY_CYCLES; i++) {
        f.vplaced[i] = 1.050f;
    }
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "accuracy off"));
}

TEST_CASE("test_json_cal_worst_case_fits_endpoint_buffer", TAG)
{
    cal_t c;
    cal_init_default(&c);
    c.imported_unverified = 1;
    c.noise_counts = 9999999.0f;
    for (int i = 0; i < CAL_MAX_POINTS; i++) {
        cal_point_t *p = &c.points[i];
        p->kg = 10.0f - 0.001f * (float)(CAL_MAX_POINTS - i);
        p->ntests = CAL_TESTS_PER_POINT;
        for (int j = 0; j < CAL_TESTS_PER_POINT; j++) {
            p->tests[j].counts = 16000000.0f + (float)i;
            p->tests[j].sd = 9999999.0f;
            p->tests[j].n = 1;
        }
    }
    c.npoints = CAL_MAX_POINTS;
    cal_quality_t q;
    memset(&q, 0, sizeof(q));
    for (int i = 0; i < CAL_MAX_POINTS; i++) {
        q.residual_g[i] = -99999.99f;
        q.uncertainty_g[i] = 99999.99f;
    }
    q.grade = CAL_Q_FAIL;
    char buf[PROV_CAL_JSON_MAX];
    size_t n = prov_json_cal(buf, sizeof(buf), &c, &q, 0.0f, 9999999.0f);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(n < PROV_CAL_JSON_MAX - 200);
}

TEST_CASE("test_json_weight_pending_kg_only_when_needs_confirm", TAG)
{
    char buf[480];
    prov_weight_view_t v = {.have_reading = true, .status = ST_PAUSED, .null_weight = true, .state = PJ_NEEDS_CONFIRM, .msg = "x",
                            .pending_valid = true, .pending_kg = 1.5f};
    TEST_ASSERT_TRUE(prov_json_weight(buf, sizeof(buf), &v) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"pending_kg\":1.5000"));
    v.state = PJ_DONE;
    prov_json_weight(buf, sizeof(buf), &v);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"pending_kg\":null"));
}

TEST_CASE("test_json_cal_source_field", TAG)
{
    cal_t c;
    cal_init_default(&c);
    char buf[1536];
    TEST_ASSERT_TRUE(prov_json_cal(buf, sizeof(buf), &c, NULL, 1.0f, 30.0f) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"source\":\"default\""));
    c.imported_unverified = 1;
    TEST_ASSERT_TRUE(prov_json_cal(buf, sizeof(buf), &c, NULL, 1.0f, 30.0f) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"source\":\"imported\""));
    c.imported_unverified = 0;
    add_point(&c, 1.0f, 200000.0f);
    TEST_ASSERT_TRUE(prov_json_cal(buf, sizeof(buf), &c, NULL, 1.0f, 30.0f) > 0);
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"source\":\"calibrated\""));
}

TEST_CASE("test_verify_flow_waits_for_core_rezero_of_creep", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.vmode = VM_CREEP_REZERO;
    for (int i = 0; i < PROV_VERIFY_CYCLES; i++) {
        f.vzero[i] = 0.020f;
    }
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL_MESSAGE(PJ_DONE, out.state, out.msg);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "pass"));
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "mean zero return 1.0 g"));
}

TEST_CASE("test_verify_flow_zero_wait_constant_matches_core_rezero_time", TAG)
{
    scale_cfg_t cfg;
    scale_cfg_default(&cfg);
    TEST_ASSERT_EQUAL_UINT32(cfg.zero_return_ms, PROV_VERIFY_ZERO_RETURN_MS);
    TEST_ASSERT_EQUAL_UINT32(8000u, PROV_VERIFY_ZERO_WAIT_MS);
    TEST_ASSERT_TRUE(PROV_VERIFY_ZERO_WAIT_MS >= cfg.zero_return_ms + PROV_VERIFY_HOLD_MS);
}

TEST_CASE("test_verify_flow_never_returning_zero_names_the_stuck_value", TAG)
{
    fake_t f;
    prov_outcome_t out;
    fake_init(&f);
    f.vmode = VM_ZERO_STUCK;
    for (int i = 0; i < PROV_VERIFY_CYCLES; i++) {
        f.vzero[i] = 0.150f;
    }
    prov_ops_t ops = make_ops(&f);
    prov_flow_verify(&ops, 1.0f, &out);
    TEST_ASSERT_EQUAL(PJ_FAIL, out.state);
    TEST_ASSERT_NOT_NULL(strstr(out.msg, "zero did not return to 0 (stayed at 150 g)"));
}

TEST_CASE("test_learned_noise_growth_is_capped_per_session", TAG)
{
    TEST_ASSERT_EQUAL_FLOAT(30.0f, prov_flow_learned_noise(0.0f, 30.0f));
    TEST_ASSERT_EQUAL_FLOAT(30.0f, prov_flow_learned_noise(NAN, 30.0f));
    TEST_ASSERT_EQUAL_FLOAT(12.5f, prov_flow_learned_noise(10.0f, 100.0f));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 10.6f, prov_flow_learned_noise(10.0f, 12.0f));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 7.3f, prov_flow_learned_noise(10.0f, 1.0f));
    TEST_ASSERT_EQUAL_FLOAT(10.0f, prov_flow_learned_noise(10.0f, 0.2f));
    TEST_ASSERT_EQUAL_FLOAT(10.0f, prov_flow_learned_noise(10.0f, NAN));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, prov_flow_learned_noise(NAN, NAN));
    float n = 10.0f;
    for (int i = 0; i < 5; i++) {
        float next = prov_flow_learned_noise(n, 1000.0f);
        TEST_ASSERT_TRUE(next <= 1.25f * n + 1e-4f);
        n = next;
    }
}

TEST_CASE("test_close_retry_decision", TAG)
{
    TEST_ASSERT_TRUE(prov_close_should_retry(false, 0, PROV_JOB_POSTPONE_MAX_MS));
    TEST_ASSERT_TRUE(prov_close_should_retry(false, PROV_JOB_POSTPONE_MAX_MS - 1, PROV_JOB_POSTPONE_MAX_MS));
    TEST_ASSERT_FALSE(prov_close_should_retry(false, PROV_JOB_POSTPONE_MAX_MS, PROV_JOB_POSTPONE_MAX_MS));
    TEST_ASSERT_FALSE(prov_close_should_retry(true, 0, PROV_JOB_POSTPONE_MAX_MS));
    TEST_ASSERT_FALSE(prov_close_should_retry(true, 5000, PROV_JOB_POSTPONE_MAX_MS));
}
