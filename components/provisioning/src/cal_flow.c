#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_err.h"
#include "prov_cal.h"

#define DEFAULT_NOISE_COUNTS 50.0f
/* a tenth of the 50 g tolerance: with the 128 sample buffer a 2 g target is unreachable once the jitter is about 25 g sigma */
#define TARGET_SE_G (CALS_TOLERANCE_G / 10.0f)
#define TARGET_SE_NOISE_FRACTION 0.1f
#define TARGET_SE_NET_FRACTION 0.01f
#define MIN_TARGET_SE_COUNTS 1.0f
#define SETTLE_TIMEOUT_MS 30000u
#define MEASURE_TIMEOUT_MS 20000u
#define MIN_NET_COUNTS 1000.0f
#define SENSOR_GAP_MS 2000u
#define READ_TIMEOUT_MS 500u
#define MAX_READ_ERRORS 4
#define DEADLINE_MARGIN_MS 3000u
#define LIVE_EMA_ALPHA 0.3
#define NOISE_KEEP 0.7f
#define SETTLE_UP 0.5f
#define SETTLE_DOWN 0.1f

#define VERIFY_POLL_MS 100u
#define VERIFY_HOLD_MS PROV_VERIFY_HOLD_MS
#define VERIFY_STEP_TIMEOUT_MS 60000u
#define VERIFY_ZERO_WAIT_KG 0.100f
#define VERIFY_ZERO_LIMIT_G 10.0f
#define VERIFY_SPREAD_MIN_G 10.0f
#define VERIFY_SPREAD_FRACTION 0.01f
#define VERIFY_PLACE_FRACTION 0.5f

