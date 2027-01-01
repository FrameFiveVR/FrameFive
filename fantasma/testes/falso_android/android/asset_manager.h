/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * So o que o teste no PC precisa dos arquivos de dentro do app. */
#pragma once
#include <stddef.h>
#include <sys/types.h>
typedef struct AAssetManager AAssetManager;
typedef struct AAsset AAsset;
enum { AASSET_MODE_BUFFER = 3 };
AAsset *AAssetManager_open(AAssetManager *m, const char *nome, int modo);
const void *AAsset_getBuffer(AAsset *a);
off64_t AAsset_getLength64(AAsset *a);
void AAsset_close(AAsset *a);
