/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: sound through PulseAudio (PipeWire on SteamOS), loaded at run time. Based on NexoVR by LPZ. */
#include <aaudio/AAudio.h>
#include "comum.h"
#include <dlfcn.h>
#include <stdlib.h>
#include <unistd.h>

/* the few declarations of libpulse-simple that are needed */
typedef struct { int format; uint32_t rate; uint8_t channels; } pa_sample_spec;
typedef struct { uint32_t maxlength, tlength, prebuf, minreq, fragsize; } pa_buffer_attr;
enum { PA_STREAM_PLAYBACK = 1, PA_SAMPLE_FLOAT32LE = 5 };
static void *(*p_novo)(const char *, const char *, int, const char *, const char *, const pa_sample_spec *, const void *, const pa_buffer_attr *, int *);
static int (*p_por)(void *, const void *, size_t, int *);
static void (*p_fim)(void *);
static const char *(*p_erro)(int);

struct AAudioStream { void *pa; pthread_t t; _Atomic int parar; frame_tocar_t tocar; frame_erro_t erro; };
static _Thread_local int s_ultimo;
const char *AAudio_convertResultToText(aaudio_result_t r) { return p_erro ? p_erro(r) : "PulseAudio not found"; }

static void *linha(void *x)
{
    AAudioStream *s = x;
    float b[240 * 2];       /* 5 ms */
    while (!atomic_load(&s->parar)) {
        s->tocar(s, NULL, b, 240);
        int e = 0;
        if (p_por(s->pa, b, sizeof b, &e) < 0) { if (!atomic_load(&s->parar)) s->erro(s, NULL, e); break; }
    }
    return NULL;
}
AAudioStream *frame_som_abrir(frame_tocar_t tocar, frame_erro_t erro)
{
    if (!p_novo) {
        void *l = dlopen("libpulse-simple.so.0", RTLD_NOW | RTLD_GLOBAL);
        if (!l) { LOGW("audio: %s", dlerror()); return NULL; }
        p_por = (int (*)(void *, const void *, size_t, int *))dlsym(l, "pa_simple_write");
        p_fim = (void (*)(void *))dlsym(l, "pa_simple_free");
        p_erro = (const char *(*)(int))dlsym(RTLD_DEFAULT, "pa_strerror");
        p_novo = (void *(*)(const char *, const char *, int, const char *, const char *, const pa_sample_spec *, const void *, const pa_buffer_attr *, int *))dlsym(l, "pa_simple_new");
        if (!p_novo || !p_por || !p_fim) { p_novo = NULL; return NULL; }
    }
    AAudioStream *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    const pa_sample_spec f = {PA_SAMPLE_FLOAT32LE, 48000, 2};
    const uint32_t alvo = 48000 * 8 * 20 / 1000;    /* 20 ms */
    const pa_buffer_attr a = {(uint32_t)-1, alvo, (uint32_t)-1, (uint32_t)-1, (uint32_t)-1};
    s->tocar = tocar;
    s->erro = erro;
    s->pa = p_novo(NULL, MARCA, PA_STREAM_PLAYBACK, NULL, "PS5", &f, NULL, &a, &s_ultimo);
    if (!s->pa || pthread_create(&s->t, NULL, linha, s) != 0) {
        LOGW("audio: output did not open (%s)", AAudio_convertResultToText(s_ultimo));
        if (s->pa) p_fim(s->pa);
        free(s);
        return NULL;
    }
    LOGI("audio: output open (PulseAudio, 48000 Hz, 20 ms)");
    return s;
}
aaudio_result_t AAudioStream_close(AAudioStream *s)
{
    if (!s) return 0;
    atomic_store(&s->parar, 1);
    pthread_join(s->t, NULL);
    p_fim(s->pa);
    free(s);
    return 0;
}
