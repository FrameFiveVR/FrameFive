/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
#pragma once
#include <stdint.h>
typedef struct AHardwareBuffer AHardwareBuffer;   /* one decoded picture's memory (codec.c) */
typedef struct { uint32_t width, height; } AHardwareBuffer_Desc;
#define AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE 0x100
void AHardwareBuffer_acquire(AHardwareBuffer *b);
void AHardwareBuffer_release(AHardwareBuffer *b);
void AHardwareBuffer_describe(const AHardwareBuffer *b, AHardwareBuffer_Desc *d);
