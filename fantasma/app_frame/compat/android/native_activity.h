/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
#pragma once
#include <jni.h>
#include <android/asset_manager.h>
typedef struct ANativeActivity { JavaVM *vm; jobject clazz; const char *externalDataPath; AAssetManager *assetManager; } ANativeActivity;
void ANativeActivity_finish(ANativeActivity *a);
