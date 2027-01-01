#include "eng_agc_vr_camera_filter.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_HISTORY_GAP_US 50000u
#define EXPOSURE_JUMP 0.06f

void eng_agc_camera_filter_medians(const uint8_t *atlas, uint32_t pitch, float out[2])
{
    const unsigned step = ENG_CAMERA_FILTER_EYE_W / 16;
    for (unsigned camera = 0; camera < 2; camera++) {
        uint16_t histogram[256] = {0};
        for (unsigned y = 0; y < 16; y++)
            for (unsigned x = 0; x < 16; x++)
                ++histogram[atlas[(size_t)(y * step + step / 2) * pitch +
                                  camera * ENG_CAMERA_FILTER_EYE_W + x * step + step / 2]];
        unsigned seen = 0, value = 0;
        while (value < 255 && (seen += histogram[value]) < 128)
            ++value;
        out[camera] = value / 255.0f;
    }
}

eng_agc_camera_filter_settings eng_agc_camera_filter_normalize(int mode, int brightness_pct)
{
    eng_agc_camera_filter_settings s;
    s.mode = mode >= ENG_CAMERA_FILTER_OFF && mode <= ENG_CAMERA_FILTER_CINEMA
                 ? mode : ENG_CAMERA_FILTER_OFF;
    if (brightness_pct < 25) brightness_pct = 25;
    if (brightness_pct > 100) brightness_pct = 100;
    s.brightness_pct = (brightness_pct + 2) / 5 * 5;
    return s;
}

eng_agc_camera_filter_profile eng_agc_camera_filter_profile_for(int mode)
{
    eng_agc_camera_filter_profile p;
    memset(&p, 0, sizeof p);
    if (mode != ENG_CAMERA_FILTER_CLEAN && mode != ENG_CAMERA_FILTER_CINEMA)
        return p;
    const int cinema = mode == ENG_CAMERA_FILTER_CINEMA;
    p.alpha60 = cinema ? 0.20f : 0.35f;
    /* Provisional noise knots, to be replaced after feed measurements. */
    static const float sigma[4] = {0.030f, 0.025f, 0.020f, 0.015f};
    memcpy(p.sigma, sigma, sizeof p.sigma);
    p.spatial_radius = cinema ? 2 : 1;
    /* Cinema as chosen on the console (2026-12-10): strong cleanup, upscaled
     * to 2560 per camera and sharpened strongly. Clean stays light. */
    p.eye_px = cinema ? 2560 : 960;
    p.temporal_enabled = 1;
    p.rcas_enabled = cinema;
    p.rcas_stops = cinema ? 0.2f : 2.0f;
    p.rcas_mix = cinema ? 1.0f : ENG_CAMERA_FILTER_SHARPEN_MIX;
    return p;
}

float eng_agc_camera_filter_alpha(float alpha60, uint64_t dt_us)
{
    float a = 1.0f - powf(1.0f - alpha60, (float)((double)dt_us / (1000000.0 / 60.0)));
    return a < 0 ? 0 : a > 1 ? 1 : a;
}

