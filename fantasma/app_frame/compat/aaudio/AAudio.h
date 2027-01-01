/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
#pragma once
#include <stdint.h>
typedef int32_t aaudio_result_t;
typedef int aaudio_data_callback_result_t;
typedef struct AAudioStream AAudioStream;
enum { AAUDIO_OK = 0, AAUDIO_CALLBACK_RESULT_CONTINUE = 0 };
typedef aaudio_data_callback_result_t (*frame_tocar_t)(AAudioStream *s, void *user, void *data, int32_t frames);
typedef void (*frame_erro_t)(AAudioStream *s, void *user, aaudio_result_t e);
const char *AAudio_convertResultToText(aaudio_result_t r);
aaudio_result_t AAudioStream_close(AAudioStream *s);
AAudioStream *frame_som_abrir(frame_tocar_t play, frame_erro_t failed);   /* float stereo, 48 kHz (som_pulse.c) */
