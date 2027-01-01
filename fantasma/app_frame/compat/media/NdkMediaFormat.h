/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef enum { AMEDIA_OK = 0, AMEDIA_ERROR_UNKNOWN = -10000, AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE = -30001 } media_status_t;
typedef struct AMediaFormat AMediaFormat;
AMediaFormat *AMediaFormat_new(void);
void AMediaFormat_delete(AMediaFormat *f);
void AMediaFormat_setString(AMediaFormat *f, const char *k, const char *v);
void AMediaFormat_setInt32(AMediaFormat *f, const char *k, int32_t v);
void AMediaFormat_setBuffer(AMediaFormat *f, const char *k, const void *d, size_t n);
const char *AMediaFormat_toString(AMediaFormat *f);
