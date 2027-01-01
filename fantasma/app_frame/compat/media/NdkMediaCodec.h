/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
#pragma once
#include <sys/types.h>
#include <media/NdkImageReader.h>
typedef struct AMediaCodec AMediaCodec;
typedef struct { int32_t offset, size; int64_t presentationTimeUs; uint32_t flags; } AMediaCodecBufferInfo;
enum { AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG = 2, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM = 4 };
enum { AMEDIACODEC_INFO_TRY_AGAIN_LATER = -1, AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED = -2, AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED = -3 };
AMediaCodec *AMediaCodec_createCodecByName(const char *name);
AMediaCodec *AMediaCodec_createDecoderByType(const char *mime);
media_status_t AMediaCodec_configure(AMediaCodec *c, const AMediaFormat *f, ANativeWindow *w, void *crypto, uint32_t flags);
media_status_t AMediaCodec_start(AMediaCodec *c);
media_status_t AMediaCodec_stop(AMediaCodec *c);
media_status_t AMediaCodec_delete(AMediaCodec *c);
ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec *c, int64_t timeout_us);
uint8_t *AMediaCodec_getInputBuffer(AMediaCodec *c, size_t i, size_t *cap);
media_status_t AMediaCodec_queueInputBuffer(AMediaCodec *c, size_t i, off_t off, size_t n, uint64_t pts, uint32_t flags);
ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec *c, AMediaCodecBufferInfo *info, int64_t timeout_us);
media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec *c, size_t i, int render);
AMediaFormat *AMediaCodec_getOutputFormat(AMediaCodec *c);
media_status_t AMediaCodec_getName(AMediaCodec *c, char **name);
void AMediaCodec_releaseName(AMediaCodec *c, char *name);
