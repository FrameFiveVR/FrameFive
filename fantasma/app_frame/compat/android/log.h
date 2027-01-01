/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026-2027 FrameFiveVR (FrameFive). Additional terms under GPL section 7: see NOTICE.md
 * FrameFive: the small part of Android that the NexoVR headset app uses, on SteamOS. Based on NexoVR by LPZ. */
#pragma once
enum { ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5 };
int __android_log_write(int prio, const char *tag, const char *text);
