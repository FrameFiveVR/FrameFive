/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
/* What codec.c tells gl.c about a decoded picture (NV12). */
#pragma once
#include <android/hardware_buffer.h>
typedef struct { int fd; const uint8_t *px; uint32_t offset, pitch; } frame_plano_t;   /* fd -1 = only mapped */
typedef struct { uint32_t w, h; frame_plano_t y, uv; } frame_imagem_t;
void frame_imagem(const AHardwareBuffer *b, frame_imagem_t *i);
