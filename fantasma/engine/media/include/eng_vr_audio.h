/*
 * eng_vr_audio.h - PS5VR: head-tracked spatial audio rendered to stereo.
 */
#ifndef ENG_VR_AUDIO_H
#define ENG_VR_AUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

/* The head's orientation in the video's space (x,y,z,w; head -> video), from
 * the tracker. tracked = 0 renders as if facing the front. */
void eng_vr_audio_set_head(const float q[4], int tracked);

/* 0: no head tracking - stereo plays as it is, other layouts as a fixed
 * binaural downmix facing the front. 1 (the default): head-tracked. */
void eng_vr_audio_set_enabled(int on);

/* The renderer: ENG_VR_AUDIO_SURROUND (the default) - virtual speakers at the
 * film's channel positions through measured head-related responses, in a
 * small room; ENG_VR_AUDIO_SIMPLE - the earlier one, a spherical head model
 * with no room (a fallback). */
#define ENG_VR_AUDIO_SURROUND 0
#define ENG_VR_AUDIO_SIMPLE   1
void eng_vr_audio_set_mode(int mode);
int  eng_vr_audio_mode(void);

/* The surround renderer's room, 0 (none: the direct sound only) to 1 (the
 * default level). */
void eng_vr_audio_set_room(float amount);

/* Whose ears the surround renderer hears with: one of the measured heads
 * (eng_vr_hrtf_data.h), 0 the default. Taken at the next block (the filters
 * start over). */
int  eng_vr_audio_hrtf_count(void);
const char *eng_vr_audio_hrtf_name(int i);
void eng_vr_audio_set_hrtf(int i);
int  eng_vr_audio_hrtf(void);

/* Forget the sound so far (delay lines, room, filters, limiter): a flag the
 * rendering thread takes at its next block - a seek, and tests. */
void eng_vr_audio_reset(void);

/* Ambisonics: decode plainly below a crossover (340 Hz a order) and with
 * max-rE above it (on, the default), or with max-rE throughout (off: the
 * renderer before 2026-12-08, kept for comparison). */
void eng_vr_audio_set_dual_band(int on);

/* Render `frames` interleaved samples of `ch` channels (1, 2, 8 = FFmpeg's
 * 7.1 order, 12 = 7.1.4: 7.1 then TFL TFR TBL TBR; 4, 9 or 16 with
 * ambisonic = AmbiX first, second or third order) to interleaved stereo. */
void eng_vr_audio_render(const float *in, int ch, int ambisonic, int frames, float *out);

/* Objects (Dolby Atmos, eng_atmos_play): `ch` channels, each one a sound at
 * its own direction rather than a loudspeaker - the surround renderer puts it
 * there through the measured ears; part of it, `diffuse`, comes from all
 * around instead (a large object, or one in the middle of the room). The
 * simple renderer has no height: it plays them at their azimuth. */
#define ENG_VR_AUDIO_MAX_OBJ 16
enum { ENG_VR_OBJ_NONE, ENG_VR_OBJ_SOURCE, ENG_VR_OBJ_LFE };
typedef struct {
    int kind;                       /* ENG_VR_OBJ_*: NONE is skipped */
    float v[3];                     /* its direction, video space (x right, y up, z back),
                                       unit; at the end of this call */
    float diffuse;                  /* 0 (all of it from there) .. 1 (all around) */
} eng_vr_object;
void eng_vr_audio_render_objects(const float *in, int ch, const eng_vr_object *obj, int frames,
                                 float *out);

#ifdef __cplusplus
}
#endif

#endif
