/*
 * eng_audio_test - the headset's sound test (Settings > Playback): sounds
 * from known directions, through the same binaural renderer, head and room as
 * a film, to the same place - the PS VR2 earbuds, or Bluetooth headphones - so
 * a head (eng_vr_audio_set_hrtf) can be judged by ear: is "behind you" behind
 * you, "above you" above?
 *
 * Soft bursts of pink noise (every ear cue needs the whole spectrum) from in
 * front, the sides, behind, above, above-front, above-behind and below-front;
 * then one circling round you at ear level, and one passing overhead from
 * front to back. About 38 seconds; the step playing has a label for the
 * screen.
 * Directions are in the room, as a film's: turn your head and they stay.
 *
 * Only while no video plays (it opens the port itself): starting a video stops
 * it.
 */
#ifndef ENG_AUDIO_TEST_H
#define ENG_AUDIO_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

/* Start (0), or < 0: a video is playing, or the port would not open. */
int eng_audio_test_start(void);
void eng_audio_test_stop(void);
int eng_audio_test_running(void);
/* Where the sound now playing should come from ("Behind you"), or NULL. */
const char *eng_audio_test_label(void);

/* -- the signal (no port, no thread: for the host tests) ------------------ */
typedef struct {
    long long t;                    /* samples since the start */
    unsigned seed;
    float b0, b1, b2;               /* the pink-noise filter */
} eng_audio_test_gen;
#define ENG_AUDIO_TEST_RATE 48000
void eng_audio_test_gen_init(eng_audio_test_gen *g);
/* The next `frames` samples of the test signal and where it comes from at
 * their end (video space: x right, y up, z back; unit). Returns the step's
 * index, or -1 when the test is over (silence). */
int eng_audio_test_gen_next(eng_audio_test_gen *g, float *mono, int frames, float v[3]);
const char *eng_audio_test_step_label(int step);
int eng_audio_test_steps(void);

#ifdef __cplusplus
}
#endif

#endif
