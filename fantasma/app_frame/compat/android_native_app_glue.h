/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
#pragma once
#include <android/configuration.h>
#include <android/native_activity.h>
struct android_app;
struct android_poll_source { void (*process)(struct android_app *app, struct android_poll_source *src); };
struct android_app { ANativeActivity *activity; AConfiguration *config; volatile int destroyRequested; void (*onAppCmd)(struct android_app *app, int32_t cmd); };
enum { APP_CMD_RESUME = 11, APP_CMD_PAUSE = 13, APP_CMD_DESTROY = 15 };
int ALooper_pollOnce(int timeout_ms, int *fd, int *events, void **data);
void android_main(struct android_app *app);
