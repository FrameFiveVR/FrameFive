#pragma once
/* Passthrough camera filter: shared settings, capture and history types, and
 * the pure policy that decides what one camera pair may reuse. No Sony
 * headers; nothing here allocates or submits GPU work. */
#include <stddef.h>
#include <stdint.h>
#include "eng_agc_vr_camera_math.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { ENG_CAMERA_FILTER_OFF = 0, ENG_CAMERA_FILTER_CLEAN = 1, ENG_CAMERA_FILTER_CINEMA = 2 };
typedef struct eng_agc_camera_filter_settings {
    int mode, brightness_pct;
} eng_agc_camera_filter_settings;

typedef struct eng_agc_camera_capture {
    uint64_t sequence, session_generation, calibration_generation, capture_us;
    uint32_t image_id, slot_us;   /* slot_us is the app render period, not the camera's */
    int pose_valid, tracked;
    float eye_q[2][4];            /* XYZW, local eye -> tracker/world */
    float median[2];              /* normalized camera-code statistics */
} eng_agc_camera_capture;

typedef struct eng_agc_camera_filter_profile {
    float alpha60;                /* temporal current weight at 60 pairs/s */
    float sigma[4];               /* noise at code values 0, .25, .5, 1 */
    int spatial_radius, eye_px;   /* eye_px 0: no processing */
    int temporal_enabled, rcas_enabled;
    float rcas_stops, rcas_mix;   /* strength: 0 stops strongest; share of the sharpened value */
} eng_agc_camera_filter_profile;

typedef struct eng_agc_camera_filter_state {
    eng_agc_camera_capture capture;   /* the last committed pair */
    int valid;
    uint64_t config_generation;
} eng_agc_camera_filter_state;

enum {
    ENG_CAMERA_FILTER_BYPASS = 0,     /* draw the unfiltered camera */
    ENG_CAMERA_FILTER_REUSE,          /* same pair: no enhancement draws */
    ENG_CAMERA_FILTER_SEED,           /* process without history */
    ENG_CAMERA_FILTER_ACCUMULATE
};
typedef struct eng_agc_camera_filter_plan {
    int action;
    float alpha;
    int history_valid[2];
    float h[2][9];                    /* current pixel -> previous pixel */
    int eye_px, spatial_radius, temporal_enabled, rcas_enabled;
    int reason;                       /* ENG_CAMERA_RESET_* behind a SEED */
} eng_agc_camera_filter_plan;
enum {
    ENG_CAMERA_RESET_NONE = 0, ENG_CAMERA_RESET_FIRST, ENG_CAMERA_RESET_CONFIG,
    ENG_CAMERA_RESET_SESSION, ENG_CAMERA_RESET_CALIBRATION, ENG_CAMERA_RESET_POSE,
    ENG_CAMERA_RESET_TIME, ENG_CAMERA_RESET_EXPOSURE, ENG_CAMERA_RESET_SPATIAL_ONLY
};

#define ENG_CAMERA_FILTER_ATLAS_W 1280
#define ENG_CAMERA_FILTER_EYE_W 640
#define ENG_CAMERA_FILTER_EYE_H 640
#define ENG_CAMERA_FILTER_MAX_PX 2560   /* upscaled outputs, development "size=" */

/* The fragment constants of every vr_camera_* pass: ten std140 vec4 slots,
 * mirrored in tools/shaders/gen_vr_camera_filter_pipes.py. */
typedef struct eng_agc_camera_filter_constants {
    float h0[4], h1[4], h2[4];   /* homography rows in xyz */
    float source[4];             /* input width, height, atlas x offset */
    float destination[4];        /* output width, height, history valid, radius */
    float temporal[4];           /* alpha, accept, reject, clamp (sigmas) */
    float noise[4];              /* profile sigma knots */
    float controls[4];           /* RCAS stops, sharpen mix, impulse enable */
    float reserved0[4], reserved1[4];
} eng_agc_camera_filter_constants;
#ifdef __cplusplus
static_assert(sizeof(eng_agc_camera_filter_constants) == 160, "camera filter shader ABI");
#else
_Static_assert(sizeof(eng_agc_camera_filter_constants) == 160, "camera filter shader ABI");
#endif
#define ENG_CAMERA_FILTER_ACCEPT_SIGMA 2.0f   /* residual still accumulated */
#define ENG_CAMERA_FILTER_REJECT_SIGMA 4.0f   /* residual that keeps only the new pixel */
#define ENG_CAMERA_FILTER_CLAMP_SIGMA 1.5f    /* history clamp past the 3x3 range */
#define ENG_CAMERA_FILTER_SHARPEN_MIX 0.5f    /* RCAS comparison, weak */