int eng_agc_camera_filter_plan_make(const eng_agc_camera_filter_state *state,
                                    const eng_agc_camera_capture *capture,
                                    uint64_t config_generation,
                                    const eng_agc_camera_filter_profile *profile,
                                    eng_agc_camera_filter_plan *out)
{
    memset(out, 0, sizeof *out);
    for (int e = 0; e < 2; e++)
        out->h[e][0] = out->h[e][4] = out->h[e][8] = 1;
    if (!capture || !capture->sequence || !profile->eye_px)
        return out->action = ENG_CAMERA_FILTER_BYPASS;
    out->eye_px = profile->eye_px;
    out->spatial_radius = profile->spatial_radius;
    out->temporal_enabled = profile->temporal_enabled;
    out->rcas_enabled = profile->rcas_enabled;
    out->alpha = 1;
    const eng_agc_camera_capture *old = &state->capture;
    out->reason = !state->valid ? ENG_CAMERA_RESET_FIRST
        : state->config_generation != config_generation ? ENG_CAMERA_RESET_CONFIG
        : old->session_generation != capture->session_generation ? ENG_CAMERA_RESET_SESSION
        : old->calibration_generation != capture->calibration_generation ? ENG_CAMERA_RESET_CALIBRATION
        : ENG_CAMERA_RESET_NONE;
    if (out->reason)
        return out->action = ENG_CAMERA_FILTER_SEED;
    if (old->sequence == capture->sequence)
        return out->action = ENG_CAMERA_FILTER_REUSE;
    out->reason = !profile->temporal_enabled ? ENG_CAMERA_RESET_SPATIAL_ONLY
        : !capture->pose_valid || !capture->tracked || !old->pose_valid || !old->tracked
            ? ENG_CAMERA_RESET_POSE
        : capture->sequence < old->sequence || capture->capture_us <= old->capture_us ||
          capture->capture_us - old->capture_us > MAX_HISTORY_GAP_US ? ENG_CAMERA_RESET_TIME
        : fabsf(capture->median[0] - old->median[0]) > EXPOSURE_JUMP ||
          fabsf(capture->median[1] - old->median[1]) > EXPOSURE_JUMP ? ENG_CAMERA_RESET_EXPOSURE
        : ENG_CAMERA_RESET_NONE;
    if (out->reason)
        return out->action = ENG_CAMERA_FILTER_SEED;
    out->alpha = eng_agc_camera_filter_alpha(profile->alpha60,
                                             capture->capture_us - old->capture_us);
    out->history_valid[0] = out->history_valid[1] = 1;
    return out->action = ENG_CAMERA_FILTER_ACCUMULATE;
}

void eng_agc_camera_filter_commit(eng_agc_camera_filter_state *state,
                                  const eng_agc_camera_capture *capture,
                                  uint64_t config_generation, int retired)
{
    if (retired < 0) {
        state->valid = 0;
    } else if (retired > 0 && capture) {
        state->capture = *capture;
        state->config_generation = config_generation;
        state->valid = 1;
    }
}

void eng_agc_camera_filter_track(eng_agc_camera_filter_state *state, int tracked)
{
    if (!tracked)
        state->capture.tracked = 0;
}

/* The firmware's one-second re-read is not bit-identical: on the console the
 * eye pose wobbled by up to 0.0039 and 0.38 mm, the intrinsics not at all.
 * History lives in camera pixels, so only a real change (lens or IPD
 * adjustment) may drop it: 0.1 px of intrinsics, 1.1 degrees or 2 mm of pose. */
#define SAME_INTRINSICS 0.1f
#define SAME_ROTATION 0.02f
#define SAME_TRANSLATION 2e-3f

void eng_agc_camera_filter_calibration_delta(const eng_agc_camera_calibration *a,
                                             const eng_agc_camera_calibration *b,
                                             float *intrinsics, float *rotation, float *translation)
{
    *intrinsics = *rotation = *translation = 0;
    for (int i = 0; i < 9; i++)
        *intrinsics = fmaxf(*intrinsics, fabsf(a->k[i] - b->k[i]));
    for (int e = 0; e < 2; e++)
        for (int i = 0; i < 12; i++) {
            float *worst = i % 4 == 3 ? translation : rotation;
            *worst = fmaxf(*worst, fabsf(a->eye[e][i] - b->eye[e][i]));
        }
}

int eng_agc_camera_filter_calibration_same(const eng_agc_camera_calibration *a,
                                           const eng_agc_camera_calibration *b)
{
    if (!a->valid || !b->valid)
        return 0;
    float k, rotation, translation;
    eng_agc_camera_filter_calibration_delta(a, b, &k, &rotation, &translation);
    return k <= SAME_INTRINSICS && rotation <= SAME_ROTATION && translation <= SAME_TRANSLATION;
}

int eng_agc_camera_filter_begin(eng_agc_camera_filter_txn *t,
                                const eng_agc_camera_capture *capture, uint64_t config_generation)
{
    eng_agc_camera_filter_abort(t);
    if (t->quarantined)
        return -1;
    t->recording = 1;
    t->used = 1;
    t->capture = *capture;
    t->config_generation = config_generation;
    return t->history_index ^ 1;
}

void eng_agc_camera_filter_camera_done(eng_agc_camera_filter_txn *t, int camera)
{
    if (t->recording)
        t->cameras |= 1 << camera;
}

