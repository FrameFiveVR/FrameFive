/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
#pragma once
#include <android/hardware_buffer.h>
#include <media/NdkMediaFormat.h>
typedef struct AImageReader AImageReader, ANativeWindow;
typedef struct AImage AImage;
typedef struct { int32_t left, top, right, bottom; } AImageCropRect;
typedef struct { void *context; void (*onImageAvailable)(void *context, AImageReader *reader); } AImageReader_ImageListener;
enum { AIMAGE_FORMAT_PRIVATE = 0x22 };
media_status_t AImageReader_newWithUsage(int32_t w, int32_t h, int32_t format, uint64_t usage, int32_t max, AImageReader **r);
void AImageReader_delete(AImageReader *r);
media_status_t AImageReader_getWindow(AImageReader *r, ANativeWindow **w);
media_status_t AImageReader_setImageListener(AImageReader *r, AImageReader_ImageListener *l);
media_status_t AImageReader_acquireNextImage(AImageReader *r, AImage **i);
media_status_t AImageReader_acquireLatestImage(AImageReader *r, AImage **i);
void AImage_delete(AImage *i);
media_status_t AImage_getHardwareBuffer(const AImage *i, AHardwareBuffer **b);
media_status_t AImage_getCropRect(const AImage *i, AImageCropRect *r);