/* One recorded-but-unretired enhancement. The two history surfaces alternate;
 * committed names the one holding state.capture. */
typedef struct eng_agc_camera_filter_txn {
    eng_agc_camera_filter_state state;
    int history_index;                 /* committed history surface, 0 or 1 */
    int recording, cameras;            /* pending work, one bit per camera */
    int quarantined;                   /* unknown completion: keep, never reuse */
    int used;                          /* this frame's commands touch the surfaces */
    eng_agc_camera_capture capture;    /* of the pending work */
    uint64_t config_generation;
} eng_agc_camera_filter_txn;

/* Returns the history index to write (the other one is read), -1 when
 * quarantined. Nothing is committed until retire(1). */
int  eng_agc_camera_filter_begin(eng_agc_camera_filter_txn *t,
                                 const eng_agc_camera_capture *capture, uint64_t config_generation);
void eng_agc_camera_filter_camera_done(eng_agc_camera_filter_txn *t, int camera);
void eng_agc_camera_filter_abort(eng_agc_camera_filter_txn *t);
/* This frame samples the filtered surfaces (begin implies it). Only such a
 * frame's unknown completion quarantines. */
void eng_agc_camera_filter_use(eng_agc_camera_filter_txn *t);
/* 1 when this pair is already fully recorded and waiting for retirement. */
int  eng_agc_camera_filter_pending(const eng_agc_camera_filter_txn *t,
                                   const eng_agc_camera_capture *capture, uint64_t config_generation);
/* retired as in _commit. Only a pair with both cameras recorded commits. */
void eng_agc_camera_filter_retire(eng_agc_camera_filter_txn *t, int retired);
/* drained: every submitted frame's fence was observed. */
int  eng_agc_camera_filter_may_free(const eng_agc_camera_filter_txn *t, int drained);
void eng_agc_camera_filter_constants_fill(eng_agc_camera_filter_constants *k,
                                          const eng_agc_camera_filter_profile *profile,
                                          const eng_agc_camera_filter_plan *plan, int camera,
                                          uint32_t in_w, uint32_t in_h,
                                          uint32_t out_w, uint32_t out_h);
/* Development fixture (tools/ar-poc/make_filter_fixture.py): the eight atlases
 * as one malloc'd block, or NULL for a missing or malformed file. */
#define ENG_CAMERA_FILTER_FIXTURE_FRAMES 8
uint8_t *eng_agc_camera_filter_fixture_load(const char *path);

/* ---- effective quality ---- */
enum {
    ENG_CAMERA_STAGE_RAW = 0, ENG_CAMERA_STAGE_NATIVE_SPATIAL, ENG_CAMERA_STAGE_NATIVE_TEMPORAL,
    ENG_CAMERA_STAGE_EASU960, ENG_CAMERA_STAGE_REDUCED_SPATIAL, ENG_CAMERA_STAGE_NO_RCAS,
    ENG_CAMERA_STAGE_FULL
};
/* The largest part of `base` that `effective` has given up. */
int eng_agc_camera_filter_stage(const eng_agc_camera_filter_profile *base,
                                const eng_agc_camera_filter_profile *effective);
/* Whole-frame pressure: two windows of 60 rendered frames whose p95
 * submit-to-observed-fence time exceeds 75% of the app slot remove the next
 * expensive stage of `profile`. No promotion until reset. */
typedef struct eng_agc_camera_filter_budget {
    eng_agc_camera_filter_profile profile;
    int active, frames, slow, bad_windows;
    uint64_t session;                 /* camera session the reductions belong to */
} eng_agc_camera_filter_budget;
/* A new camera session starts from the chosen quality again. */
void eng_agc_camera_filter_budget_session(eng_agc_camera_filter_budget *budget, uint64_t session_generation);
void eng_agc_camera_filter_budget_reset(eng_agc_camera_filter_budget *budget,
                                        const eng_agc_camera_filter_profile *base);
/* 1 when the effective quality changed. ready 0 or slot_us 0: not counted. */
int  eng_agc_camera_filter_note_frame(eng_agc_camera_filter_budget *budget, uint64_t observed_us,
                                      uint32_t slot_us, int ready);

