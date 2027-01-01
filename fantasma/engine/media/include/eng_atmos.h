/*
 * eng_atmos - Dolby Atmos objects to a 7.1.4 bed.
 *
 * eng_joc (E-AC-3) and eng_truehd (TrueHD) hand over object signals and, as
 * eng_oamd payloads, where those objects are. This pans every object into the
 * twelve channels of 7.1.4 - FFmpeg's 7.1.4 order (AV_CH_LAYOUT_7POINT1POINT4_BACK):
 * FL FR FC LFE BL BR SL SR TFL TFR TBL TBR - which the rest of the audio path
 * already plays: the headset renders the four heights as speakers of their own
 * above you, a 7.1 TV port gets them folded into the bed below.
 *
 * Panning is in the room, as a Dolby mix is authored, not by angle: the
 * speakers sit at the room's corners and edges (FL at the front-left corner,
 * SL halfway down the left wall, TFL above the front-left corner, ...), an
 * object between them is shared by equal-power panning along each axis, and
 * the binaural renderer then puts each speaker at its own angle. An object's
 * size spreads it toward all speakers alike. Bed objects go straight to their
 * speaker.
 */
#ifndef ENG_ATMOS_H
#define ENG_ATMOS_H

#include "eng_oamd.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    ENG_ATMOS_FL, ENG_ATMOS_FR, ENG_ATMOS_FC, ENG_ATMOS_LFE,
    ENG_ATMOS_BL, ENG_ATMOS_BR, ENG_ATMOS_SL, ENG_ATMOS_SR,
    ENG_ATMOS_TFL, ENG_ATMOS_TFR, ENG_ATMOS_TBL, ENG_ATMOS_TBR,
    ENG_ATMOS_OUT                           /* 12 */
};

#define ENG_ATMOS_MAX_IN 24                 /* inputs per render call */

/* What an input channel is: an OAMD object (its index in the payload, >= 0);
 * the k-th dynamic object, counted after the payload's bed and ISF objects
 * (ENG_ATMOS_DYNAMIC(k): E-AC-3's JOC objects); or a fixed output channel
 * (ENG_ATMOS_FIXED(ENG_ATMOS_FL) ...) - a core's channel, or a channel-based
 * presentation's. */
#define ENG_ATMOS_FIXED(out)  (-1 - (out))
#define ENG_ATMOS_DYNAMIC(k)  (-100 - (k))
/* A channel of a channel-based presentation at a named speaker
 * (ENG_OAMD_SPK_*, or the three below that OAMD's bed list lacks): a top
 * middle one splits between the front and back tops, a wide between front and
 * side, as eng_audio_resample folds them. */
#define ENG_ATMOS_SPEAKER(spk) (-200 - (spk))
enum {
    ENG_ATMOS_SPK_CS = ENG_OAMD_SPK_COUNT,  /* back centre */
    ENG_ATMOS_SPK_TFC,                      /* top front centre */
    ENG_ATMOS_SPK_TC,                       /* top centre */
    ENG_ATMOS_SPK_COUNT
};

typedef struct eng_atmos eng_atmos;

eng_atmos *eng_atmos_create(void);
void eng_atmos_destroy(eng_atmos *a);
/* Forget the objects (their places, pending updates) and the metadata state:
 * a seek. */
void eng_atmos_reset(eng_atmos *a);

/* A payload, raw (as eng_joc / eng_truehd give it): its timing counts from
 * `sample` of the next eng_atmos_render call's input (0 = its first sample;
 * later ones may be in a later call). Returns < 0 if it did not parse. */
int eng_atmos_metadata(eng_atmos *a, const uint8_t *data, int len, int sample);

/* Render nsamples of the inputs into out[0..11] (overwritten). in[i] plays as
 * role[i]. An object with no metadata yet is silent. */
void eng_atmos_render(eng_atmos *a, const float *const *in, const int *role, int nin,
                      int nsamples, float *const *out);

/* A gain on every object (not on fixed or speaker inputs), linear; 1 at
 * create. Takes effect at each object's next metadata update. */
void eng_atmos_set_object_gain(eng_atmos *a, float gain);

/*
 * Object mode (the headset): instead of panning into 7.1.4, every input stays
 * a channel of its own, its gain applied sample by sample (with the ramps),
 * and where it is goes alongside - for a renderer that puts each object at
 * its own direction. A fixed or speaker input sits where that speaker is.
 */
enum { ENG_ATMOS_OBJ_NONE, ENG_ATMOS_OBJ_SOURCE, ENG_ATMOS_OBJ_LFE };
typedef struct {
    int8_t kind;                            /* ENG_ATMOS_OBJ_*; NONE: silent, nothing to place */
    float x, y, z;                          /* the room, as eng_oamd_object */
    float size;                             /* 0 (a point) .. 1 */
} eng_atmos_obj;

/* in[i] (role[i]) -> out[i]; meta0[i] / meta1[i]: where it is at the first
 * sample / after the last. nin outputs. */
void eng_atmos_render_objects(eng_atmos *a, const float *const *in, const int *role, int nin,
                              int nsamples, float *const *out, eng_atmos_obj *meta0,
                              eng_atmos_obj *meta1);

/* A place in the room as the listener hears it: a direction (video space: x
 * right, y up, z back; unit) and how much of it is diffuse (0..1).
 *  - Around the walls the room is warped onto the speaker angles a channel
 *    plays from: the front corners at +-30 degrees, the back ones at +-150,
 *    the middle of a side wall at +-90; the wall at ceiling height is 45
 *    degrees up, the middle of the ceiling straight up.
 *  - An object's size, and nearness to the middle of the room (where it is
 *    all around you rather than somewhere), make it diffuse. */
void eng_atmos_direction(const eng_atmos_obj *o, float v[3], float *diffuse);

/* The 7.1.4 gains of one point (for tests and for the fixed roles): x, y, z
 * as in eng_oamd_object, size 0..1. */
void eng_atmos_pan(float x, float y, float z, float size, float g[ENG_ATMOS_OUT]);

#ifdef __cplusplus
}
#endif

#endif