static void set_msg(prov_outcome_t *o, prov_job_state_t st, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void set_msg(prov_outcome_t *o, prov_job_state_t st, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(o->msg, sizeof(o->msg), fmt, ap);
    va_end(ap);
    o->state = st;
}

static void out_init(prov_outcome_t *o)
{
    memset(o, 0, sizeof(*o));
    o->state = PJ_FAIL;
}

static void report(const prov_ops_t *ops, prov_job_state_t st, float progress, const char *msg, bool has_live, float live)
{
    if (!ops->report) {
        return;
    }
    prov_report_t r;
    memset(&r, 0, sizeof(r));
    r.state = st;
    r.progress = progress;
    r.has_live = has_live;
    r.live_kg = live;
    strncpy(r.msg, msg ? msg : "", sizeof(r.msg) - 1);
    ops->report(ops->ctx, &r);
}

static void finish_view(prov_flow_work_t *w, prov_outcome_t *out)
{
    out->cal_changed = true;
    out->have_quality = w->cal.npoints > 0;
    if (out->have_quality) {
        cal_quality(&w->cal, &out->quality);
    }
    out->suggest_kg = w->cal.npoints < CAL_MAX_POINTS ? cal_suggest_next_kg(&w->cal) : 0.0f;
}

float prov_flow_learned_noise(float old, float sd)
{
    if (!isfinite(sd) || sd < 0.5f) {
        return isfinite(old) ? old : 0.0f;
    }
    if (!isfinite(old) || old <= 0.0f) {
        return sd;
    }
    float n = NOISE_KEEP * old + (1.0f - NOISE_KEEP) * sd;
    float cap = PROV_NOISE_MAX_GROWTH * old;
    return n > cap ? cap : n;
}

static float learned_settle(float old, uint32_t settle_ms)
{
    float s = (float)settle_ms;
    if (!isfinite(old) || old <= 0.0f) {
        return s;
    }
    return s > old ? old + SETTLE_UP * (s - old) : old - SETTLE_DOWN * (old - s);
}

static const char *session_fail_msg(cal_session_state_t st)
{
    switch (st) {
    case CALS_FAIL_CREEP:
        return "fail: still creeping, check the bin touches nothing";
    case CALS_FAIL_NOISY:
        return "fail: too noisy, check the cable and that the bin is still";
    case CALS_FAIL_SENSOR:
        return "fail: sensor not responding";
    case CALS_FAIL_SMALL:
        return "fail: weight too small, place the known weight first";
    default:
        return "fail: calibration did not complete";
    }
}

static prov_job_state_t job_state_of(cal_session_state_t st)
{
    return st == CALS_MEASURING ? PJ_MEASURING : PJ_SETTLING;
}

#define MSG_NOT_ZEROED "fail: tare first, the scale is not zeroed"
#define MSG_CAL_CHANGED "fail: calibration changed during the session, try again"

static void set_pending(prov_outcome_t *out, prov_pending_reason_t reason, float kg, float counts)
{
    out->pending.set = true;
    out->pending.reason = reason;
    out->pending.kg = kg;
    out->pending.counts = counts;
}

static void run_calibrate(const prov_ops_t *ops, prov_flow_work_t *w, float kg, const prov_pending_t *confirm, prov_outcome_t *out)
{
    int32_t zero = 0;
    if (!ops->zero_state(ops->ctx, &zero)) {
        set_msg(out, PJ_FAIL, MSG_NOT_ZEROED);
        return;
    }
    if (ops->cal_copy(ops->ctx, &w->cal) != ESP_OK) {
        set_msg(out, PJ_FAIL, "fail: calibration data not available");
        return;
    }
    uint32_t seq0 = w->cal.seq;
    report(ops, PJ_SETTLING, 0.0f, "reading the sensor", false, 0.0f);

    double raw = 0.0;
    if (ops->read_raw(ops->ctx, READ_TIMEOUT_MS, &raw) != ESP_OK) {
        set_msg(out, PJ_FAIL, "%s", session_fail_msg(CALS_FAIL_SENSOR));
        return;
    }
    double net0 = raw - (double)zero;
    float sign = 1.0f;
    if (w->cal.npoints > 0) {
        sign = w->cal.polarity_neg ? -1.0f : 1.0f;
    } else if (net0 < 0.0) {
        sign = -1.0f;
    }
    float noise = (isfinite(w->cal.noise_counts) && w->cal.noise_counts > 0.0f) ? w->cal.noise_counts : DEFAULT_NOISE_COUNTS;
    float per_count = w->cal.default_factor;
    if (fabs(net0) >= MIN_NET_COUNTS) {
        /* the known mass gives counts per kg directly, the stored factor may be wrong or the default */
        per_count = kg / (float)fabs(net0);
    }
    float target = per_count > 0.0f ? (TARGET_SE_G / 1000.0f) / per_count : 0.0f;
    if (fabs(net0) >= MIN_NET_COUNTS && target > TARGET_SE_NET_FRACTION * (float)fabs(net0)) {
        target = TARGET_SE_NET_FRACTION * (float)fabs(net0);
    }
    if (!isfinite(target) || target < TARGET_SE_NOISE_FRACTION * noise) {
        target = TARGET_SE_NOISE_FRACTION * noise;
    }
    if (target < MIN_TARGET_SE_COUNTS) {
        target = MIN_TARGET_SE_COUNTS;
    }
    cal_session_cfg_t cfg = {
        .noise_counts = noise,
        .settle_timeout_ms = SETTLE_TIMEOUT_MS,
        .measure_timeout_ms = MEASURE_TIMEOUT_MS,
        .target_se_counts = target,
        .min_net_counts = MIN_NET_COUNTS,
        .sensor_gap_ms = SENSOR_GAP_MS,
        .known_mass_g = kg * 1000.0f,
        .tolerance_g = CALS_TOLERANCE_G,
    };

    uint32_t t0 = ops->now_ms(ops->ctx);
    uint32_t deadline = SETTLE_TIMEOUT_MS + MEASURE_TIMEOUT_MS + DEADLINE_MARGIN_MS;
    cal_session_start(&w->sess, &cfg, t0);
    double ema = net0;
    cal_session_state_t st = cal_session_feed(&w->sess, (double)sign * net0, t0);
    int errors = 0;
    bool timed_out = false;
    while (st == CALS_SETTLING || st == CALS_MEASURING) {
        double r = 0.0;
        esp_err_t e = ops->read_raw(ops->ctx, READ_TIMEOUT_MS, &r);
        uint32_t now = ops->now_ms(ops->ctx);
        if (e != ESP_OK) {
            errors++;
            st = cal_session_tick(&w->sess, now);
            if (errors >= MAX_READ_ERRORS && (st == CALS_SETTLING || st == CALS_MEASURING)) {
                st = CALS_FAIL_SENSOR;
            }
        } else {
            errors = 0;
            double net = r - (double)zero;
            ema += LIVE_EMA_ALPHA * (net - ema);
            st = cal_session_feed(&w->sess, (double)sign * net, now);
            report(ops, job_state_of(st), cal_session_progress(&w->sess), st == CALS_MEASURING ? "measuring" : "waiting for the reading to settle",
                   true, cal_counts_to_kg(&w->cal, (float)ema));
        }
        if ((st == CALS_SETTLING || st == CALS_MEASURING) && (uint32_t)(now - t0) > deadline) {
            timed_out = true;
            break;
        }
    }
    if (timed_out) {
        set_msg(out, PJ_FAIL, "fail: timed out, check the sensor and that the bin is still");
        return;
    }
    if (st != CALS_DONE) {
        set_msg(out, PJ_FAIL, "%s", session_fail_msg(st));
        return;
    }

    cal_test_t test;
    uint32_t settle_ms = 0;
    if (!cal_session_result(&w->sess, &test, &settle_ms)) {
        set_msg(out, PJ_FAIL, "fail: calibration did not complete");
        return;
    }
    float session_sd = test.sd;
    float net_mean = sign * test.counts;

    int32_t zero_after = 0;
    if (!ops->zero_state(ops->ctx, &zero_after) || zero_after != zero) {
        set_msg(out, PJ_FAIL, "fail: the zero changed during the session, try again");
        return;
    }
    bool conf_sanity = confirm && confirm->set;
    bool conf_outlier = conf_sanity && confirm->reason == PCR_OUTLIER;
    if (conf_sanity && fabsf(net_mean - confirm->counts) > PROV_PENDING_COUNTS_TOL * fabsf(confirm->counts)) {
        set_msg(out, PJ_FAIL, "fail: reading changed, try again");
        return;
    }
    if (ops->cal_copy(ops->ctx, &w->cal) != ESP_OK || w->cal.seq != seq0) {
        set_msg(out, PJ_FAIL, MSG_CAL_CHANGED);
        return;
    }

    cal_sanity_t sn = cal_sanity(&w->cal, kg, net_mean);
    if (sn.needs_confirm && !conf_sanity) {
        set_pending(out, PCR_SANITY, kg, net_mean);
        set_msg(out, PJ_NEEDS_CONFIRM, "needs confirmation: you typed %.3f kg but the scale reads %.3f kg with the current calibration", (double)kg,
                (double)sn.predicted_kg);
        return;
    }
    test.counts = net_mean;
    cal_result_t cr = cal_add_test(&w->cal, kg, test, conf_outlier);
    if (cr == CAL_NEEDS_CONFIRM_OUTLIER) {
        set_pending(out, PCR_OUTLIER, kg, net_mean);
        set_msg(out, PJ_NEEDS_CONFIRM, "needs confirmation: this reading differs from earlier tests of %.3f kg, confirm only if the weight is right", (double)kg);
        return;
    }
    if (cr == CAL_ERR_FULL) {
        set_msg(out, PJ_FAIL, "fail: the table is full (%d weights), test one of the existing weights or reset", CAL_MAX_POINTS);
        return;
    }
    if (cr == CAL_ERR_ORDER) {
        set_msg(out, PJ_FAIL, "fail: a heavier weight must read higher than a lighter one, check the typed weight");
        return;
    }
    if (cr != CAL_OK) {
        set_msg(out, PJ_FAIL, "fail: reading out of range for this weight, check the typed weight and the sensor");
        return;
    }
    /* a session that had to restart its measurement saw creep: its sd is not noise, keep the learned noise */
    if (cal_session_was_steady(&w->sess)) {
        w->cal.noise_counts = prov_flow_learned_noise(w->cal.noise_counts, session_sd);
    }
    w->cal.settle_ms_p90 = learned_settle(w->cal.settle_ms_p90, settle_ms);
    out->noise_counts_last = session_sd;

    esp_err_t ae = ops->apply_if_seq(ops->ctx, &w->cal, seq0);
    if (ae == ESP_ERR_INVALID_STATE) {
        set_msg(out, PJ_FAIL, MSG_CAL_CHANGED);
        return;
    }
    if (ae != ESP_OK) {
        set_msg(out, PJ_FAIL, "fail: could not save the calibration (%s), nothing was changed", esp_err_to_name(ae));
        return;
    }
    (void)ops->cal_copy(ops->ctx, &w->cal);
    finish_view(w, out);
    set_msg(out, PJ_DONE, "saved: %.3f kg measured as %.0f counts (sd %.1f, %u samples)", (double)kg, (double)test.counts, (double)session_sd,
            (unsigned)test.n);
}

void prov_flow_calibrate(const prov_ops_t *ops, prov_flow_work_t *w, float kg, const prov_pending_t *confirm, prov_outcome_t *out)
{
    out_init(out);
    if (!ops || !w || !isfinite(kg) || kg <= 0.0f) {
        set_msg(out, PJ_FAIL, "fail: invalid request");
        return;
    }
    int32_t probe = 0;
    if (!ops->zero_state(ops->ctx, &probe)) {
        set_msg(out, PJ_FAIL, MSG_NOT_ZEROED);
        return;
    }
    ops->lock(ops->ctx, true);
    run_calibrate(ops, w, kg, confirm, out);
    ops->lock(ops->ctx, false);
}

void prov_flow_tare(const prov_ops_t *ops, prov_outcome_t *out)
{
    out_init(out);
    report(ops, PJ_BUSY, 0.0f, "taring, keep the bin empty and still", false, 0.0f);
    esp_err_t e = ops->tare(ops->ctx);
    if (e == ESP_OK) {
        set_msg(out, PJ_DONE, "tare done");
    } else if (e == ESP_ERR_INVALID_RESPONSE) {
        set_msg(out, PJ_FAIL, "fail: too noisy to tare, check the cable and that the bin is empty and still");
    } else if (e == ESP_ERR_TIMEOUT) {
        set_msg(out, PJ_FAIL, "fail: sensor not responding");
    } else if (e == ESP_FAIL) {
        set_msg(out, PJ_FAIL, "tare active but could not be saved, it is lost on reboot");
    } else {
        set_msg(out, PJ_FAIL, "fail: tare error (%s)", esp_err_to_name(e));
    }
}

void prov_flow_restore(const prov_ops_t *ops, prov_flow_work_t *w, prov_outcome_t *out)
{
    out_init(out);
    report(ops, PJ_BUSY, 0.0f, "restoring the previous calibration", false, 0.0f);
    esp_err_t e = ops->restore_previous(ops->ctx);
    if (e == ESP_ERR_NOT_FOUND) {
        set_msg(out, PJ_FAIL, "fail: there is no previous calibration to restore");
        return;
    }
    if (e != ESP_OK) {
        set_msg(out, PJ_FAIL, "fail: storage error (%s), the calibration was not changed", esp_err_to_name(e));
        return;
    }
    if (ops->cal_copy(ops->ctx, &w->cal) != ESP_OK) {
        set_msg(out, PJ_DONE, "previous calibration restored, reload the table");
        return;
    }
    finish_view(w, out);
    set_msg(out, PJ_DONE, "previous calibration restored");
}

void prov_flow_reset(const prov_ops_t *ops, prov_flow_work_t *w, bool confirm, prov_outcome_t *out)
{
    out_init(out);
    if (!confirm) {
        set_msg(out, PJ_FAIL, "fail: reset needs confirmation");
        return;
    }
    report(ops, PJ_BUSY, 0.0f, "resetting the calibration", false, 0.0f);
    cal_init_default(&w->cal);
    esp_err_t e = ops->apply(ops->ctx, &w->cal);
    if (e != ESP_OK) {
        set_msg(out, PJ_FAIL, "fail: could not save the reset (%s), nothing was changed", esp_err_to_name(e));
        return;
    }
    (void)ops->cal_copy(ops->ctx, &w->cal);
    finish_view(w, out);
    set_msg(out, PJ_DONE, "calibration reset to the factory default, tare and calibrate again");
}

typedef enum { WAIT_OK, WAIT_TIMEOUT, WAIT_SENSOR } wait_result_t;

typedef struct {
    bool saw_stable;
    float last_stable_kg;
} wait_info_t;

static void poll_delay(const prov_ops_t *ops)
{
    ops->delay_ms(ops->ctx, VERIFY_POLL_MS);
}

static wait_result_t wait_hold(const prov_ops_t *ops, bool want_zero, float known_kg, float *kg_out, wait_info_t *info)
{
    uint32_t start = ops->now_ms(ops->ctx);
    uint32_t held_since = 0;
    bool holding = false;
    bool saw_reading = false;
    bool left = false;
    uint32_t left_at = 0;
    float last_kg = 0.0f;
    info->saw_stable = false;
    info->last_stable_kg = 0.0f;
    while ((uint32_t)(ops->now_ms(ops->ctx) - start) < VERIFY_STEP_TIMEOUT_MS) {
        scale_reading_t r;
        uint32_t now = ops->now_ms(ops->ctx);
        bool have = ops->latest(ops->ctx, &r) && r.status != ST_SENSOR_ERROR;
        bool cond = false;
        if (have) {
            saw_reading = true;
            bool ok = r.status == ST_OK && !r.null_weight && r.stable && isfinite(r.kg);
            if (ok) {
                info->saw_stable = true;
                info->last_stable_kg = r.kg;
                if (want_zero) {
                    if (r.kg < VERIFY_PLACE_FRACTION * known_kg) {
                        if (!left) {
                            left = true;
                            left_at = now;
                        }
                    } else {
                        left = false;
                    }
                }
                cond = want_zero ? fabsf(r.kg) <= VERIFY_ZERO_WAIT_KG : r.kg >= VERIFY_PLACE_FRACTION * known_kg;
            }
            if (cond) {
                last_kg = r.kg;
            }
        }
        if (cond && !holding) {
            holding = true;
            held_since = now;
        } else if (!cond) {
            holding = false;
        }
        bool settled = !want_zero || (left && (uint32_t)(now - left_at) >= PROV_VERIFY_ZERO_WAIT_MS);
        if (holding && settled && (uint32_t)(now - held_since) >= VERIFY_HOLD_MS) {
            *kg_out = last_kg;
            return WAIT_OK;
        }
        poll_delay(ops);
    }
    return saw_reading ? WAIT_TIMEOUT : WAIT_SENSOR;
}

void prov_flow_verify(const prov_ops_t *ops, float kg, prov_outcome_t *out)
{
    out_init(out);
    int32_t zero_probe = 0;
    if (!ops->zero_state(ops->ctx, &zero_probe)) {
        set_msg(out, PJ_FAIL, MSG_NOT_ZEROED);
        return;
    }
    float placed[PROV_VERIFY_CYCLES];
    float zero_g[PROV_VERIFY_CYCLES];
    for (int c = 0; c < PROV_VERIFY_CYCLES; c++) {
        char label[40];
        wait_info_t info;
        float base = (float)c / PROV_VERIFY_CYCLES;
        snprintf(label, sizeof(label), "cycle %d of %d: remove the weight", c + 1, PROV_VERIFY_CYCLES);
        report(ops, PJ_REMOVE, base, label, false, 0.0f);
        float z = 0.0f;
        wait_result_t w = wait_hold(ops, true, kg, &z, &info);
        if (w == WAIT_SENSOR) {
            set_msg(out, PJ_FAIL, "fail: sensor not responding");
            return;
        }
        if (w == WAIT_TIMEOUT) {
            if (info.saw_stable && info.last_stable_kg < VERIFY_PLACE_FRACTION * kg) {
                set_msg(out, PJ_FAIL, "fail: zero did not return to 0 (stayed at %.0f g), likely zero creep: check nothing touches the bin",
                        (double)(info.last_stable_kg * 1000.0f));
            } else {
                set_msg(out, PJ_FAIL, "fail: timed out waiting for the weight to be removed");
            }
            return;
        }
        zero_g[c] = z * 1000.0f;
        snprintf(label, sizeof(label), "cycle %d of %d: place the weight", c + 1, PROV_VERIFY_CYCLES);
        report(ops, PJ_PLACE, base + 0.5f / PROV_VERIFY_CYCLES, label, false, 0.0f);
        float p = 0.0f;
        w = wait_hold(ops, false, kg, &p, &info);
        if (w != WAIT_OK) {
            set_msg(out, PJ_FAIL, "%s", w == WAIT_SENSOR ? "fail: sensor not responding" : "fail: timed out waiting for the weight to be placed");
            return;
        }
        placed[c] = p;
    }
    float lo = placed[0];
    float hi = placed[0];
    float sum = 0.0f;
    float zsum = 0.0f;
    for (int c = 0; c < PROV_VERIFY_CYCLES; c++) {
        if (placed[c] < lo) {
            lo = placed[c];
        }
        if (placed[c] > hi) {
            hi = placed[c];
        }
        sum += placed[c];
        zsum += fabsf(zero_g[c]);
    }
    float spread_g = (hi - lo) * 1000.0f;
    float zero_mean_g = zsum / PROV_VERIFY_CYCLES;
    float mean_kg = sum / PROV_VERIFY_CYCLES;
    float err_g = (mean_kg - kg) * 1000.0f;
    float limit = kg * 1000.0f * VERIFY_SPREAD_FRACTION;
    if (limit < VERIFY_SPREAD_MIN_G) {
        limit = VERIFY_SPREAD_MIN_G;
    }
    if (zero_mean_g > VERIFY_ZERO_LIMIT_G) {
        set_msg(out, PJ_FAIL, "fail: the zero does not come back (%.1f g), likely zero creep: check nothing touches the bin and let the load cell rest",
                (double)zero_mean_g);
    } else if (spread_g > limit) {
        set_msg(out, PJ_FAIL, "fail: placements differ by %.1f g, likely a mechanical bind or noise: check the bin sits flat and nothing rubs",
                (double)spread_g);
    } else if (fabsf(err_g) > limit) {
        set_msg(out, PJ_FAIL, "fail: accuracy off by %.1f g: recalibrate", (double)err_g);
    } else {
        set_msg(out, PJ_DONE, "pass: spread %.1f g, mean zero return %.1f g, mean error %.1f g", (double)spread_g, (double)zero_mean_g, (double)err_g);
    }
}