void eng_agc_camera_filter_abort(eng_agc_camera_filter_txn *t)
{
    t->recording = t->cameras = 0;
}

void eng_agc_camera_filter_use(eng_agc_camera_filter_txn *t)
{
    t->used = 1;
}

int eng_agc_camera_filter_pending(const eng_agc_camera_filter_txn *t,
                                  const eng_agc_camera_capture *capture, uint64_t config_generation)
{
    return t->recording && t->cameras == 3 && t->config_generation == config_generation &&
           t->capture.sequence == capture->sequence &&
           t->capture.session_generation == capture->session_generation &&
           t->capture.calibration_generation == capture->calibration_generation;
}

void eng_agc_camera_filter_retire(eng_agc_camera_filter_txn *t, int retired)
{
    if (retired < 0) {
        if (t->used) {
            t->quarantined = 1;
            eng_agc_camera_filter_commit(&t->state, NULL, 0, -1);
        }
    } else if (retired > 0 && !t->quarantined && t->recording && t->cameras == 3) {
        eng_agc_camera_filter_commit(&t->state, &t->capture, t->config_generation, 1);
        t->history_index ^= 1;
    }
    eng_agc_camera_filter_abort(t);
    t->used = 0;
}

int eng_agc_camera_filter_may_free(const eng_agc_camera_filter_txn *t, int drained)
{
    return drained && !t->quarantined && !t->recording;
}

void eng_agc_camera_filter_constants_fill(eng_agc_camera_filter_constants *k,
                                          const eng_agc_camera_filter_profile *profile,
                                          const eng_agc_camera_filter_plan *plan, int camera,
                                          uint32_t in_w, uint32_t in_h,
                                          uint32_t out_w, uint32_t out_h)
{
    memset(k, 0, sizeof *k);
    for (int i = 0; i < 3; i++) {
        k->h0[i] = plan->h[camera][i];
        k->h1[i] = plan->h[camera][3 + i];
        k->h2[i] = plan->h[camera][6 + i];
    }
    k->source[0] = (float)in_w;
    k->source[1] = (float)in_h;
    k->source[2] = (float)(camera * ENG_CAMERA_FILTER_EYE_W);   /* read by prepare only */
    k->destination[0] = (float)out_w;
    k->destination[1] = (float)out_h;
    k->destination[2] = (float)plan->history_valid[camera];
    k->destination[3] = (float)plan->spatial_radius;
    k->temporal[0] = plan->alpha;
    k->temporal[1] = ENG_CAMERA_FILTER_ACCEPT_SIGMA;
    k->temporal[2] = ENG_CAMERA_FILTER_REJECT_SIGMA;
    k->temporal[3] = ENG_CAMERA_FILTER_CLAMP_SIGMA;
    memcpy(k->noise, profile->sigma, sizeof k->noise);
    k->controls[0] = profile->rcas_stops;
    k->controls[1] = profile->rcas_mix;
}

uint8_t *eng_agc_camera_filter_fixture_load(const char *path)
{
    const size_t bytes = (size_t)ENG_CAMERA_FILTER_FIXTURE_FRAMES *
                         ENG_CAMERA_FILTER_ATLAS_W * ENG_CAMERA_FILTER_EYE_H;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    uint8_t head[16], extra, *data = NULL;
    static const uint8_t expected[16] = {'P', 'C', 'F', '1', 0x00, 0x05, 0, 0,
                                         0x80, 0x02, 0, 0, ENG_CAMERA_FILTER_FIXTURE_FRAMES, 0, 0, 0};
    if (fread(head, 1, sizeof head, f) == sizeof head && !memcmp(head, expected, sizeof head) &&
        (data = (uint8_t *)malloc(bytes)) != NULL &&
        (fread(data, 1, bytes, f) != bytes || fread(&extra, 1, 1, f) != 0)) {
        free(data);
        data = NULL;
    }
    fclose(f);
    return data;
}