/* One rendered frame with the filter requested, for development telemetry.
 * No pixels, names or addresses. */
typedef struct eng_agc_camera_filter_record {
    uint64_t frame, render_us, sequence, capture_us, alloc_bytes;
    uint32_t image_id, slot_us, output_px, cpu_us;
    uint32_t gpu_us;                  /* submit to observed fence, 0 unknown */
    int capture_valid, requested, stage, action, reset_reason;
    int retired;                      /* 1 done, 0 not submitted, -1 unknown */
    int pipes;                        /* bit per vr_camera_* pipeline */
    float alpha;
    int output;                       /* ENG_CAMERA_OUTPUT_* on screen */
    int history;                      /* bit per camera that used its history */
} eng_agc_camera_filter_record;

/* ---- development chain check ---- */
typedef struct eng_agc_camera_filter_tally {
    eng_agc_camera_filter_record last;
    unsigned renders, fresh, reused, seeds, failed, timed;
    int seed_reason;
    uint64_t gpu_sum, gpu_max;
} eng_agc_camera_filter_tally;
void eng_agc_camera_filter_tally_note(eng_agc_camera_filter_tally *t, const eng_agc_camera_filter_record *r);
void eng_agc_camera_filter_tally_line(const eng_agc_camera_filter_tally *t, char *out, size_t n);
/* R of every step-th RGBA16F texel (any layout): did a pass write sane values?
 * Numbers only, never pixels. */
typedef struct eng_agc_camera_filter_stats {
    float mean, min, max;
    unsigned samples, invalid;        /* invalid: NaN or infinity */
} eng_agc_camera_filter_stats;
void eng_agc_camera_filter_surface_stats(const uint16_t *rgba_half, size_t texels, size_t step,
                                         eng_agc_camera_filter_stats *out);
/* The same texels of two consecutive frames: mean absolute change, the largest
 * tenth (motion) left out. */
#define ENG_CAMERA_FILTER_SAMPLES 1024
unsigned eng_agc_camera_filter_samples(const uint16_t *rgba_half, size_t texels, size_t step,
                                       float *out, unsigned max);
float eng_agc_camera_filter_flicker(const float *a, const float *b, unsigned n);

/* Development A/B overrides, "key=value" words: alpha, temporal, radius, easu,
 * rcas, sharp (0..4 stops, 0 strongest), mix (0..1), size (960..2560 per
 * camera), impulse. Unknown or out-of-range words change nothing. */
void eng_agc_camera_filter_tune(eng_agc_camera_filter_profile *profile, const char *text, int *impulse);

/* Per-camera medians of the owned side-by-side R8 atlas (16 x 16 samples). */
void eng_agc_camera_filter_medians(const uint8_t *atlas, uint32_t pitch, float out[2]);
eng_agc_camera_filter_settings eng_agc_camera_filter_normalize(int mode, int brightness_pct);
eng_agc_camera_filter_profile eng_agc_camera_filter_profile_for(int mode);
float eng_agc_camera_filter_alpha(float alpha60, uint64_t dt_us);
/* Fills *out and returns its action. Homographies are identity here. */
int eng_agc_camera_filter_plan_make(const eng_agc_camera_filter_state *state,
                                    const eng_agc_camera_capture *capture,
                                    uint64_t config_generation,
                                    const eng_agc_camera_filter_profile *profile,
                                    eng_agc_camera_filter_plan *out);
/* retired: 1 the GPU finished the work; 0 it was never submitted (keep the old
 * history); -1 unknown (the history cannot be used again). */
void eng_agc_camera_filter_commit(eng_agc_camera_filter_state *state,
                                  const eng_agc_camera_capture *capture,
                                  uint64_t config_generation, int retired);
/* Tracking lost on any render ends the committed history's eligibility. */
void eng_agc_camera_filter_track(eng_agc_camera_filter_state *state, int tracked);
/* Largest differences: intrinsics (pixels), eye rotation entries, eye
 * translation (metres). */
void eng_agc_camera_filter_calibration_delta(const eng_agc_camera_calibration *a,
                                             const eng_agc_camera_calibration *b,
                                             float *intrinsics, float *rotation, float *translation);
/* 1 when two valid calibrations agree within the refresh tolerances. */
int eng_agc_camera_filter_calibration_same(const eng_agc_camera_calibration *a,
                                           const eng_agc_camera_calibration *b);

#ifdef __cplusplus
}
#endif
