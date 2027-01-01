#pragma once
/*
 * eng_volume.h - PS5VR: the headset's volume (the play bar's Volume button).
 *
 * The TV remote only changes the TV's own sound; the PS VR2 earbuds and
 * Bluetooth headphones get what the renderer makes. This is a gain on that
 * rendered stereo, before it goes to the port or the headphones: 0 to 2
 * (200 %, as HearBridge's slider), ramped over each slice so a step never clicks, and above unity a
 * peak limiter (instant attack, 150 ms release, -0.5 dBFS ceiling) so the
 * boost never clips. At exactly 1.0 with the limiter at rest the samples pass
 * untouched. Every PS5VR start begins at 1.0 (not kept between runs).
 */
#ifdef __cplusplus
extern "C" {
#endif

#define ENG_VOLUME_MAX 2.0f

typedef struct eng_volume {
    float gain;      /* the gain the last slice ended on */
    float env;       /* the limiter's gain (1: at rest) */
    float release;   /* per-frame release coefficient */
} eng_volume;

void eng_volume_init(eng_volume *v, int rate);
/* frames of interleaved ch-channel float audio, in place, ramping from the
 * last gain to target (clamped to 0..ENG_VOLUME_MAX). */
void eng_volume_apply(eng_volume *v, float target, float *buf, int frames, int ch);

/* The app's wish (any thread) and the output's use of it (the audio thread). */
void eng_volume_set(float gain);
float eng_volume_get(void);
void eng_volume_process(float *buf, int frames, int ch);

#ifdef __cplusplus
}
#endif