void eng_agc_camera_filter_tune(eng_agc_camera_filter_profile *profile, const char *text, int *impulse)
{
    while (*text) {
        char word[32], *value, *end;
        size_t n = strcspn(text, " \t\r\n");
        if (n && n < sizeof word) {
            memcpy(word, text, n);
            word[n] = 0;
            value = strchr(word, '=');
            if (value) {
                *value++ = 0;
                const double v = strtod(value, &end);
                const int flag = v == 0 || v == 1;
                if (end != value && !*end && isfinite(v)) {
                    if (!strcmp(word, "alpha") && v >= .05 && v <= 1) profile->alpha60 = (float)v;
                    else if (!strcmp(word, "temporal") && flag) profile->temporal_enabled = (int)v;
                    else if (!strcmp(word, "radius") && (v == 0 || v == 1 || v == 2)) profile->spatial_radius = (int)v;
                    else if (!strcmp(word, "easu") && v == 0) profile->eye_px = ENG_CAMERA_FILTER_EYE_W;
                    else if (!strcmp(word, "size") && v >= 960 && v <= ENG_CAMERA_FILTER_MAX_PX && v == (int)v)
                        profile->eye_px = (int)v;
                    else if (!strcmp(word, "rcas") && flag) profile->rcas_enabled = (int)v;
                    else if (!strcmp(word, "sharp") && v >= 0 && v <= 4) profile->rcas_stops = (float)v;
                    else if (!strcmp(word, "mix") && v >= 0 && v <= 1) profile->rcas_mix = (float)v;
                    else if (!strcmp(word, "impulse") && flag) *impulse = (int)v;
                }
            }
        }
        text += n;
        text += strspn(text, " \t\r\n");
    }
}

int eng_agc_camera_filter_stage(const eng_agc_camera_filter_profile *base,
                                const eng_agc_camera_filter_profile *effective)
{
    if (!effective->eye_px)
        return ENG_CAMERA_STAGE_RAW;
    if (base->temporal_enabled && !effective->temporal_enabled)
        return ENG_CAMERA_STAGE_NATIVE_SPATIAL;
    if (base->eye_px > ENG_CAMERA_FILTER_EYE_W && effective->eye_px <= ENG_CAMERA_FILTER_EYE_W)
        return ENG_CAMERA_STAGE_NATIVE_TEMPORAL;
    if (effective->eye_px < base->eye_px)
        return ENG_CAMERA_STAGE_EASU960;
    if (effective->spatial_radius < base->spatial_radius)
        return ENG_CAMERA_STAGE_REDUCED_SPATIAL;
    if (base->rcas_enabled && !effective->rcas_enabled)
        return ENG_CAMERA_STAGE_NO_RCAS;
    return ENG_CAMERA_STAGE_FULL;
}

void eng_agc_camera_filter_budget_session(eng_agc_camera_filter_budget *budget, uint64_t session_generation)
{
    if (budget->session != session_generation) {
        budget->session = session_generation;
        budget->active = 0;
    }
}

void eng_agc_camera_filter_budget_reset(eng_agc_camera_filter_budget *budget,
                                        const eng_agc_camera_filter_profile *base)
{
    const uint64_t session = budget->session;
    memset(budget, 0, sizeof *budget);
    budget->session = session;
    budget->profile = *base;
    budget->active = 1;
}

/* The next active expensive stage; 0 when only the raw camera is left. */
static int degrade(eng_agc_camera_filter_profile *p)
{
    if (!p->eye_px)
        return 0;
    if (p->rcas_enabled)
        p->rcas_enabled = 0;
    else if (p->spatial_radius > 1)
        p->spatial_radius = 1;
    else if (p->eye_px > 1280)
        p->eye_px = 1280;
    else if (p->eye_px > 960)
        p->eye_px = 960;
    else if (p->eye_px > ENG_CAMERA_FILTER_EYE_W)
        p->eye_px = ENG_CAMERA_FILTER_EYE_W;
    else if (p->temporal_enabled)
        p->temporal_enabled = 0;
    else
        p->eye_px = 0;
    return 1;
}

int eng_agc_camera_filter_note_frame(eng_agc_camera_filter_budget *budget, uint64_t observed_us,
                                     uint32_t slot_us, int ready)
{
    enum { WINDOW = 60, ALLOWED_SLOW = 3 };   /* p95 of 60: the 57th of them */
    if (!budget->active || !ready || !slot_us || !observed_us)
        return 0;
    budget->slow += observed_us * 4 > (uint64_t)slot_us * 3;
    if (++budget->frames < WINDOW)
        return 0;
    budget->bad_windows = budget->slow > ALLOWED_SLOW ? budget->bad_windows + 1 : 0;
    budget->frames = budget->slow = 0;
    if (budget->bad_windows < 2)
        return 0;
    budget->bad_windows = 0;
    return degrade(&budget->profile);
}

