/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 LPZ (NexoVR). Additional terms under GPL section 7: see NOTICE.md
 * So o que os testes no PC precisam do log do Android. */
#pragma once
enum { ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5 };
int __android_log_write(int prio, const char *tag, const char *texto);
