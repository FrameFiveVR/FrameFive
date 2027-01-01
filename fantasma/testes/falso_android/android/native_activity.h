/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * So o que o teste no PC precisa da atividade do Android. */
#pragma once
#include <jni.h>
struct AAssetManager;
typedef struct { JavaVM *vm; jobject clazz; const char *externalDataPath; struct AAssetManager *assetManager; } ANativeActivity;