void eng_agc_camera_filter_tally_note(eng_agc_camera_filter_tally *t, const eng_agc_camera_filter_record *r)
{
    t->last = *r;
    t->renders++;
    t->fresh += r->action == ENG_CAMERA_FILTER_SEED || r->action == ENG_CAMERA_FILTER_ACCUMULATE;
    t->reused += r->action == ENG_CAMERA_FILTER_REUSE;
    if (r->action == ENG_CAMERA_FILTER_SEED) {
        t->seeds++;
        t->seed_reason = r->reset_reason;
    }
    t->failed += r->retired != 1;
    if (r->retired == 1 && r->gpu_us) {
        t->timed++;
        t->gpu_sum += r->gpu_us;
        if (r->gpu_us > t->gpu_max)
            t->gpu_max = r->gpu_us;
    }
}

void eng_agc_camera_filter_tally_line(const eng_agc_camera_filter_tally *t, char *out, size_t n)
{
    static const char *const names[] = {"raw", "native", "easu", "rcas"};
    const eng_agc_camera_filter_record *r = &t->last;
    snprintf(out, n, "camfilter: mode=%d stage=%d on-screen=%s %upx history=%d alpha=%.2f renders=%u "
                     "new=%u reused=%u seeds=%u(last reason %d) failed=%u gpu_ms avg=%.2f max=%.2f",
             r->requested, r->stage, names[r->output & 3], (unsigned)r->output_px, r->history,
             (double)r->alpha, t->renders, t->fresh, t->reused, t->seeds, t->seed_reason, t->failed,
             t->timed ? (double)t->gpu_sum / t->timed / 1000.0 : 0.0, (double)t->gpu_max / 1000.0);
}

static float half_value(uint16_t h)
{
    const int exponent = (h >> 10) & 31, fraction = h & 1023;
    const float v = exponent == 31 ? (fraction ? NAN : INFINITY)
                  : exponent ? ldexpf((float)(fraction + 1024), exponent - 25)
                  : ldexpf((float)fraction, -24);
    return h & 0x8000 ? -v : v;
}

void eng_agc_camera_filter_surface_stats(const uint16_t *rgba_half, size_t texels, size_t step,
                                         eng_agc_camera_filter_stats *out)
{
    memset(out, 0, sizeof *out);
    double sum = 0;
    unsigned valid = 0;
    for (size_t i = 0; i < texels; i += step ? step : 1) {
        const float v = half_value(rgba_half[i * 4]);
        out->samples++;
        if (!isfinite(v)) {
            out->invalid++;
            continue;
        }
        if (!valid || v < out->min) out->min = v;
        if (!valid || v > out->max) out->max = v;
        sum += v;
        valid++;
    }
    out->mean = valid ? (float)(sum / valid) : 0;
}

unsigned eng_agc_camera_filter_samples(const uint16_t *rgba_half, size_t texels, size_t step,
                                       float *out, unsigned max)
{
    unsigned n = 0;
    for (size_t i = 0; i < texels && n < max; i += step ? step : 1)
        out[n++] = half_value(rgba_half[i * 4]);
    return n;
}

static int by_size(const void *a, const void *b)
{
    const float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

float eng_agc_camera_filter_flicker(const float *a, const float *b, unsigned n)
{
    float d[ENG_CAMERA_FILTER_SAMPLES];
    if (n > ENG_CAMERA_FILTER_SAMPLES)
        n = ENG_CAMERA_FILTER_SAMPLES;
    for (unsigned i = 0; i < n; i++)
        d[i] = isfinite(a[i] - b[i]) ? fabsf(a[i] - b[i]) : 1.0f;
    qsort(d, n, sizeof d[0], by_size);
    const unsigned kept = n - n / 10;          /* the largest tenth is motion */
    double sum = 0;
    for (unsigned i = 0; i < kept; i++)
        sum += d[i];
    return kept ? (float)(sum / kept) : 0;
}
