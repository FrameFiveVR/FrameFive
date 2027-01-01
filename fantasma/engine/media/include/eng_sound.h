#pragma once
/*
 * eng_sound.h - PS5VR: sound presets and night mode on the headset's sound
 * (the PS VR2 earbuds and Bluetooth headphones alike), after the spatial
 * render and before the volume (eng_volume.h).
 *
 * HearBridge-PS5's (hb_eq.c, hb_night.c): five presets on its 5-band EQ
 * (80 Hz shelf, 250 Hz / 1 kHz / 3.5 kHz peaks, 10 kHz shelf) and its night
 * mode - a gentle compressor (above -30 dB 4:1, +9 dB for quiet sound, none
 * below -62 dB): explosions come down, dialogue comes up.
 */
#ifdef __cplusplus
extern "C" {
#endif

enum {
    ENG_SOUND_FLAT = 0,
    ENG_SOUND_BASS_BOOST,
    ENG_SOUND_BASS_CUT,
    ENG_SOUND_TREBLE_BOOST,
    ENG_SOUND_VOICE,
    ENG_SOUND_PRESETS
};

/* The dB per band of a preset (HearBridge's PRESETS). */
const int *eng_sound_preset_db(int preset);

/* The app's wish (any thread). */
void eng_sound_set(int preset, int night);
int eng_sound_preset(void);
int eng_sound_night(void);

/* The audio thread: interleaved stereo float at 48 kHz, in place. Flat with
 * night mode off: untouched. */
void eng_sound_process(float *lr, int frames);

#ifdef __cplusplus
}
#endif
